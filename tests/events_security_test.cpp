// 事件总线与安全策略单元测试：EventBus 主题订阅、CapabilityPolicy 判定、IPC 权限与事件回传。
#include <cstdio>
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
    void clear() { last_message_.clear(); }

   private:
    MessageCallback message_cb_;
    std::string last_message_;
};

bool contains(std::string_view text, std::string_view needle) {
    return text.find(needle) != std::string_view::npos;
}

void test_event_bus() {
    using fns::kernel::EventBus;

    EventBus events;
    std::string first;
    std::string second;

    const auto first_id = events.subscribe(
        "demo.event", [&first](std::string_view payload) { first = std::string(payload); });
    const auto second_id = events.subscribe(
        "demo.event", [&second](std::string_view payload) { second = std::string(payload); });

    // ID 非零且互不相同；同一主题的订阅者计数正确。
    CHECK(first_id != 0);
    CHECK(second_id != 0);
    CHECK(first_id != second_id);
    CHECK(events.subscriber_count("demo.event") == 2);
    CHECK(events.subscriber_count("other.event") == 0);

    events.publish("demo.event", "one");
    CHECK(first == "one");
    CHECK(second == "one");

    // 退订一个后，另一个仍能收到；重复退订返回 false。
    CHECK(events.unsubscribe(first_id));
    CHECK(!events.unsubscribe(first_id));
    CHECK(events.subscriber_count("demo.event") == 1);

    events.publish("demo.event", "two");
    CHECK(first == "one");
    CHECK(second == "two");

    // 发布过程中退订自身：处理器列表已复制，不应崩溃，也不影响后续发布。
    fns::kernel::SubscriptionId self_id = 0;
    self_id = events.subscribe(
        "self.event", [&events, &self_id](std::string_view) { (void)events.unsubscribe(self_id); });
    CHECK(events.subscriber_count("self.event") == 1);
    events.publish("self.event", "x");
    CHECK(events.subscriber_count("self.event") == 0);

    // 单个订阅者抛异常被吞掉，其它订阅者仍收到事件。
    bool survived = false;
    (void)events.subscribe("boom.event", [](std::string_view) { throw 1; });
    (void)events.subscribe("boom.event", [&survived](std::string_view) { survived = true; });
    events.publish("boom.event", "p");
    CHECK(survived);

    // 无人订阅的主题发布是安全的空操作。
    events.publish("no.subscriber", "p");
}

void test_capability_policy() {
    using fns::kernel::CapabilityPolicy;

    CapabilityPolicy policy;
    // 默认拒绝：未声明的能力一律不可用。
    CHECK(!policy.is_allowed("fs.read"));
    CHECK(!policy.is_allowed("app.greet"));

    policy.allow("fs.read");
    CHECK(policy.is_allowed("fs.read"));

    // deny 覆盖 allow。
    policy.deny("fs.read");
    CHECK(!policy.is_allowed("fs.read"));

    // set_default(true) 让未列出的能力放行，但显式 deny 仍然生效。
    policy.set_default(true);
    CHECK(policy.is_allowed("app.greet"));
    CHECK(!policy.is_allowed("fs.read"));

    // 再次 allow 会撤销同名的显式拒绝。
    policy.allow("fs.read");
    CHECK(policy.is_allowed("fs.read"));
}

void test_ipc_security() {
    using fns::kernel::CommandDescriptor;
    using fns::kernel::CommandRegistry;
    using fns::kernel::Status;

    CommandRegistry commands;
    CHECK(commands.add(CommandDescriptor{
        .name = "fs.read",
        .capability = "fs.read",
        .exec_on = fns::kernel::ExecOn::Main,
        .timeout_ms = 30000,
        .one_way = false,
        .handler = [](std::string_view payload) { return std::string(payload); }}));
    CHECK(commands.add(
        CommandDescriptor{.name = "public.ping",
                          .capability = "",
                          .exec_on = fns::kernel::ExecOn::Main,
                          .timeout_ms = 30000,
                          .one_way = false,
                          .handler = [](std::string_view) { return std::string("pong"); }}));

    FakeWebView webview;
    fns::kernel::CapabilityPolicy security;
    fns::kernel::EventBus events;
    const auto bridge = fns::kernel::make_kernel_ipc_bridge(commands, security, events, webview);

    // 默认拒绝：受保护命令回 forbidden，且不执行处理器。
    webview.fire_message(R"({"id":1,"method":"fs.read","payload":"secret"})");
    CHECK(contains(webview.last_message(), "\"id\":1"));
    CHECK(contains(webview.last_message(), "\"ok\":false"));
    CHECK(contains(webview.last_message(), "\"error\":\"forbidden\""));
    const auto denied = bridge->invoke(fns::kernel::InvokeRequest{"fs.read", "direct"});
    CHECK(!denied.has_value());
    CHECK(!denied.has_value() && denied.error() == Status::Forbidden);

    // 空能力命令始终放行。
    webview.fire_message(R"({"id":2,"method":"public.ping","payload":""})");
    CHECK(contains(webview.last_message(), "\"ok\":true"));
    CHECK(contains(webview.last_message(), "\"result\":\"pong\""));

    // allow 后同一命令恢复可用。
    security.allow("fs.read");
    webview.fire_message(R"({"id":3,"method":"fs.read","payload":"secret"})");
    CHECK(contains(webview.last_message(), "\"id\":3"));
    CHECK(contains(webview.last_message(), "\"ok\":true"));
    CHECK(contains(webview.last_message(), "\"result\":\"secret\""));

    // 未知命令仍是 not_found，与权限错误区分。
    webview.fire_message(R"({"id":4,"method":"fs.write","payload":""})");
    CHECK(contains(webview.last_message(), "\"error\":\"not_found\""));
}

void test_emit_event() {
    using fns::kernel::CommandRegistry;

    CommandRegistry commands;
    FakeWebView webview;
    fns::kernel::CapabilityPolicy security;
    fns::kernel::EventBus events;
    const auto bridge = fns::kernel::make_kernel_ipc_bridge(commands, security, events, webview);

    std::string received;
    const auto id = events.subscribe(
        "demo.event", [&received](std::string_view payload) { received = std::string(payload); });

    bridge->emit_event("demo.event", "payload");
    CHECK(received == "payload");
    CHECK(contains(webview.last_message(), "\"event\":\"demo.event\""));
    CHECK(contains(webview.last_message(), "\"payload\":\"payload\""));

    // 主题与载荷中的特殊字符需转义，保证回传 JSON 合法。
    bridge->emit_event("topic\"x", "line\nbreak");
    CHECK(contains(webview.last_message(), "\"event\":\"topic\\\"x\""));
    CHECK(contains(webview.last_message(), "\"payload\":\"line\\nbreak\""));

    events.unsubscribe(id);
}

}  // namespace

int main() {
    test_event_bus();
    test_capability_policy();
    test_ipc_security();
    test_emit_event();

    std::printf("events_security_test: %s\n", g_failures == 0 ? "ALL PASS" : "FAIL");
    return g_failures == 0 ? 0 : 1;
}
