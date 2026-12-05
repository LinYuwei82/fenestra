// 无边框 hit-test 纯函数与拖拽区 payload 严格解析（#8 WP4，判据契约见
// fns/kernel/window_frameless.h 注释）。三后端与命令面共用本段逻辑，
// 表驱动用例 tests/window_frameless_test.cpp。
#include "fns/kernel/window_frameless.h"

#include <string>

#include "json_text.h"

namespace fns::kernel {
namespace {

// 矩形包含判定（半开区间 [x, x+width)）：零宽/零高天然不命中。
bool rect_contains(const Rect& rect, int x, int y) {
    return rect.width > 0 && rect.height > 0 && x >= rect.x && x < rect.x + rect.width &&
           y >= rect.y && y < rect.y + rect.height;
}

// 严格整数 token：仅十进制（可带负号），不允许小数/指数/空白/引号。
// 溢出按非法（不截断），与「不半应用」纪律一致。
bool parse_int_token(std::string_view token, int& out) {
    if (token.empty() || token.size() > 11) {
        return false;
    }
    std::size_t i = 0;
    bool negative = false;
    if (token[0] == '-') {
        negative = true;
        i = 1;
    } else if (token[0] == '+') {
        return false;  // JSON number 本就不允许 +，防御双保险。
    }
    if (i >= token.size()) {
        return false;
    }
    long long value = 0;
    for (; i < token.size(); ++i) {
        const char c = token[i];
        if (c < '0' || c > '9') {
            return false;
        }
        value = value * 10 + (c - '0');
        if (value > 1000000000LL) {
            return false;  // 几何值域远超物理屏幕，超界按非法。
        }
    }
    out = negative ? -static_cast<int>(value) : static_cast<int>(value);
    return true;
}

// 对象元素内取四个整数字段（值文本经 find_member 原样截出，"5" 带引号即非法）。
bool parse_rect_member(std::string_view obj, std::string_view key, int& out) {
    std::string_view field;
    if (!fns::detail::find_member(obj, key, field)) {
        return false;
    }
    return parse_int_token(field, out);
}

// 单个矩形元素解析（x/y 任意整数，width/height 非负；多余键忽略）。
bool parse_rect_object(std::string_view obj, Rect& out) {
    return parse_rect_member(obj, "x", out.x) && parse_rect_member(obj, "y", out.y) &&
           parse_rect_member(obj, "width", out.width) &&
           parse_rect_member(obj, "height", out.height) && out.width >= 0 && out.height >= 0;
}

}  // namespace

FramelessHit hit_test_frameless(int client_width, int client_height, int border_thickness,
                                const std::vector<Rect>& drag_regions, int x, int y) {
    if (x < 0 || y < 0 || x >= client_width || y >= client_height) {
        return FramelessHit::Client;  // 出界探针：回落客户区，不猜。
    }
    if (border_thickness > 0) {
        const bool left = x < border_thickness;
        const bool right = x >= client_width - border_thickness;
        const bool top = y < border_thickness;
        const bool bottom = y >= client_height - border_thickness;
        if (left && top) {
            return FramelessHit::ResizeTopLeft;
        }
        if (right && top) {
            return FramelessHit::ResizeTopRight;
        }
        if (left && bottom) {
            return FramelessHit::ResizeBottomLeft;
        }
        if (right && bottom) {
            return FramelessHit::ResizeBottomRight;
        }
        if (left) {
            return FramelessHit::ResizeLeft;
        }
        if (right) {
            return FramelessHit::ResizeRight;
        }
        if (top) {
            return FramelessHit::ResizeTop;
        }
        if (bottom) {
            return FramelessHit::ResizeBottom;
        }
    }
    for (const Rect& rect : drag_regions) {
        if (rect_contains(rect, x, y)) {
            return FramelessHit::Drag;
        }
    }
    return FramelessHit::Client;
}

bool parse_drag_regions(std::string_view payload, std::vector<Rect>& out) {
    std::size_t lead = 0;
    fns::detail::skip_ws(payload, lead);
    std::string_view array;
    if (!payload.empty() && payload.front() == '[') {
        array = payload;
    } else {
        std::string_view member;
        if (!fns::detail::find_member(payload, "regions", member)) {
            return false;
        }
        std::size_t mpos = 0;
        fns::detail::skip_ws(member, mpos);
        if (member.empty() || member.front() != '[') {
            return false;
        }
        array = member;
    }
    std::size_t pos = 0;
    fns::detail::skip_ws(array, pos);
    if (pos >= array.size() || array[pos] != '[') {
        return false;
    }
    ++pos;
    std::vector<Rect> parsed;
    fns::detail::skip_ws(array, pos);
    if (pos < array.size() && array[pos] == ']') {
        out.clear();  // 空表合法＝全客户区。
        return true;
    }
    while (pos < array.size()) {
        fns::detail::skip_ws(array, pos);
        if (pos >= array.size() || array[pos] != '{') {
            return false;
        }
        const std::size_t object_begin = pos;
        if (!fns::detail::skip_object(array, pos)) {
            return false;
        }
        Rect rect;
        if (!parse_rect_object(array.substr(object_begin, pos - object_begin), rect)) {
            return false;
        }
        if (parsed.size() >= kMaxDragRegions) {
            return false;  // 超限整体拒绝，不截断半应用。
        }
        parsed.push_back(rect);
        fns::detail::skip_ws(array, pos);
        if (pos < array.size() && array[pos] == ',') {
            ++pos;
            continue;
        }
        fns::detail::skip_ws(array, pos);
        if (pos < array.size() && array[pos] == ']') {
            out = std::move(parsed);
            return true;
        }
        return false;
    }
    return false;  // 数组未闭合。
}

}  // namespace fns::kernel
