// 事件总线与安全策略单元测试：EventBus 主题订阅、CapabilityPolicy 判定、IPC 权限与事件回传。
#include <cstdio>
#include <string>
#include <string_view>
#include <utility>

#include "fns/ipc/frame.h"
#include "fns/kernel/asset.h"
#include "fns/kernel/command.h"
#include "fns/kernel/diagnostic.h"
#include "fns/kernel/event.h"
#include "fns/kernel/ipc.h"
#include "fns/kernel/security.h"
#include "fns/kernel/status.h"
#include "fns/kernel/webview.h"
#include "frame_test_util.h"
#include "webview_csp.h"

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

    void on_diagnostic(fns::kernel::DiagnosticSink callback) override {
        diagnostic_cb_ = std::move(callback);
    }

    void post_text(std::string_view text) override { last_text_ = std::string(text); }
    void set_asset_provider(const fns::kernel::AssetProvider*) override {}

    void fire_message(std::string_view raw) {
        if (message_cb_) {
            message_cb_(raw);
        }
    }

    // 模拟平台/内核触发诊断事件（真实平台里 JSONL 已由 Diagnostic::report 落盘）。
    void fire_diagnostic(std::string_view event, std::string_view url, std::string_view reason,
                         std::string_view hint) {
        if (diagnostic_cb_) {
            diagnostic_cb_(event, url, reason, hint);
        }
    }

    const std::string& last_text() const { return last_text_; }
    void clear() { last_text_.clear(); }

   private:
    MessageCallback message_cb_;
    fns::kernel::DiagnosticSink diagnostic_cb_;
    std::string last_text_;
};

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

    // 默认拒绝：受保护命令回 Error 帧 forbidden，且不执行处理器。
    // 载荷为 JSON 信封：code 语义不变，detail 携带 capability 名与修复指引。
    webview.fire_message(fns::test::invoke_text(1, "fs.read", "secret"));
    const auto denied_frame = fns::test::decode_text(webview.last_text());
    CHECK(denied_frame && denied_frame->type == fns::ipc::FrameType::Error);
    CHECK(denied_frame && denied_frame->id == 1);
    CHECK(denied_frame &&
          denied_frame->payload.find("\"code\":\"forbidden\"") != std::string::npos);
    CHECK(denied_frame && denied_frame->payload.find("'fs.read'") != std::string::npos);
    CHECK(denied_frame && denied_frame->payload.find("[permissions]") != std::string::npos);
    const auto denied = bridge->invoke(fns::kernel::InvokeRequest{"fs.read", "direct"});
    CHECK(!denied.has_value());
    CHECK(!denied.has_value() && denied.error() == Status::Forbidden);

    // detail 里的 capability 名需经 JSON 转义，可直接嵌入信封。
    const auto detail = fns::kernel::Diagnostic::forbidden("we\"ird");
    CHECK(detail.find("'we\\\"ird'") != std::string::npos);

    // 诊断文案三要素：现象 + 值 + 修复字段；URL 等值由 log_event 统一转义。
    const auto nav_hint =
        fns::kernel::Diagnostic::navigation_intercepted("https://example.com", "external_scheme");
    CHECK(nav_hint.find("系统浏览器") != std::string::npos);
    const auto block_hint = fns::kernel::Diagnostic::navigation_intercepted("app://localhost/next",
                                                                            "blocked_by_policy");
    CHECK(block_hint.find("拦截") != std::string::npos);
    const auto csp_hint =
        fns::kernel::Diagnostic::csp_violation("app://localhost/index.html", "connect-src");
    CHECK(csp_hint.find("connect-src") != std::string::npos);
    CHECK(csp_hint.find("allowed_connect_origins") != std::string::npos);
    // 具体值：origin 从 URL 提取并回显，修复字段指向 TOML 配置段。
    CHECK(csp_hint.find("'app://localhost'") != std::string::npos);
    CHECK(csp_hint.find("[security] allowed_connect_origins") != std::string::npos);
    const auto csp_hint_empty =
        fns::kernel::Diagnostic::csp_violation("app://localhost/index.html", "");
    CHECK(csp_hint_empty.find("违反指令") == std::string::npos);
    const auto asset_hint = fns::kernel::Diagnostic::asset_miss("missing.js");
    CHECK(asset_hint.find("404.html") != std::string::npos);
    CHECK(asset_hint.find("fns embed") != std::string::npos);
    // 修复字段指向实际 TOML 键与 C++ 字段。
    CHECK(asset_hint.find("[build] frontend_dir") != std::string::npos);
    CHECK(asset_hint.find("asset_root") != std::string::npos);

    // 空能力命令始终放行。
    webview.fire_message(fns::test::invoke_text(2, "public.ping", ""));
    const auto ping = fns::test::decode_text(webview.last_text());
    CHECK(ping && ping->type == fns::ipc::FrameType::Response);
    CHECK(ping && ping->payload == "pong");

    // allow 后同一命令恢复可用。
    security.allow("fs.read");
    webview.fire_message(fns::test::invoke_text(3, "fs.read", "secret"));
    const auto allowed = fns::test::decode_text(webview.last_text());
    CHECK(allowed && allowed->type == fns::ipc::FrameType::Response);
    CHECK(allowed && allowed->id == 3);
    CHECK(allowed && allowed->payload == "secret");

    // 未知命令仍是 not_found，与权限错误区分。
    webview.fire_message(fns::test::invoke_text(4, "fs.write", ""));
    const auto unknown = fns::test::decode_text(webview.last_text());
    CHECK(unknown && unknown->type == fns::ipc::FrameType::Error);
    CHECK(unknown && unknown->payload == "{\"code\":\"not_found\"}");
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
    const auto event = fns::test::decode_text(webview.last_text());
    CHECK(event && event->type == fns::ipc::FrameType::Event);
    CHECK(event && event->id == 0);
    CHECK(event && event->method == "demo.event");
    CHECK(event && event->payload == "payload");

    // 主题与载荷是二进制正文，特殊字符无需转义即可原样回传。
    bridge->emit_event("topic\"x", "line\nbreak");
    const auto special = fns::test::decode_text(webview.last_text());
    CHECK(special && special->method == "topic\"x");
    CHECK(special && special->payload == "line\nbreak");

    events.unsubscribe(id);
}

// 诊断事件推前端：sink 注册后事件帧回传页面并投递 EventBus 订阅者；
// 未注册 sink 时 Diagnostic::report 只落 JSONL，不崩溃。
void test_diagnostic_events() {
    using fns::kernel::CommandRegistry;

    CommandRegistry commands;
    FakeWebView webview;
    fns::kernel::CapabilityPolicy security;
    fns::kernel::EventBus events;
    const auto bridge = fns::kernel::make_kernel_ipc_bridge(commands, security, events, webview);

    // 模拟 Runtime 接线：sink 直接转给桥（无 post_to_ui 时在当前线程投递）。
    webview.on_diagnostic(
        [&bridge](std::string_view event, std::string_view url, std::string_view reason,
                  std::string_view hint) { bridge->emit_diagnostic(event, url, reason, hint); });

    std::string received;
    (void)events.subscribe(
        "asset.miss", [&received](std::string_view payload) { received = std::string(payload); });

    webview.fire_diagnostic("asset.miss", "missing.js", "not_found",
                            "资源未命中：请检查 asset_root 目录。");
    const auto frame = fns::test::decode_text(webview.last_text());
    CHECK(frame && frame->type == fns::ipc::FrameType::Event);
    CHECK(frame && frame->id == 0);
    CHECK(frame && frame->method == "asset.miss");
    CHECK(frame && frame->payload.find("\"url\":\"missing.js\"") != std::string::npos);
    CHECK(frame && frame->payload.find("\"reason\":\"not_found\"") != std::string::npos);
    CHECK(frame && frame->payload.find("\"hint\":\"") != std::string::npos);
    CHECK(received.find("\"url\":\"missing.js\"") != std::string::npos);

    // hint 为空时省略字段，与 JSONL 输出对称；url/reason 值需经 JSON 转义。
    webview.clear();
    webview.fire_diagnostic("csp.violated", "app://x/a\"b", "renderer_console", "");
    const auto no_hint = fns::test::decode_text(webview.last_text());
    CHECK(no_hint && no_hint->method == "csp.violated");
    CHECK(no_hint && no_hint->payload.find("\"hint\"") == std::string::npos);
    CHECK(no_hint && no_hint->payload.find("app://x/a\\\"b") != std::string::npos);

    // 未注册 sink：report 只落 JSONL，页面收不到事件帧，也不崩溃。
    FakeWebView plain;
    webview.clear();
    fns::kernel::Diagnostic::report(
        fns::kernel::DiagnosticSink(), "navigation.intercepted", "https://example.com",
        "external_scheme",
        fns::kernel::Diagnostic::navigation_intercepted("https://example.com", "external_scheme"));
    CHECK(plain.last_text().empty());

    // load_asset_or_404 的 sink 参数：未命中时把 asset.miss 转发给前端。
    std::string sink_event;
    std::string sink_reason;
    fns::kernel::DiagnosticSink sink = [&sink_event, &sink_reason](
                                           std::string_view event, std::string_view url,
                                           std::string_view reason, std::string_view hint) {
        (void)url;
        (void)hint;
        sink_event = std::string(event);
        sink_reason = std::string(reason);
    };
    const auto provider = fns::kernel::make_memory_asset_provider({});
    bool used_404 = false;
    const auto missing = fns::kernel::load_asset_or_404(*provider, "gone.js", used_404, sink);
    CHECK(!missing.has_value());
    CHECK(!used_404);
    CHECK(sink_event == "asset.miss");
    CHECK(sink_reason == "not_found");
}

// CSP 违规采集注入：fnsCsp: 前缀消息归一化为 csp.violated 诊断事件，
// 非本框架消息交回 IPC 流程，载荷损坏时吞掉且不伪造事件。
void test_csp_violation_injection() {
    using fns::kernel::DiagnosticSink;
    using fns::kernel::detail::kCspViolationScript;
    using fns::kernel::detail::try_report_csp_violation;

    // 注入脚本监听标准事件并按宿主通道回传 fnsCsp: 前缀消息。
    CHECK(kCspViolationScript.find("securitypolicyviolation") != std::string_view::npos);
    CHECK(kCspViolationScript.find("fnsCsp:") != std::string_view::npos);
    CHECK(kCspViolationScript.find("fnsDiag") != std::string_view::npos);

    std::string event;
    std::string url;
    std::string reason;
    std::string hint;
    DiagnosticSink sink = [&event, &url, &reason, &hint](std::string_view e, std::string_view u,
                                                         std::string_view r, std::string_view h) {
        event = std::string(e);
        url = std::string(u);
        reason = std::string(r);
        hint = std::string(h);
    };

    // 非本框架消息（含任意 JSON）：返回 false，调用方继续 IPC 流程。
    CHECK(!try_report_csp_violation("not-a-fns-message", sink));
    CHECK(!try_report_csp_violation("{\"fnsCsp\":{}}", sink));
    CHECK(event.empty());

    // 合规载荷：归一化为 csp.violated，directive 进入 hint。
    CHECK(try_report_csp_violation(
        "fnsCsp:{\"url\":\"app://localhost/\",\"directive\":\"connect-src\"}", sink));
    CHECK(event == "csp.violated");
    CHECK(url == "app://localhost/");
    CHECK(reason == "blocked_by_policy");
    CHECK(hint.find("connect-src") != std::string::npos);
    CHECK(hint.find("allowed_connect_origins") != std::string::npos);

    // 载荷损坏或字段缺失：吞掉消息（归属已确认），不进 IPC 也不伪造事件。
    event.clear();
    CHECK(try_report_csp_violation("fnsCsp:not-json", sink));
    CHECK(event.empty());
    CHECK(try_report_csp_violation("fnsCsp:{\"url\":\"app://x/\"}", sink));
    CHECK(event.empty());
}

}  // namespace

int main() {
    test_event_bus();
    test_capability_policy();
    test_ipc_security();
    test_emit_event();
    test_diagnostic_events();
    test_csp_violation_injection();

    std::printf("events_security_test: %s\n", g_failures == 0 ? "ALL PASS" : "FAIL");
    return g_failures == 0 ? 0 : 1;
}
