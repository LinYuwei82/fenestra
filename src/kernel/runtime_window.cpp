// 窗口关闭 / 应用退出拦截（狗粮 #19）：window.close_requested、app.quit_requested
// 事件与 window.close、app.quit 内置命令的 Runtime 成员实现，从 runtime.cpp
// 拆出以控制单文件行数。
#include <cstddef>
#include <string>
#include <string_view>
#include <utility>

#include "fns/kernel/log.h"
#include "fns/kernel/runtime.h"

namespace fns::kernel {
namespace {

// window.close / set_dirty payload 的极小解析：接受空 payload / {} /
// {"index":N}。省略 index 时由调用方窗口上下文决定，旧式后端直接调用回退 0。
std::size_t parse_window_index(std::string_view payload) {
    const std::size_t key = payload.find("\"index\"");
    if (key == std::string_view::npos) {
        return current_command_window_index().value_or(0);
    }
    const std::size_t colon = payload.find(':', key);
    if (colon == std::string_view::npos) {
        return current_command_window_index().value_or(0);
    }
    const std::size_t digits = payload.find_first_of("0123456789", colon + 1);
    if (digits == std::string_view::npos) {
        return current_command_window_index().value_or(0);
    }
    std::size_t value = 0;
    std::size_t cursor = digits;
    while (cursor < payload.size() && payload[cursor] >= '0' && payload[cursor] <= '9') {
        value = value * 10 + static_cast<std::size_t>(payload[cursor] - '0');
        ++cursor;
    }
    return value;
}

// window.set_dirty payload 的极小解析：{"dirty":true|false}，缺省按 false。
bool parse_dirty_value(std::string_view payload) {
    const std::size_t key = payload.find("\"dirty\"");
    if (key == std::string_view::npos) {
        return false;
    }
    const std::size_t colon = payload.find(':', key);
    if (colon == std::string_view::npos) {
        return false;
    }
    const std::size_t value = payload.find_first_not_of(" \t\r\n", colon + 1);
    return value != std::string_view::npos && payload.compare(value, 4, "true") == 0;
}

}  // namespace

void Runtime::register_window_commands() {
    // 页面启动时读取自己的稳定槽位索引；多窗口事件过滤与显式跨窗口命令使用。
    CommandDescriptor self_command;
    self_command.name = "window.self_info";
    // 只读返回当前桥的索引，不操作其他窗口；与 fs_startup_path 一样免授权。
    self_command.capability = "";
    self_command.exec_on = ExecOn::Main;
    self_command.sync_ok = true;
    self_command.handler = [](std::string_view) -> CommandResult {
        const auto index = current_command_window_index();
        if (!index.has_value()) {
            return std::unexpected(CommandError(Status::Failed, "命令没有窗口调用上下文"));
        }
        return "{\"index\":" + std::to_string(*index) + "}";
    };
    (void)commands_.add(std::move(self_command));

    // 内置关窗命令：前端收到 window.close_requested 确认后经此放行关闭。
    // capability 与命令同名，CapabilityPolicy 默认拒绝，应用显式 allow；
    // Main 亲和：Window::close 要求在平台 UI 线程执行。
    CommandDescriptor close_command;
    close_command.name = "window.close";
    close_command.capability = "window.close";
    close_command.exec_on = ExecOn::Main;
    close_command.handler = [this](std::string_view payload) -> CommandResult {
        if (!close_window(parse_window_index(payload))) {
            return std::unexpected(
                CommandError(Status::InvalidArgument, "窗口不存在：index 越界或窗口未创建"));
        }
        return "true";
    };
    (void)commands_.add(std::move(close_command));

    // 内置退出命令：前端收到 app.quit_requested 确认后经此放行退出。
    // 走 Runtime::quit -> Platform::quit（macOS 为停止主循环），不再触发
    // applicationShouldTerminate，避免二次拦截成死循环。
    CommandDescriptor quit_command;
    quit_command.name = "app.quit";
    quit_command.capability = "app.quit";
    quit_command.exec_on = ExecOn::Main;
    quit_command.handler = [this](std::string_view payload) -> CommandResult {
        (void)payload;
        quit();
        return "true";
    };
    (void)commands_.add(std::move(quit_command));

    // 前端推送 dirty：payload {"index":N,"dirty":true|false}；capability 同名。
    // Main 亲和：窗口槽位不是线程安全的，统一回 UI 线程写。
    CommandDescriptor dirty_command;
    dirty_command.name = "window.set_dirty";
    dirty_command.capability = "window.set_dirty";
    dirty_command.exec_on = ExecOn::Main;
    dirty_command.handler = [this](std::string_view payload) -> CommandResult {
        set_window_dirty(parse_window_index(payload), parse_dirty_value(payload));
        return "true";
    };
    (void)commands_.add(std::move(dirty_command));
}

void Runtime::set_window_dirty(std::size_t index, bool dirty) {
    if (index < windows_.size()) {
        windows_[index].dirty = dirty;
    }
}

bool Runtime::window_dirty(std::size_t index) const {
    if (index >= windows_.size()) {
        return false;
    }
    if (config_.quit_guard.is_dirty) {
        return config_.quit_guard.is_dirty(index);
    }
    return windows_[index].dirty;
}

bool Runtime::quit_guard_active() const noexcept {
    return config_.quit_guard.enabled;
}

ConfirmDialogOptions Runtime::quit_guard_dialog_options(std::size_t index) const {
    ConfirmDialogOptions options;
    const std::string app_name =
        config_.window.title.empty() ? std::string("应用") : config_.window.title;
    options.title = config_.quit_guard.title.empty()
                        ? "退出 " + app_name + "？"
                        : config_.quit_guard.title;
    options.message = config_.quit_guard.message.empty()
                          ? "有未保存的修改。退出将丢弃这些修改。"
                          : config_.quit_guard.message;
    options.confirm_label =
        config_.quit_guard.confirm_label.empty() ? "退出" : config_.quit_guard.confirm_label;
    options.cancel_label =
        config_.quit_guard.cancel_label.empty() ? "取消" : config_.quit_guard.cancel_label;
    if (config_.quit_guard.include_window_name && index < windows_.size() &&
        !windows_[index].title.empty()) {
        options.message += "\n\n" + windows_[index].title;
    }
    return options;
}

// 框架级退出拦截（默认流程）：只有框架知道窗口集合与如何重入终止。
// 1) force 已置：本次是确认后的第二次进入，直接放行（不再询问）；
// 2) 找第一个脏窗口并激活；没有脏窗口直接放行；
// 3) 弹框架确认框；取消中止，确认置 force 后异步重入终止流程。
bool Runtime::on_quit_guard_request() {
    if (quit_guard_force_) {
        quit_guard_force_ = false;
        return true;
    }

    std::size_t dirty = windows_.size();
    for (std::size_t i = 0; i < windows_.size(); ++i) {
        if (window_dirty(i)) {
            dirty = i;
            break;
        }
    }
    if (dirty == windows_.size()) {
        return true;  // 没有脏窗口：本次终止直接放行
    }

    (void)focus_window(dirty);
    if (platform_ == nullptr || windows_[dirty].window == nullptr) {
        return false;
    }
    const ConfirmDialogOptions options = quit_guard_dialog_options(dirty);
    if (!platform_->confirm_dialog(*windows_[dirty].window, options)) {
        return false;  // 取消：进程继续运行
    }
    quit_guard_force_ = true;
    platform_->request_app_terminate();
    return false;  // 本次先取消，异步重入时由 force 分支放行
}

bool Runtime::set_window_title(std::size_t index, std::string title) {
    Window* target = window_at(index);
    if (target == nullptr || index >= windows_.size()) {
        return false;
    }
    windows_[index].title = title;
    target->set_title(title);
    return true;
}

bool Runtime::close_window(std::size_t index) {
    Window* target = window_at(index);
    if (target == nullptr) {
        return false;
    }
    target->close();
    return true;
}

// 关闭拦截回调（狗粮 #19）：在平台 UI 线程触发，发布 window.close_requested。
// 这里只悬置不关闭——确认经内置命令 window.close -> close_window 完成，
// 不回应即取消，窗口保持打开（无 handler 时平台层直接关，不走此路径）。
void Runtime::on_close_requested(std::size_t index) {
    if (index >= windows_.size()) {
        return;
    }
    const std::string payload = "{\"index\":" + std::to_string(static_cast<long long>(index)) + "}";
    log_info("window.close_requested", payload);
    deliver_topic_to_window(index, "window.close_requested", payload);
}

// 应用退出拦截回调（与窗口关闭拦截同一套管线）：只悬置不退出——确认经
// 内置命令 app.quit -> Runtime::quit 完成，不回应即取消，进程继续运行。
void Runtime::on_app_quit_requested() {
    log_info("app.quit_requested", "{}");
    deliver_topic("app.quit_requested", "{}");
}

namespace {

const char* session_phase_name(SessionEndPhase phase) {
    return phase == SessionEndPhase::Query ? "query" : "end";
}

const char* session_reason_name(SessionEndReason reason) {
    switch (reason) {
        case SessionEndReason::Shutdown:
            return "shutdown";
        case SessionEndReason::Logoff:
            return "logoff";
        case SessionEndReason::Sigterm:
            return "sigterm";
        case SessionEndReason::Unknown:
            return "unknown";
    }
    return "unknown";
}

}  // namespace

// 系统会话结束：先同步发布内核事件（原生订阅者可在此执行保存），再处理
// Windows Query 的 dirty 确认。End 阶段只通知，绝不弹“取消结束”的框：
// WM_ENDSESSION(TRUE)、SIGTERM、logind/GTK query-end 都没有否决语义。
bool Runtime::on_session_end(const SessionEndInfo& info) {
    const std::string payload = std::string("{\"phase\":\"") + session_phase_name(info.phase) +
                                "\",\"reason\":\"" + session_reason_name(info.reason) +
                                "\",\"source\":\"" + std::string(info.source) +
                                "\",\"cancelable\":" + (info.cancelable ? "true" : "false") +
                                ",\"critical\":" + (info.critical ? "true" : "false") +
                                ",\"proceeding\":" + (info.proceeding ? "true" : "false") + "}";
    log_info("app.session_end", payload);
    deliver_topic("app.session_end", payload);

    const bool can_veto = info.phase == SessionEndPhase::Query && info.cancelable &&
                          !info.critical && info.proceeding;
    if (!can_veto || !config_.quit_guard.enabled || !config_.guard_session_end) {
        return true;
    }

    std::size_t dirty = windows_.size();
    for (std::size_t i = 0; i < windows_.size(); ++i) {
        if (window_dirty(i)) {
            dirty = i;
            break;
        }
    }
    if (dirty == windows_.size()) {
        return true;
    }

    (void)focus_window(dirty);
    if (platform_ == nullptr || windows_[dirty].window == nullptr) {
        return false;
    }
    // 与普通退出共用 dirty 文案；取消返回 false，由 Win32 转成 QueryEndSession
    // 的 FALSE。确认返回 true，不调用 request_app_terminate：系统会继续发送
    // WM_ENDSESSION，不能在 Query 内自行退出而跳过最终收尾通知。
    return platform_->confirm_dialog(*windows_[dirty].window, quit_guard_dialog_options(dirty));
}

}  // namespace fns::kernel
