#pragma once

#include <optional>
#include <string>
#include <string_view>

namespace fns::kernel {

// 生成 Windows "HTML Format"（CF_HTML）剪贴板载荷。
// source_url 非空时写入 SourceURL 头；偏移量按 UTF-8 字节计算。
std::string make_cf_html(std::string_view html, std::string_view source_url = {});

// 从 CF_HTML 载荷中提取 HTML 片段；头部缺失或偏移越界时回退到
// <!--StartFragment--> 标记；仍失败返回 nullopt。
std::optional<std::string> parse_cf_html(std::string_view data) noexcept;

}  // namespace fns::kernel
