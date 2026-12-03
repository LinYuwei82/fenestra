// IPC 最小通路单元测试：用假 WebView 驱动帧文本收发，验证命令注册与二进制帧协议。
#include <cstddef>
#include <cstdio>
#include <span>
#include <string>
#include <string_view>
#include <utility>

#include "fns/ipc/base64.h"
#include "fns/ipc/frame.h"
#include "fns/kernel/command.h"
#include "fns/kernel/event.h"
#include "fns/kernel/ipc.h"
#include "fns/kernel/security.h"
#include "fns/kernel/status.h"
#include "fns/kernel/webview.h"
#include "frame_test_util.h"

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

// 假 WebView：记录最近一次下发的帧文本，并可手动注入前端消息。
class FakeWebView final : public WebView {
   public:
    bool load_url(std::string_view) override { return true; }
    bool load_html(std::string_view) override { return true; }
    void eval(std::string_view) override {}
    void resize(int, int) override {}
    void on_navigation_completed(NavigationCallback) override {}

    void on_message(MessageCallback callback) override { message_cb_ = std::move(callback); }
    void post_text(std::string_view text) override { last_text_ = std::string(text); }
    void set_asset_provider(const fns::kernel::AssetProvider*) override {}

    void fire_message(std::string_view raw) {
        if (message_cb_) {
            message_cb_(raw);
        }
    }

    const std::string& last_text() const { return last_text_; }

   private:
    MessageCallback message_cb_;
    std::string last_text_;
};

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

    // 正常调用：回包是 Response 帧，id 与正文原样带回。
    webview.fire_message(fns::test::invoke_text(7, "test.echo", "hello"));
    const auto ok = fns::test::decode_text(webview.last_text());
    CHECK(ok.has_value());
    CHECK(ok && ok->type == fns::ipc::FrameType::Response);
    CHECK(ok && ok->id == 7);
    CHECK(ok && ok->payload == "hello");

    // 未知方法：Error 帧且错误码为 not_found。
    webview.fire_message(fns::test::invoke_text(8, "test.missing", ""));
    const auto missing = fns::test::decode_text(webview.last_text());
    CHECK(missing && missing->type == fns::ipc::FrameType::Error);
    CHECK(missing && missing->id == 8);
    CHECK(missing && missing->payload == "{\"code\":\"not_found\"}");

    // 引号与中文是二进制正文的一部分，往返后逐字节一致。
    webview.fire_message(fns::test::invoke_text(9, "test.echo", "a\"b 中文"));
    const auto echoed = fns::test::decode_text(webview.last_text());
    CHECK(echoed && echoed->type == fns::ipc::FrameType::Response);
    CHECK(echoed && echoed->payload == "a\"b 中文");

    // 坏输入：非法 Base64 与非法帧都回 bad_request 信封。
    webview.fire_message("not-base64!!");
    const auto bad = fns::test::decode_text(webview.last_text());
    CHECK(bad && bad->type == fns::ipc::FrameType::Error);
    CHECK(bad && bad->payload == "{\"code\":\"bad_request\"}");

    webview.fire_message(fns::ipc::base64_encode(
        std::span<const std::byte>(reinterpret_cast<const std::byte*>("garbage"), 7)));
    const auto malformed = fns::test::decode_text(webview.last_text());
    CHECK(malformed && malformed->type == fns::ipc::FrameType::Error);
    CHECK(malformed && malformed->payload == "{\"code\":\"bad_request\"}");

    // 直接调用接口与消息通道共用同一套命令语义。
    const auto direct = bridge->invoke(InvokeRequest{"test.echo", "direct"});
    CHECK(direct.has_value());
    CHECK(direct.has_value() && direct->ok);
    CHECK(direct.has_value() && direct->payload == "direct");

    const auto not_found = bridge->invoke(InvokeRequest{"test.missing", ""});
    CHECK(!not_found.has_value());
    CHECK(!not_found.has_value() && not_found.error() == Status::NotFound);

    // 每个 IPC 桥携带自己的窗口索引；注册表直接调用可显式提供来源，
    // 执行结束后不残留到后续调用。
    CHECK(commands.add(CommandDescriptor{
        .name = "test.window",
        .capability = "",
        .exec_on = fns::kernel::ExecOn::Main,
        .timeout_ms = 30000,
        .one_way = false,
        .handler = [](std::string_view) -> fns::kernel::Result<std::string> {
            const auto index = fns::kernel::current_command_window_index();
            return index ? std::to_string(*index) : std::string("none");
        }}));
    webview.fire_message(fns::test::invoke_text(10, "test.window", ""));
    const auto no_window = fns::test::decode_text(webview.last_text());
    CHECK(no_window && no_window->payload == "none");

    FakeWebView second_webview;
    const auto second_bridge = make_kernel_ipc_bridge(commands, security, events, second_webview,
                                                      nullptr, {}, 7);
    second_webview.fire_message(fns::test::invoke_text(11, "test.window", ""));
    const auto second_window = fns::test::decode_text(second_webview.last_text());
    CHECK(second_window && second_window->payload == "7");
    const auto scoped = commands.invoke("test.window", "", 3);
    CHECK(scoped.has_value() && *scoped == "3");
    const auto after_scope = commands.invoke("test.window", "");
    CHECK(after_scope.has_value() && *after_scope == "none");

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
