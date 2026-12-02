// e2e：目录式 URL（app://localhost/xiaotu/）应回退到目录下的 index.html，
// 并按 HTML 返回 Content-Type，导航后才能执行脚本并完成 IPC 回报。
// 临时根每进程唯一（fenestra-directory-smoke-<pid>）：旧版共用固定路径且
// 启动时无条件 remove_all，多实例互删资产导致 404 后 ack 永不到来、进程
// 挂死（狗粮复盘）。清理交给 RAII，任何 return 路径都不泄漏目录。
#include <cstdio>
#include <filesystem>
#include <fstream>
#include <string>
#include <string_view>
#include <system_error>

#if defined(_WIN32)
#define WIN32_LEAN_AND_MEAN
#define NOMINMAX
#include <windows.h>
#else
#include <unistd.h>
#endif

#include "../platform_factory.h"
#include "fns/frontend/ipc_client.h"
#include "fns/kernel/runtime.h"

namespace fs = std::filesystem;

// 作用域退出时递归删除临时根：早退/异常路径同样无残留。
struct TempRootGuard {
    fs::path root;
    ~TempRootGuard() {
        std::error_code ec;
        fs::remove_all(root, ec);
    }
};

std::string process_tag() {
#if defined(_WIN32)
    return std::to_string(GetCurrentProcessId());
#else
    return std::to_string(getpid());
#endif
}

int main() {
    using fns::examples::make_host_platform;
    using fns::kernel::CommandDescriptor;
    using fns::kernel::Runtime;
    using fns::kernel::RuntimeConfig;

    std::error_code ec;
    const fs::path root =
        fs::temp_directory_path(ec) / ("fenestra-directory-smoke-" + process_tag());
    TempRootGuard guard{root};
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

    if (ack == "Fenestra Directory") {
        std::printf("directory_smoke: OK\n");
        return 0;
    }
    std::printf("directory_smoke: FAIL (ack=\"%s\")\n", ack.c_str());
    return 1;
}
