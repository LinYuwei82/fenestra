// v2 版本解析与比较回归：解析严格性（段数／前缀／空段／溢出）与三位比较语义——
// 这是「是否下载更旧版本」的判定基础。渠道放行见 channel_test。
#include <cstdio>
#include <string_view>

#include "fns/updater/version.h"

namespace {

int g_failures = 0;

#define CHECK(cond)                                                              \
    do {                                                                         \
        if (!(cond)) {                                                           \
            std::fprintf(stderr, "FAIL %s:%d: %s\n", __FILE__, __LINE__, #cond); \
            ++g_failures;                                                        \
        }                                                                        \
    } while (false)

using fns::updater::Version;

void expect_rejected(std::string_view text) {
    CHECK(!fns::updater::parse_version(text).has_value());
}

}  // namespace

int main() {
    // 1) 正例：三段十进制，逐位归位。
    for (const auto* const text : {"0.0.0", "1.2.3", "1.4.1", "0.2.1", "4294967295.0.1"}) {
        const auto parsed = fns::updater::parse_version(text);
        CHECK(parsed.has_value());
        CHECK(fns::updater::format_version(*parsed) == text);
    }
    const auto v141 = fns::updater::parse_version("1.4.1");
    CHECK(v141->major == 1 && v141->minor == 4 && v141->patch == 1);

    // 2) 反例：任何非「纯三段」形态都不接受。
    expect_rejected("");
    expect_rejected("v1.4.1");       // 前缀由清单层剥除，本类型不认
    expect_rejected("1.4");           // 段数不足
    expect_rejected("1.4.1.0");       // 段数超出
    expect_rejected("1.4.");          // 尾点＝第四段空
    expect_rejected("1..4.1");        // 空段
    expect_rejected("1.4.1-beta");    // 预发布标记不属于本类型
    expect_rejected("1.4.x");         // 非数字
    expect_rejected("1. 4.1");        // 空格
    expect_rejected("+1.4.1");        // 符号
    expect_rejected("4294967296.0.0");  // 单段超 uint32
    expect_rejected("99999999999999999999999.0.0");  // 超出 uint64 中间量

    // 3) 比较：三位按高位优先，相等判定与 <=> 一致。
    //    版本量先落成具名对象再进 CHECK：花括号里的逗号会被函数式宏当成参数分隔。
    const Version low{1, 4, 0};
    const Version high{1, 4, 1};
    const Version v200{2, 0, 0};
    const Version v1_999_999{1, 999, 999};
    const Version v1_5_0{1, 5, 0};
    const Version v1_4_999{1, 4, 999};
    const Version v1_4_1{1, 4, 1};
    CHECK(low < high);
    CHECK(high > low);
    CHECK(!(low == high));
    CHECK(v200 > v1_999_999);
    CHECK(v1_5_0 > v1_4_999);
    CHECK(v1_4_1 == *v141);

    std::printf("version_test: %s\n", g_failures == 0 ? "ALL PASS" : "FAIL");
    return g_failures == 0 ? 0 : 1;
}
