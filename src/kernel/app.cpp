#include "fns/kernel/app.h"

#include <memory>
#include <utility>

namespace fns::kernel {

App::App(RuntimeConfig config, std::unique_ptr<Platform> platform)
    : runtime_(std::move(config), std::move(platform)) {}

bool App::initialize() { return runtime_.initialize(); }

int App::run() { return runtime_.run(); }

CommandRegistry& App::commands() noexcept { return runtime_.commands(); }

EventBus& App::events() noexcept { return runtime_.events(); }

CapabilityPolicy& App::security() noexcept { return runtime_.security(); }

AssetProvider& App::assets() noexcept { return runtime_.assets(); }

}  // namespace fns::kernel
