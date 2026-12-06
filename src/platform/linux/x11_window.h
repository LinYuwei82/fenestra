#pragma once

// X11 后端的窗口所有权层：从 x11_platform_gtk.cpp 抽出（对齐 win32_window.h），
// 让生命周期回归测试可以不经平台工厂直接构造。
#include "webkit_compat.h"

#include <algorithm>
#include <functional>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

#include "fns/kernel/window.h"
#include "fns/kernel/window_frameless.h"
#include "x11_accessibility_gtk.h"

namespace fns::kernel {

class X11Window final : public Window {
   public:
    explicit X11Window(GtkWidget* window, bool frameless = false) : window_(window) {
        frameless_ = frameless;
        // 垂直盒容器：菜单栏与 WebView 依次排布。
        box_ = gtk_box_new(GTK_ORIENTATION_VERTICAL, 0);
        gtk_container_add(GTK_CONTAINER(window_), box_);
        // 关闭拦截（狗粮 #19 第三平台）：WM 删除协议（标题栏 X / Alt+F4）以
        // "delete-event" 到达。类内 lambda 可访问私有成员；返回 TRUE 悬置
        // GTK 默认销毁，FALSE 放行。
        g_signal_connect(window_, "delete-event",
                         G_CALLBACK(+[](GtkWidget*, GdkEvent*, gpointer self) -> gboolean {
                             return static_cast<X11Window*>(self)->handle_delete_event() ? TRUE
                                                                                         : FALSE;
                         }),
                         this);
        g_signal_connect(window_, "focus-in-event",
                         G_CALLBACK(+[](GtkWidget*, GdkEvent*, gpointer self) -> gboolean {
                             auto* window = static_cast<X11Window*>(self);
                             if (window->focus_handler_) {
                                 window->focus_handler_();
                             }
                             return FALSE;
                         }),
                         this);
        // 真实销毁通知（槽位失效）：程序化 close 的 gtk_widget_destroy 与
        // WM 放行后的默认销毁都会发 "destroy"，恰回调一次。Runtime 侧只做
        // 同步墓碑，资源拆除经 post 延后，不嵌在销毁回调栈内。
        g_signal_connect(window_, "destroy", G_CALLBACK(+[](GtkWidget*, gpointer self) {
                             auto* window = static_cast<X11Window*>(self);
                             window->handle_destroyed();
                         }),
                         this);
        // 无边框 WP4 拖拽/缩放：去装饰后 WM 不再提供标题栏与边框，button-press
        // 经共用 hit-test 判据转 begin_move_drag/begin_resize（拖拽区＝移动，
        // 外圈＝八向缩放）。WebView 子窗吞掉的指针事件到不了顶层窗——前端须走
        // window.start_drag 兜底（裁决 D②，与 mac 同口径）。
        if (frameless_) {
            g_signal_connect(
                window_, "button-press-event",
                G_CALLBACK(+[](GtkWidget* widget, GdkEvent* event, gpointer self) -> gboolean {
                    auto* window = static_cast<X11Window*>(self);
                    return window->handle_frameless_press(widget, event) ? TRUE : FALSE;
                }),
                this);
        }
    }

    ~X11Window() override {
        // 析构路径不触发 closed 回调（Runtime 正在拆槽位），与 cocoa/win32 一致。
        closed_handler_ = nullptr;
        if (window_ != nullptr) {
            gtk_widget_destroy(window_);
            window_ = nullptr;
        }
    }

    void show() override {
        gtk_widget_show_all(window_);
        open_ = true;
    }

    void hide() override { gtk_widget_hide(window_); }

    // 程序化关闭：gtk_widget_destroy 直接销毁，不经 delete-event，天然绕过
    // 拦截——与 cocoa/win32 的 close() 即放行语义一致。
    void close() override {
        if (window_ == nullptr) {
            return;
        }
        gtk_widget_destroy(window_);
        window_ = nullptr;
        open_ = false;
    }

    bool is_open() const override { return open_; }

    // 关闭拦截：非空 handler 后 WM 删除请求被悬置并回调一次；空 handler
    // 解除拦截，关闭行为回归默认。
    void set_close_request_handler(std::function<void()> handler) override {
        close_handler_ = std::move(handler);
    }

    void set_closed_handler(std::function<void()> handler) override {
        closed_handler_ = std::move(handler);
    }

    void set_focus_handler(std::function<void()> handler) override {
        focus_handler_ = std::move(handler);
    }

    void set_title(std::string_view title) override {
        const std::string text(title);
        gtk_window_set_title(GTK_WINDOW(window_), text.c_str());
    }

    // GTK 通过 ATK 暴露组件名称；窗口标题与无障碍名称可独立设置。
    Status set_accessible_name(std::string_view name) override {
        return gtk_detail::apply_accessible_name(window_, name);
    }

    Status set_accessible_role(AccessibleRole role) override {
        return gtk_detail::apply_accessible_role(window_, role);
    }

    Extent client_size() const override {
        if (box_ == nullptr) {
            return {};
        }
        GtkAllocation allocation{};
        gtk_widget_get_allocation(box_, &allocation);
        return Extent{allocation.width, allocation.height};
    }

    void focus() override {
        gtk_window_present(GTK_WINDOW(window_));
        open_ = true;
    }

    // 窗口状态持久化（WP3）：物理像素。gtk_window_get_position/size 给出
    // 逻辑像素（GDK 坐标），乘窗口 scale factor 换算物理值；CSD 阴影与
    // reparent 装饰原点差异如实保留（X11 无统一外框口径，clamp 的 64px
    // 可抓条容差覆盖小偏差）。maximized 用 _NET_WM_STATE 派生的
    // gtk_window_is_maximized。
    WindowState get_state() const override {
        WindowState state;
        if (window_ == nullptr) {
            return state;
        }
        const gint scale = std::max(gint{1}, gtk_widget_get_scale_factor(window_));
        gint x = 0;
        gint y = 0;
        gtk_window_get_position(GTK_WINDOW(window_), &x, &y);
        gint width = 0;
        gint height = 0;
        gtk_window_get_size(GTK_WINDOW(window_), &width, &height);
        state.x = static_cast<int>(x) * scale;
        state.y = static_cast<int>(y) * scale;
        state.width = static_cast<int>(width) * scale;
        state.height = static_cast<int>(height) * scale;
        state.maximized = gtk_window_is_maximized(GTK_WINDOW(window_)) == TRUE;
        return state;
    }

    // 无边框 WP4：start_drag 以当前指针事件为锚发起 WM 移动环（button=1，
    // 坐标缺省 0——多数 WM 按指针现值处理，如实档待真机核）。
    Status start_drag() override {
        if (window_ == nullptr) {
            return Status::Failed;
        }
        gtk_window_begin_move_drag(GTK_WINDOW(window_), 1, 0, 0, GDK_CURRENT_TIME);
        return Status::Ok;
    }

    Status maximize() override {
        if (window_ == nullptr) {
            return Status::Failed;
        }
        gtk_window_maximize(GTK_WINDOW(window_));
        return Status::Ok;
    }

    // 幂等：未最大化时 unmaximize 亦成功（与 Win 后端同口径）。
    Status unmaximize() override {
        if (window_ == nullptr) {
            return Status::Failed;
        }
        gtk_window_unmaximize(GTK_WINDOW(window_));
        return Status::Ok;
    }

   protected:
    // 应用已 clamp 的矩形：物理像素除以当前窗口 scale factor 反推逻辑值。
    // 跨 DPI（GDK_XSCALE/HiDPI 多屏）按窗口当前缩放近似——移动后 GDK 随
    // 目标屏 scale 重投影，二次快照收敛（如实：GTK 无「目标屏换算」API）。
    // 最大化态先 unmaximize 让 move/resize 生效，落位后按需重新 maximize，
    // 与 get_state 的还原态口径对称。
    bool apply_state_raw(const WindowState& state) override {
        if (window_ == nullptr || state.width <= 0 || state.height <= 0) {
            return false;
        }
        const gint scale = std::max(gint{1}, gtk_widget_get_scale_factor(window_));
        if (gtk_window_is_maximized(GTK_WINDOW(window_)) == TRUE) {
            gtk_window_unmaximize(GTK_WINDOW(window_));
        }
        gtk_window_move(GTK_WINDOW(window_), state.x / scale, state.y / scale);
        gtk_window_resize(GTK_WINDOW(window_), state.width / scale, state.height / scale);
        if (state.maximized) {
            gtk_window_maximize(GTK_WINDOW(window_));
        }
        return true;
    }

   public:
    bool set_parent(Window* parent) override {
        if (parent == nullptr) {
            gtk_window_set_transient_for(GTK_WINDOW(window_), nullptr);
            return true;
        }
        auto* other = dynamic_cast<X11Window*>(parent);
        if (other == nullptr) {
            return false;
        }
        gtk_window_set_transient_for(GTK_WINDOW(window_), GTK_WINDOW(other->handle()));
        return true;
    }

    bool set_modal(bool modal) override {
        if (gtk_window_get_transient_for(GTK_WINDOW(window_)) == nullptr) {
            return false;
        }
        gtk_window_set_modal(GTK_WINDOW(window_), modal ? TRUE : FALSE);
        return true;
    }

    GtkWidget* handle() const { return window_; }

    // WebView 与菜单栏的挂载容器。竖排 GtkBox：子件必须 expand 挂载
    // （gtk_box_pack_start(..., TRUE, TRUE, 0)），gtk_container_add 等价
    // expand=FALSE，会把 webview 塌成 1 像素高（#27）。
    GtkWidget* content() const { return box_; }

   private:
    GtkWidget* window_;
    GtkWidget* box_ = nullptr;
    bool open_ = false;
    bool frameless_ = false;
    // 非空表示拦截 armed；delete-event 回调在 GTK 主循环（UI 线程）触发。
    std::function<void()> close_handler_;
    std::function<void()> closed_handler_;
    std::function<void()> focus_handler_;

    // 返回 true 悬置关闭，false 放行 GTK 默认销毁。
    bool handle_delete_event() {
        if (close_handler_) {
            close_handler_();
            return true;
        }
        return false;
    }

    // "destroy" 信号入口：GtkWidget 此刻正在销毁，句柄即刻失效。
    void handle_destroyed() {
        open_ = false;
        window_ = nullptr;
        box_ = nullptr;
        std::function<void()> handler;
        handler.swap(closed_handler_);
        if (handler) {
            handler();
        }
    }

    // 无边框 WP4 指针命中：Drag＝移动环，八向缩放条＝resize 环，Client 放行
    // 给子级。GDK 指针事件坐标为客户区口径（#18 §4），直接进共用纯函数。
    bool handle_frameless_press(GtkWidget* widget, GdkEvent* event) {
        if (event == nullptr || event->type != GDK_BUTTON_PRESS || event->button.button != 1 ||
            window_ == nullptr) {
            return false;
        }
        GtkAllocation allocation{};
        gtk_widget_get_allocation(widget, &allocation);
        constexpr int kResizeBorderPx = 6;  // 去装饰后无系统边框，取窄抓手。
        const std::vector<Rect>& regions = drag_regions();
        const FramelessHit hit = hit_test_frameless(
            allocation.width, allocation.height, kResizeBorderPx, regions,
            static_cast<int>(event->button.x), static_cast<int>(event->button.y));
        if (hit == FramelessHit::Client) {
            return false;
        }
        GdkWindow* gdk_window = gtk_widget_get_window(widget);
        guint32 time = gdk_window != nullptr ? gtk_get_current_event_time() : GDK_CURRENT_TIME;
        if (hit == FramelessHit::Drag) {
            gtk_window_begin_move_drag(GTK_WINDOW(window_), static_cast<gint>(event->button.button),
                                       static_cast<gint>(event->button.x_root),
                                       static_cast<gint>(event->button.y_root), time);
            return TRUE;
        }
        int edges = 0;
        switch (hit) {
            case FramelessHit::ResizeLeft:
                edges = GDK_WINDOW_EDGE_WEST;
                break;
            case FramelessHit::ResizeRight:
                edges = GDK_WINDOW_EDGE_EAST;
                break;
            case FramelessHit::ResizeTop:
                edges = GDK_WINDOW_EDGE_NORTH;
                break;
            case FramelessHit::ResizeBottom:
                edges = GDK_WINDOW_EDGE_SOUTH;
                break;
            case FramelessHit::ResizeTopLeft:
                edges = GDK_WINDOW_EDGE_NORTH | GDK_WINDOW_EDGE_WEST;
                break;
            case FramelessHit::ResizeTopRight:
                edges = GDK_WINDOW_EDGE_NORTH | GDK_WINDOW_EDGE_EAST;
                break;
            case FramelessHit::ResizeBottomLeft:
                edges = GDK_WINDOW_EDGE_SOUTH | GDK_WINDOW_EDGE_WEST;
                break;
            case FramelessHit::ResizeBottomRight:
                edges = GDK_WINDOW_EDGE_SOUTH | GDK_WINDOW_EDGE_EAST;
                break;
            default:
                return false;
        }
        // 去装饰后部分 WM 拒绝 resize 请求（不崩、无效果＝如实降级档，真机核）。
        gtk_window_begin_resize_drag(GTK_WINDOW(window_), static_cast<GdkWindowEdge>(edges),
                                     static_cast<gint>(event->button.button),
                                     static_cast<gint>(event->button.x_root),
                                     static_cast<gint>(event->button.y_root), time);
        return TRUE;
    }
};

}  // namespace fns::kernel
