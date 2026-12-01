// e2e：两个窗口各自加载 app:// 页面，经各自 IPC 桥调用同一命令并回报，
// 验证多 WebView 并存、窗口创建与主线程命令分发互不干扰。
#include <cstdio>
#include <filesystem>
#include <fstream>
#include <string>
#include <string_view>
#include <system_error>
#include <vector>

#include "../platform_factory.h"
#include "fns/frontend/ipc_client.h"
#include "fns/kernel/runtime.h"

namespace {

void write_page(const std::filesystem::path& root, std::string_view name, std::string_view title) {
    std::ofstream page(root / (std::string(name) + ".html"), std::ios::binary);
    page << "<!doctype html><html><head><meta charset=\"utf-8\"><title>" << title
         << "</title></head><body><h1>" << title
         << "</h1><script src=\"fns-client.js\"></script><script src=\"" << name
         << ".js\"></script></body></html>";
    std::ofstream script(root / (std::string(name) + ".js"), std::ios::binary);
    script << "window.__fns.invoke('win.echo', '" << name
           << "').then(function (value) { return window.__fns.invoke('app.ack', value); });";
}

}  // namespace

int main() {
    using fns::examples::make_host_platform;
    using fns::kernel::CommandDescriptor;
    using fns::kernel::ExecOn;
    using fns::kernel::Runtime;
    using fns::kernel::RuntimeConfig;
    namespace fs = std::filesystem;

    std::error_code ec;
    const fs::path root = fs::temp_directory_path(ec) / "fenestra-multi-window-smoke";
    fs::remove_all(root, ec);
    fs::create_directories(root, ec);
    write_page(root, "one", "Fenestra Window One");
    write_page(root, "two", "Fenestra Window Two");
    {
        std::ofstream client(root / "fns-client.js", std::ios::binary);
        client << fns::frontend::kIpcClientJs;
    }

    RuntimeConfig config;
    config.window.title = "Fenestra Multi Window";
    config.window.width = 720;
    config.window.height = 480;
    config.asset_root = root;
    config.start_url = "app://localhost/one.html";

    Runtime runtime(config, make_host_platform());

    std::vector<std::string> acks;
    const bool echo_added = runtime.commands().add(CommandDescriptor{
        .name = "win.echo",
        .capability = "",
        .exec_on = ExecOn::Main,
        .timeout_ms = 30000,
        .one_way = false,
        .handler = [](std::string_view payload) -> fns::kernel::Result<std::string> {
            return "echo:" + std::string(payload);
        }});
    const bool ack_added = runtime.commands().add(CommandDescriptor{
        .name = "app.ack",
        .capability = "",
        .exec_on = ExecOn::Main,
        .timeout_ms = 30000,
        .one_way = false,
        .handler = [&acks, &runtime](std::string_view payload) -> fns::kernel::Result<std::string> {
            acks.emplace_back(payload);
            if (acks.size() == 2) {
                runtime.quit();
            }
            return std::string("ack");
        }});
    if (!echo_added || !ack_added) {
        std::fprintf(stderr, "multi_window_smoke: command registration failed\n");
        return 1;
    }

    if (!runtime.initialize()) {
        std::fprintf(stderr, "multi_window_smoke: initialize failed\n");
        return 2;
    }

    fns::kernel::WindowOptions second;
    second.title = "Fenestra Window Two";
    second.width = 640;
    second.height = 420;
    if (runtime.create_window(second, "app://localhost/two.html") == nullptr) {
        std::fprintf(stderr, "multi_window_smoke: create_window failed\n");
        return 3;
    }

    runtime.run();
    fs::remove_all(root, ec);

    const bool saw_one = acks.size() == 2 && (acks[0] == "echo:one" || acks[1] == "echo:one");
    const bool saw_two = acks.size() == 2 && (acks[0] == "echo:two" || acks[1] == "echo:two");
    const bool windows_ok = runtime.window_count() == 2 && runtime.webview_at(0) != nullptr &&
                            runtime.webview_at(1) != nullptr;
    if (saw_one && saw_two && windows_ok) {
        std::printf("multi_window_smoke: OK\n");
        return 0;
    }
    std::printf("multi_window_smoke: FAIL (acks=%zu, windows=%zu)\n", acks.size(),
                runtime.window_count());
    for (const std::string& ack : acks) {
        std::printf("  ack: %s\n", ack.c_str());
    }
    return 1;
}
