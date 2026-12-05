// 窗口关闭 / 应用退出拦截（狗粮 #19）：window.close_requested、app.quit_requested
// 事件与 window.close、app.quit 内置命令的 Runtime 成员实现，从 runtime.cpp
// 拆出以控制单文件行数。
#include <cstddef>
#include <string>
#include <string_view>
#include <utility>

#include "fns/kernel/dev_metrics_panel.h"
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

bool Runtime::quit_guard_active() const noexcept { return config_.quit_guard.enabled; }

ConfirmDialogOptions Runtime::quit_guard_dialog_options(std::size_t index) const {
    ConfirmDialogOptions options;
    const bool can_save = static_cast<bool>(config_.quit_guard.save);
    const std::string app_name =
        config_.window.title.empty() ? std::string("应用") : config_.window.title;
    options.title =
        config_.quit_guard.title.empty() ? "退出 " + app_name + "？" : config_.quit_guard.title;
    if (!config_.quit_guard.message.empty()) {
        options.message = config_.quit_guard.message;
    } else {
        options.message =
            can_save ? "有未保存的修改。是否先保存？" : "有未保存的修改。退出将丢弃这些修改。";
    }
    // 无保存回调时保持旧的二选一文案；有保存回调时 confirm 按钮表示「不保存」。
    if (!config_.quit_guard.confirm_label.empty()) {
        options.confirm_label = config_.quit_guard.confirm_label;
    } else {
        options.confirm_label = can_save ? "不保存" : "退出";
    }
    options.cancel_label =
        config_.quit_guard.cancel_label.empty() ? "取消" : config_.quit_guard.cancel_label;
    options.save_label =
        config_.quit_guard.save_label.empty() ? "保存" : config_.quit_guard.save_label;
    if (config_.quit_guard.include_window_name && index < windows_.size() &&
        !windows_[index].title.empty()) {
        options.message += "\n\n" + windows_[index].title;
    }
    return options;
}

std::vector<std::size_t> Runtime::dirty_window_indices() const {
    std::vector<std::size_t> dirty;
    for (std::size_t i = 0; i < windows_.size(); ++i) {
        if (windows_[i].closed) {
            continue;
        }
        if (window_dirty(i)) {
            dirty.push_back(i);
        }
    }
    return dirty;
}

// 三选一的「保存」与会话结束最终通知共用：逐个窗口调用应用的同步保存钩子。
// 不做任何「清 dirty」的假设——保存后是否已落盘由应用的回调负责；任一失败
// 都如实返回 false，让调用方保留进程而不是假装保存成功。
bool Runtime::save_dirty_windows() {
    if (!config_.quit_guard.save) {
        return false;
    }
    bool ok = true;
    for (const std::size_t index : dirty_window_indices()) {
        if (!config_.quit_guard.save(index)) {
            log_warn("quit_guard.save_failed",
                     "{\"index\":" + std::to_string(static_cast<long long>(index)) + "}");
            ok = false;
        }
    }
    return ok;
}

// 框架级退出拦截（默认流程）：只有框架知道窗口集合与如何重入终止。
// 1) force 已置：本次是确认后的第二次进入，直接放行（不再询问）；
// 2) 找第一个脏窗口并激活；没有脏窗口直接放行；
// 3) 有 save 回调时弹三选一：保存（全部成功才继续）/ 不保存 / 取消；
//    没有 save 回调时退化为二选一，绝不提供假装成功的保存项；
// 4) 继续退出则置 force 后异步重入终止流程。
bool Runtime::on_quit_guard_request() {
    if (quit_guard_force_) {
        quit_guard_force_ = false;
        return true;
    }

    const std::vector<std::size_t> dirty = dirty_window_indices();
    if (dirty.empty()) {
        return true;  // 没有脏窗口：本次终止直接放行
    }
    const std::size_t first = dirty.front();

    (void)focus_window(first);
    if (platform_ == nullptr || windows_[first].window == nullptr) {
        return false;
    }
    const ConfirmDialogOptions options = quit_guard_dialog_options(first);
    if (config_.quit_guard.save) {
        const ConfirmDialogChoice choice =
            platform_->confirm_save_dialog(*windows_[first].window, options);
        if (choice == ConfirmDialogChoice::Cancel) {
            return false;
        }
        if (choice == ConfirmDialogChoice::Save && !save_dirty_windows()) {
            return false;  // 保存失败：留在进程内，不丢内容
        }
    } else if (!platform_->confirm_dialog(*windows_[first].window, options)) {
        return false;  // 无保存回调：二选一取消，进程继续运行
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
    if (target == nullptr || windows_[index].closed) {
        return false;
    }
    // 窗口状态持久化（WP3）：趁原生窗口仍可读，先把几何记入关窗快照并落盘
    // （真关闭后 Win32/X11 已无处读矩形）。
    record_window_state(index);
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

// 窗口真实关闭（取证 debug-cocoa-exit-dirty.md：槽位不随关窗失效导致
// WebView/IPC 常驻与 exit 阶段重复 close）。同步置墓碑让所有决策路径立刻
// 排除该槽位，资源拆除投递到主线程——与 webview.crashed 同理，不能在窗口
// 自身 close 回调栈内销毁后端对象。槽位向量不 erase，保持 index 稳定。
void Runtime::on_window_closed(std::size_t index) {
    if (index >= windows_.size()) {
        return;
    }
    WindowSlot& slot = windows_[index];
    if (slot.closed) {
        return;
    }
    slot.closed = true;
    if (about_window_index_ == index) {
        about_window_index_.reset();
    }
    const std::string payload = "{\"index\":" + std::to_string(static_cast<long long>(index)) + "}";
    log_info("window.closed", payload);
    // 走统一管线：EventBus publish + 存活窗口 IPC 回传，应用可据此过滤
    // 已关闭槽位（如多窗口 confirm/定向逻辑）。
    deliver_topic("window.closed", payload);
    if (platform_ != nullptr) {
        std::weak_ptr<std::atomic<bool>> alive = window_teardown_alive_;
        platform_->post([this, alive, index] {
            const auto held = alive.lock();
            if (held != nullptr && held->load()) {
                detach_window_slot(index);
            }
        });
    } else {
        detach_window_slot(index);
    }
}

void Runtime::detach_window_slot(std::size_t index) {
    if (index >= windows_.size()) {
        return;
    }
    WindowSlot& slot = windows_[index];
    if (!slot.closed) {
        return;
    }
    // 与 restart_webview 一致的析构序：指标面板 -> IPC 桥 -> WebView -> 窗口。
    slot.metrics_panel.reset();
    slot.ipc.reset();
    slot.webview.reset();
    slot.window.reset();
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

// 系统会话结束：先同步发布内核事件（原生订阅者可在此执行保存），再按阶段处理。
// - Query（仅 Windows、可取消）：三选一确认；保存失败或取消时否决本次结束。
// - End（WM_ENDSESSION / SIGTERM / logind / GTK）：不能否决也不弹框，只在
//   确实要结束时调用同步保存钩子尽力落盘，失败只记录、不阻止系统。
bool Runtime::on_session_end(const SessionEndInfo& info) {
    const std::string payload = std::string("{\"phase\":\"") + session_phase_name(info.phase) +
                                "\",\"reason\":\"" + session_reason_name(info.reason) +
                                "\",\"source\":\"" + std::string(info.source) +
                                "\",\"cancelable\":" + (info.cancelable ? "true" : "false") +
                                ",\"critical\":" + (info.critical ? "true" : "false") +
                                ",\"proceeding\":" + (info.proceeding ? "true" : "false") + "}";
    log_info("app.session_end", payload);
    deliver_topic("app.session_end", payload);

    const bool guard_active = config_.quit_guard.enabled && config_.guard_session_end;
    if (!guard_active) {
        return true;
    }

    if (info.phase == SessionEndPhase::End) {
        // proceeding=false 表示本轮结束已被其他应用/用户取消，不需要收尾。
        if (info.proceeding && config_.quit_guard.save) {
            (void)save_dirty_windows();
        }
        return true;
    }

    // Query 但不可取消（ENDSESSION_CRITICAL）：不能弹「可取消」的框，也不能否决；
    // 系统随后会发 End，落盘集中在 End 阶段完成。
    if (!info.cancelable || info.critical || !info.proceeding) {
        return true;
    }

    const std::vector<std::size_t> dirty = dirty_window_indices();
    if (dirty.empty()) {
        return true;
    }
    const std::size_t first = dirty.front();

    (void)focus_window(first);
    if (platform_ == nullptr || windows_[first].window == nullptr) {
        return false;
    }
    const ConfirmDialogOptions options = quit_guard_dialog_options(first);
    if (config_.quit_guard.save) {
        const ConfirmDialogChoice choice =
            platform_->confirm_save_dialog(*windows_[first].window, options);
        if (choice == ConfirmDialogChoice::Cancel) {
            return false;  // 取消：否决本次可取消的注销/关机
        }
        if (choice == ConfirmDialogChoice::Save && !save_dirty_windows()) {
            return false;  // 保存失败：否决结束，保留进程与内容
        }
        return true;
    }
    // 无保存回调：保持旧的二选一，取消返回 false，确认返回 true；不调用
    // request_app_terminate，系统会继续发送最终的 End 通知。
    return platform_->confirm_dialog(*windows_[first].window, options);
}

}  // namespace fns::kernel
