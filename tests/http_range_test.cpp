// Content-Range／响应头解析回归（#12 续传判定面）。这里是纯函数，无网络无平台依赖，
// 故用例把「可接受」与「必须拒绝」两侧都逐条钉住——续传误判的代价是把坏前缀拼进成品。
#include <cstddef>
#include <cstdint>
#include <cstdio>
#include <optional>
#include <string>
#include <vector>

#include "fns/kernel/http_range.h"
#include "fns/kernel/http_transport.h"

namespace {

int g_failures = 0;

#define CHECK(cond)                                                              \
    do {                                                                         \
        if (!(cond)) {                                                           \
            std::fprintf(stderr, "FAIL %s:%d: %s\n", __FILE__, __LINE__, #cond); \
            ++g_failures;                                                        \
        }                                                                        \
    } while (false)

using fns::kernel::ContentRange;
using fns::kernel::HttpHeaderEntry;

std::optional<ContentRange> parse(std::string_view value) { return fns::kernel::parse_content_range(value); }

void expect_ok(std::string_view value, std::uint64_t start, std::uint64_t end, std::uint64_t total,
               bool total_known) {
    auto got = parse(value);
    if (!got || got->start != start || got->end != end || got->total != total ||
        got->total_known != total_known) {
        std::fprintf(stderr, "FAIL 应接受 \"%s\" -> start=%llu end=%llu total=%llu known=%d\n",
                     std::string(value).c_str(),
                     got ? static_cast<unsigned long long>(got->start) : 0ull,
                     got ? static_cast<unsigned long long>(got->end) : 0ull,
                     got ? static_cast<unsigned long long>(got->total) : 0ull,
                     got ? (got->total_known ? 1 : 0) : -1);
        ++g_failures;
        return;
    }
    // 规范形态回环：自己生成的头串必须再被自己接受，且逐字段相等。
    const std::string text = total_known
                                 ? "bytes " + std::to_string(start) + "-" + std::to_string(end) +
                                       "/" + std::to_string(total)
                                 : "bytes " + std::to_string(start) + "-" + std::to_string(end) + "/*";
    auto again = parse(text);
    if (!again || again->start != start || again->end != end || again->total_known != total_known ||
        again->total != total) {
        std::fprintf(stderr, "FAIL 回环失配 \"%s\"\n", text.c_str());
        ++g_failures;
    }
}

void expect_reject(std::string_view value) {
    if (parse(value).has_value()) {
        std::fprintf(stderr, "FAIL 应拒绝 \"%s\"\n", std::string(value).c_str());
        ++g_failures;
    }
}

}  // namespace

int main() {
    // ---------- 接受侧 ----------
    expect_ok("bytes 0-0/1", 0, 0, 1, true);
    expect_ok("bytes 0-499/1234", 0, 499, 1234, true);
    expect_ok("bytes 500-999/1000", 500, 999, 1000, true);
    expect_ok("bytes 100-199/*", 100, 199, 0, false);
    expect_ok("bytes 18446744073709551613-18446744073709551614/18446744073709551615",
              18446744073709551613ull, 18446744073709551614ull, 18446744073709551615ull, true);

    // ---------- 拒绝侧：单位／分隔／数字／区间关系 ----------
    expect_reject("");
    expect_reject("bytes=0-1/2");       // 请求头写法
    expect_reject("bytes  0-1/2");      // 多一个空格
    expect_reject("bytes 0-1/2 ");      // 尾部残留
    expect_reject("BYTES 0-1/2");       // 单位大小写敏感（RFC 规定小写 token）
    expect_reject("bytes 01-2/3");      // 前导零
    expect_reject("bytes 0-01/3");
    expect_reject("bytes 0-1/007");
    expect_reject("bytes +0-1/2");
    expect_reject("bytes -1/2");        // 缺起点
    expect_reject("bytes 0-1");         // 缺 total
    expect_reject("bytes 0-1/");        // total 为空
    expect_reject("bytes 0-1/2/3");     // 多余斜杠
    expect_reject("bytes 0--1/2");      // 双横线
    expect_reject("bytes 5-4/10");      // start > end
    expect_reject("bytes 0-9/5");       // end >= total
    // 闭区间末位＝total-1 是合法尾段（0-4/5＝整包），end>=total 才是越界。
    expect_ok("bytes 0-4/5", 0, 4, 5, true);
    expect_reject("bytes 0-1/x");
    expect_reject("bytes 18446744073709551616-18446744073709551617/18446744073709551618");  // 溢出
    expect_reject("bytes 18446744073709551615-18446744073709551615/*");  // 无 total 时的全 1 可疑值

    // ---------- find_header：大小写不敏感，首个匹配 ----------
    const std::vector<HttpHeaderEntry> entries{
        {"Content-Length", "10"},
        {"content-range", "bytes 0-1/10"},
        {"Content-Range", "bytes 2-3/10"}};
    const std::string* first = fns::kernel::find_header(entries, "CONTENT-RANGE");
    CHECK(first != nullptr);
    CHECK(first != nullptr && *first == "bytes 0-1/10");  // 首个匹配生效，不被后一条覆盖
    CHECK(fns::kernel::find_header(entries, "content-length") != nullptr);
    CHECK(fns::kernel::find_header(entries, "etag") == nullptr);
    CHECK(fns::kernel::find_header({}, "any") == nullptr);

    // ---------- Accept-Ranges ----------
    const auto accept = [](std::string_view value) {
        const std::vector<HttpHeaderEntry> entries{{"Accept-Ranges", std::string(value)}};
        return fns::kernel::accepts_byte_ranges(entries);
    };
    CHECK(accept("bytes"));
    CHECK(accept("Bytes"));
    CHECK(accept(" bytes "));
    CHECK(accept("none, bytes"));  // 任一令牌命中即算支持
    CHECK(!accept("none"));
    CHECK(!accept("bytes;"));
    CHECK(!accept(""));
    const std::vector<HttpHeaderEntry> missing{{"Content-Length", "1"}};
    CHECK(!fns::kernel::accepts_byte_ranges(missing));

    std::printf("http_range_test: %s\n", g_failures == 0 ? "ALL PASS" : "FAIL");
    return g_failures == 0 ? 0 : 1;
}
