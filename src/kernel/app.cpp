#include "fns/kernel/app.h"

#include <memory>
#include <utility>

namespace fns::kernel {

App::App(RuntimeConfig config, std::unique_ptr<Platform> platform)
    : runtime_(std::move(config), std::move(platform)) {}

bool App::initialize() { return runtime_.initialize(); }

int App::run() { return runtime_.run(); }

InstanceState App::claim_instance() { return runtime_.claim_instance(); }

InstanceState App::instance_state() const noexcept { return runtime_.instance_state(); }

Status App::enable_deep_link_events() { return runtime_.enable_deep_link_events(); }

Status App::enable_file_open_events() { return runtime_.enable_file_open_events(); }

std::vector<std::string> App::take_pending_documents() { return runtime_.take_pending_documents(); }

CommandRegistry& App::commands() noexcept { return runtime_.commands(); }

EventBus& App::events() noexcept { return runtime_.events(); }

CapabilityPolicy& App::security() noexcept { return runtime_.security(); }

AssetProvider& App::assets() noexcept { return runtime_.assets(); }

AboutService& App::about() noexcept { return runtime_.about(); }

AccessibilitySupport App::accessibility_support() const noexcept {
    return runtime_.accessibility_support();
}

AccessibilityPreferences App::accessibility_preferences() const noexcept {
    return runtime_.accessibility_preferences();
}

Status App::apply_accessibility(const AccessibilityOptions& options, std::size_t index) {
    return runtime_.apply_accessibility(options, index);
}

bool App::focus_webview(std::size_t index) { return runtime_.focus_webview(index); }

void App::refresh_accessibility() { runtime_.refresh_accessibility(); }

}  // namespace fns::kernel
