// e2e：Worker 命令异步执行、AbortSignal 取消、超时与完整错误码映射。
#include <chrono>
#include <cstdio>
#include <filesystem>
#include <fstream>
#include <string>
#include <string_view>
#include <system_error>
#include <thread>

#include "../platform_factory.h"
#include "fns/frontend/ipc_client.h"
#include "fns/kernel/runtime.h"

int main() {
    using fns::examples::make_host_platform;
    using fns::kernel::CommandDescriptor;
    using fns::kernel::ExecOn;
    using fns::kernel::Runtime;
    using fns::kernel::RuntimeConfig;
    namespace fs = std::filesystem;

    std::error_code ec;
    const fs::path root = fs::temp_directory_path(ec) / "fenestra-async-ipc-smoke";
    fs::remove_all(root, ec);
    fs::create_directories(root, ec);
    {
        std::ofstream page(root / "index.html", std::ios::binary);
        page << "<!doctype html><html><head><meta charset=\"utf-8\">"
                "<title>Fenestra Async IPC</title></head><body>"
                "<script src=\"/fns-client.js\"></script>"
                "<script src=\"/app.js\"></script></body></html>";
        std::ofstream client(root / "fns-client.js", std::ios::binary);
        client << fns::frontend::kIpcClientJs;
        std::ofstream script(root / "app.js", std::ios::binary);
        script << R"JS((function () {
  var results = [];
  function step(promise) {
    return promise.then(
      function (value) { results.push(value); },
      function (error) { results.push(error.code || error.name); }
    );
  }
  step(window.__fns.invoke("demo.work", "x"))
    .then(function () {
      var controller = new AbortController();
      var pending = window.__fns.invoke("demo.long", "", { signal: controller.signal });
      setTimeout(function () { controller.abort(); }, 50);
      return step(pending);
    })
    .then(function () {
      return step(window.__fns.invoke("demo.timeout", ""));
    })
    .then(function () {
      return step(window.__fns.invoke("demo.fail", ""));
    })
    .then(function () {
      window.__fns.invoke("app.ack", results.join(","));
    });
})();)JS";
    }

    RuntimeConfig config;
    config.window.title = "Fenestra Async IPC Smoke";
    config.window.width = 720;
    config.window.height = 480;
    config.asset_root = root;
    config.start_url = "app://localhost/index.html";

    Runtime runtime(config, make_host_platform());

    std::string ack;
    const bool added =
        runtime.commands().add(CommandDescriptor{
            .name = "demo.work",
            .capability = "",
            .exec_on = ExecOn::Worker,
            .timeout_ms = 2000,
            .one_way = false,
            .serial = true,
            .handler = [](std::string_view payload) -> fns::kernel::Result<std::string> {
                return std::string(payload);
            }}) &&
        runtime.commands().add(
            CommandDescriptor{.name = "demo.long",
                              .capability = "",
                              .exec_on = ExecOn::Worker,
                              .timeout_ms = 5000,
                              .one_way = false,
                              .serial = false,
                              .handler = [](std::string_view) -> fns::kernel::Result<std::string> {
                                  std::this_thread::sleep_for(std::chrono::milliseconds(300));
                                  return std::string("late");
                              }}) &&
        runtime.commands().add(
            CommandDescriptor{.name = "demo.timeout",
                              .capability = "",
                              .exec_on = ExecOn::Worker,
                              .timeout_ms = 50,
                              .one_way = false,
                              .serial = false,
                              .handler = [](std::string_view) -> fns::kernel::Result<std::string> {
                                  std::this_thread::sleep_for(std::chrono::milliseconds(200));
                                  return std::string("late");
                              }}) &&
        runtime.commands().add(
            CommandDescriptor{.name = "demo.fail",
                              .capability = "",
                              .exec_on = ExecOn::Worker,
                              .timeout_ms = 2000,
                              .one_way = false,
                              .serial = false,
                              .handler = [](std::string_view) -> fns::kernel::Result<std::string> {
                                  return std::unexpected(fns::kernel::Status::InvalidArgument);
                              }}) &&
        runtime.commands().add(CommandDescriptor{
            .name = "app.ack",
            .capability = "",
            .exec_on = ExecOn::Main,
            .timeout_ms = 30000,
            .one_way = false,
            .serial = false,
            .handler = [&ack,
                        &runtime](std::string_view payload) -> fns::kernel::Result<std::string> {
                ack = std::string(payload);
                runtime.quit();
                return std::string("ack");
            }});
    if (!added) {
        std::fprintf(stderr, "async_ipc_smoke: command registration failed\n");
        return 1;
    }

    if (!runtime.initialize()) {
        std::fprintf(stderr, "async_ipc_smoke: initialize failed\n");
        return 2;
    }

    runtime.run();
    fs::remove_all(root, ec);

    if (ack == "x,cancelled,timed_out,invalid_argument") {
        std::printf("async_ipc_smoke: OK\n");
        return 0;
    }
    std::printf("async_ipc_smoke: FAIL (ack=\"%s\")\n", ack.c_str());
    return 1;
}
