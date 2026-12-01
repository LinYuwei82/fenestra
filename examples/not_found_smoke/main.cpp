// e2e：请求不存在的资源时回退到站点自己的 404.html，并正常完成 IPC 回报。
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
    namespace fs = std::filesystem;

    std::error_code ec;
    const fs::path root = fs::temp_directory_path(ec) / "fenestra-not-found-smoke";
    fs::remove_all(root, ec);
    fs::create_directories(root, ec);
    {
        // 站点自带 404 页面；页面通过绝对路径引用客户端与脚本（严格 CSP 禁止内联脚本）。
        std::ofstream page(root / "404.html", std::ios::binary);
        page << "<!doctype html><html><head><meta charset=\"utf-8\">"
                "<title>Fenestra Not Found</title></head><body><h1>404</h1>"
                "<script src=\"/fns-client.js\"></script>"
                "<script src=\"/nf.js\"></script></body></html>";
        std::ofstream client(root / "fns-client.js", std::ios::binary);
        client << fns::frontend::kIpcClientJs;
        std::ofstream script(root / "nf.js", std::ios::binary);
        script << "window.__fns.invoke('app.ack', document.title);";
    }

    RuntimeConfig config;
    config.window.title = "Fenestra Not Found Smoke";
    config.window.width = 720;
    config.window.height = 480;
    config.asset_root = root;
    // 关键：指向不存在的资源，应由 404.html 接管。
    config.start_url = "app://localhost/missing/page.html";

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
        std::fprintf(stderr, "not_found_smoke: command registration failed\n");
        return 1;
    }

    if (!runtime.initialize()) {
        std::fprintf(stderr, "not_found_smoke: initialize failed\n");
        return 2;
    }

    runtime.run();
    fs::remove_all(root, ec);

    if (ack == "Fenestra Not Found") {
        std::printf("not_found_smoke: OK\n");
        return 0;
    }
    std::printf("not_found_smoke: FAIL (ack=\"%s\")\n", ack.c_str());
    return 1;
}
