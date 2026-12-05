// showcase_clipboard（fenestra#11 WP-B·简单工具型）：剪贴板历史。
// 覆盖＝自定义命令 + 服务端事件推送 + 窗口状态持久化 + 历史落盘 + fns package
// （Fenestra.toml 随目录，实拍见 docs/evidence/）。
// --e2e＝页面内剧本自驱（结构定序，零固定 sleep），主进程双路判定：
// JS 断言结论（app.e2e_finish）＋服务端记账/落盘回读，两路都真才 0。

#include <chrono>
#include <cstdio>
#include <cstdlib>
#include <filesystem>
#include <string>

#include "../platform_factory.h"
#include "app.h"
#include "fns/kernel/state.h"
#include "ui.h"

namespace {

using namespace fns::showcase_clipboard;
using fns::kernel::Runtime;
using fns::kernel::RuntimeConfig;
using fns::kernel::StateStore;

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

// 默认状态目录：HOME / USERPROFILE 下的 .fenestra-showcase-clipboard；
// 两个环境变量都缺时回落当前目录（README 标注该行为）。
std::filesystem::path default_state_dir() {
    for (const char* key : {"HOME", "USERPROFILE"}) {
        if (const std::string home = env_or_empty(key); !home.empty()) {
            return std::filesystem::path(home) / ".fenestra-showcase-clipboard";
        }
    }
    return std::filesystem::current_path() / ".fenestra-showcase-clipboard";
}

int fail_usage() {
    std::fprintf(stderr,
                 "usage: showcase_clipboard [--e2e] [--state <dir>] [--poll-ms N] "
                 "[--max-entries N]\n");
    return 2;
}

}  // namespace

int main(int argc, char** argv) {
    const bool e2e_mode = has_flag(argc, argv, "--e2e");
    const int poll_ms = std::atoi(opt_value(argc, argv, "--poll-ms", "300").c_str());
    const int max_entries = std::atoi(opt_value(argc, argv, "--max-entries", "50").c_str());
    if (poll_ms <= 0 || max_entries <= 0) {
        return fail_usage();
    }
    const std::filesystem::path state_dir = opt_value(argc, argv, "--state", "");
    const std::filesystem::path dir =
        state_dir.empty() ? default_state_dir() : state_dir;
    std::error_code ec;
    std::filesystem::create_directories(dir, ec);  // ec 容忍：目录已存/无权限时下方落盘自报
    if (e2e_mode) {
        // e2e 前删旧产物，防跨轮残留把断言带偏（判例＝残留假绿，测试先删产物）。
        std::filesystem::remove(dir / "state.json", ec);
        std::filesystem::remove(dir / "window.json", ec);
    }

    RuntimeConfig config;
    config.app_id = "dev.fenestra.showcase.clipboard";
    config.window.title = "Fenestra Clipboard";
    config.window.width = 760;
    config.window.height = 560;
    config.start_html = build_html(e2e_mode);
    // 窗口状态持久化（框架自带，runtime_window_state.cpp）：位置/尺寸跨重启恢复。
    config.window_state_file = dir / "window.json";

    Runtime runtime(config, fns::examples::make_host_platform());
    AppState state(dir / "state.json", max_entries);
    state.load();
    register_showcase_commands(runtime, state, e2e_mode);

    if (!runtime.initialize()) {
        std::fprintf(stderr, "showcase_clipboard: initialize failed\n");
        return 3;
    }

    // 启动基线＝当时的剪贴板内容：开机恢复不该把遗留条目记成「新复制」。
    if (const auto current = runtime.clipboard_text()) {
        state.set_baseline(*current);
    }

    ClipboardWatcher watcher(runtime, state, poll_ms);
    if (e2e_mode) {
        watcher.set_deadline(25000);
    }
    watcher.start();
    runtime.run();
    watcher.stop();

    if (!e2e_mode) {
        return 0;
    }

    // 双路判定（防 JS 侧永绿错觉）：①JS 剧本结论必须是 ok；②服务端独立回读
    // 落盘文件，history_last 必须等于最后一次种入的哨兵值。
    StateStore probe(dir / "state.json");
    const bool persisted = probe.load() && probe.get("history_last").has_value() &&
                           *probe.get("history_last") == state.expected_seed();
    const bool js_ok = state.js_verdict() == "ok";
    if (js_ok && persisted && state.capture_count() >= 4) {
        std::printf("showcase_clipboard e2e: OK (captures=%d)\n", state.capture_count());
        return 0;
    }
    std::printf("showcase_clipboard e2e: FAIL (js=\"%s\" persisted=%d captures=%d)\n",
                state.js_verdict().empty() ? "timeout" : state.js_verdict().c_str(),
                persisted ? 1 : 0, state.capture_count());
    return 1;
}
