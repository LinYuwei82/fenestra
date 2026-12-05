// 窗口状态持久化内核侧（WP3）：clamp 纯函数、WindowState 序列化与
// Window::apply_state 统一入口（先 clamp 再交后端 raw 应用）。全部不依赖
// 平台代码，表驱动单测三端共用一段。
#include <charconv>
#include <cstddef>
#include <string>
#include <utility>

#include "fns/kernel/window.h"
#include "fns/kernel/window_state.h"
#include "json_text.h"

namespace fns::kernel {
namespace {

// JSON number（整数）严格解析：范围溢出与非法字符一律失败。
bool parse_json_int(std::string_view text, int& out) {
    const char* first = text.data();
    const char* last = first + text.size();
    int value = 0;
    const auto [ptr, ec] = std::from_chars(first, last, value);
    if (ec != std::errc{} || ptr != last) {
        return false;
    }
    out = value;
    return true;
}

// 顶层整数成员：字段缺失/非法数值一律 false（严格，不做宽容回落）。
bool parse_int_member(std::string_view payload, std::string_view key, int& out) {
    std::string_view field;
    if (!fns::detail::find_member(payload, key, field)) {
        return false;
    }
    return parse_json_int(field, out);
}

bool parse_bool_member(std::string_view payload, std::string_view key, bool& out) {
    std::string_view field;
    if (!fns::detail::find_member(payload, key, field)) {
        return false;
    }
    if (field == "true") {
        out = true;
        return true;
    }
    if (field == "false") {
        out = false;
        return true;
    }
    return false;
}

// 矩形（一般坐标）与 work area 的交集高度；无交叠返回 0。
int overlap_height(int x, int y, int width, int height, const MonitorInfo& area) {
    const int right = x + width;
    const int bottom = y + height;
    const int area_right = area.x + area.width;
    const int area_bottom = area.y + area.height;
    const int left = x > area.x ? x : area.x;
    const int top = y > area.y ? y : area.y;
    const int cross_right = right < area_right ? right : area_right;
    const int cross_bottom = bottom < area_bottom ? bottom : area_bottom;
    if (cross_right - left <= 0 || cross_bottom - top <= 0) {
        return 0;
    }
    return cross_bottom - top;
}

}  // namespace

MonitorInfo work_area_of(const MonitorInfo& monitor) noexcept {
    if (monitor.work_width > 0 && monitor.work_height > 0) {
        MonitorInfo area = monitor;
        area.x = monitor.work_x;
        area.y = monitor.work_y;
        area.width = monitor.work_width;
        area.height = monitor.work_height;
        return area;
    }
    // 后端答不上 work area（如 X11 WM 未写 _NET_WORKAREA）：回落全屏几何，
    // 宁可判据偏松也不伪造一个不存在的任务栏高度。
    return monitor;
}

ClampResult clamp_window_state(const WindowState& state, const std::vector<MonitorInfo>& monitors) {
    if (monitors.empty()) {
        // 平台答不上显示器布局：透传（跨桌面/无头场景不硬造判据）。
        return ClampResult{state, false};
    }
    for (const MonitorInfo& monitor : monitors) {
        const MonitorInfo area = work_area_of(monitor);
        if (overlap_height(state.x, state.y, state.width, state.height, area) >=
            kWindowGrabStripPx) {
            return ClampResult{state, false};
        }
    }
    // 所有 work area 都抓不住标题栏：平移至主屏 work area 中央。
    const MonitorInfo* primary = &monitors.front();
    for (const MonitorInfo& monitor : monitors) {
        if (monitor.primary) {
            primary = &monitor;
            break;
        }
    }
    const MonitorInfo area = work_area_of(*primary);
    WindowState centered = state;
    centered.x = area.x + (area.width - state.width) / 2;
    centered.y = area.y + (area.height - state.height) / 2;
    return ClampResult{centered, true};
}

std::string serialize_window_state(const WindowState& state) {
    std::string out = "{\"x\":" + std::to_string(state.x) + ",\"y\":" + std::to_string(state.y) +
                      ",\"width\":" + std::to_string(state.width) +
                      ",\"height\":" + std::to_string(state.height) +
                      ",\"maximized\":" + (state.maximized ? "true" : "false") +
                      ",\"version\":" + std::to_string(kWindowStateVersion) + "}";
    return out;
}

bool parse_window_state(std::string_view text, WindowState& out) {
    WindowState parsed;
    if (!parse_int_member(text, "x", parsed.x) || !parse_int_member(text, "y", parsed.y) ||
        !parse_int_member(text, "width", parsed.width) ||
        !parse_int_member(text, "height", parsed.height)) {
        return false;
    }
    if (!parse_bool_member(text, "maximized", parsed.maximized)) {
        return false;
    }
    int version = 0;
    if (!parse_int_member(text, "version", version) || version != kWindowStateVersion) {
        return false;
    }
    out = parsed;
    return true;
}

// 统一应用入口：内核侧先 clamp（多屏 work area 可抓条判据），再交后端
// apply_state_raw 执行 Move/Resize；跨 DPI 外框反推归后端（目标屏）。
WindowStateApplyResult Window::apply_state(const WindowState& state) {
    const ClampResult outcome = clamp_window_state(state, list_monitors());
    WindowStateApplyResult result;
    result.clamped = outcome.clamped;
    result.applied = apply_state_raw(outcome.state);
    return result;
}

}  // namespace fns::kernel
