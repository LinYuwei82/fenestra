// 关于页内置命令与窗口打开（从 runtime.cpp 拆出以控制单文件行数）。
#include <string>
#include <string_view>

#include "fns/kernel/log.h"
#include "fns/kernel/runtime.h"

namespace fns::kernel {
namespace {

constexpr std::string_view kAboutWindowUrl = "app://localhost/__fenestra/about.html";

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
}

bool Runtime::show_about_window() {
    if (!platform_) {
        return false;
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
    // 关于页没有未保存状态，不需要前端确认流程；清空拦截后原生关闭直接生效。
    window->set_close_request_handler(nullptr);
    window->show();
    window->focus();
    return true;
}

}  // namespace fns::kernel
