#pragma once

#include <filesystem>
#include <memory>
#include <string>

#include "fns/kernel/asset.h"
#include "fns/kernel/command.h"
#include "fns/kernel/csp.h"
#include "fns/kernel/event.h"
#include "fns/kernel/ipc.h"
#include "fns/kernel/platform.h"
#include "fns/kernel/security.h"
#include "fns/kernel/webview.h"
#include "fns/kernel/window.h"

namespace fns::kernel {

class DevReloader;

struct RuntimeConfig {
    WindowOptions window;
    std::string start_url;
    std::string start_html;
    // 目录资源根；非空时装配目录资源提供者。
    std::filesystem::path asset_root;
    // 自定义资源提供者（如构建期内嵌资源）。优先级高于 asset_root；
    // 环境变量 FNS_DEV_ASSETS 非空时会被开发目录覆盖。
    std::shared_ptr<AssetProvider> asset_provider;
    // 开发态热更新：资源目录指纹变化时重新加载 start_url / start_html。
    // 环境变量 FNS_DEV_RELOAD 为真时同样生效。
    bool dev_reload = false;
    // app:// 资源响应的内容安全策略；默认启用 kDefaultCsp，置空可关闭。
    std::string content_security_policy{kDefaultCsp};
    // 是否同样向内联 start_html 注入 CSP meta（默认关闭，避免破坏内联脚本）。
    bool csp_inline_html = false;
};

// 组合根：持有平台、窗口、WebView 与各子系统，只负责装配与生命周期。
// 业务能力应注册进 commands() / events()，而不是塞进 Runtime 本身。
class Runtime {
   public:
    Runtime(RuntimeConfig config, std::unique_ptr<Platform> platform);
    ~Runtime();

    Runtime(const Runtime&) = delete;
    Runtime& operator=(const Runtime&) = delete;

    // 创建窗口与 WebView，并按 asset_root 装配资源提供者。
    bool initialize();

    // 显示窗口并进入平台主循环；未初始化时返回非零。
    int run();
    void quit();

    // 以下访问器均需在 initialize 之后调用。
    CommandRegistry& commands() noexcept;
    EventBus& events() noexcept;
    CapabilityPolicy& security() noexcept;
    AssetProvider& assets() noexcept;
    Platform& platform() noexcept;

    // initialize 之前为 nullptr。
    Window* window() noexcept;
    WebView* webview() noexcept;
    IpcBridge* ipc() noexcept;

   private:
    RuntimeConfig config_;
    std::unique_ptr<Platform> platform_;
    std::unique_ptr<Window> window_;
    // assets_ 必须先于 webview_ 声明：析构时 WebView 先销毁，资源回调不会悬空。
    std::shared_ptr<AssetProvider> assets_;
    std::unique_ptr<WebView> webview_;
    // 声明在 webview_ 之后，保证先于 WebView 销毁，回调不会悬空。
    std::unique_ptr<IpcBridge> ipc_;
    // 开发态热更新器：析构时先于 WebView 停止轮询线程。
    std::unique_ptr<DevReloader> dev_reloader_;
    CommandRegistry commands_;
    EventBus events_;
    CapabilityPolicy security_;
};

}  // namespace fns::kernel
