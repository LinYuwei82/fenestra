#include "fns/kernel/runtime.h"

#include <cstdlib>
#include <filesystem>
#include <memory>
#include <optional>
#include <string>
#include <string_view>
#include <utility>

#include "fns/kernel/dev_reload.h"

namespace fns::kernel {
namespace {

// 空资源提供者：initialize 之前与未配置 asset_root 时使用，读取一律返回空。
class NullAssetProvider final : public AssetProvider {
   public:
    std::optional<std::string> load(std::string_view) const override { return std::nullopt; }
};

// 开发态资源覆盖：设置 FNS_DEV_ASSETS 后直接读目录，前端改动无需重新嵌入。
std::filesystem::path dev_asset_root() {
#if defined(_MSC_VER)
    char* value = nullptr;
    std::size_t length = 0;
    if (_dupenv_s(&value, &length, "FNS_DEV_ASSETS") != 0 || value == nullptr) {
        return {};
    }
    const std::filesystem::path root(value);
    std::free(value);
    return root;
#else
    const char* value = std::getenv("FNS_DEV_ASSETS");
    return value != nullptr ? std::filesystem::path(value) : std::filesystem::path{};
#endif
}

// 读取布尔型环境变量：1/true/on/yes 视为开启。
bool env_flag(const char* name) {
#if defined(_MSC_VER)
    char* value = nullptr;
    std::size_t length = 0;
    if (_dupenv_s(&value, &length, name) != 0 || value == nullptr) {
        return false;
    }
    const std::string text(value);
    std::free(value);
#else
    const char* raw = std::getenv(name);
    if (raw == nullptr) {
        return false;
    }
    const std::string text(raw);
#endif
    return text == "1" || text == "true" || text == "on" || text == "yes";
}

}  // namespace

Runtime::Runtime(RuntimeConfig config, std::unique_ptr<Platform> platform)
    : config_(std::move(config)),
      platform_(std::move(platform)),
      assets_(std::make_shared<NullAssetProvider>()) {}

Runtime::~Runtime() {
    // 先停轮询线程再销毁 WebView，避免回调落到已释放对象上。
    if (dev_reloader_) {
        dev_reloader_->stop();
    }
}

bool Runtime::initialize() {
    if (!platform_) {
        return false;
    }

    auto window = platform_->create_window(config_.window);
    if (!window.has_value()) {
        return false;
    }
    window_ = std::move(*window);

    // WebView 尚未接入属于里程碑 1 的预期状态：拿不到就继续，窗口仍应能起。
    auto webview = platform_->create_webview(*window_);
    if (webview.has_value()) {
        webview_ = std::move(*webview);
    } else {
        webview_.reset();
    }

    const std::filesystem::path dev_root = dev_asset_root();
    if (!dev_root.empty()) {
        assets_ = make_directory_asset_provider(dev_root);
    } else if (config_.asset_provider) {
        assets_ = config_.asset_provider;
    } else if (!config_.asset_root.empty()) {
        assets_ = make_directory_asset_provider(config_.asset_root);
    }

    // 默认对 app:// 的 HTML 资源注入 CSP；置空策略即关闭。
    assets_ = make_csp_asset_provider(assets_, config_.content_security_policy);

    if (webview_) {
        // app:// 拦截需在首次导航前注册，否则首帧资源请求会落空。
        webview_->set_asset_provider(assets_.get());

        // IPC 桥必须先于页面加载建立，否则页面首帧的调用会丢失。
        ipc_ = make_kernel_ipc_bridge(commands_, security_, events_, *webview_);

        // 内联 HTML 优先于 URL；导航失败不阻断初始化，加载问题交由页面自身反馈。
        if (!config_.start_html.empty()) {
            const std::string html =
                config_.csp_inline_html
                    ? inject_csp_meta(config_.start_html, config_.content_security_policy)
                    : config_.start_html;
            (void)webview_->load_html(html);
        } else if (!config_.start_url.empty()) {
            (void)webview_->load_url(config_.start_url);
        }

        // 开发态热更新：仅在有可重载目标时启用，回调经平台主线程重载页面。
        if (!dev_root.empty() && (config_.dev_reload || env_flag("FNS_DEV_RELOAD")) &&
            (!config_.start_url.empty() || !config_.start_html.empty())) {
            dev_reloader_ = std::make_unique<DevReloader>(dev_root, [this] {
                if (!platform_) {
                    return;
                }
                platform_->post([this] {
                    if (!webview_) {
                        return;
                    }
                    if (!config_.start_url.empty()) {
                        (void)webview_->load_url(config_.start_url);
                    } else {
                        (void)webview_->load_html(config_.start_html);
                    }
                });
            });
        }
    }
    return true;
}

int Runtime::run() {
    if (!window_ || !platform_) {
        return 1;
    }
    window_->show();
    return platform_->run();
}

void Runtime::quit() {
    if (platform_) {
        platform_->quit();
    }
}

CommandRegistry& Runtime::commands() noexcept { return commands_; }

EventBus& Runtime::events() noexcept { return events_; }

CapabilityPolicy& Runtime::security() noexcept { return security_; }

// 构造时即创建空资源提供者，因此 initialize 之前调用也安全。
AssetProvider& Runtime::assets() noexcept { return *assets_; }

Platform& Runtime::platform() noexcept { return *platform_; }

Window* Runtime::window() noexcept { return window_.get(); }

WebView* Runtime::webview() noexcept { return webview_.get(); }

IpcBridge* Runtime::ipc() noexcept { return ipc_.get(); }

}  // namespace fns::kernel
