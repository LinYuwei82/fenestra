// e2e：目录式 URL（app://localhost/xiaotu/）应回退到目录下的 index.html，
// 并按 HTML 返回 Content-Type，导航后才能执行脚本并完成 IPC 回报。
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
    const fs::path root = fs::temp_directory_path(ec) / "fenestra-directory-smoke";
    fs::remove_all(root, ec);
    fs::create_directories(root / "xiaotu", ec);
    {
        // 页面通过绝对路径引用根目录下的客户端与脚本；严格 CSP 禁止内联脚本。
        std::ofstream page(root / "xiaotu" / "index.html", std::ios::binary);
        page << "<!doctype html><html><head><meta charset=\"utf-8\">"
                "<title>Fenestra Directory</title></head><body><h1>xiaotu</h1>"
                "<script src=\"/fns-client.js\"></script>"
                "<script src=\"/dir.js\"></script></body></html>";
        std::ofstream client(root / "fns-client.js", std::ios::binary);
        client << fns::frontend::kIpcClientJs;
        std::ofstream dir(root / "dir.js", std::ios::binary);
        dir << "window.__fns.invoke('app.ack', document.title);";
    }

    RuntimeConfig config;
    config.window.title = "Fenestra Directory Smoke";
    config.window.width = 720;
    config.window.height = 480;
    config.asset_root = root;
    // 关键：目录式 URL，不带具体文件名。
    config.start_url = "app://localhost/xiaotu/";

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
        std::fprintf(stderr, "directory_smoke: command registration failed\n");
        return 1;
    }

    if (!runtime.initialize()) {
        std::fprintf(stderr, "directory_smoke: initialize failed\n");
        return 2;
    }

    runtime.run();
    fs::remove_all(root, ec);

    if (ack == "Fenestra Directory") {
        std::printf("directory_smoke: OK\n");
        return 0;
    }
    std::printf("directory_smoke: FAIL (ack=\"%s\")\n", ack.c_str());
    return 1;
}
