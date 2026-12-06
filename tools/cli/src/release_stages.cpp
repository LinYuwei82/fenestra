// 执行链阶段实现（#10 WP-D，docs/catchup-release-chain.md §4/§5.3/§5.4）：
// 编排与状态机在 release_pipeline.cpp，本文件只落阶段动作与如实回显。
#include "release_stages.h"

#include <algorithm>
#include <filesystem>
#include <fstream>
#include <iostream>
#include <string>
#include <system_error>
#include <vector>

#include "cli_common.h"
#include "proc.h"
#include "release_remote.h"
#include "release_secret.h"

namespace fns::cli {
namespace fs = std::filesystem;

namespace {

// fns 既有链＝shell 字符串拼接，调用方负责引号（与 package_cmd 同口径）。
std::string package_command(const ReleaseCtx& ctx) {
    return rel_quote(ctx.self.string()) + " package --dir " + rel_quote(ctx.project.string()) +
           " --out " + rel_quote(ctx.assets.string()) + " --targets " + rel_join(ctx.cfg.targets, ",") +
           " 2>&1";
}

// Windows 的 Store 应用执行别名让 where python3 恒真、执行却退 9009，故选中判据＝实际跑通一次。
std::string usable_python() {
    for (const std::string& cand : {std::string("python3"), std::string("python")}) {
        if (!tool_on_path(cand)) {
            continue;
        }
        const Captured probe = run_capture(cand + " -c \"print(1)\" 2>&1", false);
        if (probe.code == 0) {
            return cand;
        }
    }
    return {};
}

// 签名脚本的 status 行如实回显（skipped/unsigned＝黄列，不冒充绿，§5.3/§5.4）。
void report_sign_status(const std::string& label, const Captured& out) {
    std::string status = "未回显";
    for (const std::string& line : split_nonempty_lines(out.output)) {
        const std::size_t at = line.find("status:");
        if (at == std::string::npos) {
            continue;
        }
        status = line.substr(at + std::string("status:").size());
        while (!status.empty() && status.front() == ' ') {
            status.erase(status.begin());
        }
    }
    if (out.code != 0) {
        status = "脚本失败（exit " + std::to_string(out.code) + "）: " + rel_first_line(out.output);
    }
    std::cout << "fns: sign(binary) " << label << ": " << status
              << (status == "signed" ? "" : "（黄列：§5.3 分级降级，链继续）") << "\n";
}

// 私钥不进子进程环境（§5.2）：清掉 FNS_UPDATE_SIGNING_KEY，签名交 sign(manifest) 用物化文件。
// 同时钉死子进程 IO 码页＝消费项目的 gen_release_manifest.py 副本可能是旧版（中文诊断行在
// cp1252 控制台会 UnicodeEncodeError 退 1，Windows hosted runner 真机判例），由 CLI 侧兜住。
std::string python_child_env_prefix() {
#if defined(_WIN32)
    return "set FNS_UPDATE_SIGNING_KEY=&& set FNS_ORCHESTRATION=1&& set PYTHONIOENCODING=utf-8&& ";
#else
    return "env -u FNS_UPDATE_SIGNING_KEY FNS_ORCHESTRATION=1 PYTHONIOENCODING=utf-8 ";
#endif
}

std::vector<fs::path> payloads_of(const fs::path& dir) {
    std::vector<fs::path> out;
    for (const fs::path& file : list_asset_files(dir)) {
        const std::string name = file.filename().string();
        if (name.rfind("manifest-", 0) == 0 && name.ends_with(".payload.json")) {
            out.push_back(file);
        }
    }
    return out;
}

// manifest-<p>.payload.json <-> manifest-<p>.json（CI 真实产物名约定，勿改口径）。
std::string envelope_for(const fs::path& name) {
    const std::string suffix = ".payload.json";
    if (name.filename().string().ends_with(suffix)) {
        return name.filename().string().substr(0, name.filename().string().size() - suffix.size()) +
               ".json";
    }
    return name.filename().string().substr(0, name.filename().string().size() - std::string(".json").size()) +
           ".payload.json";
}

std::vector<fs::path> envelopes_of(const fs::path& dir) {
    std::vector<fs::path> out;
    for (const fs::path& file : list_asset_files(dir)) {
        const std::string name = file.filename().string();
        if (name.rfind("manifest-", 0) == 0 && name.ends_with(".json") &&
            !name.ends_with(".payload.json")) {
            out.push_back(file);
        }
    }
    return out;
}

// digest 判等计划：远端已有且服务端 digest 相同＝跳过；同名异内容/判等不可用＝停手不覆盖。
bool plan_uploads(const ReleaseCtx& ctx, const RemoteRelease& rel, std::vector<fs::path>& files,
                  std::vector<std::string>& names, std::string& error) {
    std::vector<fs::path> all = list_asset_files(ctx.assets);
    const std::vector<fs::path> manifests = list_asset_files(ctx.manifests);
    all.insert(all.end(), manifests.begin(), manifests.end());
    for (const fs::path& file : all) {
        const std::string name = file.filename().string();
        std::string remote_digest;
        bool found = false;
        for (const RemoteAsset& asset : rel.assets) {
            if (asset.name == name) {
                remote_digest = asset.digest;
                found = true;
                break;
            }
        }
        if (!found) {
            files.push_back(file);
            names.push_back(name);
            continue;
        }
        if (remote_digest.empty()) {
            error = "远端已有 " + name + " 但服务端 digest 不可用＝无法判等（§4：不覆盖，停手）";
            return false;
        }
        // digest 只认 gh 的 `sha256:<hex>` 形态：拿不到前缀＝值不是摘要（gh 版本差异/子进程报错串混入），
        // 此时判「内容不同」会把工具链故障伪装成半发布冲突，必须分开报。
        if (remote_digest.rfind("sha256:", 0) != 0) {
            error = "远端 digest 格式无法解析（预期 sha256: 前缀，§4：不覆盖，停手） name=" + name +
                    " raw=" + remote_digest;
            return false;
        }
        std::string hex;
        if (!local_sha256(file, hex, error)) {
            return false;
        }
        if (remote_digest == "sha256:" + hex) {
            std::cout << "fns: upload-assets: " << name << " 同内容跳过（digest 判等）\n";
            continue;
        }
        error = "远端已有 " + name + " 且内容不同＝半发布冲突（§4：不覆盖，停手） local=sha256:" +
                hex + " remote=" + remote_digest;
        return false;
    }
    return true;
}

}  // namespace

std::string rel_quote(const std::string& text) {
    return "\"" + text + "\"";
}

std::string rel_join(const std::vector<std::string>& items, const std::string& sep) {
    std::string out;
    for (std::size_t i = 0; i < items.size(); ++i) {
        if (i != 0) {
            out += sep;
        }
        out += items[i];
    }
    return out;
}

std::string rel_first_line(const std::string& text) {
    const std::size_t nl = text.find('\n');
    return nl == std::string::npos ? text : text.substr(0, nl);
}

std::vector<fs::path> list_asset_files(const fs::path& dir) {
    std::vector<fs::path> files;
    std::error_code ec;
    if (!fs::is_directory(dir, ec)) {
        return files;
    }
    for (const fs::directory_entry& entry : fs::directory_iterator(dir, ec)) {
        if (!entry.is_regular_file(ec)) {
            continue;
        }
        const std::string name = entry.path().filename().string();
        if (name.rfind(".stage", 0) == 0) {
            continue;
        }
        files.push_back(entry.path());
    }
    std::sort(files.begin(), files.end(), [](const fs::path& a, const fs::path& b) {
        return a.filename().string() < b.filename().string();
    });
    return files;
}

fs::path resolve_scripts_dir(const fs::path& project) {
    std::error_code ec;
    const std::string root = get_env("FENESTRA_ROOT");
    if (!root.empty() &&
        fs::is_regular_file(fs::path(root) / "scripts" / "gen_release_manifest.py", ec)) {
        return fs::path(root) / "scripts";
    }
    if (fs::is_regular_file(project / "scripts" / "gen_release_manifest.py", ec)) {
        return project / "scripts";
    }
    return {};
}

// —— plan：seq（远端 tag 计数+1）、sha（HEAD）、目录骨架、计划回显 ——
bool stage_plan(ReleaseCtx& ctx) {
    if (ctx.st.seq.empty()) {
        const long count = count_prefixed_tags(ctx.repo, ctx.cfg.tag_prefix);
        if (count < 0) {
            fail("plan: 远端 tag 计数失败（git 不可达或私有仓未授权）＝release_seq 无法推导。"
                 "修复：配置 github_repo/凭据，或手工在 state.json 写入 seq");
            return false;
        }
        ctx.st.seq = std::to_string(count + 1);
    }
    if (ctx.st.sha.empty()) {
        const Captured head =
            run_capture("git -C " + rel_quote(ctx.project.string()) + " rev-parse HEAD 2>&1", false);
        const std::vector<std::string> lines = split_nonempty_lines(head.output);
        if (head.code != 0 || lines.empty()) {
            fail("plan: 无法解析 HEAD（非 git 工作树？）＝publish 的 --target 缺依据");
            return false;
        }
        ctx.st.sha = lines[0];
    }
    std::error_code ec;
    fs::create_directories(ctx.assets, ec);
    fs::create_directories(ctx.manifests, ec);
    std::cout << "fns: plan: tag=" << ctx.tag << " seq=" << ctx.st.seq << " sha=" << ctx.st.sha
              << " channel=" << ctx.cfg.channel << "\n";
    for (const std::string& target : ctx.cfg.targets) {
        std::cout << "fns: plan: target " << target << ": "
                  << (target_supported_here(target) ? "产出" : "标灰跳过（Q1）") << "\n";
    }
    return true;
}

bool stage_build(ReleaseCtx& ctx) {
    const int code = run_passthrough(
        rel_quote(ctx.self.string()) + " build --dir " + rel_quote(ctx.project.string()) + " 2>&1");
    if (code != 0) {
        fail("build: fns build 失败（exit " + std::to_string(code) + "）");
        return false;
    }
    return true;
}

bool stage_package(ReleaseCtx& ctx) {
    const int code = run_passthrough(package_command(ctx));
    if (code != 0) {
        fail("package: fns package 失败（exit " + std::to_string(code) + "）");
        return false;
    }
    if (list_asset_files(ctx.assets).empty()) {
        fail("package: 资产目录为空（targets 全被 Q1 标灰？＝无可发布产物）");
        return false;
    }
    return true;
}

// —— sign(binary)：可降级阶段（§5.3/§5.4）。凭据缺失＝脚本自身 skipped(no-credential)，非停。 ——
// 平台门禁＝运行期令牌判定（非 #if），保证所有分支在每个编译面都被类型检查。
void stage_sign_binary(ReleaseCtx& ctx) {
    std::error_code ec;
    const std::string platform = platform_token();
    const fs::path sign_macos = ctx.scripts / "sign_macos.sh";
    const fs::path notarize = ctx.scripts / "notarize_macos.sh";
    const fs::path sign_windows = ctx.scripts / "sign_windows.ps1";
    bool macos_signed = false;
    if (platform == "macos" && fs::is_regular_file(sign_macos, ec)) {
        const Captured out = run_capture("FNS_ORCHESTRATION=1 bash " +
                                             rel_quote(sign_macos.string()) + " --path " +
                                             rel_quote(ctx.assets.string()) + " 2>&1",
                                         true);
        report_sign_status("macos codesign", out);
        macos_signed = out.code == 0 && out.output.find("status: signed") != std::string::npos;
    }
    if (macos_signed && fs::is_regular_file(notarize, ec)) {
        for (const fs::path& file : list_asset_files(ctx.assets)) {
            const std::string name = file.filename().string();
            if (!name.ends_with(".dmg") && !name.ends_with(".app")) {
                continue;
            }
            std::string command = "FNS_ORCHESTRATION=1 bash " +
                                  rel_quote(notarize.string()) + " --artifact " +
                                  rel_quote(name);
            if (!ctx.cfg.notarize_profile.empty()) {
                command += " --profile " + rel_quote(ctx.cfg.notarize_profile);
            }
            const Captured out =
                run_capture("cd " + rel_quote(ctx.assets.string()) + " && " + command + " 2>&1",
                            true);
            report_sign_status("macos notarize " + name, out);
        }
    }
    if (platform != "windows" || !fs::is_regular_file(sign_windows, ec)) {
        return;
    }
    if (!tool_on_path("pwsh")) {
        if (windows_sign_credential_present()) {
            std::cout << "fns: sign(binary) windows: 黄列（有签名凭据 PFX/ATS 但 pwsh 不在 PATH）\n";
        }
        return;
    }
    // Windows 签的是 build 产物目录（zip 内的二进制签了等于没签），签成功后重出资产。
    const Captured out = run_capture("set FNS_ORCHESTRATION=1&& pwsh -NoProfile -File " +
                                         rel_quote(sign_windows.string()) +
                                         " -Path " +
                                         rel_quote((ctx.project / "build" / "Release").string()) +
                                         " 2>&1",
                                     true);
    report_sign_status("windows authenticode", out);
    if (out.code == 0 && out.output.find("status: signed") != std::string::npos) {
        std::cout << "fns: sign(binary) 二进制已变更，重跑 package 使资产含签名产物\n";
        run_passthrough(package_command(ctx));
    }
}

// —— manifest：gen_release_manifest.py 只出 payload（未签），信封由下一阶段生成 ——
bool stage_manifest(ReleaseCtx& ctx) {
    const std::string python = usable_python();
    if (python.empty()) {
        fail("manifest: 未找到 python3/python（gen_release_manifest.py 前置）");
        return false;
    }
    const std::string command = python_child_env_prefix() + python + " " +
                                rel_quote((ctx.scripts / "gen_release_manifest.py").string()) +
                                " --assets " + rel_quote(ctx.assets.string()) + " --out-dir " +
                                rel_quote(ctx.manifests.string()) + " --version " +
                                ctx.cfg.version + " --release-seq " + ctx.st.seq + " --channel " +
                                ctx.cfg.channel + " --base-url " + rel_quote(ctx.base_url) +
                                " --notes " + rel_quote(ctx.title);
    const Captured out = run_capture(command + " 2>&1", true);
    if (out.code != 0) {
        for (const std::string& line : split_nonempty_lines(out.output)) {
            std::cout << "fns:   " << line << "\n";
        }
        fail("manifest: gen_release_manifest.py 失败（exit " + std::to_string(out.code) + "）");
        return false;
    }
    if (payloads_of(ctx.manifests).empty()) {
        fail("manifest: 无 payload 产出（资产名无法识别平台？见上方 warning）");
        return false;
    }
    return true;
}

// —— sign(manifest)：§5.2 物化→fns-sign sign→即时删除（此阶段不可降级）——
bool stage_sign_manifest(ReleaseCtx& ctx) {
    SecretKeyFile key;
    std::string error;
    if (!key.prepare(ctx.cfg, ctx.project, error)) {
        fail("sign(manifest): " + error);
        return false;
    }
    bool ok = true;
    for (const fs::path& payload : payloads_of(ctx.manifests)) {
        const fs::path envelope = ctx.manifests / envelope_for(payload);
        const Captured out = run_capture(rel_quote(ctx.signer.string()) + " sign --manifest " +
                                             rel_quote(payload.string()) + " --key " +
                                             rel_quote(key.path().string()) + " --out " +
                                             rel_quote(envelope.string()) + " 2>&1",
                                         false);
        if (out.code != 0) {
            fail("sign(manifest): " + payload.filename().string() +
                 " 签名失败: " + rel_first_line(out.output));
            ok = false;
        } else {
            std::cout << "fns: sign(manifest): " << envelope.filename().string() << " 已生成\n";
        }
    }
    key.drop();
    return ok;
}

// —— verify：未签禁传的硬断言（§4）＝本地公钥重验签＋Q2 版本一致性，全绿才进上传门 ——
bool stage_verify(ReleaseCtx& ctx) {
    const std::vector<fs::path> envelopes = envelopes_of(ctx.manifests);
    if (envelopes.empty()) {
        fail("verify: 零信封＝未签禁传（§4 硬断言），上传阶段不可达");
        return false;
    }
    std::error_code ec;
    const fs::path pub = ctx.root / "public.hex";
    {
        std::ofstream out(pub, std::ios::binary);
        out << ctx.cfg.public_key << "\n";
    }
    bool ok = true;
    for (const fs::path& envelope : envelopes) {
        const fs::path payload = ctx.manifests / envelope_for(envelope);
        const Captured out = run_capture(rel_quote(ctx.signer.string()) + " verify --manifest " +
                                             rel_quote(payload.string()) + " --envelope " +
                                             rel_quote(envelope.string()) + " --key " +
                                             rel_quote(pub.string()) + " 2>&1",
                                         false);
        if (out.code != 0) {
            fail("verify: " + envelope.filename().string() +
                 " 公钥重验签不通过（红，不上传）: " + rel_first_line(out.output));
            ok = false;
            continue;
        }
        const std::string manifest_version = json_string_field(read_file_text(payload), "version");
        if (manifest_version != ctx.cfg.version) {
            fail("verify: 清单 version=" + (manifest_version.empty() ? "未读出" : manifest_version) +
                 " 与 tag version=" + ctx.cfg.version + " 不一致（红，Q2）");
            ok = false;
            continue;
        }
        std::cout << "fns: verify: " << envelope.filename().string()
                  << " 验签通过＋version 一致（seq=" << ctx.st.seq << "）\n";
    }
    fs::remove(pub, ec);
    return ok;
}

// —— upload-assets：只读计划 → 交互门 → 草稿＋逐个上传（远端写在门之后才发生）——
bool stage_upload(ReleaseCtx& ctx, bool assume_yes) {
    std::string error;
    RemoteRelease rel;
    std::string view_error;
    const bool viewed = gh_release_view(ctx.repo, ctx.tag, rel, view_error);
    // 「不存在」与「探测失败」不可混为一谈：后者停手（不得假绿），前者按全量计划上传。
    if (!viewed && view_error.find("404") == std::string::npos) {
        fail("upload-assets: 远端 Release 探测失败（非 404）＝实况未知，停手不写。原始输出: " +
             view_error);
        return false;
    }
    if (!viewed) {
        rel = RemoteRelease{};
    }
    std::vector<fs::path> files;
    std::vector<std::string> names;
    if (!plan_uploads(ctx, rel, files, names, error)) {
        fail("upload-assets: " + error);
        return false;
    }
    std::vector<std::string> planned = names;
    planned.push_back(rel.exists ? "Release 已存在（复用）" : "Release 草稿 " + ctx.tag);
    planned.push_back("tag " + ctx.tag);
    planned.push_back("publish " + ctx.tag);
    if (!gate_allows(planned, assume_yes)) {
        return false;
    }
    if (!gh_create_draft(ctx.repo, ctx.tag, ctx.st.sha, ctx.title, ctx.notes_file.string(),
                         ctx.prerelease, error)) {
        fail("upload-assets: " + error);
        return false;
    }
    for (const fs::path& file : files) {
        if (!gh_upload_asset(ctx.repo, ctx.tag, file, error)) {
            fail("upload-assets: " + error);
            return false;
        }
    }
    std::cout << "fns: upload-assets: 新上传 " << files.size() << " 项（远端原有 "
              << rel.assets.size() << " 项）\n";
    return true;
}

bool stage_tag(ReleaseCtx& ctx) {
    std::string error;
    const int state = tag_on_remote(ctx.repo, ctx.tag);
    if (state < 0) {
        fail("tag: 远端不可达（git ls-remote 失败）＝无法判定，不盲推");
        return false;
    }
    if (state > 0) {
        std::cout << "fns: tag: " << ctx.tag << " 已在远端，跳过（幂等）\n";
        return true;
    }
    if (!push_tag(ctx.project, ctx.repo, ctx.tag, ctx.st.sha, error)) {
        fail("tag: " + error);
        return false;
    }
    return true;
}

bool stage_publish(ReleaseCtx& ctx) {
    std::string error;
    if (!gh_publish(ctx.repo, ctx.tag, ctx.prerelease, error)) {
        fail("publish-release: " + error);
        return false;
    }
    return true;
}

}  // namespace fns::cli
