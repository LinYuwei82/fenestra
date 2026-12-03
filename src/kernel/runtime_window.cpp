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

// window.close payload 的极小解析：接受空 payload / {} / {"index":N}，
// 其余形态一律回落窗口 0（单窗口应用无需关心 index）。
std::size_t parse_window_index(std::string_view payload) {
    const std::size_t key = payload.find("\"index\"");
    if (key == std::string_view::npos) {
        return 0;
    }
    const std::size_t colon = payload.find(':', key);
    if (colon == std::string_view::npos) {
        return 0;
    }
    const std::size_t digits = payload.find_first_of("0123456789", colon + 1);
    if (digits == std::string_view::npos) {
        return 0;
    }
    std::size_t value = 0;
    std::size_t cursor = digits;
    while (cursor < payload.size() && payload[cursor] >= '0' && payload[cursor] <= '9') {
        value = value * 10 + static_cast<std::size_t>(payload[cursor] - '0');
        ++cursor;
    }
    return value;
}

}  // namespace

void Runtime::register_window_commands() {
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
    deliver_topic("window.close_requested", payload);
}

// 应用退出拦截回调（与窗口关闭拦截同一套管线）：只悬置不退出——确认经
// 内置命令 app.quit -> Runtime::quit 完成，不回应即取消，进程继续运行。
void Runtime::on_app_quit_requested() {
    log_info("app.quit_requested", "{}");
    deliver_topic("app.quit_requested", "{}");
}

}  // namespace fns::kernel
