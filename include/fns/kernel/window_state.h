#pragma once

#include <string>
#include <string_view>
#include <vector>

#include "fns/kernel/system.h"

namespace fns::kernel {

// 窗口状态持久化（docs/catchup-window-system.md §3.3，裁决 C）：框架自带
// 读写、文件路径由应用给（RuntimeConfig.window_state_file），文件内容＝
// 框架私有 JSON、应用不解析。
//
// 坐标与尺寸＝物理像素（#18 §4 口径）：width/height 与客户区契约一致
// （WindowOptions.width/height＝客户区物理像素），x/y＝窗口外框左上角，
// 坐标基准＝主屏原点锚定（不做副屏 id 匹配，跨平台稳定 monitor id 三端皆弱项）。
struct WindowState {
    int x = 0;
    int y = 0;
    int width = 0;
    int height = 0;
    bool maximized = false;
    int version = 1;
};

// 序列化版本：文件内每条记录携带 version；解析时 version 不符＝整体回落
// 默认（绝不半应用），并记 window.state_corrupted 日志。
inline constexpr int kWindowStateVersion = 1;

// clamp 判据：恢复矩形与任一 monitor work area 的交集高度 ≥ 该值（标题栏
// 可抓条）则保留；否则平移至主屏 work area 中央。
inline constexpr int kWindowGrabStripPx = 64;

// Window::apply_state 的结果：applied＝后端 raw 应用是否成功；clamped＝
// 恢复矩形是否被 clamp 平移（透传给 window.state_restored 事件）。
struct WindowStateApplyResult {
    bool applied = false;
    bool clamped = false;
};

// clamp_window_state 的结果：state＝可直接应用的矩形；clamped＝是否发生
// 平移（true＝原矩形在所有 work area 上都不可抓，已被安放到主屏中央）。
struct ClampResult {
    WindowState state;
    bool clamped = false;
};

// 显示器 work area 取值：后端未能填充 work area（work_width/height <= 0，
// 如 X11 部分 WM 无 _NET_WORKAREA）时回落全屏几何——如实，不猜。
MonitorInfo work_area_of(const MonitorInfo& monitor) noexcept;

// clamp 纯函数（表驱动单测三端共用一段，不依赖平台代码）：
// 1. monitors 为空（平台答不上来）→ 原样透传，clamped=false；
// 2. 与任一 work area 交集高度 >= kWindowGrabStripPx（且宽度 > 0）→ 保留；
// 3. 否则平移到主屏（primary 项，无标记则列表首项）work area 中央；
//    maximized 标志原样保留（回落默认尺寸语义归应用/创建参数）。
ClampResult clamp_window_state(const WindowState& state, const std::vector<MonitorInfo>& monitors);

// 框架私有 JSON 形状（单条记录，作为 StateStore 的字符串值存储）：
//   {"x":120,"y":80,"width":1280,"height":800,"maximized":false,"version":1}
// parse 严格校验：必须是合法顶层对象、字段齐全、类型正确（数值为 JSON
// number、maximized 为字面量 true/false）、version == kWindowStateVersion；
// 任一不满足返回 false（调用方整体回落）。
std::string serialize_window_state(const WindowState& state);
bool parse_window_state(std::string_view text, WindowState& out);

}  // namespace fns::kernel
