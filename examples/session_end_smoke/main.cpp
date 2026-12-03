// 真机会话结束验收：有脏窗口时等待 WM_QUERYENDSESSION / GTK query-end /
// logind / SIGTERM。事件与同步落盘结果写 JSONL，供关机/重启后核对。
//
// 参数：--result=cancel|confirm|clean  --report=PATH  --state=PATH
//       --save=query|end|all|none（默认 query）
//       --auto-quit-ms=MS（可选；只用于普通启动自检，不模拟系统会话）
// Windows 真机辅助：--choose=cancel|confirm 自动操作原生确认框；
//       --action=logoff|reboot|shutdown|force-shutdown，
//       --action-delay-ms=MS（从当前交互进程内发起系统动作）。
#include <algorithm>
#include <atomic>
#include <chrono>
#include <cstdio>
#include <ctime>
#include <filesystem>
#include <fstream>
#include <mutex>
#include <string>
#include <string_view>
#include <thread>

#ifdef _WIN32
#include <process.h>
#include <windows.h>

#include <atomic>
#include <unordered_map>
#include <unordered_set>
#include <vector>
#else
#include <unistd.h>
#endif

#include "../platform_factory.h"
#include "fns/kernel/runtime.h"

namespace {

using fns::kernel::Runtime;
using fns::kernel::RuntimeConfig;
using fns::kernel::SessionEndInfo;

std::string g_report;
std::string g_state;
std::ofstream g_log;
std::mutex g_log_mutex;
std::atomic<bool> g_saved{false};

std::string json_escape(std::string_view value) {
    std::string out;
    for (unsigned char c : value) {
        if (c == '\\' || c == '"') {
            out.push_back('\\');
            out.push_back(static_cast<char>(c));
        } else if (c < 0x20) {
            char buf[7];
            std::snprintf(buf, sizeof(buf), "\\u%04x", c);
            out += buf;
        } else {
            out.push_back(static_cast<char>(c));
        }
    }
    return out;
}

std::string timestamp() {
    const auto now = std::chrono::system_clock::now();
    const std::time_t time = std::chrono::system_clock::to_time_t(now);
    std::tm local{};
#ifdef _WIN32
    localtime_s(&local, &time);
#else
    localtime_r(&time, &local);
#endif
    char buffer[40];
    std::strftime(buffer, sizeof(buffer), "%Y-%m-%dT%H:%M:%S", &local);
    return buffer;
}

void append_record(const std::string& record) {
    std::lock_guard<std::mutex> lock(g_log_mutex);
    if (!g_log.is_open()) {
        g_log.open(g_report, std::ios::app | std::ios::binary);
    }
    // 在 JSON 对象中插入统一时间戳；测试记录只用于离线核对。
    const std::string timed =
        record.front() == '{' ? "{\"at\":\"" + timestamp() + "\"," + record.substr(1) : record;
    g_log << timed << '\n';
    g_log.flush();
}

void save_state(const std::string& source) {
    // 故意走真实文件 I/O，并先写临时文件再 replace；测试不是只改内存标志。
    const std::filesystem::path target = g_state;
    const std::filesystem::path temporary = g_state + ".tmp";
    std::ofstream out(temporary, std::ios::trunc | std::ios::binary);
    out << "{\"saved\":true,\"source\":\"" << json_escape(source) << "\",\"sequence\":1}\n";
    out.flush();
    const bool good = out.good();
    out.close();
    std::error_code ec;
    std::filesystem::rename(temporary, target, ec);
    const bool saved = good && !ec;
    g_saved = saved;
    append_record(std::string("{\"kind\":\"save\",\"source\":\"") + json_escape(source) +
                  "\",\"ok\":" + (saved ? "true" : "false") + ",\"error\":\"" +
                  json_escape(ec.message()) + "\"}");
}

#ifdef _WIN32
std::unordered_map<HWND, WNDPROC> g_original_procs;

const char* win_message_name(UINT message) {
    switch (message) {
        case WM_QUERYENDSESSION:
            return "WM_QUERYENDSESSION";
        case WM_ENDSESSION:
            return "WM_ENDSESSION";
        case WM_CLOSE:
            return "WM_CLOSE";
        case WM_DESTROY:
            return "WM_DESTROY";
        default:
            return nullptr;
    }
}

LRESULT CALLBACK trace_wnd_proc(HWND hwnd, UINT message, WPARAM wparam, LPARAM lparam) {
    const char* name = win_message_name(message);
    if (name != nullptr) {
        append_record(
            std::string("{\"kind\":\"win_message\",\"message\":\"") + name +
            "\",\"phase\":\"enter\",\"hwnd\":" + std::to_string(reinterpret_cast<uintptr_t>(hwnd)) +
            ",\"wparam\":" + std::to_string(wparam) + ",\"lparam\":" + std::to_string(lparam) +
            "}");
    }
    const auto original = g_original_procs.find(hwnd);
    const WNDPROC original_proc =
        original == g_original_procs.end() ? DefWindowProcW : original->second;
    const LRESULT result = CallWindowProcW(original_proc, hwnd, message, wparam, lparam);
    if (name != nullptr) {
        append_record(
            std::string("{\"kind\":\"win_message\",\"message\":\"") + name +
            "\",\"phase\":\"exit\",\"hwnd\":" + std::to_string(reinterpret_cast<uintptr_t>(hwnd)) +
            ",\"result\":" + std::to_string(result) + "}");
    }
    return result;
}

void install_message_trace() {
    // 窗口类名是 fenestra 平台内部固定值；测试只按本进程 PID 精确匹配，
    // 不依赖平台私有头或暴露原生句柄。枚举全部顶层窗口以覆盖多窗口 Query。
    struct Context {
        DWORD pid;
        std::vector<HWND> windows;
    };
    Context context{static_cast<DWORD>(_getpid()), {}};
    EnumWindows(
        [](HWND hwnd, LPARAM lparam) -> BOOL {
            auto* ctx = reinterpret_cast<Context*>(lparam);
            DWORD pid = 0;
            GetWindowThreadProcessId(hwnd, &pid);
            wchar_t cls[64]{};
            if (pid == ctx->pid && GetClassNameW(hwnd, cls, 64) != 0 &&
                wcscmp(cls, L"FenestraWindow") == 0) {
                ctx->windows.push_back(hwnd);
            }
            return TRUE;
        },
        reinterpret_cast<LPARAM>(&context));
    for (HWND hwnd : context.windows) {
        const auto original = reinterpret_cast<WNDPROC>(
            SetWindowLongPtrW(hwnd, GWLP_WNDPROC, reinterpret_cast<LONG_PTR>(&trace_wnd_proc)));
        if (original != nullptr) {
            g_original_procs.emplace(hwnd, original);
        }
        append_record(std::string("{\"kind\":\"message_trace\",\"hwnd\":") +
                      std::to_string(reinterpret_cast<uintptr_t>(hwnd)) +
                      ",\"installed\":" + (original != nullptr ? "true" : "false") + "}");
    }
    if (context.windows.empty()) {
        append_record("{\"kind\":\"message_trace\",\"installed\":false}");
    }
}

void disable_console_quick_edit() {
    HANDLE input = GetStdHandle(STD_INPUT_HANDLE);
    DWORD mode = 0;
    if (input == INVALID_HANDLE_VALUE || !GetConsoleMode(input, &mode)) {
        return;
    }
    mode &= ~ENABLE_QUICK_EDIT_MODE;
    mode |= ENABLE_EXTENDED_FLAGS;
    SetConsoleMode(input, mode);
}

// 只用于真机验收：测试进程自己选择原生确认框，避免依赖注销安全桌面上的
// 外部 UI 自动化。框架仍然创建并模态显示真实 MessageBox。
std::atomic<bool> g_choose_running{false};
std::thread g_chooser;
std::thread g_action_thread;

void start_dialog_chooser(int button_id) {
    g_choose_running = true;
    g_chooser = std::thread([button_id] {
        std::unordered_set<HWND> clicked;
        while (g_choose_running) {
            struct Context {
                DWORD pid;
                int button;
                std::unordered_set<HWND>* clicked;
            };
            Context context{static_cast<DWORD>(_getpid()), button_id, &clicked};
            EnumWindows(
                [](HWND hwnd, LPARAM lparam) -> BOOL {
                    auto* ctx = reinterpret_cast<Context*>(lparam);
                    DWORD pid = 0;
                    GetWindowThreadProcessId(hwnd, &pid);
                    wchar_t cls[64]{};
                    if (pid != ctx->pid || !IsWindowVisible(hwnd) ||
                        GetClassNameW(hwnd, cls, 64) == 0 || wcscmp(cls, L"#32770") != 0) {
                        return TRUE;
                    }
                    if (ctx->clicked->insert(hwnd).second) {
                        append_record("{\"kind\":\"test_choose\",\"button\":" +
                                      std::to_string(ctx->button) + "}");
                        PostMessageW(hwnd, WM_COMMAND, MAKEWPARAM(ctx->button, BN_CLICKED), 0);
                    }
                    return TRUE;
                },
                reinterpret_cast<LPARAM>(&context));
            std::this_thread::sleep_for(std::chrono::milliseconds(150));
        }
    });
}

void stop_dialog_chooser() {
    g_choose_running = false;
    if (g_chooser.joinable()) {
        g_chooser.join();
    }
}

void start_system_action(const std::string& action, int delay_ms) {
    g_action_thread = std::thread([action, delay_ms] {
        std::this_thread::sleep_for(std::chrono::milliseconds(delay_ms));
        if (action == "logoff") {
            const BOOL ok = ExitWindowsEx(EWX_LOGOFF, SHTDN_REASON_MAJOR_OTHER);
            append_record(std::string("{\"kind\":\"system_action\",\"action\":\"logoff\",\"ok\":") +
                          (ok != FALSE ? "true" : "false") +
                          ",\"error\":" + std::to_string(GetLastError()) + "}");
        } else if (action == "reboot" || action == "shutdown" || action == "force-shutdown") {
            HANDLE token = nullptr;
            if (OpenProcessToken(GetCurrentProcess(), TOKEN_ADJUST_PRIVILEGES | TOKEN_QUERY,
                                 &token)) {
                TOKEN_PRIVILEGES privileges{};
                privileges.PrivilegeCount = 1;
                privileges.Privileges[0].Attributes = SE_PRIVILEGE_ENABLED;
                if (LookupPrivilegeValueW(nullptr, L"SeShutdownPrivilege",
                                          &privileges.Privileges[0].Luid)) {
                    AdjustTokenPrivileges(token, FALSE, &privileges, 0, nullptr, nullptr);
                }
                CloseHandle(token);
            }
            UINT flags = action == "reboot" ? EWX_REBOOT : EWX_SHUTDOWN;
            if (action == "force-shutdown") {
                flags |= EWX_FORCE;
            }
            const BOOL ok = ExitWindowsEx(flags, SHTDN_REASON_MAJOR_OTHER);
            append_record(std::string("{\"kind\":\"system_action\",\"action\":\"") + action +
                          "\",\"ok\":" + (ok != FALSE ? "true" : "false") +
                          ",\"error\":" + std::to_string(GetLastError()) + "}");
        }
    });
}
#endif

std::string argument(int argc, char** argv, std::string_view name, std::string fallback) {
    const std::string prefix = "--" + std::string(name) + "=";
    for (int i = 1; i < argc; ++i) {
        const std::string arg = argv[i];
        if (arg.rfind(prefix, 0) == 0) {
            return arg.substr(prefix.size());
        }
    }
    return fallback;
}

}  // namespace

int main(int argc, char** argv) {
    g_report = argument(argc, argv, "report", "session-end-events.jsonl");
    g_state = argument(argc, argv, "state", "session-end-state.json");
    const std::string result = argument(argc, argv, "result", "cancel");
    const int auto_quit_ms = std::stoi(argument(argc, argv, "auto-quit-ms", "0"));
    const int window_count = (std::max)(1, std::stoi(argument(argc, argv, "windows", "1")));
#ifdef _WIN32
    disable_console_quick_edit();
    const std::string choose = argument(argc, argv, "choose", "");
    const std::string action = argument(argc, argv, "action", "");
    const int action_delay_ms = std::stoi(argument(argc, argv, "action-delay-ms", "4000"));
#endif
    // query：仅 Query 保存（默认，验证取消时已落盘）；end：仅最终
    // End(proceeding=true) 保存，用于验证“确认丢弃后最后一次机会”；
    // all：每个通知都保存；none：不保存，用于验证强制结束会丢数据。
    const std::string save_mode = argument(argc, argv, "save", "query");

    std::error_code ec;
    const std::filesystem::path report_path = g_report;
    if (!report_path.parent_path().empty()) {
        std::filesystem::create_directories(report_path.parent_path(), ec);
    }
    g_log.open(g_report, std::ios::app | std::ios::binary);
    append_record(std::string("{\"kind\":\"start\",\"result\":\"") + json_escape(result) +
                  "\",\"save\":\"" + json_escape(save_mode) + "\",\"pid\":" +
                  std::to_string(static_cast<long long>(
#ifdef _WIN32
                      _getpid()
#else
                      ::getpid()
#endif
                          )) +
                  "}");
    RuntimeConfig config;
    config.window.title = "Fenestra Session End Dirty";
    config.window.width = 640;
    config.window.height = 360;
    config.start_html =
        "<!doctype html><html><body style='font:20px sans-serif;padding:32px'>"
        "<h1>Unsaved test document</h1><p>session-end smoke; close through system</p>"
        "</body></html>";
    config.crash_handler_enabled = false;
    config.single_instance_id.clear();
    config.quit_guard.enabled = result != "clean";
    config.quit_guard.include_window_name = false;
    config.quit_guard.title = "有未保存的测试修改";
    config.quit_guard.message = "会话结束验收：选择取消应留在桌面；选择结束应继续。";
    config.quit_guard.confirm_label = "仍然结束";
    config.quit_guard.cancel_label = "取消，继续保存";

    append_record("{\"kind\":\"before_initialize\"}");
    Runtime runtime(config, fns::examples::make_host_platform());
    append_record("{\"kind\":\"platform_created\"}");
    if (!runtime.initialize()) {
        append_record("{\"kind\":\"initialize\",\"ok\":false}");
        return 2;
    }
    append_record("{\"kind\":\"initialized\",\"window_count\":" + std::to_string(window_count) +
                  "}");
    for (int index = 1; index < window_count; ++index) {
        fns::kernel::WindowOptions options;
        options.title = "Fenestra Session End Dirty " + std::to_string(index + 1);
        options.width = 640;
        options.height = 360;
        if (runtime.create_window(options) == nullptr) {
            append_record("{\"kind\":\"create_window\",\"index\":" + std::to_string(index) +
                          ",\"ok\":false}");
            return 3;
        }
        if (auto* webview = runtime.webview_at(static_cast<std::size_t>(index));
            webview != nullptr) {
            webview->load_html(config.start_html);
        }
    }
    for (int index = 0; index < window_count; ++index) {
        runtime.set_window_dirty(static_cast<std::size_t>(index), result != "clean");
    }
#ifdef _WIN32
    install_message_trace();
    if (choose == "cancel" || choose == "confirm") {
        start_dialog_chooser(choose == "confirm" ? IDOK : IDCANCEL);
    }
    if (!action.empty()) {
        start_system_action(action, action_delay_ms);
    }
#endif

    // EventBus 在 Runtime 发布 app.session_end 时同步调用；这里执行真实落盘。
    // 注意：页面 JS 事件是异步 IPC，不纳入这个同步保存保证。
    (void)runtime.events().subscribe("app.session_end", [save_mode](std::string_view payload) {
        append_record(std::string("{\"kind\":\"bus\",\"payload\":") + std::string(payload) + "}");
        const bool is_query = payload.find("\"phase\":\"query\"") != std::string_view::npos;
        const bool proceeding_false =
            payload.find("\"proceeding\":false") != std::string_view::npos;
        const bool should_save = save_mode == "all" || (save_mode == "query" && is_query) ||
                                 (save_mode == "end" && !is_query && !proceeding_false);
        if (should_save) {
            save_state(is_query ? "query" : "end");
        }
    });

    append_record(
        "{\"kind\":\"ready\",\"dirty\":" + std::string(result == "clean" ? "false" : "true") + "}");

    if (auto_quit_ms > 0) {
        // 仅普通启动自检；不得用于模拟系统会话结束。post 到 UI 线程后等待，
        // 线程在 runtime.run() 返回前 join，避免析构后访问 Runtime。
        std::thread quitter([&runtime, auto_quit_ms] {
            std::this_thread::sleep_for(std::chrono::milliseconds(auto_quit_ms));
            runtime.platform().post([&runtime] { runtime.quit(); });
        });
        runtime.run();
        quitter.join();
    } else {
        runtime.run();
    }

#ifdef _WIN32
    stop_dialog_chooser();
    if (g_action_thread.joinable()) {
        g_action_thread.join();
    }
#endif
    append_record(
        "{\"kind\":\"runtime_exit\",\"saved\":" + std::string(g_saved ? "true" : "false") + "}");
    return 0;
}
