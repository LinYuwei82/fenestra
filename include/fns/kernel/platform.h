#pragma once

#include <functional>
#include <memory>
#include <string_view>

#include "fns/kernel/status.h"
#include "fns/kernel/webview.h"
#include "fns/kernel/window.h"

namespace fns::kernel {

// 平台与 WebView 后端信息。supported 为 false 表示当前仅有占位实现。
struct PlatformInfo {
    std::string_view name;
    std::string_view webview;
    bool supported = false;
};

// 平台抽象：创建窗口 / WebView、驱动主循环、请求退出。
// 实现位于 src/platform/<os>/，三平台保持同一接口。
class Platform {
   public:
    virtual ~Platform() = default;

    virtual PlatformInfo info() const = 0;
    virtual Result<std::unique_ptr<Window>> create_window(const WindowOptions& options) = 0;
    virtual Result<std::unique_ptr<WebView>> create_webview(Window& window) = 0;

    // 进入主循环，返回进程退出码；无头平台立即返回 0。
    virtual int run() = 0;
    virtual void quit() = 0;

    // 从任意线程投递任务到平台主线程执行。
    // 无头/占位后端可直接执行或丢弃，调用方不应依赖其调度语义。
    virtual void post(std::function<void()> task) = 0;
};

// 无副作用平台：供测试与无头环境使用。
std::unique_ptr<Platform> make_null_platform();

// 三平台工厂。当前均为占位实现，返回 NotSupported；
// 工厂声明保持无条件，便于三平台后端在同一套接口下配平与编译验证。
std::unique_ptr<Platform> make_win32_platform();
std::unique_ptr<Platform> make_cocoa_platform();
std::unique_ptr<Platform> make_x11_platform();

}  // namespace fns::kernel
