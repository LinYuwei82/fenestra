// 里程碑 4 端到端样例：生成物注册的 greet/add 经 IPC 调用，回包拼装后 ack 自动退出。
// 仅 Windows 构建；运行后应在数秒内输出 generated_smoke: OK 并退出。
#include <cstdio>
#include <string>
#include <string_view>

#include "fns/kernel/platform.h"
#include "fns/kernel/runtime.h"

namespace fns::gen {
void register_commands(::fns::kernel::CommandRegistry& registry);
}

int main() {
    using fns::kernel::CommandDescriptor;
    using fns::kernel::make_win32_platform;
    using fns::kernel::Runtime;
    using fns::kernel::RuntimeConfig;

    // 两个 invoke 并行发出，收齐 id=1/2 的回包后再调 app.ack，形成全链路闭环。
    const std::string html =
        "<!doctype html><html><head><meta charset=\"utf-8\"><title>Fenestra Generated</title>"
        "</head><body><h1>Fenestra Generated</h1><script>"
        "(function () {"
        "  var pending = {};"
        "  function maybeAck() {"
        "    if (pending[1] !== undefined && pending[2] !== undefined) {"
        "      window.chrome.webview.postMessage({id: 3, method: 'app.ack',"
        "        payload: pending[1] + '|' + pending[2]});"
        "    }"
        "  }"
        "  window.chrome.webview.addEventListener('message', function (event) {"
        "    var msg = event.data;"
        "    if (msg && msg.ok && (msg.id === 1 || msg.id === 2)) {"
        "      pending[msg.id] = msg.result;"
        "      maybeAck();"
        "    }"
        "  });"
        "  window.chrome.webview.postMessage("
        "    {id: 1, method: 'greet', payload: '{\"name\":\"Fenestra\"}'});"
        "  window.chrome.webview.postMessage("
        "    {id: 2, method: 'add', payload: '{\"a\":2,\"b\":3}'});"
        "})();"
        "</script></body></html>";

    RuntimeConfig config;
    config.window.title = "Fenestra Generated Smoke";
    config.window.width = 900;
    config.window.height = 600;
    config.start_html = html;

    Runtime runtime(config, make_win32_platform());

    // 生成命令必须在 initialize 之前注册：页面首帧的调用可能早于主循环。
    fns::gen::register_commands(runtime.commands());

    // 生成物声明了能力，默认拒绝策略下需显式放行；app.ack 为空能力，无需授权。
    runtime.security().allow("app.greet");
    runtime.security().allow("app.add");

    std::string ack;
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

    if (runtime.commands().find("greet") == nullptr || !ack_added) {
        std::fprintf(stderr, "generated_smoke: command registration failed\n");
        return 1;
    }

    if (!runtime.initialize()) {
        std::fprintf(stderr, "generated_smoke: initialize failed\n");
        return 2;
    }

    runtime.run();

    if (ack == "Hello, Fenestra|5") {
        std::printf("generated_smoke: OK\n");
        return 0;
    }
    std::printf("generated_smoke: FAIL (ack=\"%s\")\n", ack.c_str());
    return 1;
}
