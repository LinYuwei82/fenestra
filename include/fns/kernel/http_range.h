#pragma once

// HTTP 响应头解析（#12 断点续传面）：纯函数、无平台依赖，故常驻编译并纳入 fuzz 语料。
// 更新器续传的正确性完全建立在这两个判定上，宁严勿宽：任何不确定的头值都当「不可信」拒绝。
#include <cstdint>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

namespace fns::kernel {

struct HttpHeaderEntry;

// 已校验的 Content-Range 区间：闭区间 [start, end]，total_known＝false 时 total 无意义（服务端写
// *）。
struct ContentRange {
    std::uint64_t start = 0;
    std::uint64_t end = 0;
    std::uint64_t total = 0;
    bool total_known = false;
};

// 严格解析 RFC 9110 `bytes 0-499/1234`。以下一律 nullopt（不做「大概对」的宽容）：
// 单位不是小写 bytes、分隔符缺失或多空格、数字带正负号或前导零、start>end、
// 已知 total 时 end>=total、任意非数字字符、末尾残留、超 uint64。
std::optional<ContentRange> parse_content_range(std::string_view value);

// 大小写不敏感查首个匹配头；未命中＝nullptr。响应头大小写由平台决定，不可假定。
const std::string* find_header(const std::vector<HttpHeaderEntry>& headers, std::string_view name);

// 服务端是否声明支持区间请求（`Accept-Ranges: bytes`，大小写不敏感）。
// 注意：缺该头不等于不支持（RFC 允许省略），故续传只以「回包是否 206」为准。
bool accepts_byte_ranges(const std::vector<HttpHeaderEntry>& headers);

}  // namespace fns::kernel
