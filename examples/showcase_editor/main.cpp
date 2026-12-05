// showcase_editor（fenestra#11 WP-C·mini 编辑器型）：mdpad 教学缩小版。
// 覆盖＝file.opened（含启动期 pending 队列补齐）+ 内置 fs 命令 roots +
// 对话框同形的逐文件临时放行 + 编辑置脏/同步保存 + quit_guard 接线
// （headless 分支＝e2e；原生确认框真机档）+ 窗口状态持久化 + 单实例（普通运行）。
// --e2e＝页面内剧本自驱（结构定序，零固定 sleep），主进程双路判定：
// JS 断言结论（app.e2e_finish）＋服务端独立回读落盘文件，两路都真才 0。

#include <cstdio>
#include <cstdlib>
#include <filesystem>
#include <fstream>
#include <string>
#include <thread>

#include "../platform_factory.h"
#include "app.h"
#include "fns/kernel/fs_commands.h"
#include "ui.h"

namespace {

using namespace fns::showcase_editor;
using fns::kernel::FsOptions;
using fns::kernel::Runtime;
using fns::kernel::RuntimeConfig;

bool has_flag(const int argc, char** argv, const std::string& name) {
    for (int i = 1; i < argc; ++i) {
        if (name == argv[i]) {
            return true;
        }
    }
    return false;
}

std::string opt_value(const int argc, char** argv, const std::string& name,
                      const std::string& fallback) {
    for (int i = 1; i + 1 < argc; ++i) {
        if (name == argv[i]) {
            return argv[i + 1];
        }
    }
    return fallback;
}

std::string env_or_empty(const char* name) {
    // MSVC 走 _dupenv_s 避 C4996（kernel log.cpp 同判例）。
#if defined(_MSC_VER)
    char* value = nullptr;
    std::size_t length = 0;
    if (_dupenv_s(&value, &length, name) != 0 || value == nullptr) {
        return {};
    }
    std::string text(value);
    std::free(value);
    return text;
#else
    const char* raw = std::getenv(name);
    return raw == nullptr ? std::string() : std::string(raw);
#endif
}

// 默认状态目录：HOME / USERPROFILE 下的 .fenestra-showcase-editor；
// 两个环境变量都缺时回落当前目录（README 标注该行为）。
std::filesystem::path default_state_dir() {
    for (const char* key : {"HOME", "USERPROFILE"}) {
        if (const std::string home = env_or_empty(key); !home.empty()) {
            return std::filesystem::path(home) / ".fenestra-showcase-editor";
        }
    }
    return std::filesystem::current_path() / ".fenestra-showcase-editor";
}

void write_text(const std::filesystem::path& path, std::string_view content) {
    std::ofstream out(path, std::ios::binary | std::ios::trunc);
    out << content;
}

int fail_usage() {
    std::fprintf(stderr, "usage: showcase_editor [--e2e] [--state <dir>] [打开的文档路径…]\n");
    return 2;
}

}  // namespace

int main(int argc, char** argv) {
    // 未知 --旗标直接用法错误；位置参数一律按「待打开文档」进 startup_args。
    for (int i = 1; i < argc; ++i) {
        const std::string arg(argv[i]);
        if (arg.rfind("--", 0) != 0) {
            continue;
        }
        if (arg != "--e2e" && arg != "--state") {
            return fail_usage();
        }
    }
    const bool e2e_mode = has_flag(argc, argv, "--e2e");
    const std::filesystem::path state_dir = opt_value(argc, argv, "--state", "");
    // 强制绝对化：内置 fs 命令把相对路径按 roots 解析，相对 scratch 目录会让
    // 「页面 fs 路径」与「应用 ifstream 路径」落在两处（演示假象，勿踩）。
    std::filesystem::path dir = state_dir.empty() ? default_state_dir() : state_dir;
    if (!dir.is_absolute()) {
        std::error_code ec_dir;
        dir = std::filesystem::absolute(dir, ec_dir);  // ec_dir 容忍：极端环境下回退原值无害
    }
    std::error_code ec;
    std::filesystem::create_directories(dir / "doc", ec);
    std::filesystem::create_directories(dir / "escape", ec);  // roots 之外，演示临时放行
    if (e2e_mode) {
        // e2e 前删旧产物，防跨轮残留把断言带偏（判例＝残留假绿，测试先删产物）。
        std::filesystem::remove(dir / "window.json", ec);
        std::filesystem::remove(dir / "doc" / "a.md", ec);
        std::filesystem::remove(dir / "escape" / "outside.txt", ec);
        std::filesystem::remove(dir / "escape" / "blocked.txt", ec);
        std::filesystem::remove(dir / "escape" / "untitled.txt", ec);
        write_text(dir / "doc" / "startup.md", "启动期文档 STARTUP 哨兵\n");
    }

    RuntimeConfig config;
    config.app_id = "dev.fenestra.showcase.editor";
    config.window.title = "Fenestra Editor";
    config.window.width = 860;
    config.window.height = 620;
    config.start_html = build_html(e2e_mode);
    config.window_state_file = dir / "window.json";
    // 双击文档（冷启动 argv / 二次启动转发）→ file.opened 的显式回退源：
    // 绝对路径命中扩展名清单即识别（主源为进程内文件关联登记，同 demo 口径）。
    config.openable_extensions = {"md", "txt"};
    for (int i = 1; i < argc; ++i) {
        config.startup_args.emplace_back(argv[i]);
    }
    // 单实例转发＝普通运行形态；e2e 关闭（CI 并发/残留锁会把用例带进偶发分岔，
    // 转发链路的自动化档在 examples/system_showcase --instance 真机剧本）。
    if (!e2e_mode) {
        config.single_instance_id = "dev.fenestra.showcase.editor";
    }
    EditorState state;
    state.set_scratch_dir(dir);
    // 框架级退出拦截：脏窗口退出前弹原生确认（真机档）；is_dirty/save 都指向
    // 应用状态——save 与 document.save 共用同一函数体（headless 分支即可 e2e 验，
    // 原生确认框本体留真机）。程序化 Runtime::quit 不拦截（内置 app.quit 同路，
    // runtime_window.cpp:90 注释语义），e2e 收口不受影响。
    config.quit_guard.enabled = true;
    config.quit_guard.message = "当前文档尚未保存。";
    config.quit_guard.is_dirty = [&state](std::size_t) { return state.dirty(); };
    config.quit_guard.save = [&state](std::size_t) { return state.save_now(); };

    Runtime runtime(config, fns::examples::make_host_platform());

    if (!runtime.initialize()) {
        std::fprintf(stderr, "showcase_editor: initialize failed\n");
        return 3;
    }

    // 运行期文档打开（macOS odoc / 二次启动转发）：订阅补镜像。
    // 页面侧同主题事件由内核投递，两边共享一次 publish（deliver 语义）。
    runtime.events().subscribe("file.opened", [&state](std::string_view payload) {
        if (const std::string path = parse_first_array_string(payload); !path.empty()) {
            state.note_opened(path);
        }
    });

    // 内置 fs 命令面：roots＝scratch/doc；能力显式放行（网关默认拒绝）。
    for (const char* cap : {"fs.read", "fs.write", "fs.write_atomic", "fs.stat", "fs.list"}) {
        runtime.security().allow(cap);
    }
    FsOptions fs_options;
    fs_options.roots = {dir / "doc"};
    fs_options.temporary_scope = runtime.fs_temporary_scope();
    if (fns::kernel::register_fs_commands(runtime.commands(), fs_options) != 5) {
        std::fprintf(stderr, "showcase_editor: fs command registration incomplete\n");
        return 4;
    }
    register_showcase_commands(runtime, state, e2e_mode);

    // 有界收口：剧本结论经 app.e2e_finish 唤醒；无结论到点 quit（防挂死）。
    std::thread watchdog;
    if (e2e_mode) {
        watchdog = std::thread([&state, &runtime] {
            if (!state.wait_for_finish(25000)) {
                runtime.quit();
            }
        });
    }
    runtime.run();
    if (watchdog.joinable()) {
        watchdog.join();
    }

    if (!e2e_mode) {
        return 0;
    }

    // 双路判定（防 JS 侧永绿错觉）：①JS 剧本结论必须是 ok；②服务端独立回读：
    // a.md＝编辑后镜像（document.save 落盘）、outside.txt＝剧本报告的 temp
    // （放行后 fs.write_atomic 落盘）、blocked.txt 必须不存在（未连带放行）。
    const std::string doc_a = (dir / "doc" / "a.md").generic_string();
    const std::string outside = state.expected_temp_path();
    const std::string blocked = (dir / "escape" / "blocked.txt").generic_string();
    const bool js_ok = state.js_verdict() == "ok";
    const bool a_saved = js_ok && EditorState::read_file(doc_a) == state.mirror();
    const bool temp_written = !outside.empty() && !state.expected_temp_body().empty() &&
                              EditorState::read_file(outside) == state.expected_temp_body();
    const bool blocked_absent = blocked.empty() || !EditorState::file_exists(blocked);
    if (js_ok && a_saved && temp_written && blocked_absent && state.save_count() >= 2) {
        std::printf("showcase_editor e2e: OK (opens=%d saves=%d)\n", state.open_count(),
                    state.save_count());
        return 0;
    }
    std::printf("showcase_editor e2e: FAIL (js=\"%s\" a_saved=%d temp=%d blocked_absent=%d saves=%d)\n",
                state.js_verdict().empty() ? "timeout" : state.js_verdict().c_str(),
                a_saved ? 1 : 0, temp_written ? 1 : 0, blocked_absent ? 1 : 0,
                state.save_count());
    return 1;
}
