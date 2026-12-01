#pragma once

#include <memory>

#include "fns/kernel/runtime.h"

namespace fns::kernel {

// 应用门面：仅做薄转发，不承载任何业务逻辑。
class App {
   public:
    App(RuntimeConfig config, std::unique_ptr<Platform> platform);

    App(const App&) = delete;
    App& operator=(const App&) = delete;

    bool initialize();
    int run();

    CommandRegistry& commands() noexcept;
    EventBus& events() noexcept;
    CapabilityPolicy& security() noexcept;
    AssetProvider& assets() noexcept;

   private:
    Runtime runtime_;
};

}  // namespace fns::kernel
