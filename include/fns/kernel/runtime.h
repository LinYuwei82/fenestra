#pragma once

#include <filesystem>
#include <memory>
#include <string>

#include "fns/kernel/asset.h"
#include "fns/kernel/command.h"
#include "fns/kernel/event.h"
#include "fns/kernel/ipc.h"
#include "fns/kernel/platform.h"
#include "fns/kernel/security.h"
#include "fns/kernel/webview.h"
#include "fns/kernel/window.h"

namespace fns::kernel {

struct RuntimeConfig {
    WindowOptions window;
    std::string start_url;
    std::string start_html;
    std::filesystem::path asset_root;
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
    std::unique_ptr<AssetProvider> assets_;
    std::unique_ptr<WebView> webview_;
    // 声明在 webview_ 之后，保证先于 WebView 销毁，回调不会悬空。
    std::unique_ptr<IpcBridge> ipc_;
    CommandRegistry commands_;
    EventBus events_;
    CapabilityPolicy security_;
};

}  // namespace fns::kernel
