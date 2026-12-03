// fns::Value 单元测试：序列化口径与回传解码（issue #4 phase 2）。
// 重点护栏：64 位整型出带引号 JSON 串且 to_json 不剥引号；string 值解码回原始文本的行为不变。

#include <cstdint>
#include <cstdio>
#include <string>

#include "fns/command_runtime.h"

namespace {

int g_failures = 0;

#define CHECK(cond)                                                                  \
    do {                                                                             \
        if (!(cond)) {                                                               \
            std::fprintf(stderr, "FAIL %s:%d: %s\n", __FILE__, __LINE__, #cond);     \
            ++g_failures;                                                            \
        }                                                                            \
    } while (false)

using fns::Value;

void test_small_scalars() {
    CHECK(Value::from(42).to_json() == "42");
    CHECK(Value::from(-7).to_json() == "-7");
    CHECK(Value::from(static_cast<short>(3)).to_json() == "3");
    CHECK(Value::from(true).to_json() == "true");
    CHECK(Value::from(false).to_json() == "false");
    CHECK(Value::from(3.5).to_json() == "3.5");
}

void test_64bit_quoted() {
    CHECK(Value::from(INT64_C(5000000000)).to_json() == "\"5000000000\"");
    CHECK(Value::from(INT64_MIN).to_json() == "\"-9223372036854775808\"");
    CHECK(Value::from(UINT64_MAX).to_json() == "\"18446744073709551615\"");
    CHECK(Value::from(static_cast<long long>(0)).to_json() == "\"0\"");
    CHECK(Value::from(std::size_t{16}).to_json() == "\"16\"");
}

void test_string_decoding_unchanged() {
    // string 值 to_json 解码去引号：回归护栏，行为不得变。
    CHECK(Value::from(std::string_view("hello")).to_json() == "hello");
    const std::string tricky = "say \"hi\"\ntab\tend";
    CHECK(Value::from(tricky).to_json() == tricky);
    // 看起来像数字/JSON 的字符串同样解码为原始文本。
    CHECK(Value::from(std::string_view("42")).to_json() == "42");
    CHECK(Value::from(std::string_view("{\"a\":1}")).to_json() == "{\"a\":1}");
}

void test_error_value() {
    const auto v = Value::error(fns::Error{"坏掉了 \"x\""});
    CHECK(v.is_error());
    CHECK(v.error_message() == "坏掉了 \"x\"");
    CHECK(v.to_json() == "{\"error\":\"坏掉了 \\\"x\\\"\"}");
}

void test_parse() {
    CHECK(!Value::parse("  ").has_value());
    CHECK(!Value::parse("{bad").has_value());
    CHECK(!Value::parse("1 2").has_value());

    const auto obj = Value::parse(R"({"a":"s","b":1,"c":true,"d":2.5,"e":null})");
    CHECK(obj.has_value());
    if (!obj) {
        return;
    }
    CHECK(!obj->is_error());
    // 非字符串复合值 to_json 原样透传。
    CHECK(obj->to_json() == R"({"a":"s","b":1,"c":true,"d":2.5,"e":null})");

    const auto str = Value::parse(R"("文本")");
    CHECK(str && str->to_json() == "文本");
}

void test_view() {
    const auto obj = Value::parse(R"({"name":"n","count":3,"flag":false,"ratio":0.5,"nested":{"k":"v"}})");
    CHECK(obj.has_value());
    if (!obj) {
        return;
    }
    const auto view = obj->view();
    auto throws = []<class F>(F&& f) {
        try {
            f();
            return false;
        } catch (const std::runtime_error&) {
            return true;
        }
    };
    CHECK(view.require<std::string>("name") == "n");
    CHECK(view.require<int>("count") == 3);
    CHECK(!view.require<bool>("flag"));
    CHECK(view.require<double>("ratio") == 0.5);
    CHECK(view.at("nested").require<std::string>("k") == "v");
    // 缺失键指向 "null"：任何 require 都应报类型不符。
    CHECK(throws([&] { view.at("missing").require<std::string>("deep"); }));
    CHECK(throws([&] { view.require<std::string>("count"); }));
    CHECK(throws([&] { view.require<int>("name"); }));
    // require_int 只接受数字字面量，带引号串必须拒绝。
    const auto quoted = Value::parse(R"({"n":"42"})");
    CHECK(quoted && throws([&] { quoted->view().require<int>("n"); }));
}

}  // namespace

int main() {
    test_small_scalars();
    test_64bit_quoted();
    test_string_decoding_unchanged();
    test_error_value();
    test_parse();
    test_view();

    if (g_failures == 0) {
        std::printf("command_runtime_test: ALL PASS\n");
        return 0;
    }
    std::fprintf(stderr, "command_runtime_test: %d failure(s)\n", g_failures);
    return 1;
}
