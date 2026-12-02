#pragma once

// GTK 后端文本辅助：JS 字符串字面量转义（与 cocoa_text.h 对称）。
#include <string>
#include <string_view>

namespace fns::kernel::gtk_detail {

// 生成 JS 字符串字面量，供 evaluateJavaScript 注入下行消息。
inline std::string js_string_literal(std::string_view text) {
    std::string out;
    out.reserve(text.size() + 2);
    out.push_back('"');
    static constexpr char kHex[] = "0123456789abcdef";
    for (const char raw : text) {
        const auto c = static_cast<unsigned char>(raw);
        switch (c) {
            case '"':
                out += "\\\"";
                break;
            case '\\':
                out += "\\\\";
                break;
            case '\n':
                out += "\\n";
                break;
            case '\r':
                out += "\\r";
                break;
            case '\t':
                out += "\\t";
                break;
            default:
                if (c < 0x20) {
                    out += "\\u00";
                    out.push_back(kHex[c >> 4]);
                    out.push_back(kHex[c & 0x0F]);
                } else {
                    out.push_back(raw);
                }
                break;
        }
    }
    out.push_back('"');
    return out;
}

}  // namespace fns::kernel::gtk_detail
