// 里程碑 1 人工验收样例：创建真实 Win32 窗口并进入消息循环。
// 仅 Windows 构建；运行后会停留在事件循环，关闭窗口即退出。
#include <cstdio>
#include <memory>

#include "fns/kernel/app.h"
#include "fns/kernel/platform.h"

int main() {
    using fns::kernel::App;
    using fns::kernel::make_win32_platform;
    using fns::kernel::RuntimeConfig;

    RuntimeConfig config;
    config.window.title = "Fenestra Skeleton";
    config.window.width = 960;
    config.window.height = 600;
    config.start_url.clear();

    App app(config, make_win32_platform());
    if (!app.initialize()) {
        std::fprintf(stderr, "hello_window: initialize failed\n");
        return 1;
    }
    return app.run();
}
