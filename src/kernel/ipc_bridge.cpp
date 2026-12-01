#include "fns/kernel/ipc.h"

#include <charconv>
#include <cstddef>
#include <cstdint>
#include <memory>
#include <string>
#include <string_view>
#include <system_error>
#include <utility>

#include "fns/kernel/command.h"
#include "fns/kernel/event.h"
#include "fns/kernel/security.h"
#include "fns/kernel/status.h"
#include "fns/kernel/webview.h"

namespace fns::kernel {
namespace {

// 一次前端消息的解析结果；缺失字段由 has_* 标记，交给上层判定 bad_request。
struct ParsedMessage {
    std::int64_t id = 0;
    std::string method;
    std::string payload;
    bool has_id = false;
    bool has_method = false;
    bool has_payload = false;
};

bool is_space(char c) noexcept { return c == ' ' || c == '\t' || c == '\n' || c == '\r'; }

void skip_ws(std::string_view text, std::size_t& pos) noexcept {
    while (pos < text.size() && is_space(text[pos])) {
        ++pos;
    }
}

int hex_digit(char c) noexcept {
    if (c >= '0' && c <= '9') {
        return c - '0';
    }
    if (c >= 'a' && c <= 'f') {
        return c - 'a' + 10;
    }
    if (c >= 'A' && c <= 'F') {
        return c - 'A' + 10;
    }
    return -1;
}

// 按 UTF-8 追加一个码点；用于把 \uXXXX 转成页面可读文本。
void append_utf8(std::string& out, std::uint32_t code_point) {
    if (code_point <= 0x7F) {
        out.push_back(static_cast<char>(code_point));
    } else if (code_point <= 0x7FF) {
        out.push_back(static_cast<char>(0xC0 | (code_point >> 6)));
        out.push_back(static_cast<char>(0x80 | (code_point & 0x3F)));
    } else if (code_point <= 0xFFFF) {
        out.push_back(static_cast<char>(0xE0 | (code_point >> 12)));
        out.push_back(static_cast<char>(0x80 | ((code_point >> 6) & 0x3F)));
        out.push_back(static_cast<char>(0x80 | (code_point & 0x3F)));
    } else {
        out.push_back(static_cast<char>(0xF0 | (code_point >> 18)));
        out.push_back(static_cast<char>(0x80 | ((code_point >> 12) & 0x3F)));
        out.push_back(static_cast<char>(0x80 | ((code_point >> 6) & 0x3F)));
        out.push_back(static_cast<char>(0x80 | (code_point & 0x3F)));
    }
}

bool parse_hex4(std::string_view text, std::size_t& pos, std::uint32_t& value) {
    if (pos + 4 > text.size()) {
        return false;
    }
    value = 0;
    for (int i = 0; i < 4; ++i) {
        const int digit = hex_digit(text[pos]);
        if (digit < 0) {
            return false;
        }
        value = (value << 4) | static_cast<std::uint32_t>(digit);
        ++pos;
    }
    return true;
}

// 解析 JSON 字符串字面量（含转义与代理对），输出 UTF-8 文本。
bool parse_json_string(std::string_view text, std::size_t& pos, std::string& out) {
    if (pos >= text.size() || text[pos] != '"') {
        return false;
    }
    ++pos;
    out.clear();

    while (pos < text.size()) {
        const char c = text[pos++];
        if (c == '"') {
            return true;
        }
        if (c != '\\') {
            if (static_cast<unsigned char>(c) < 0x20) {
                return false;
            }
            out.push_back(c);
            continue;
        }

        if (pos >= text.size()) {
            return false;
        }
        const char escape = text[pos++];
        switch (escape) {
            case '"':
                out.push_back('"');
                break;
            case '\\':
                out.push_back('\\');
                break;
            case '/':
                out.push_back('/');
                break;
            case 'b':
                out.push_back('\b');
                break;
            case 'f':
                out.push_back('\f');
                break;
            case 'n':
                out.push_back('\n');
                break;
            case 'r':
                out.push_back('\r');
                break;
            case 't':
                out.push_back('\t');
                break;
            case 'u': {
                std::uint32_t code_point = 0;
                if (!parse_hex4(text, pos, code_point)) {
                    return false;
                }
                // 高位代理需与紧随其后的低位代理组合成一个码点。
                if (code_point >= 0xD800 && code_point <= 0xDBFF) {
                    if (pos + 2 > text.size() || text[pos] != '\\' || text[pos + 1] != 'u') {
                        return false;
                    }
                    pos += 2;
                    std::uint32_t low = 0;
                    if (!parse_hex4(text, pos, low) || low < 0xDC00 || low > 0xDFFF) {
                        return false;
                    }
                    code_point = 0x10000 + ((code_point - 0xD800) << 10) + (low - 0xDC00);
                } else if (code_point >= 0xDC00 && code_point <= 0xDFFF) {
                    return false;
                }
                append_utf8(out, code_point);
                break;
            }
            default:
                return false;
        }
    }
    return false;
}

bool parse_integer(std::string_view text, std::size_t& pos, std::int64_t& out) {
    skip_ws(text, pos);
    const std::size_t start = pos;
    if (pos < text.size() && text[pos] == '-') {
        ++pos;
    }
    const std::size_t digits_begin = pos;
    while (pos < text.size() && text[pos] >= '0' && text[pos] <= '9') {
        ++pos;
    }
    if (pos == digits_begin) {
        return false;
    }

    std::int64_t value = 0;
    const auto result = std::from_chars(text.data() + start, text.data() + pos, value);
    if (result.ec != std::errc{}) {
        return false;
    }
    out = value;
    return true;
}

bool skip_value(std::string_view text, std::size_t& pos);

bool skip_object(std::string_view text, std::size_t& pos) {
    ++pos;  // 跳过 '{'
    skip_ws(text, pos);
    if (pos < text.size() && text[pos] == '}') {
        ++pos;
        return true;
    }
    while (pos < text.size()) {
        std::string key;
        if (!parse_json_string(text, pos, key)) {
            return false;
        }
        skip_ws(text, pos);
        if (pos >= text.size() || text[pos] != ':') {
            return false;
        }
        ++pos;
        if (!skip_value(text, pos)) {
            return false;
        }
        skip_ws(text, pos);
        if (pos >= text.size()) {
            return false;
        }
        const char separator = text[pos++];
        if (separator == '}') {
            return true;
        }
        if (separator != ',') {
            return false;
        }
        skip_ws(text, pos);
    }
    return false;
}

bool skip_array(std::string_view text, std::size_t& pos) {
    ++pos;  // 跳过 '['
    skip_ws(text, pos);
    if (pos < text.size() && text[pos] == ']') {
        ++pos;
        return true;
    }
    while (pos < text.size()) {
        if (!skip_value(text, pos)) {
            return false;
        }
        skip_ws(text, pos);
        if (pos >= text.size()) {
            return false;
        }
        const char separator = text[pos++];
        if (separator == ']') {
            return true;
        }
        if (separator != ',') {
            return false;
        }
    }
    return false;
}

// 跳过任意 JSON 值，避免未知字段（尤其是嵌套对象）里的同名键被误读。
bool skip_value(std::string_view text, std::size_t& pos) {
    skip_ws(text, pos);
    if (pos >= text.size()) {
        return false;
    }
    const char c = text[pos];
    if (c == '"') {
        std::string ignored;
        return parse_json_string(text, pos, ignored);
    }
    if (c == '{') {
        return skip_object(text, pos);
    }
    if (c == '[') {
        return skip_array(text, pos);
    }
    if (text.compare(pos, 4, "true") == 0) {
        pos += 4;
        return true;
    }
    if (text.compare(pos, 5, "false") == 0) {
        pos += 5;
        return true;
    }
    if (text.compare(pos, 4, "null") == 0) {
        pos += 4;
        return true;
    }

    const std::size_t start = pos;
    while (pos < text.size()) {
        const char n = text[pos];
        const bool number_char =
            (n >= '0' && n <= '9') || n == '-' || n == '+' || n == '.' || n == 'e' || n == 'E';
        if (!number_char) {
            break;
        }
        ++pos;
    }
    return pos > start;
}

// 解析顶层对象里的 id / method / payload 三个字段。
bool parse_message(std::string_view text, ParsedMessage& out) {
    std::size_t pos = 0;
    skip_ws(text, pos);
    if (pos >= text.size() || text[pos] != '{') {
        return false;
    }
    ++pos;
    skip_ws(text, pos);
    if (pos < text.size() && text[pos] == '}') {
        ++pos;
        skip_ws(text, pos);
        return pos == text.size();
    }

    while (pos < text.size()) {
        std::string key;
        if (!parse_json_string(text, pos, key)) {
            return false;
        }
        skip_ws(text, pos);
        if (pos >= text.size() || text[pos] != ':') {
            return false;
        }
        ++pos;
        skip_ws(text, pos);

        if (key == "id") {
            if (!parse_integer(text, pos, out.id)) {
                return false;
            }
            out.has_id = true;
        } else if (key == "method") {
            if (!parse_json_string(text, pos, out.method)) {
                return false;
            }
            out.has_method = true;
        } else if (key == "payload") {
            if (!parse_json_string(text, pos, out.payload)) {
                return false;
            }
            out.has_payload = true;
        } else if (!skip_value(text, pos)) {
            return false;
        }

        skip_ws(text, pos);
        if (pos >= text.size()) {
            return false;
        }
        const char separator = text[pos++];
        if (separator == '}') {
            skip_ws(text, pos);
            return pos == text.size();
        }
        if (separator != ',') {
            return false;
        }
        skip_ws(text, pos);
    }
    return false;
}

// 转义 result 文本，保证回传 JSON 始终合法。
void append_escaped(std::string& out, std::string_view text) {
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
            case '\b':
                out += "\\b";
                break;
            case '\f':
                out += "\\f";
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
}

std::string make_ok_response(std::int64_t id, std::string_view result) {
    std::string out = "{\"id\":";
    out += std::to_string(id);
    out += ",\"ok\":true,\"result\":\"";
    append_escaped(out, result);
    out += "\"}";
    return out;
}

std::string make_error_response(std::int64_t id, std::string_view error) {
    std::string out = "{\"id\":";
    out += std::to_string(id);
    out += ",\"ok\":false,\"error\":\"";
    out += error;
    out += "\"}";
    return out;
}

// 内核状态码到线格式错误码的映射；仅 Forbidden/NotFound 可区分，其余统一 failed。
std::string_view error_code(Status status) noexcept {
    if (status == Status::Forbidden) {
        return "forbidden";
    }
    return status == Status::NotFound ? "not_found" : "failed";
}

// 最小 IPC 桥：前端消息 -> 能力校验 -> 命令注册表 -> 前端响应。
class KernelIpcBridge final : public IpcBridge {
   public:
    KernelIpcBridge(CommandRegistry& commands, CapabilityPolicy& security, EventBus& events,
                    WebView& webview)
        : commands_(commands), security_(security), events_(events), webview_(webview) {
        // 回调只捕获 this；桥的声明顺序保证其先于 WebView 销毁。
        webview_.on_message([this](std::string_view raw) { handle(raw); });
    }

    Result<InvokeResponse> invoke(const InvokeRequest& request) override {
        auto result = dispatch(request.method, request.payload);
        if (!result) {
            return std::unexpected(result.error());
        }
        return InvokeResponse{true, std::move(*result)};
    }

    void emit_event(std::string_view topic, std::string_view payload) override {
        // 先投递内核订阅者，再把事件回传给页面。
        events_.publish(topic, payload);

        std::string out = "{\"event\":\"";
        append_escaped(out, topic);
        out += "\",\"payload\":\"";
        append_escaped(out, payload);
        out += "\"}";
        webview_.post_message(out);
    }

   private:
    // 先查命令再判能力：未知命令一律 NotFound；空能力视为公开命令直接放行。
    Result<std::string> dispatch(std::string_view method, std::string_view payload) const {
        const CommandDescriptor* descriptor = commands_.find(method);
        if (descriptor == nullptr) {
            return std::unexpected(Status::NotFound);
        }
        if (!descriptor->capability.empty() && !security_.is_allowed(descriptor->capability)) {
            return std::unexpected(Status::Forbidden);
        }
        return commands_.invoke(method, payload);
    }

    void handle(std::string_view raw) {
        ParsedMessage message;
        const bool parsed = parse_message(raw, message);
        if (!parsed || !message.has_method || !message.has_payload) {
            webview_.post_message(make_error_response(message.id, "bad_request"));
            return;
        }

        const auto result = dispatch(message.method, message.payload);
        if (!result) {
            webview_.post_message(make_error_response(message.id, error_code(result.error())));
            return;
        }
        webview_.post_message(make_ok_response(message.id, *result));
    }

    CommandRegistry& commands_;
    CapabilityPolicy& security_;
    EventBus& events_;
    WebView& webview_;
};

}  // namespace

std::unique_ptr<IpcBridge> make_kernel_ipc_bridge(CommandRegistry& commands,
                                                  CapabilityPolicy& security, EventBus& events,
                                                  WebView& webview) {
    return std::make_unique<KernelIpcBridge>(commands, security, events, webview);
}

}  // namespace fns::kernel
