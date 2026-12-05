#pragma once

#include <cstddef>
#include <string_view>
#include <vector>

namespace fns::kernel {

// 无边框窗口＋拖拽区域（#8 WP4，docs/catchup-window-system.md §3.4，裁决 D②：
// 显式 set_drag_regions/start_drag API，不做 CSS -webkit-app-region 兼容层）。
// 本头是矩形与 hit-test 的单一真源：纯函数、无平台依赖，Win32 的
// WM_NCHITTEST、X11/GTK 的 button-press 过滤器与内核命令面共用同一段判据；
// 表驱动用例见 tests/window_frameless_test.cpp。

// 客户区坐标系矩形（物理像素，左上原点、x 右 y 下，#18 §4 客户区口径）。
// 仓内既有几何结构均带额外语义（WindowState＝持久化记录、Extent＝尺寸、
// MonitorInfo＝显示器），无通用矩形可复用，WP4 在此新增并供三端引用。
struct Rect {
    int x = 0;
    int y = 0;
    int width = 0;
    int height = 0;

    // 值比较（单测表驱动与替换语义比对用；追加式，不改布局语义）。
    friend bool operator==(const Rect&, const Rect&) = default;
};

// 命中语义（两端映射见各后端：Win32 → HT* 码；X11 → begin_move_drag 判据）。
// 数值稳定要求：新增只追加，不重排。
enum class FramelessHit {
    Client = 0,  // 客户区：WebView 正常收事件（区内按钮靠表格留洞表达）。
    Drag,        // 拖拽区：拖动窗口（Win32 HTCAPTION）。
    ResizeLeft,  // 下沿/左沿等八向缩放条（Win32 HTLEFT 等）。
    ResizeRight,
    ResizeTop,
    ResizeBottom,
    ResizeTopLeft,
    ResizeTopRight,
    ResizeBottomLeft,
    ResizeBottomRight,
};

// 拖拽区矩形表条数上限：防御超大 payload（前端按元素提交，正常量级 <20）。
inline constexpr std::size_t kMaxDragRegions = 64;

// 无边框 hit-test 纯函数。判据序（高→低）：
// 1. 探针出客户区（x<0 ∥ y<0 ∥ x>=client_width ∥ y>=client_height）→
//    Client（防御性回落，不猜）；
// 2. border_thickness > 0 且探针落在外圈缩放条内 → 角（横竖双命中）优先于
//    单边——缩放抓手恒优先于拖拽区，无边框窗不被拖拽表锁死缩放；
// 3. 按表序取首个包含探针的正尺寸矩形（半开区间 [x, x+width)）→ Drag；
// 4. 其余（含空表）→ Client。区内按钮优先客户区＝前端把按钮位从拖拽矩形
//    中拆洞提交，探针落洞即命中 4。
FramelessHit hit_test_frameless(int client_width, int client_height, int border_thickness,
                                const std::vector<Rect>& drag_regions, int x, int y);

// 拖拽区矩形表 payload 严格解析（window.set_drag_regions 命令面与单测共用）：
// 接受顶层数组 [{...}] 或对象 {"regions":[{...}]}；每个元素必须是含
// x/y/width/height 四个整数字段的对象（number 整数，不接受小数/字符串/缺省；
// width/height >= 0；0＝不可见，合法）。空表合法（＝全客户区）。超
// kMaxDragRegions 或任一元素非法 → false，out 保持不变（不半应用）。
bool parse_drag_regions(std::string_view payload, std::vector<Rect>& out);

}  // namespace fns::kernel
