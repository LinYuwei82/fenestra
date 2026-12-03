// 关于页内置命令与窗口打开（从 runtime.cpp 拆出以控制单文件行数）。
#include <string>
#include <string_view>

#include "fns/kernel/log.h"
#include "fns/kernel/runtime.h"
#include "json_text.h"

namespace fns::kernel {
namespace {

constexpr std::string_view kAboutWindowUrl = "app://localhost/__fenestra/about.html";

// 从前端 payload 中提取动作 id：接受 {"id":"..."} 或裸 id 文本。
bool extract_action_id(std::string_view payload, std::string& id) {
    std::string_view field;
    if (fns::detail::find_member(payload, "id", field)) {
        std::size_t pos = 0;
        return fns::detail::parse_string(field, pos, id);
    }
    if (payload.empty() || payload.front() == '{') {
        return false;
    }
    id = std::string(payload);
    return true;
}

}  // namespace

void Runtime::register_about_commands() {
    // 数据 API：应用不替换页面时也能自行渲染。
    CommandDescriptor info_command;
    info_command.name = "about.info";
    info_command.capability = "about.info";
    info_command.handler = [this](std::string_view) -> CommandResult {
        return about_.info_json();
    };
    (void)commands_.add(std::move(info_command));

    // 打开默认/自定义关于页。创建窗口必须使用 UI 线程。
    CommandDescriptor open_command;
    open_command.name = "about.open";
    open_command.capability = "about.open";
    open_command.exec_on = ExecOn::Main;
    open_command.handler = [this](std::string_view) -> CommandResult {
        if (!show_about_window()) {
            return std::unexpected(CommandError(
                Status::Failed, "关于页窗口创建失败：平台不可用或 WebView 初始化失败"));
        }
        return "true";
    };
    (void)commands_.add(std::move(open_command));

    // 动作区：框架只按 id 查找并执行，语义由应用注入的回调/命令决定。
    // 该命令由框架内置关于页调用，因此在这里放行能力；应用页面的能力策略不受影响。
    security_.allow("about.action");
    CommandDescriptor action_command;
    action_command.name = "about.action";
    action_command.capability = "about.action";
    action_command.exec_on = ExecOn::Main;
    action_command.handler = [this](std::string_view payload) -> CommandResult {
        std::string id;
        if (!extract_action_id(payload, id)) {
            return std::unexpected(CommandError(Status::InvalidArgument, "缺少动作 id"));
        }
        const AboutAction* action = about_.find_action(id);
        if (action == nullptr) {
            return std::unexpected(CommandError(Status::NotFound, "未找到关于页动作：" + id));
        }
        if (action->handler) {
            try {
                action->handler();
            } catch (...) {
                return std::unexpected(Status::Failed);
            }
            return "true";
        }
        if (action->command.empty()) {
            return std::unexpected(CommandError(Status::InvalidArgument, "动作未绑定回调或命令"));
        }
        // 命令型动作在 UI 线程同步执行；需要异步或阻塞的工作应由应用注册为回调。
        auto result = commands_.invoke(action->command, "");
        if (!result) {
            return result;
        }
        return *result;
    };
    (void)commands_.add(std::move(action_command));
}

bool Runtime::show_about_window() {
    if (!platform_) {
        return false;
    }
    // 已打开的关于窗直接复用：每次新建会堆积槽位与 WKWebView（关窗后
    // about_window_index_ 悬挂正是退出崩溃取证路径之一）。
    if (about_window_index_.has_value() && *about_window_index_ < windows_.size()) {
        WindowSlot& existing = windows_[*about_window_index_];
        if (!existing.closed && existing.window != nullptr) {
            existing.window->focus();
            return true;
        }
        about_window_index_.reset();
    }
    const std::string& product = about_.brand().product_name;
    WindowOptions options;
    options.title = product.empty() ? "关于" : "关于 " + product;
    options.width = 560;
    options.height = 680;
    options.resizable = false;

    Window* window = create_window(options, kAboutWindowUrl);
    if (window == nullptr) {
        log_warn("about.window_failed", "\"reason\":\"create_window\"");
        return false;
    }
    about_window_index_ = windows_.size() - 1;
    log_info("about.window", "\"index\":" + std::to_string(*about_window_index_));
    // 关于页没有未保存状态，不需要前端确认流程；清空拦截后原生关闭直接生效。
    window->set_close_request_handler(nullptr);
    window->show();
    window->focus();
    return true;
}

bool Runtime::refresh_about_window() {
    if (!about_window_index_.has_value() || *about_window_index_ >= windows_.size() ||
        windows_[*about_window_index_].closed) {
        log_warn("about.refresh_failed", "\"reason\":\"window_not_found\"");
        return false;
    }
    WebView* view = windows_[*about_window_index_].webview.get();
    if (view == nullptr) {
        log_warn("about.refresh_failed", "\"reason\":\"webview_missing\"");
        return false;
    }
    // 序号只用于绕过 WebView 缓存；app:// 资源解析会忽略查询串。
    ++about_refresh_sequence_;
    const std::string url =
        std::string(kAboutWindowUrl) + "?refresh=" + std::to_string(about_refresh_sequence_);
    const bool loaded = view->load_url(url);
    log_info("about.refresh",
             "\"index\":" + std::to_string(*about_window_index_) +
                 ",\"loaded\":" + (loaded ? "true" : "false"));
    return loaded;
}

}  // namespace fns::kernel
