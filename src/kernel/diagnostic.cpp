#include "fns/kernel/diagnostic.h"

namespace fns::kernel {
namespace {

// JSON 字符串转义：capability 名来自用户代码注解，可能包含引号等字符。
std::string json_escape(std::string_view text) {
    std::string out;
    out.reserve(text.size());
    for (const char c : text) {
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
                out.push_back(c);
                break;
        }
    }
    return out;
}

}  // namespace

std::string Diagnostic::forbidden(std::string_view capability) {
    const std::string name = json_escape(capability);
    return "capability '" + name + "' 被拒绝：当前 runtime 未授予该能力。"
           "修复：在 Fenestra.toml 的 [permissions] allow 中加入 '" + name +
           "'，或运行时调用 security().allow('" + name + "')。";
}

}  // namespace fns::kernel
