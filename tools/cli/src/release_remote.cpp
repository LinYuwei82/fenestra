// GitHub 远端读写实现（#10 WP-D）。判据纪律：写操作全部显式 --repo；判等只信服务端 digest。
#include "release_remote.h"

#include <cctype>
#include <iostream>
#include <set>
#include <string>

#include "cli_common.h"
#include "proc.h"

namespace fns::cli {
namespace fs = std::filesystem;

namespace {

std::string lower_copy(std::string text) {
    for (char& c : text) {
        c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
    }
    return text;
}

std::string repo_url(const std::string& repo) {
    return "https://github.com/" + repo;
}

std::string first_line(const std::string& text) {
    const std::size_t nl = text.find('\n');
    return nl == std::string::npos ? text : text.substr(0, nl);
}

// certutil 输出夹空格与头尾行；取中间 hex 行（仅 Windows 分支使用，非 win 编译面剔除）。
#if defined(_WIN32)
std::string extract_hex_line(const std::string& text) {
    for (const std::string& line : split_nonempty_lines(text)) {
        bool hex_line = true;
        for (const char c : line) {
            if (std::isxdigit(static_cast<unsigned char>(c)) == 0) {
                hex_line = false;
                break;
            }
        }
        if (hex_line && line.size() >= 40) {
            return line;
        }
    }
    return {};
}
#endif

}  // namespace

bool gh_release_view(const std::string& repo, const std::string& tag, RemoteRelease& out,
                     std::string& error) {
    out = RemoteRelease{};
    const Captured exists = run_capture("gh release view " + tag + " --repo " + repo +
                                            " --json tagName --jq " + jq_arg(".tagName") + " 2>&1",
                                        false);
    if (exists.code != 0) {
        error = "gh release view 失败: " + first_line(exists.output);
        return false;
    }
    out.exists = true;
    const Captured draft = run_capture("gh release view " + tag + " --repo " + repo +
                                           " --json isDraft --jq " + jq_arg(".isDraft") + " 2>&1",
                                       false);
    out.draft = draft.code == 0 && lower_copy(draft.output).find("true") != std::string::npos;
    const Captured names = run_capture("gh release view " + tag + " --repo " + repo +
                                           " --json assets --jq " + jq_arg(".assets[].name") +
                                           " 2>&1",
                                       false);
    const Captured digests = run_capture("gh release view " + tag + " --repo " + repo +
                                             " --json assets --jq " + jq_arg(".assets[].digest") +
                                             " 2>&1",
                                         false);
    const std::vector<std::string> name_list = split_nonempty_lines(names.output);
    const std::vector<std::string> digest_list = split_nonempty_lines(digests.output);
    for (std::size_t i = 0; i < name_list.size(); ++i) {
        out.assets.push_back({name_list[i], i < digest_list.size() ? digest_list[i] : ""});
    }
    return true;
}

bool local_sha256(const fs::path& file, std::string& hex, std::string& error) {
    const std::string quoted = "\"" + file.string() + "\"";
#if defined(_WIN32)
    const Captured probe = run_capture("certutil -hashfile " + quoted + " SHA256 2>&1", false);
    hex = extract_hex_line(probe.output);
#else
    Captured probe = run_capture("sha256sum " + quoted + " 2>&1", false);
    if (probe.code != 0) {
        probe = run_capture("shasum -a 256 " + quoted + " 2>&1", false);
    }
    const std::string first = first_line(probe.output);
    const std::size_t space = first.find(' ');
    hex = probe.code == 0 && space != std::string::npos ? first.substr(0, space) : "";
#endif
    if (hex.size() != 64) {
        error = "无法计算本地 sha256（工具缺失或文件不可读）: " + file.string();
        return false;
    }
    hex = lower_copy(hex);
    return true;
}

bool gh_upload_asset(const std::string& repo, const std::string& tag, const fs::path& file,
                     std::string& error) {
    const Captured done = run_capture("gh release upload " + tag + " \"" + file.string() +
                                          "\" --repo " + repo + " 2>&1",
                                      true);
    if (done.code != 0) {
        error = "gh release upload 失败: " + first_line(done.output);
        return false;
    }
    return true;
}

bool gh_create_draft(const std::string& repo, const std::string& tag, const std::string& sha,
                     const std::string& title, const std::string& notes_file, bool prerelease,
                     std::string& error) {
    RemoteRelease view;
    std::string view_error;
    if (gh_release_view(repo, tag, view, view_error) && view.exists) {
        return true;  // 幂等：草稿/已存在＝不重建
    }
    std::string command = "gh release create " + tag + " --repo " + repo +
                          " --draft --target " + sha + " --title \"" + title + "\"";
    if (!notes_file.empty()) {
        command += " --notes-file \"" + notes_file + "\"";
    }
    if (prerelease) {
        command += " --prerelease";
    }
    const Captured made = run_capture(command + " 2>&1", true);
    if (made.code != 0) {
        error = "gh release create（草稿）失败: " + first_line(made.output);
        return false;
    }
    return true;
}

bool gh_publish(const std::string& repo, const std::string& tag, bool prerelease,
                std::string& error) {
    RemoteRelease view;
    std::string view_error;
    if (!gh_release_view(repo, tag, view, view_error)) {
        error = view_error;
        return false;
    }
    if (!view.exists) {
        error = "publish-release 前置缺失：Release 不存在（先跑 upload-assets）";
        return false;
    }
    if (!view.draft) {
        std::cout << "fns: publish-release: 已是发布态，跳过（幂等）\n";
        return true;
    }
    // --latest 只在 stable 加（prerelease 钉 latest＝把 beta 顶成「最新」，语义反了）。
    const std::string latest_flag = prerelease ? "" : " --latest";
    const Captured done = run_capture(
        "gh release edit " + tag + " --repo " + repo + " --draft=false" + latest_flag + " 2>&1",
        true);
    if (done.code != 0) {
        error = "gh release edit 发布失败: " + first_line(done.output);
        return false;
    }
    return true;
}

int tag_on_remote(const std::string& repo, const std::string& tag) {
    const Captured probe = run_capture(
        git_no_prompt_prefix() + "git ls-remote --tags " + repo_url(repo) + " refs/tags/" + tag +
            " 2>&1",
        false);
    if (probe.code != 0) {
        return -1;
    }
    return split_nonempty_lines(probe.output).empty() ? 0 : 1;
}

bool push_tag(const fs::path& project, const std::string& repo, const std::string& tag,
              const std::string& sha, std::string& error) {
    const std::string git = "git -C \"" + project.string() + "\" ";
    const Captured local =
        run_capture(git + "rev-parse -q --verify refs/tags/" + tag + " 2>&1", false);
    if (local.code != 0) {
        const Captured made = run_capture(git + "tag " + tag + " " + sha + " 2>&1", true);
        if (made.code != 0) {
            error = "git tag 创建失败: " + first_line(made.output);
            return false;
        }
    }
    // remote 名探测：URL 含 github.com/<repo>（.git 后缀容忍）者即目标；缺省直推 https。
    std::string remote_name;
    const Captured remotes = run_capture(git + "remote -v 2>&1", false);
    if (remotes.code == 0) {
        const std::string needle = repo_url(repo);
        for (const std::string& line : split_nonempty_lines(remotes.output)) {
            if (line.find(needle) != std::string::npos) {
                const std::size_t tab = line.find('\t');
                const auto head = split_nonempty_lines(line.substr(0, tab));
                if (!head.empty()) {
                    remote_name = head[0];
                }
                break;
            }
        }
    }
    const Captured pushed = run_capture(
        git_no_prompt_prefix() + git +
            (remote_name.empty() ? "push " + repo_url(repo) + ".git " + tag + ":" + tag
                                 : "push " + remote_name + " " + tag) +
            " 2>&1",
        true);
    if (pushed.code != 0) {
        error = "git push tag 失败: " + first_line(pushed.output);
        return false;
    }
    return true;
}

long count_prefixed_tags(const std::string& repo, const std::string& prefix) {
    const Captured probe =
        run_capture(git_no_prompt_prefix() + "git ls-remote --tags " + repo_url(repo) + " 2>&1",
                    false);
    if (probe.code != 0) {
        return -1;
    }
    // 行形态＝"<sha>\trefs/tags/<name>"（附注 tag 另有 "<name>^{}" 剥皮行，同一 tag 只计一次）。
    const std::string needle = "refs/tags/";
    std::set<std::string> seen;
    for (const std::string& line : split_nonempty_lines(probe.output)) {
        const std::size_t at = line.find(needle);
        if (at == std::string::npos) {
            continue;
        }
        std::string name = line.substr(at + needle.size());
        if (name.ends_with("^{}")) {
            name.erase(name.size() - 3);
        }
        if (name.rfind(prefix, 0) == 0) {
            seen.insert(name);
        }
    }
    return static_cast<long>(seen.size());
}

}  // namespace fns::cli
