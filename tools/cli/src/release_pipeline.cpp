// fns release 执行链编排（#10 WP-D，docs/catchup-release-chain.md §4/§5）：
// 前置件自检＋阶段状态机（state.json 幂等续传）＋上传前交互门。阶段动作在 release_stages.cpp。
// 纪律：探测失败不得假绿；远端写只在过门后发生；未签清单不上传＝verify 硬断言。
#include "release_pipeline.h"

#include <filesystem>
#include <fstream>
#include <functional>
#include <iostream>
#include <string>
#include <system_error>
#include <vector>

#if defined(_WIN32)
#include <io.h>
#else
#include <unistd.h>
#endif

#include "cli_common.h"
#include "proc.h"
#include "release.h"
#include "release_config.h"
#include "release_secret.h"
#include "release_stages.h"

namespace fns::cli {
namespace fs = std::filesystem;

namespace {

bool stdin_is_tty() {
#if defined(_WIN32)
    return _isatty(_fileno(stdin)) != 0;
#else
    return isatty(STDIN_FILENO) != 0;
#endif
}

// 阶段失败统一出口：状态表位置＋已完成列＋续跑口径（Q3＝无 --only，靠 state.json 手工续跑）。
void note_resume(const ReleaseCtx& ctx, const std::string& stage) {
    std::cout << "fns: 状态表: " << ctx.state_path.string() << "（已完成: "
              << (ctx.st.done.empty() ? "无" : rel_join(ctx.st.done, ", ")) << "）\n";
    std::cout << "fns: 停在 " << stage
              << "；修好后重跑同一条命令即从该阶段续跑（已完成阶段自动跳过）\n";
}

bool advance(ReleaseCtx& ctx, const char* stage) {
    if (!save_release_state(ctx.state_path, ctx.st, stage)) {
        fail("state.json 写入失败: " + ctx.state_path.string());
        return false;
    }
    std::cout << "fns: [" << stage << "] 完成\n";
    return true;
}

// 前置件自检＋上下文装配。false＝已打印修复建议，调用方直接退（不触任何写操作）。
bool assemble(ReleaseCtx& ctx, const fs::path& self, const fs::path& project) {
    std::string error;
    if (!parse_release_config(project / "Fenestra.toml", ctx.cfg, error)) {
        fail(error);
        return false;
    }
    if (!resolve_github_repo(ctx.cfg, project, ctx.repo, error)) {
        fail(error);
        return false;
    }
    AppMeta app;
    std::string app_error;
    if (!parse_app_meta(project / "Fenestra.toml", app, app_error)) {
        fail(app_error);
        return false;
    }
    ctx.self = self;
    ctx.project = project;
    ctx.tag = ctx.cfg.tag_prefix + ctx.cfg.version;
    ctx.title = (app.name.empty() ? project_name_from_dir(project) : app.name) + " " +
                ctx.cfg.version + " (" + ctx.cfg.channel + ")";
    ctx.base_url = "https://github.com/" + ctx.repo + "/releases/download/" + ctx.tag;
    ctx.prerelease = ctx.cfg.channel != "stable";
    if (!ctx.cfg.notes_file.empty()) {
        std::error_code ec;
        const bool absolute = ctx.cfg.notes_file.front() == '/' ||
                              ctx.cfg.notes_file.find(':') != std::string::npos;
        const fs::path notes = absolute ? fs::path(ctx.cfg.notes_file)
                                        : project / ctx.cfg.notes_file;
        if (!fs::is_regular_file(notes, ec)) {
            fail("notes_file 指向的文件不存在: " + ctx.cfg.notes_file);
            return false;
        }
        ctx.notes_file = fs::weakly_canonical(notes, ec);
    }

    // 必需要件：gh、框架 scripts，以及「有密钥时」的 fns-sign＋私钥引用（未签禁传为硬断言）。
    // keyless＝trust_tier=simple 且未配私钥：签名不是被绕过，而是本通道按设计不产出信封，
    // verify 阶段改核裸清单（见 release_trust.cpp）。配了私钥的 simple 仍要求 fns-sign＝能签就签。
    const bool keyless = ctx.cfg.keyless();
    ctx.signer = resolve_signer(self);
    if (ctx.signer.empty() && !keyless) {
        fail("执行链需要 fns-sign（PATH 或 FNS_SIGN_PATH）：未签禁传为硬断言，不可降级");
        return false;
    }
    if (!tool_on_path("gh")) {
        fail("执行链需要 gh（GitHub CLI）：上传/发布/判等均走它");
        return false;
    }
    ctx.scripts = resolve_scripts_dir(project);
    if (ctx.scripts.empty()) {
        fail("执行链需要框架脚本目录（gen_release_manifest.py）：设置 FENESTRA_ROOT 指向 fenestra "
             "检出（§8 编排壳仍调用这些脚本）");
        return false;
    }
    std::string ref_note;
    if (keyless) {
        std::cout << "fns: 前置件: keyless（trust_tier=simple，无 secret_key_ref）＝清单不签名，"
                     "产物仍走 HTTPS＋SHA-512＋包体签名三证据（客户端 Simple 档）\n";
    } else {
        const SecretRefState ref_state = probe_secret_ref(ctx.cfg.secret_key_ref, project, ref_note);
        if (ref_state != SecretRefState::kFileOk) {
            fail("私钥引用不可用（manifest 签名不可降级，§5.1）: " + ref_note);
            return false;
        }
    }

    ctx.root = project / ".fns-release" / ctx.cfg.version;
    ctx.assets = ctx.root / "assets";
    ctx.manifests = ctx.root / "manifests";
    ctx.state_path = ctx.root / "state.json";
    if (!load_release_state(ctx.state_path, ctx.st)) {
        ctx.st = ReleaseState{};
        ctx.st.version = ctx.cfg.version;
        ctx.st.tag = ctx.tag;
        return true;
    }
    if (ctx.st.tag != ctx.tag) {
        fail("state.json 的 tag=" + ctx.st.tag + " 与当前配置 tag=" + ctx.tag +
             " 不一致＝版本已改；清理 .fns-release/" + ctx.cfg.version + " 后重跑");
        return false;
    }
    std::cout << "fns: 续传: 跳过已完成 " << rel_join(ctx.st.done, ", ") << "\n";
    return true;
}

}  // namespace

bool ReleaseState::has(const std::string& stage) const {
    for (const std::string& item : this->done) {
        if (item == stage) {
            return true;
        }
    }
    return false;
}

bool load_release_state(const fs::path& state_path, ReleaseState& out) {
    std::error_code ec;
    if (!fs::is_regular_file(state_path, ec)) {
        return false;
    }
    const std::string text = read_file_text(state_path);
    out = ReleaseState{};
    out.version = json_string_field(text, "version");
    if (out.version.empty()) {
        return false;
    }
    out.tag = json_string_field(text, "tag");
    out.seq = json_string_field(text, "seq");
    out.sha = json_string_field(text, "sha");
    out.done = json_array_strings(text, "done");
    return true;
}

bool save_release_state(const fs::path& state_path, ReleaseState& st, const std::string& stage) {
    if (!st.has(stage)) {
        st.done.push_back(stage);
    }
    std::vector<std::string> quoted;
    for (const std::string& done : st.done) {
        quoted.push_back("\"" + done + "\"");
    }
    std::error_code ec;
    fs::create_directories(state_path.parent_path(), ec);
    const std::string body = "{\"version\": \"" + st.version + "\", \"tag\": \"" + st.tag +
                             "\", \"seq\": \"" + st.seq + "\", \"sha\": \"" + st.sha +
                             "\", \"done\": [" + rel_join(quoted, ", ") + "]}\n";
    std::ofstream out(state_path, std::ios::binary | std::ios::trunc);
    if (!out) {
        return false;
    }
    out << body;
    out.flush();
    return !out.fail();
}

// 门判定（可测缝）：--yes 直通；交互终端提示确认；非交互无 --yes＝停（默认安全侧，P6）。
bool gate_allows(const std::vector<std::string>& planned_writes, bool assume_yes) {
    if (assume_yes) {
        std::cout << "fns: 交互门: --yes 直通（CI/显式授权，§4）\n";
        return true;
    }
    std::cout << "fns: 交互门: 即将写远端（默认停等确认，§4 安全侧）\n";
    for (const std::string& item : planned_writes) {
        std::cout << "fns:   · " << item << "\n";
    }
    const std::string stop_hint = "fns release --dir <project> --yes";
    if (!stdin_is_tty()) {
        fail("交互门: 非交互终端且未传 --yes＝停（P6 默认安全侧）。续跑：" + stop_hint);
        return false;
    }
    std::cout << "fns: 确认上传并发布？[y/N] " << std::flush;
    std::string answer;
    std::getline(std::cin, answer);
    if (answer != "y" && answer != "Y") {
        fail("交互门: 未确认＝停（远端零写入）。续跑：" + stop_hint);
        return false;
    }
    return true;
}

int release_execute(const fs::path& self, const fs::path& project, bool assume_yes) {
    ReleaseCtx ctx;
    if (!assemble(ctx, self, project)) {
        return 1;
    }
    std::cout << "fns: release 执行链 " << ctx.repo << " " << ctx.tag << "（状态表: "
              << ctx.state_path.string() << "）\n";

    struct Step {
        const char* stage;
        std::function<bool()> body;
    };
    const std::vector<Step> steps = {
        {"plan", [&] { return stage_plan(ctx); }},
        {"build", [&] { return stage_build(ctx); }},
        {"package", [&] { return stage_package(ctx); }},
        {"sign(binary)", [&] {
             stage_sign_binary(ctx);
             return true;
         }},
        {"manifest", [&] { return stage_manifest(ctx); }},
        {"sign(manifest)", [&] { return stage_sign_manifest(ctx); }},
        {"verify", [&] { return stage_verify(ctx); }},
        {"upload-assets", [&] { return stage_upload(ctx, assume_yes); }},
        {"tag", [&] { return stage_tag(ctx); }},
        {"publish-release", [&] { return stage_publish(ctx); }},
    };
    for (const Step& step : steps) {
        if (ctx.st.has(step.stage)) {
            std::cout << "fns: [" << step.stage << "] 已完成，跳过（幂等续传）\n";
            continue;
        }
        if (!step.body() || !advance(ctx, step.stage)) {
            note_resume(ctx, step.stage);
            return 1;
        }
    }
    if (release_status(project) != 0) {
        note_resume(ctx, "status");
        return 1;
    }
    std::cout << "fns: release 链完成（status 全列通过）\n";
    return 0;
}

}  // namespace fns::cli
