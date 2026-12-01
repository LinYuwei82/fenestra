// IPC 最小通路单元测试：用假 WebView 驱动消息收发，验证命令注册与协议编解码。
#include <cstdio>
#include <memory>
#include <string>
#include <string_view>
#include <utility>

#include "fns/kernel/command.h"
#include "fns/kernel/event.h"
#include "fns/kernel/ipc.h"
#include "fns/kernel/security.h"
#include "fns/kernel/status.h"
#include "fns/kernel/webview.h"

namespace {

int g_failures = 0;

#define CHECK(cond)                                                              \
    do {                                                                         \
        if (!(cond)) {                                                           \
            std::fprintf(stderr, "FAIL %s:%d: %s\n", __FILE__, __LINE__, #cond); \
            ++g_failures;                                                        \
        }                                                                        \
    } while (false)

using fns::kernel::MessageCallback;
using fns::kernel::NavigationCallback;
using fns::kernel::WebView;

// 假 WebView：记录最近一次下发的 JSON，并可手动触发前端消息。
class FakeWebView final : public WebView {
   public:
    bool load_url(std::string_view) override { return true; }
    bool load_html(std::string_view) override { return true; }
    void eval(std::string_view) override {}
    void resize(int, int) override {}
    void on_navigation_completed(NavigationCallback) override {}

    void on_message(MessageCallback callback) override { message_cb_ = std::move(callback); }
    void post_message(std::string_view json) override { last_message_ = std::string(json); }
    void set_asset_provider(const fns::kernel::AssetProvider*) override {}

    void fire_message(std::string_view raw) {
        if (message_cb_) {
            message_cb_(raw);
        }
    }

    const std::string& last_message() const { return last_message_; }

   private:
    MessageCallback message_cb_;
    std::string last_message_;
};

bool contains(std::string_view text, std::string_view needle) {
    return text.find(needle) != std::string_view::npos;
}

fns::kernel::Result<std::string> echo_handler(std::string_view payload) {
    return std::string(payload);
}

}  // namespace

int main() {
    using fns::kernel::CommandDescriptor;
    using fns::kernel::CommandRegistry;
    using fns::kernel::InvokeRequest;
    using fns::kernel::make_kernel_ipc_bridge;
    using fns::kernel::Status;

    CommandRegistry commands;
    CHECK(commands.add(CommandDescriptor{.name = "test.echo",
                                         .capability = "",
                                         .exec_on = fns::kernel::ExecOn::Main,
                                         .timeout_ms = 30000,
                                         .one_way = false,
                                         .handler = echo_handler}));
    CHECK(commands.size() == 1);
    CHECK(commands.find("test.echo") != nullptr);
    CHECK(commands.find("test.missing") == nullptr);

    // 空名称、空处理器、重名注册均应被拒绝。
    CHECK(!commands.add(CommandDescriptor{}));
    CHECK(!commands.add(CommandDescriptor{.name = "",
                                          .capability = "",
                                          .exec_on = fns::kernel::ExecOn::Main,
                                          .timeout_ms = 30000,
                                          .one_way = false,
                                          .handler = echo_handler}));
    CHECK(!commands.add(CommandDescriptor{.name = "test.empty",
                                          .capability = "",
                                          .exec_on = fns::kernel::ExecOn::Main,
                                          .timeout_ms = 30000,
                                          .one_way = false,
                                          .handler = {}}));
    CHECK(!commands.add(CommandDescriptor{.name = "test.echo",
                                          .capability = "",
                                          .exec_on = fns::kernel::ExecOn::Main,
                                          .timeout_ms = 30000,
                                          .one_way = false,
                                          .handler = echo_handler}));
    CHECK(commands.size() == 1);

    FakeWebView webview;
    // 测试命令均为空能力：默认拒绝策略下也应放行。
    fns::kernel::CapabilityPolicy security;
    fns::kernel::EventBus events;
    const auto bridge = make_kernel_ipc_bridge(commands, security, events, webview);

    // 正常调用：id / ok / result 都应出现在回包中。
    webview.fire_message(R"({"id":7,"method":"test.echo","payload":"hello"})");
    CHECK(contains(webview.last_message(), "\"id\":7"));
    CHECK(contains(webview.last_message(), "\"ok\":true"));
    CHECK(contains(webview.last_message(), "\"result\":\"hello\""));

    // 未知方法：回 ok=false 且错误码为 not_found。
    webview.fire_message(R"({"id":8,"method":"test.missing","payload":""})");
    CHECK(contains(webview.last_message(), "\"id\":8"));
    CHECK(contains(webview.last_message(), "\"ok\":false"));
    CHECK(contains(webview.last_message(), "\"error\":\"not_found\""));

    // 转义引号与中文需原样回传，且回包本身仍是合法 JSON。
    webview.fire_message(R"({"id":9,"method":"test.echo","payload":"a\"b 中文"})");
    CHECK(contains(webview.last_message(), "\"id\":9"));
    CHECK(contains(webview.last_message(), "a\\\"b 中文"));

    // \uXXXX 需解码为 UTF-8 文本。
    webview.fire_message(R"({"id":10,"method":"test.echo","payload":"\u4f60\u597d"})");
    CHECK(contains(webview.last_message(), "\"result\":\"你好\""));

    // 嵌套对象里的同名键不能覆盖顶层的 method。
    webview.fire_message(
        R"({"id":11,"method":"test.echo","payload":"p","meta":{"method":"evil"}})");
    CHECK(contains(webview.last_message(), "\"id\":11"));
    CHECK(contains(webview.last_message(), "\"result\":\"p\""));

    // 坏输入：回 bad_request，不触发命令。
    webview.fire_message("not json");
    CHECK(contains(webview.last_message(), "\"ok\":false"));
    CHECK(contains(webview.last_message(), "\"error\":\"bad_request\""));

    // 直接调用接口与消息通道共用同一套命令语义。
    const auto direct = bridge->invoke(InvokeRequest{"test.echo", "direct"});
    CHECK(direct.has_value());
    CHECK(direct.has_value() && direct->ok);
    CHECK(direct.has_value() && direct->payload == "direct");

    const auto missing = bridge->invoke(InvokeRequest{"test.missing", ""});
    CHECK(!missing.has_value());
    CHECK(!missing.has_value() && missing.error() == Status::NotFound);

    // 处理器抛异常统一转为 Failed。
    CHECK(commands.add(CommandDescriptor{
        .name = "test.throw",
        .capability = "",
        .exec_on = fns::kernel::ExecOn::Main,
        .timeout_ms = 30000,
        .one_way = false,
        .handler = [](std::string_view) -> fns::kernel::Result<std::string> { throw 42; }}));
    const auto thrown = bridge->invoke(InvokeRequest{"test.throw", ""});
    CHECK(!thrown.has_value());
    CHECK(!thrown.has_value() && thrown.error() == Status::Failed);

    std::printf("ipc_test: %s\n", g_failures == 0 ? "ALL PASS" : "FAIL");
    return g_failures == 0 ? 0 : 1;
}
