#pragma once

// X11 后端的窗口所有权层：从 x11_platform_gtk.cpp 抽出（对齐 win32_window.h），
// 让生命周期回归测试可以不经平台工厂直接构造。
#include "webkit_compat.h"

#include <functional>
#include <string>
#include <string_view>
#include <utility>

#include "fns/kernel/window.h"
#include "x11_accessibility_gtk.h"

namespace fns::kernel {

class X11Window final : public Window {
   public:
    explicit X11Window(GtkWidget* window) : window_(window) {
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

    // WebView 与菜单栏的挂载容器。
    GtkWidget* content() const { return box_; }

   private:
    GtkWidget* window_;
    GtkWidget* box_ = nullptr;
    bool open_ = false;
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
};

}  // namespace fns::kernel
