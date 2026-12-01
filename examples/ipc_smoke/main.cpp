// 里程碑 3 人工验收样例：JS 发起 invoke，C++ 执行命令并回包，JS 确认后自动退出。
// 仅 Windows 构建；运行后应在数秒内输出 ipc_smoke: OK 并退出。
#include <cstdio>
#include <string>

#include "fns/kernel/platform.h"
#include "fns/kernel/runtime.h"

int main() {
    using fns::kernel::CommandDescriptor;
    using fns::kernel::make_win32_platform;
    using fns::kernel::Runtime;
    using fns::kernel::RuntimeConfig;

    RuntimeConfig config;
    config.window.title = "Fenestra IPC Smoke";
    config.window.width = 900;
    config.window.height = 600;

    // 前端收到 greet 的回包后，用同一个 result 调 app.ack，形成往返闭环。
    const std::string html =
        "<!doctype html><html><head><meta charset=\"utf-8\"><title>Fenestra IPC</title></head>"
        "<body><h1>Fenestra IPC</h1><script>"
        "window.chrome.webview.addEventListener('message', function (event) {"
        "  var msg = event.data;"
        "  if (msg && msg.id === 1 && msg.ok) {"
        "    window.chrome.webview.postMessage({id: 2, method: 'app.ack', payload: msg.result});"
        "  }"
        "});"
        "window.chrome.webview.postMessage("
        "  {id: 1, method: 'app.greet', payload: '{\"name\":\"Fenestra\"}'});"
        "</script></body></html>";
    config.start_html = html;

    Runtime runtime(config, make_win32_platform());

    // 命令必须在 initialize 之前注册：页面首帧的调用可能早于主循环。
    std::string ack;
    const bool greet_added = runtime.commands().add(CommandDescriptor{
        .name = "app.greet",
        .capability = "",
        .exec_on = fns::kernel::ExecOn::Main,
        .timeout_ms = 30000,
        .one_way = false,
        .handler = [](std::string_view) -> fns::kernel::Result<std::string> {
            return std::string("Hello, Fenestra");
        }});
    const bool ack_added = runtime.commands().add(CommandDescriptor{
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
    if (!greet_added || !ack_added) {
        std::fprintf(stderr, "ipc_smoke: command registration failed\n");
        return 1;
    }

    if (!runtime.initialize()) {
        std::fprintf(stderr, "ipc_smoke: initialize failed\n");
        return 2;
    }

    runtime.run();

    if (ack == "Hello, Fenestra") {
        std::printf("ipc_smoke: OK\n");
        return 0;
    }
    std::printf("ipc_smoke: FAIL (ack=\"%s\")\n", ack.c_str());
    return 1;
}
