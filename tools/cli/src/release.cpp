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
#include "release_pipeline.h"
#include "release_remote.h"
#include "release_secret.h"

namespace fns::cli {
namespace fs = std::filesystem;

namespace {

// Q1 标灰口径＝cli_common::target_supported_here（与 fns package 共用）。
// json/jq/git 前缀/github_repo 探测等共用件已提至 cli_common/release_config（同源，勿复制）。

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
    std::cout << "fns: trust_tier: " << (cfg.trust_tier.empty() ? "high（缺省＝既有必填口径）" : cfg.trust_tier)
              << (cfg.keyless()
                      ? " ＝ keyless：sign(manifest) 跳过、verify 改核裸清单（应用侧须走 Simple 档）"
                      : std::string())
              << "\n";
    std::cout << "fns: 阶段: plan -> build -> package -> sign(binary) -> manifest -> "
                 "sign(manifest) -> verify -> upload-assets -> tag -> publish-release -> status\n";
    for (const std::string& target : cfg.targets) {
        std::cout << "fns: target " << target << ": "
                  << (target_supported_here(target) ? "计划产出" : "标灰跳过（非当前平台，Q1）")
                  << "\n";
    }
    std::cout << "fns: 凭据 fns-sign: "
              << (cfg.keyless()
                      ? "keyless 通道不需要（配 secret_key_ref 即回到签名通道，届时必需要件）"
                      : (tool_on_path("fns-sign") ? "可用" : "缺（PATH 未找到；执行链必需要件）"))
              << "\n";
    std::string ref_note;
    const SecretRefState ref_state = probe_secret_ref(cfg.secret_key_ref, project, ref_note);
    const char* ref_label = cfg.keyless() ? "未配置（keyless 通道按设计为空）"
                                : ref_state == SecretRefState::kFileOk ? "可用（路径）"
                                                                       : "不可用（执行链将停）";
    std::cout << "fns: 凭据 secret_key_ref " << cfg.secret_key_ref << ": " << ref_label
              << (cfg.keyless() || ref_note.empty() ? std::string() : " — " + ref_note) << "\n";
#if defined(__APPLE__)
    const std::string notary_missing = macos_notary_missing_env();
    const bool any_notary_env = !get_env("FNS_NOTARY_APPLE_ID").empty() ||
                                !get_env("FNS_NOTARY_PASSWORD").empty() ||
                                !get_env("FNS_NOTARY_TEAM_ID").empty();
    std::string notary_state;
    if (notary_missing.empty()) {
        notary_state = "env 凭据在位";
    } else if (any_notary_env) {
        notary_state = "env 凭据不完整（缺 " + notary_missing + "）＝脚本不走 env 路";
        notary_state += cfg.notarize_profile.empty()
                            ? std::string("，§5.3 黄列降级，非停")
                            : "，仅剩 keychain-profile=" + cfg.notarize_profile + "（未验证存在性）";
    } else if (!cfg.notarize_profile.empty()) {
        notary_state = "keychain-profile=" + cfg.notarize_profile + "（未验证 profile 存在性）";
    } else {
        notary_state = "skipped(no-credential) 预警（§5.3 黄列降级，非停）";
    }
    std::cout << "fns: mac 公证: " << notary_state << "\n";
#endif
    std::string repo;
    std::string repo_error;
    if (!resolve_github_repo(cfg, project, repo, repo_error)) {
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
            const auto asset_count = split_nonempty_lines(assets.output);
            std::cout << "fns: 远端资产数: "
                      << (assets.code == 0 && !asset_count.empty() ? asset_count[0] : "未探测")
                      << "\n";
        }
    }
    std::cout << "fns: 交互门: 到达 upload-assets 前默认停等确认；--yes 跳过（CI 用）\n";
    std::cout << "fns: dry-run 完成（零写操作）\n";
    return 0;
}

}  // namespace

// status：tag/Release/资产/清单信封实况复查＋Q2 版本一致性；Gitee 预留列（Q5）。
// 资产配对＝CI 真实约定（gen_release_manifest 产物名）：信封 manifest-*.json ＋
// payload manifest-*.payload.json（v2＝单份 manifest-feed 覆盖全平台），逐个复查，任一红即残缺。
// keyless（trust_tier=simple 且未配私钥）读回面：本档按设计不产信封，故复查对象换成裸清单，
// 只核「清单上传了没」＋「version 与 tag 一致」两件——作者性证据在这一档不存在，不得假绿。
std::vector<std::string> payload_names_of(const RemoteRelease& rel) {
    std::vector<std::string> out;
    for (const RemoteAsset& asset : rel.assets) {
        std::string lower = asset.name;
        for (char& c : lower) {
            c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
        }
        if (lower.rfind("manifest-", 0) == 0 && lower.ends_with(".payload.json")) {
            out.push_back(asset.name);
        }
    }
    return out;
}

bool status_payload_versions(const std::string& repo, const std::string& tag,
                             const ReleaseConfig& cfg, const std::vector<std::string>& payloads) {
    std::error_code ec;
    const fs::path tmp =
        fs::temp_directory_path(ec) /
        ("fns-release-status-keyless-" + repo.substr(0, repo.find('/')) + "-" +
         std::to_string(std::chrono::steady_clock::now().time_since_epoch().count()));
    fs::create_directories(tmp, ec);
    bool ok = true;
    for (const std::string& payload : payloads) {
        run_capture("gh release download " + tag + " --repo " + repo + " --dir \"" + tmp.string() +
                        "\" --pattern \"" + payload + "\" 2>&1",
                    false);
        if (!fs::exists(tmp / payload, ec)) {
            ok = false;
            std::cout << "fns: [version:" << payload << "] 未复查（payload 下载失败）\n";
            continue;
        }
        const std::string manifest_version =
            json_string_field(read_file_text(tmp / payload), "version");
        const bool version_ok = manifest_version == cfg.version;
        ok = ok && version_ok;
        std::cout << "fns: [version:" << payload << "] tag=" << cfg.version
                  << " manifest=" << (manifest_version.empty() ? "未读出" : manifest_version) << " "
                  << (version_ok ? "一致（keyless：无信封可验，黄列＝无作者性证据）"
                                 : "不一致（红，Q2）")
                  << "\n";
    }
    fs::remove_all(tmp, ec);
    return ok;
}

int release_status(const fs::path& project) {
    ReleaseConfig cfg;
    std::string error;
    if (!load(project, cfg, error)) {
        return reject_missing_config(error);
    }
    std::string repo;
    if (!resolve_github_repo(cfg, project, repo, error)) {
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
    const std::string bare_tag = bare.code != 0     ? "未探测（git 不可达或私有仓未授权）"
                                 : bare.output.empty()
                                     ? "缺（Release 存在但 tag 未推＝半发布）"
                                     : "存在";
    std::cout << "fns: [tag] " << bare_tag << "\n";
    if (bare.code == 0 && bare.output.empty()) {
        red = true;
    }

    RemoteRelease rel;
    std::string rel_error;
    gh_release_view(repo, tag, rel, rel_error);
    if (!rel.exists) {
        std::cout << "fns: [release] 缺（红）" << (rel_error.empty() ? "" : " — " + rel_error)
                  << "\n";
        std::cout << "fns: [gitee] 预留（v1 不实装，Q5）\n";
        fail("status 结论: 残缺（Release 未发布）");
        return 1;
    }
    if (rel.draft) {
        red = true;
        std::cout << "fns: [release] 存在但仍是草稿（红：publish-release 未走）\n";
    } else {
        std::cout << "fns: [release] 存在\n";
    }
    std::cout << "fns: [assets] " << rel.assets.size() << " 项\n";

    std::vector<std::string> envelopes;
    for (const RemoteAsset& asset : rel.assets) {
        std::string lower = asset.name;
        for (char& c : lower) {
            c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
        }
        if (lower.rfind("manifest-", 0) == 0 && lower.ends_with(".json") &&
            !lower.ends_with(".payload.json")) {
            envelopes.push_back(asset.name);
        }
    }
    if (envelopes.empty() && cfg.keyless()) {
        const std::vector<std::string> payloads = payload_names_of(rel);
        if (payloads.empty()) {
            red = true;
            std::cout << "fns: [manifest] 缺（keyless 通道也无 manifest-*.payload.json＝清单未上传）\n";
        } else {
            std::cout << "fns: [manifest] 裸清单 " << payloads.size()
                      << " 份（keyless：无信封属本档设计，黄列＝无作者性证据）\n";
            red = red || !status_payload_versions(repo, tag, cfg, payloads);
        }
    } else if (envelopes.empty()) {
        red = true;
        std::cout << "fns: [manifest] 缺（无 manifest-*.json 信封资产＝未签禁传的镜像面）\n";
    } else {
        const fs::path signer = resolve_signer({});
        if (signer.empty()) {
            red = true;
            std::cout << "fns: [verify] 未复查（fns-sign 不在 PATH，FNS_SIGN_PATH 亦未指向）\n";
        } else {
            std::error_code ec;
            const fs::path tmp =
                fs::temp_directory_path(ec) /
                ("fns-release-status-" + repo.substr(0, repo.find('/')) + "-" +
                 std::to_string(std::chrono::steady_clock::now().time_since_epoch().count()));
            fs::create_directories(tmp, ec);
            const fs::path pub = tmp / "public.hex";
            {
                std::ofstream pub_file(pub);
                pub_file << cfg.public_key << "\n";
            }
            for (const std::string& envelope : envelopes) {
                const std::string payload =
                    envelope.substr(0, envelope.size() - 5) + ".payload.json";
                run_capture("gh release download " + tag + " --repo " + repo + " --dir \"" +
                                tmp.string() + "\" --pattern \"" + payload + "\" 2>&1",
                            false);
                run_capture("gh release download " + tag + " --repo " + repo + " --dir \"" +
                                tmp.string() + "\" --pattern \"" + envelope + "\" 2>&1",
                            false);
                const Captured verify =
                    run_capture("\"" + signer.string() + "\" verify --manifest \"" +
                                    (tmp / payload).string() + "\" --envelope \"" +
                                    (tmp / envelope).string() + "\" --key \"" + pub.string() +
                                    "\" 2>&1",
                                false);
                const bool verify_ok = verify.code == 0 && fs::exists(tmp / envelope, ec);
                red = red || !verify_ok;
                std::cout << "fns: [" << envelope << "] "
                          << (verify_ok ? "公钥重验签通过" : "验签不通过（红，版本以线上为准）")
                          << "\n";
                if (!verify_ok) {
                    for (const std::string& line : split_nonempty_lines(verify.output)) {
                        std::cout << "fns:   " << line << "\n";
                    }
                }
                if (fs::exists(tmp / payload, ec)) {
                    const std::string manifest_version =
                        json_string_field(read_file_text(tmp / payload), "version");
                    const bool version_ok = manifest_version == cfg.version;
                    red = red || !version_ok;
                    std::cout << "fns: [version:" << envelope
                              << "] tag=" << cfg.version
                              << " manifest=" << (manifest_version.empty() ? "未读出"
                                                                           : manifest_version)
                              << " " << (version_ok ? "一致" : "不一致（红，Q2）") << "\n";
                } else {
                    red = true;
                    std::cout << "fns: [version:" << envelope << "] 未复查（payload 下载失败）\n";
                }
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
    if (status_mode) {
        return release_status(project);
    }
    if (dry_run) {
        return release_dry_run(project);
    }
    return release_execute(fs::path(argv[0]), project, assume_yes);
}

}  // namespace fns::cli
