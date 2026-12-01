// 里程碑 6 e2e：app:// 资源协议经平台拦截，加载目录资源并完成 IPC 回报。
// 三平台构建；成功输出 asset_smoke: OK 并返回 0。
#include <cstdio>
#include <filesystem>
#include <fstream>
#include <string>
#include <string_view>
#include <system_error>

#include "../platform_factory.h"
#include "fns/frontend/ipc_client.h"
#include "fns/kernel/runtime.h"

int main() {
    using fns::examples::make_host_platform;
    using fns::kernel::CommandDescriptor;
    using fns::kernel::Runtime;
    using fns::kernel::RuntimeConfig;

    // 临时目录模拟前端产物：index.html 再引一个外部脚本，验证子资源同样走 app://。
    std::error_code ec;
    const std::filesystem::path root =
        std::filesystem::temp_directory_path(ec) / "fenestra-asset-smoke";
    std::filesystem::remove_all(root, ec);
    std::filesystem::create_directories(root, ec);
    {
        std::ofstream page(root / "index.html", std::ios::binary);
        page << "<!doctype html><html><head><meta charset=\"utf-8\">"
                "<title>Fenestra Asset</title></head><body><h1>app://</h1>"
                "<script src=\"fns-client.js\"></script>"
                "<script src=\"app.js\"></script></body></html>";
    }
    {
        // 默认 CSP 禁止内联脚本，因此 IPC 客户端也作为独立资源加载。
        std::ofstream client(root / "fns-client.js", std::ios::binary);
        client << fns::frontend::kIpcClientJs;
    }
    {
        std::ofstream script(root / "app.js", std::ios::binary);
        script << "window.__fns.invoke('app.ack', document.title);";
    }

    RuntimeConfig config;
    config.window.title = "Fenestra Asset Smoke";
    config.window.width = 900;
    config.window.height = 600;
    config.asset_root = root;
    config.start_url = "app://localhost/index.html";

    Runtime runtime(config, make_host_platform());

    std::string ack;
    const bool added = runtime.commands().add(CommandDescriptor{
        .name = "app.ack",
        .capability = "",
        .exec_on = fns::kernel::ExecOn::Main,
        .timeout_ms = 30000,
        .one_way = false,
        .handler = [&ack, &runtime](std::string_view payload) -> fns::kernel::Result<std::string> {
            ack = std::string(payload);
            runtime.quit();
            return std::string("ack");
        }});
    if (!added) {
        std::fprintf(stderr, "asset_smoke: command registration failed\n");
        return 1;
    }

    if (!runtime.initialize()) {
        std::fprintf(stderr, "asset_smoke: initialize failed\n");
        return 2;
    }

    runtime.run();
    std::filesystem::remove_all(root, ec);

    if (ack == "Fenestra Asset") {
        std::printf("asset_smoke: OK\n");
        return 0;
    }
    std::printf("asset_smoke: FAIL (ack=\"%s\")\n", ack.c_str());
    return 1;
}
