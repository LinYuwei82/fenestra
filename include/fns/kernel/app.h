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

    // 单实例入口：返回 Primary/Disabled 时继续 initialize；Secondary 表示已把
    // startup_args 转发给运行中的实例，调用方应直接 return 0；Failed 表示系统调用失败。
    InstanceState claim_instance();
    InstanceState instance_state() const noexcept;

    // 安装平台原生深链接入口（macOS AppleEvent）；其他平台返回 NotSupported。
    Status enable_deep_link_events();

    CommandRegistry& commands() noexcept;
    EventBus& events() noexcept;
    CapabilityPolicy& security() noexcept;
    AssetProvider& assets() noexcept;

   private:
    Runtime runtime_;
};

}  // namespace fns::kernel
