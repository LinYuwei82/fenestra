// 生成物接线测试：register_commands 注册的 demo 命令经 CommandRegistry 走通调用。
#include <cstdio>
#include <string>
#include <string_view>

#include "fns/kernel/command.h"
#include "fns/kernel/status.h"

namespace fns::gen {
void register_commands(::fns::kernel::CommandRegistry& registry);
}

namespace {

int g_failures = 0;

#define CHECK(cond)                                                              \
    do {                                                                         \
        if (!(cond)) {                                                           \
            std::fprintf(stderr, "FAIL %s:%d: %s\n", __FILE__, __LINE__, #cond); \
            ++g_failures;                                                        \
        }                                                                        \
    } while (false)

}  // namespace

int main() {
    using fns::kernel::CommandRegistry;
    using fns::kernel::Status;

    CommandRegistry registry;
    fns::gen::register_commands(registry);

    CHECK(registry.size() == 4);
    CHECK(registry.find("greet") != nullptr);
    CHECK(registry.find("add") != nullptr);
    CHECK(registry.find("uptime") != nullptr);
    CHECK(registry.find("status") != nullptr);
    CHECK(registry.find("missing") == nullptr);

    // 注册时填写的元数据应与生成物一致。
    const auto* greet = registry.find("greet");
    if (greet != nullptr) {
        CHECK(greet->capability == "app.greet");
        // 未声明 thread 时生成物默认异步，且不启用 sync_ok。
        CHECK(greet->exec_on == fns::kernel::ExecOn::Worker);
        CHECK(!greet->sync_ok);
        CHECK(greet->timeout_ms == 30000);
        CHECK(!greet->one_way);
    }

    const auto greet_result = registry.invoke("greet", R"({"name":"Fenestra"})");
    CHECK(greet_result.has_value());
    CHECK(greet_result.has_value() && *greet_result == "Hello, Fenestra");

    const auto add_result = registry.invoke("add", R"({"a":2,"b":3})");
    CHECK(add_result.has_value());
    CHECK(add_result.has_value() && *add_result == "5");

    // phase 2（issue #4）：64 位返回值出带引号 JSON 串，帧文本保引号。
    const auto uptime_result = registry.invoke("uptime", "{}");
    CHECK(uptime_result.has_value());
    CHECK(uptime_result.has_value() && *uptime_result == "\"5000000000\"");

    // struct 返回值聚合序列化：字段按声明序、64 位带引号、可选缺省 null、
    // 字符串转义、vector 裸数字。
    const auto status_result = registry.invoke("status", "{}");
    CHECK(status_result.has_value());
    // 含 \" 的 raw string 不入 CHECK(#cond) 实参：MSVC 传统预处理器串化时
    // 会原样带出反斜杠转义，产出破损字面量（C2017/C3688）。
    const std::string expected_status =
        R"({"name":"demo \"win\"","ready":true,"uptime_ms":"5000000000","ports":[8080,9090],"last_error":null})";
    CHECK(status_result.has_value() && *status_result == expected_status);

    // 未知参数、类型不符：参数提取抛异常，注册表统一转为 Failed。
    const auto missing_key = registry.invoke("greet", R"({"other":"Fenestra"})");
    CHECK(!missing_key.has_value());
    CHECK(!missing_key.has_value() && missing_key.error().code == Status::Failed);

    const auto wrong_type = registry.invoke("greet", R"({"name":1})");
    CHECK(!wrong_type.has_value());
    CHECK(!wrong_type.has_value() && wrong_type.error().code == Status::Failed);

    // 坏 JSON：parse 失败，处理器直接返回 InvalidArgument。
    const auto bad_json = registry.invoke("greet", "not json");
    CHECK(!bad_json.has_value());
    CHECK(!bad_json.has_value() && bad_json.error().code == Status::InvalidArgument);

    // 未注册命令仍走内核的 NotFound 语义。
    const auto unknown = registry.invoke("unknown", R"({})");
    CHECK(!unknown.has_value());
    CHECK(!unknown.has_value() && unknown.error().code == Status::NotFound);

    std::printf("generated_registry_test: %s\n", g_failures == 0 ? "ALL PASS" : "FAIL");
    return g_failures == 0 ? 0 : 1;
}
