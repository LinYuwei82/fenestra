#include "fns/kernel/runtime.h"

#include <filesystem>
#include <memory>
#include <optional>
#include <string>
#include <string_view>
#include <utility>

namespace fns::kernel {
namespace {

// 空资源提供者：initialize 之前与未配置 asset_root 时使用，读取一律返回空。
class NullAssetProvider final : public AssetProvider {
   public:
    std::optional<std::string> load(std::string_view) const override { return std::nullopt; }
};

// 目录资源占位实现：里程碑 1 尚未接入真实文件读取，先返回空结果。
class PendingDirectoryAssetProvider final : public AssetProvider {
   public:
    explicit PendingDirectoryAssetProvider(std::filesystem::path root) : root_(std::move(root)) {}

    std::optional<std::string> load(std::string_view) const override { return std::nullopt; }

   private:
    std::filesystem::path root_;
};

}  // namespace

Runtime::Runtime(RuntimeConfig config, std::unique_ptr<Platform> platform)
    : config_(std::move(config)),
      platform_(std::move(platform)),
      assets_(std::make_unique<NullAssetProvider>()) {}

Runtime::~Runtime() = default;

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

    if (!config_.asset_root.empty()) {
        assets_ = std::make_unique<PendingDirectoryAssetProvider>(config_.asset_root);
    }

    if (webview_) {
        // IPC 桥必须先于页面加载建立，否则页面首帧的调用会丢失。
        ipc_ = make_kernel_ipc_bridge(commands_, security_, events_, *webview_);

        // 内联 HTML 优先于 URL；导航失败不阻断初始化，加载问题交由页面自身反馈。
        if (!config_.start_html.empty()) {
            (void)webview_->load_html(config_.start_html);
        } else if (!config_.start_url.empty()) {
            (void)webview_->load_url(config_.start_url);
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
