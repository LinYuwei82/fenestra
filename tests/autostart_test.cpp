// 开机自启内核契约测试（#8 WP2）：FakePlatform 记录调用序，验证应用标识注入、
// set 幂等覆盖写/删除转发、真状态回读（每次查询必须落到后端，绝不内存缓存——
// 变异必红锚点）、命令面（app.autostart_set / app.autostart_get）payload 解析与
// 输出形状、nullopt 回读如实报 NotSupported 错误（不伪 false）、WrongThread
// 拒绝与空 app_id 守卫。真实注册表/~/Library/家目录配置零触碰。
#include <cstddef>
#include <cstdio>
#include <functional>
#include <memory>
#include <optional>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

#include "fns/kernel/command.h"
#include "fns/kernel/platform.h"
#include "fns/kernel/runtime.h"
#include "fns/kernel/status.h"

namespace {

int g_failures = 0;

#define CHECK(cond)                                                              \
    do {                                                                         \
        if (!(cond)) {                                                           \
            std::fprintf(stderr, "FAIL %s:%d: %s\n", __FILE__, __LINE__, #cond); \
            ++g_failures;                                                        \
        }                                                                        \
    } while (false)

using fns::kernel::CommandResult;
using fns::kernel::ExecOn;
using fns::kernel::Platform;
using fns::kernel::PlatformInfo;
using fns::kernel::Result;
using fns::kernel::Runtime;
using fns::kernel::RuntimeConfig;
using fns::kernel::Status;
using fns::kernel::WebView;
using fns::kernel::Window;
using fns::kernel::WindowOptions;

RuntimeConfig make_config() {
    RuntimeConfig config;
    config.window.title = "autostart_test";
    config.start_url = "about:blank";
    config.app_id = "com.example.demo";
    return config;
}

// 记录调用序列的假平台：post 就地执行；自启三方法全量落账。
// 账本放进程级静态，Runtime 析构后仍可校验顺序。
class FakePlatform final : public Platform {
   public:
    PlatformInfo info() const override { return {"fake", "none", true}; }
    Result<std::unique_ptr<Window>> create_window(const WindowOptions&) override {
        return std::unexpected(Status::NotSupported);
    }
    Result<std::unique_ptr<WebView>> create_webview(Window&) override {
        return std::unexpected(Status::NotSupported);
    }
    int run() override { return 0; }
    void quit() override {}
    void post(std::function<void()> task) override {
        if (task) {
            task();
        }
    }

    bool autostart_supported() const override { return supported; }
    // WrongThread 用例开关：置 true 后所有守卫按「非 UI 线程」判定。
    bool running_on_ui_thread() const override { return !ui_off; }
    void configure_autostart(std::string_view app_id) override {
        log.push_back("cfg:" + std::string(app_id));
    }
    Status set_autostart(bool enable, std::string_view extra_args) override {
        log.push_back(std::string(enable ? "set:true:" : "set:false:") + std::string(extra_args));
        if (next_status != Status::Ok) {
            const Status forced = next_status;
            next_status = Status::Ok;
            return forced;
        }
        return Status::Ok;
    }
    std::optional<bool> autostart_enabled() const override {
        log.push_back("get");
        return enabled;
    }

    static std::vector<std::string> log;
    static std::size_t log_size() { return log.size(); }

    bool supported = true;
    bool ui_off = false;
    Status next_status = Status::Ok;
    std::optional<bool> enabled = std::nullopt;
};

std::vector<std::string> FakePlatform::log;

bool log_contains_tail(const std::vector<std::string>& expected) {
    if (FakePlatform::log.size() < expected.size()) {
        return false;
    }
    const std::size_t begin = FakePlatform::log.size() - expected.size();
    for (std::size_t i = 0; i < expected.size(); ++i) {
        if (FakePlatform::log[begin + i] != expected[i]) {
            return false;
        }
    }
    return true;
}

// 统计日志中 "get" 条目的数量：回读必须逐次落到后端（无缓存锚点）。
std::size_t count_gets() {
    std::size_t count = 0;
    for (const std::string& entry : FakePlatform::log) {
        if (entry == "get") {
            ++count;
        }
    }
    return count;
}

// 统计日志中 "set:" 条目数：非法 payload 与守卫拒绝都不得触后端。
std::size_t count_sets() {
    std::size_t count = 0;
    for (const std::string& entry : FakePlatform::log) {
        if (entry.rfind("set:", 0) == 0) {
            ++count;
        }
    }
    return count;
}

// null 后端零破坏：默认虚函数全为「不支持/无法作答」，命令面如实报错。
void test_null_platform_zero_break() {
    auto platform = fns::kernel::make_null_platform();
    CHECK(!platform->autostart_supported());
    CHECK(platform->set_autostart(true, "--foo") == Status::NotSupported);
    CHECK(platform->autostart_enabled() == std::nullopt);

    Runtime app(make_config(), fns::kernel::make_null_platform());
    CHECK(app.initialize());
    CHECK(!app.autostart_supported());
    CHECK(app.set_autostart(true) == Status::NotSupported);
    CHECK(app.autostart_enabled() == std::nullopt);

    const auto set_result = app.commands().invoke("app.autostart_set", R"({"enable":true})");
    CHECK(!set_result.has_value());
    if (!set_result.has_value()) {
        CHECK(set_result.error().code == Status::NotSupported);
        // 三要素 detail：发生了什么 + 具体值 + 改哪里。
        CHECK(set_result.error().detail.find("不支持开机自启") != std::string::npos);
        CHECK(set_result.error().detail.find("macOS 13") != std::string::npos);
    }

    // get：后端答不上来必须回 NotSupported 错误，绝不伪造成 {"enabled":false}。
    const auto get_result = app.commands().invoke("app.autostart_get", "{}");
    CHECK(!get_result.has_value());
    if (!get_result.has_value()) {
        CHECK(get_result.error().code == Status::NotSupported);
        CHECK(get_result.error().detail.find("不以 false 伪装") != std::string::npos);
    }
}

// 命令描述符形状与 app_id 注入：capability 与命令同名、exec_on=Main；
// initialize 把解析后的应用标识（app_id 优先，空回退 crash_app_id）注入后端。
void test_app_id_injection_and_surface() {
    {
        FakePlatform::log.clear();
        auto fake = std::make_unique<FakePlatform>();
        Runtime app(make_config(), std::move(fake));
        (void)app.initialize();  // 假平台建不出窗口，但命令注册已完成（hotkey 测试同型）。
        CHECK(log_contains_tail({"cfg:com.example.demo"}));

        const auto* set_descriptor = app.commands().find("app.autostart_set");
        CHECK(set_descriptor != nullptr);
        if (set_descriptor != nullptr) {
            CHECK(set_descriptor->exec_on == ExecOn::Main);
            CHECK(set_descriptor->capability == "app.autostart_set");
        }
        const auto* get_descriptor = app.commands().find("app.autostart_get");
        CHECK(get_descriptor != nullptr);
        if (get_descriptor != nullptr) {
            CHECK(get_descriptor->exec_on == ExecOn::Main);
            CHECK(get_descriptor->capability == "app.autostart_get");
        }
        CHECK(app.autostart_supported());
    }
    {
        // app_id 空 → 回退 crash_app_id（既有同源解析口径）。
        FakePlatform::log.clear();
        RuntimeConfig config = make_config();
        config.app_id.clear();
        config.crash_app_id = "fallback-id";
        Runtime app(config, std::make_unique<FakePlatform>());
        (void)app.initialize();
        CHECK(log_contains_tail({"cfg:fallback-id"}));
    }
    {
        // 两者皆空：set 判 InvalidArgument（detail 指配置位），不触后端。
        FakePlatform::log.clear();
        RuntimeConfig config = make_config();
        config.app_id.clear();
        config.crash_app_id.clear();
        Runtime app(config, std::make_unique<FakePlatform>());
        (void)app.initialize();
        const std::size_t before = FakePlatform::log.size();
        CHECK(app.set_autostart(true) == Status::InvalidArgument);
        const auto failed = app.commands().invoke("app.autostart_set", R"({"enable":true})");
        CHECK(!failed.has_value());
        if (!failed.has_value()) {
            CHECK(failed.error().code == Status::InvalidArgument);
            CHECK(failed.error().detail.find("identifier") != std::string::npos);
        }
        CHECK(FakePlatform::log.size() == before);  // 空 app_id：守卫在前，不触后端。
    }
}

// set 幂等契约：enable=true 覆盖写（每次都转发，后端覆盖）；enable=false
// 对「未开启」态同样转发删除（后端幂等），调用序严格落账。
void test_set_idempotent_overwrite() {
    FakePlatform::log.clear();
    auto fake = std::make_unique<FakePlatform>();
    FakePlatform* fp = fake.get();
    Runtime app(make_config(), std::move(fake));
    (void)app.initialize();  // 假平台建不出窗口，但命令注册已完成。

    fp->enabled = false;  // 后端声称未开启——Runtime 不据此短路。
    CHECK(app.set_autostart(true, "--foo") == Status::Ok);
    CHECK(log_contains_tail({"set:true:--foo"}));
    // 重复 enable=true（参数变更）＝覆盖写：再次转发，不短路。
    CHECK(app.set_autostart(true, "--bar") == Status::Ok);
    CHECK(log_contains_tail({"set:true:--foo", "set:true:--bar"}));
    // set(false)：删除转发（后端对不存在的项回 Ok，幂等）。
    const auto off = app.commands().invoke("app.autostart_set",
                                           R"({"enable":false,"args":"ignored-on-disable"})");
    CHECK(off.has_value() && *off == "true");
    CHECK(log_contains_tail({"set:true:--bar", "set:false:ignored-on-disable"}));

    // 后端失败透传：Forbidden → Status::Forbidden + 策略向三要素 detail。
    fp->next_status = Status::Forbidden;
    CHECK(app.set_autostart(true, "--foo") == Status::Forbidden);
    fp->next_status = Status::Forbidden;  // 一次性注错：命令路径再次注入。
    const auto denied = app.commands().invoke("app.autostart_set", R"({"enable":true})");
    CHECK(!denied.has_value());
    if (!denied.has_value()) {
        CHECK(denied.error().code == Status::Forbidden);
        CHECK(denied.error().detail.find("策略") != std::string::npos);
    }
    // 后端能力缺失（supported=false）：不触后端 set，NotSupported 带 detail。
    fp->supported = false;
    const std::size_t before = FakePlatform::log.size();
    CHECK(app.set_autostart(true) == Status::NotSupported);
    CHECK(FakePlatform::log.size() == before);
}

// 真状态回读锚（变异必红）：app.autostart_get 每次必须查询后端——
// 若改成内存缓存/首查缓存，第二次查询的 get 计数与新值都会翻红。
void test_get_reads_real_state_every_time() {
    FakePlatform::log.clear();
    auto fake = std::make_unique<FakePlatform>();
    FakePlatform* fp = fake.get();
    Runtime app(make_config(), std::move(fake));
    (void)app.initialize();  // 假平台建不出窗口，但命令注册已完成。

    fp->enabled = std::nullopt;
    CHECK(app.autostart_enabled() == std::nullopt);
    const auto unknown = app.commands().invoke("app.autostart_get", "{}");
    CHECK(!unknown.has_value());
    if (!unknown.has_value()) {
        CHECK(unknown.error().code == Status::NotSupported);
    }

    fp->enabled = true;
    const auto on = app.commands().invoke("app.autostart_get", "{}");
    CHECK(on.has_value() && *on == R"({"enabled":true})");
    // 用户手动删除登录项（后端态翻转）→ 下一次查询必须如实翻转，无缓存滞留。
    fp->enabled = false;
    const auto off = app.commands().invoke("app.autostart_get", "{}");
    CHECK(off.has_value() && *off == R"({"enabled":false})");
    const auto again = app.commands().invoke("app.autostart_get", "{}");
    CHECK(again.has_value() && *again == R"({"enabled":false})");
    // 一次直调 + 四次命令查询 → 五次后端回读（任何一层加缓存都会少条数）。
    CHECK(count_gets() == 5);
}

// payload 解析：缺 enable / 非布尔 enable / 非字符串 args 均回
// InvalidArgument（detail 指向字段），args 省略时按空串转发。
void test_payload_parsing() {
    FakePlatform::log.clear();
    auto fake = std::make_unique<FakePlatform>();
    Runtime app(make_config(), std::move(fake));
    (void)app.initialize();  // 假平台建不出窗口，但命令注册已完成。

    const std::size_t sets_before = count_sets();

    const auto missing = app.commands().invoke("app.autostart_set", "{}");
    CHECK(!missing.has_value());
    if (!missing.has_value()) {
        CHECK(missing.error().code == Status::InvalidArgument);
        CHECK(missing.error().detail.find("enable") != std::string::npos);
    }
    const auto stringy = app.commands().invoke("app.autostart_set", R"({"enable":"yes"})");
    CHECK(!stringy.has_value());
    if (!stringy.has_value()) {
        CHECK(stringy.error().code == Status::InvalidArgument);
        CHECK(stringy.error().detail.find("enable") != std::string::npos);
    }
    const auto numeric = app.commands().invoke("app.autostart_set", R"({"enable":true,"args":5})");
    CHECK(!numeric.has_value());
    if (!numeric.has_value()) {
        CHECK(numeric.error().code == Status::InvalidArgument);
        CHECK(numeric.error().detail.find("args") != std::string::npos);
    }
    // 非法 payload 一律在守卫层拦下，不触后端。
    CHECK(count_sets() == sets_before);

    const auto minimal = app.commands().invoke("app.autostart_set", R"({"enable":true})");
    CHECK(minimal.has_value() && *minimal == "true");
    CHECK(log_contains_tail({"set:true:"}));
    CHECK(count_sets() == sets_before + 1);

    // 带空格的多参数 args 原样透传。
    const auto with_args =
        app.commands().invoke("app.autostart_set", R"({"enable":true,"args":"--min --flag=1"})");
    CHECK(with_args.has_value() && *with_args == "true");
    CHECK(log_contains_tail({"set:true:--min --flag=1"}));
}

// WrongThread 拒绝：与真实后端同构的 off-UI 判定；set 回 WrongThread 且
// 不触后端，get 答 nullopt 且不触后端（绝不跨线程摸系统状态、绝不伪造）。
void test_wrong_thread_rejected() {
    FakePlatform::log.clear();
    auto fake = std::make_unique<FakePlatform>();
    FakePlatform* fp = fake.get();
    fp->ui_off = true;
    fp->enabled = true;
    Runtime app(make_config(), std::move(fake));
    (void)app.initialize();  // 假平台建不出窗口，但命令注册已完成。
    const std::size_t after_init = FakePlatform::log.size();

    CHECK(app.set_autostart(true, "--foo") == Status::WrongThread);
    CHECK(app.autostart_enabled() == std::nullopt);
    // 守卫在前：后端 set/get 均未被触碰（日志无新增条目）。
    CHECK(FakePlatform::log.size() == after_init);
}

}  // namespace

int main() {
    test_null_platform_zero_break();
    test_app_id_injection_and_surface();
    test_set_idempotent_overwrite();
    test_get_reads_real_state_every_time();
    test_payload_parsing();
    test_wrong_thread_rejected();

    std::printf("autostart_test: %s\n", g_failures == 0 ? "ALL PASS" : "FAIL");
    return g_failures == 0 ? 0 : 1;
}
