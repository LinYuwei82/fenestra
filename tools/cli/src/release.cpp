// `fns release` WP-B：--dry-run 计划表＋status 实况复查（零写操作，读远端）。
// 判据对齐 docs/catchup-release-chain.md §4 读侧子集：探测失败如实标注，不得假绿。
#include "release.h"

#include <cctype>
#include <chrono>
#include <cstdlib>
#include <filesystem>
#include <fstream>
#include <iostream>
#include <sstream>
#include <string>
#include <string_view>
#include <vector>

#include "cli_common.h"
#include "proc.h"
#include "release_config.h"

namespace fns::cli {
namespace fs = std::filesystem;

namespace {

std::string trim(std::string_view text) {
    std::size_t begin = 0;
    while (begin < text.size() && std::isspace(static_cast<unsigned char>(text[begin])) != 0) {
        ++begin;
    }
    std::size_t end = text.size();
    while (end > begin && std::isspace(static_cast<unsigned char>(text[end - 1])) != 0) {
        --end;
    }
    return std::string(text.substr(begin, end - begin));
}

std::vector<std::string> split_lines(const std::string& text) {
    std::vector<std::string> lines;
    std::istringstream stream(text);
    std::string line;
    while (std::getline(stream, line)) {
        const std::string cut = trim(line);
        if (!cut.empty()) {
            lines.push_back(cut);
        }
    }
    return lines;
}

// Q1 裁决：当前环境不产出的目标＝标灰跳过，不报错。
bool supported_here(const std::string& target) {
#if defined(_WIN32)
    return target == "zip" || target == "nsis" || target == "msi";
#elif defined(__APPLE__)
    return target == "zip" || target == "dmg";
#else
    return target == "zip" || target == "deb" || target == "appimage";
#endif
}

// jq 表达式按平台加引号（cmd 不认单引号；表达式内不含双引号）。
std::string jq_arg(const std::string& expr) {
#if defined(_WIN32)
    return "\"" + expr + "\"";
#else
    return "'" + expr + "'";
#endif
}

// github_repo 解析：配置优先，缺省 git remote 探测（§3）。owner/name 校验。
bool parse_owner_repo(const std::string& raw, std::string& repo) {
    std::string text = raw;
    const std::size_t host = text.find("github.com");
    if (host == std::string::npos) {
        // 已是 owner/name 形态？
        const std::size_t slash = text.find('/');
        if (slash == std::string::npos || slash == 0 || slash + 1 >= text.size() ||
            text.find(' ') != std::string::npos) {
            return false;
        }
        repo = trim(text);
        return true;
    }
    text = text.substr(host + std::string_view("github.com").size());
    while (!text.empty() && (text.front() == ':' || text.front() == '/')) {
        text.erase(text.begin());
    }
    if (text.ends_with(".git")) {
        text = text.substr(0, text.size() - 4);
    }
    const std::size_t slash = text.find('/');
    if (slash == std::string::npos || slash == 0 || slash + 1 >= text.size()) {
        return false;
    }
    repo = text.substr(0, slash) + "/" + trim(text.substr(slash + 1));
    return repo.find(' ') == std::string::npos;
}

bool resolve_repo(const ReleaseConfig& cfg, const fs::path& project, std::string& repo,
                  std::string& error) {
    if (!cfg.github_repo.empty()) {
        if (parse_owner_repo(cfg.github_repo, repo)) {
            return true;
        }
        error = "release.github_repo 非 owner/name 也非 github.com URL: \"" + cfg.github_repo + "\"";
        return false;
    }
    for (const char* remote : {"origin", "github"}) {
        const Captured probe = run_capture(
            "git -C \"" + project.string() + "\" remote get-url " + remote + " 2>&1", false);
        if (probe.code == 0 && parse_owner_repo(trim(probe.output), repo)) {
            return true;
        }
    }
    error = "未能探测 GitHub 目标仓。修复：在 Fenestra.toml 声明 release.github_repo = "
            "\"owner/name\"，或为项目配置 origin/github remote";
    return false;
}

// 清单 JSON 的顶层字符串字段最小提取（status 的 version 回读；非通用解析器）。
std::string json_string_field(const std::string& text, const std::string& key) {
    const std::string pattern = "\"" + key + "\"";
    const std::size_t key_at = text.find(pattern);
    if (key_at == std::string::npos) {
        return {};
    }
    const std::size_t colon = text.find(':', key_at + pattern.size());
    if (colon == std::string::npos) {
        return {};
    }
    const std::size_t open = text.find('"', colon + 1);
    if (open == std::string::npos) {
        return {};
    }
    const std::size_t close = text.find('"', open + 1);
    if (close == std::string::npos) {
        return {};
    }
    return text.substr(open + 1, close - open - 1);
}

std::string read_file_text(const fs::path& path) {
    std::ifstream file(path);
    std::stringstream buffer;
    buffer << file.rdbuf();
    return buffer.str();
}

bool load(const fs::path& project, ReleaseConfig& cfg, std::string& error) {
    return parse_release_config(project / "Fenestra.toml", cfg, error);
}

int reject_missing_config(const std::string& error) {
    fail(error);
    return 1;
}

// dry-run：plan→探测，全只读（§4 读侧子集）。探测不可用＝如实标注，不影响 exit 0。
int release_dry_run(const fs::path& project) {
    ReleaseConfig cfg;
    std::string error;
    if (!load(project, cfg, error)) {
        return reject_missing_config(error);
    }
    std::error_code ec;
    const fs::path abs = fs::weakly_canonical(project, ec);
    const std::string tag = cfg.tag_prefix + cfg.version;
    std::cout << "fns: release dry-run (只读，零写操作)\n";
    std::cout << "fns: project=" << abs.string() << " tag=" << tag << " channel=" << cfg.channel
              << "\n";
    std::cout << "fns: 阶段: plan -> build -> package -> sign(binary) -> manifest -> "
                 "sign(manifest) -> verify -> upload-assets -> tag -> publish-release -> status\n";
    for (const std::string& target : cfg.targets) {
        std::cout << "fns: target " << target << ": "
                  << (supported_here(target) ? "计划产出" : "标灰跳过（非当前平台，Q1）") << "\n";
    }
    std::cout << "fns: 凭据 fns-sign: "
              << (tool_on_path("fns-sign") ? "可用" : "缺（PATH 未找到；执行链必需要件）") << "\n";
    std::string ref_note;
    const SecretRefState ref_state = probe_secret_ref(cfg.secret_key_ref, project, ref_note);
    const char* ref_label = ref_state == SecretRefState::kFileOk      ? "可用（路径）"
                            : ref_state == SecretRefState::kValueOk   ? "可用（128-hex 值）"
                                                                      : "不可用（执行链将停）";
    std::cout << "fns: 凭据 secret_key_ref: " << ref_label << " — " << ref_note << "\n";
#if defined(__APPLE__)
    const bool notary_env = std::getenv("FNS_NOTARY_APPLE_ID") != nullptr &&
                            std::getenv("FNS_NOTARY_PASSWORD") != nullptr;
    std::cout << "fns: mac 公证: "
              << (notary_env              ? "env 凭据在位"
                  : !cfg.notarize_profile.empty()
                      ? "keychain-profile=" + cfg.notarize_profile + "（未验证 profile 存在性）"
                      : "skipped(no-credential) 预警（§5.3 黄列降级，非停）")
              << "\n";
#endif
    std::string repo;
    std::string repo_error;
    if (!resolve_repo(cfg, project, repo, repo_error)) {
        std::cout << "fns: 远端探测: 未探测 — " << repo_error << "\n";
    } else if (!tool_on_path("gh")) {
        std::cout << "fns: 远端探测: 未探测（gh 未安装）repo=" << repo << " tag=" << tag << "\n";
    } else {
        const Captured rel = run_capture("gh release view " + tag + " --repo " + repo +
                                             " --json tagName --jq " + jq_arg(".tagName") +
                                             " 2>&1",
                                         false);
        std::cout << "fns: 远端 Release: " << (rel.code == 0 ? "已存在" : "不存在") << " ("
                  << repo << " " << tag << ")\n";
        if (rel.code == 0) {
            const Captured assets = run_capture("gh release view " + tag + " --repo " + repo +
                                                    " --json assets --jq " +
                                                    jq_arg(".assets | length") + " 2>&1",
                                                false);
            std::cout << "fns: 远端资产数: "
                      << (assets.code == 0 ? trim(assets.output) : "未探测") << "\n";
        }
    }
    std::cout << "fns: 交互门: 到达 upload-assets 前默认停等确认；--yes 跳过（CI 用，WP-D 接线）\n";
    std::cout << "fns: dry-run 完成（零写操作）\n";
    return 0;
}

// 远端 git 探测禁交互（CI 无凭据时快速失败，不挂起等 prompt）。
std::string git_no_prompt_prefix() {
#if defined(_WIN32)
    return "set GIT_TERMINAL_PROMPT=0&& ";
#else
    return "GIT_TERMINAL_PROMPT=0 ";
#endif
}

// status：tag/Release/资产/manifest.sig 实况复查＋Q2 版本一致性；Gitee 预留列（Q5）。
int release_status(const fs::path& project) {
    ReleaseConfig cfg;
    std::string error;
    if (!load(project, cfg, error)) {
        return reject_missing_config(error);
    }
    std::string repo;
    if (!resolve_repo(cfg, project, repo, error)) {
        return reject_missing_config(error);
    }
    if (!tool_on_path("gh")) {
        fail("fns release status 需要 gh（GitHub CLI）在线复查清单。修复：安装 gh 或改用真机轮");
        return 1;
    }
    const std::string tag = cfg.tag_prefix + cfg.version;
    bool red = false;
    std::cout << "fns: release status " << repo << " " << tag << "\n";

    const Captured bare = run_capture(
        git_no_prompt_prefix() + "git ls-remote --tags https://github.com/" + repo +
        " refs/tags/" + tag + " 2>&1", false);
    const std::string bare_tag = bare.code != 0       ? "未探测（git 不可达或私有仓未授权）"
                                 : split_lines(bare.output).empty()
                                     ? "缺（Release 存在但 tag 未推＝半发布）"
                                     : "存在";
    std::cout << "fns: [tag] " << bare_tag << "\n";

    const Captured rel = run_capture("gh release view " + tag + " --repo " + repo +
                                         " --json tagName --jq " + jq_arg(".tagName") + " 2>&1",
                                     false);
    const bool release_exists = rel.code == 0 && trim(rel.output) == tag;
    if (!release_exists) {
        red = true;
    }
    std::cout << "fns: [release] " << (release_exists ? "存在" : "缺（红）") << "\n";
    if (!release_exists) {
        std::cout << "fns: [gitee] 预留（v1 不实装，Q5）\n";
        fail("status 结论: 残缺（Release 未发布）");
        return 1;
    }

    const Captured assets = run_capture("gh release view " + tag + " --repo " + repo +
                                            " --json assets --jq " +
                                            jq_arg(".assets[].name") + " 2>&1",
                                        false);
    const std::vector<std::string> names = assets.code == 0 ? split_lines(assets.output)
                                                            : std::vector<std::string>{};
    std::cout << "fns: [assets] " << names.size() << " 项\n";
    std::string payload_name;
    std::string envelope_name;
    for (const std::string& name : names) {
        const std::string lower = [&] {
            std::string out = name;
            for (char& c : out) {
                c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
            }
            return out;
        }();
        if (lower.find("manifest") == std::string::npos) {
            continue;
        }
        if (payload_name.empty() && lower.ends_with(".json")) {
            payload_name = name;
        }
        if (envelope_name.empty() && lower.ends_with(".sig")) {
            envelope_name = name;
        }
    }
    if (payload_name.empty() || envelope_name.empty()) {
        red = true;
        std::cout << "fns: [manifest] payload=" << (payload_name.empty() ? "缺" : "有")
                  << " sig=" << (envelope_name.empty() ? "缺（红：未签禁传的镜像面）" : "有") << "\n";
    }

    if (!payload_name.empty() && !envelope_name.empty()) {
        if (!tool_on_path("fns-sign")) {
            red = true;
            std::cout << "fns: [verify] 未复查（fns-sign 不在 PATH）\n";
        } else {
            std::error_code ec;
            const fs::path tmp =
                fs::temp_directory_path(ec) /
                ("fns-release-status-" + repo.substr(0, repo.find('/')) + "-" +
                 std::to_string(std::chrono::steady_clock::now().time_since_epoch().count()));
            fs::create_directories(tmp, ec);
            run_capture("gh release download " + tag + " --repo " + repo + " --dir \"" +
                            tmp.string() + "\" --pattern \"" + payload_name + "\" 2>&1",
                        false);
            run_capture("gh release download " + tag + " --repo " + repo + " --dir \"" +
                            tmp.string() + "\" --pattern \"" + envelope_name + "\" 2>&1",
                        false);
            const fs::path pub = tmp / "public.hex";
            {
                std::ofstream pub_file(pub);
                pub_file << cfg.public_key << "\n";
            }
            const Captured verify =
                run_capture("fns-sign verify --manifest \"" + (tmp / payload_name).string() +
                                "\" --envelope \"" + (tmp / envelope_name).string() +
                                "\" --key \"" + pub.string() + "\" 2>&1",
                            false);
            const bool verify_ok = verify.code == 0;
            red = red || !verify_ok;
            std::cout << "fns: [manifest.sig] "
                      << (verify_ok ? "线上清单公钥重验签通过" : "验签不通过（红，版本以线上为准）")
                      << "\n";
            if (verify.code != 0) {
                for (const std::string& line : split_lines(verify.output)) {
                    std::cout << "fns:   " << line << "\n";
                }
            }
            if (fs::exists(tmp / payload_name)) {
                const std::string manifest_version =
                    json_string_field(read_file_text(tmp / payload_name), "version");
                const bool version_ok = manifest_version == cfg.version;
                red = red || !version_ok;
                std::cout << "fns: [version] tag=" << cfg.version
                          << " manifest=" << (manifest_version.empty() ? "未读出" : manifest_version)
                          << " " << (version_ok ? "一致" : "不一致（红，Q2）") << "\n";
            } else {
                red = true;
                std::cout << "fns: [version] 未复查（清单下载失败）\n";
            }
            fs::remove_all(tmp, ec);
        }
    }
    std::cout << "fns: [gitee] 预留（v1 不实装，Q5）\n";
    if (red) {
        fail("status 结论: 残缺（见红列；半发布判定）");
        return 1;
    }
    std::cout << "fns: status 结论: 全列通过\n";
    return 0;
}

}  // namespace

int command_release(int argc, char** argv) {
    fs::path project = ".";
    bool dry_run = false;
    bool status_mode = false;
    bool assume_yes = false;
    for (int i = 2; i < argc; ++i) {
        const std::string_view arg = argv[i];
        if (arg == "status") {
            status_mode = true;
        } else if (arg == "--dry-run") {
            dry_run = true;
        } else if (arg == "--yes") {
            assume_yes = true;
        } else if (arg == "--dir" && i + 1 < argc) {
            project = argv[++i];
        } else {
            fail("fns release 未知参数: " + std::string(arg));
            return 2;
        }
    }
    (void)assume_yes;
    if (status_mode) {
        return release_status(project);
    }
    if (dry_run) {
        return release_dry_run(project);
    }
    fail(
        "fns release 执行链（build→package→sign→upload）尚未接线（WP-D，"
        "docs/catchup-release-chain.md §9）。当前仅支持: fns release --dir <project> --dry-run / "
        "fns release status --dir <project>");
    return 2;
}

}  // namespace fns::cli
