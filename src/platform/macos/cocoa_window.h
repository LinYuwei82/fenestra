// Cocoa 窗口包装与关闭拦截委托（从 cocoa_platform.mm 拆出以控制单文件行数）。
#pragma once

#include <Cocoa/Cocoa.h>

#include <functional>
#include <string_view>

#include "fns/kernel/platform.h"

// 窗口关闭拦截（狗粮 #19）：armed 时 windowShouldClose 悬置关闭并回调一次；
// force_close 放行程序化 close()，避免二次进入拦截造成无限悬置。
@interface FnsWindowDelegate : NSObject <NSWindowDelegate>
@property(nonatomic) BOOL intercept;
@property(nonatomic) BOOL force_close;
@property(nonatomic, copy) void (^on_close_request)(void);
@property(nonatomic, copy) void (^on_focus)(void);
// 真实关闭通知（一次性）：Runtime 据此失效窗口槽位。
@property(nonatomic, copy) void (^on_closed)(void);
@end

namespace fns::kernel {

class CocoaWindow final : public Window {
   public:
    explicit CocoaWindow(NSWindow* window);
    ~CocoaWindow() override;

    void show() override;
    void hide() override;
    void close() override;
    // 关闭拦截：handler 为空表示解除拦截；delegate 在窗口创建时即已装上。
    void set_close_request_handler(std::function<void()> handler) override;
    void set_focus_handler(std::function<void()> handler) override;
    void set_closed_handler(std::function<void()> handler) override;
    void handle_native_close();
    bool is_open() const override;
    void set_title(std::string_view title) override;
    Status set_accessible_name(std::string_view name) override;
    Status set_accessible_role(AccessibleRole role) override;
    Extent client_size() const override;
    void focus() override;
    // 窗口状态持久化（WP3）：物理像素、主屏左上角锚定（AppKit 全局坐标为
    // 主屏左下、y 向上，换算见 .mm）。maximized 用「外框与所在屏 frame 或
    // visibleFrame 重合」判据（NSWindow 无公开 zoomed 态，如实）。
    WindowState get_state() const override;
    bool set_parent(Window* parent) override;
    // 使用 macOS 原生 sheet 呈现模态窗口。
    bool set_modal(bool modal) override;

    NSWindow* handle() const { return window_; }

    // 无边框 WP4：start_drag 走 performWindowDragWithEvent（取当前 NSEvent，
    // 无需前端坐标）；maximize/unmaximize 走 performZoom（绿钮语义＝zoom 态，
    // 与 get_state 的 maximized 判据对称）。
    Status start_drag() override;
    Status maximize() override;
    Status unmaximize() override;

   protected:
    // 应用已 clamp 的矩形：px→pt 按目标屏 scale 反推（两段近似见 .mm）。
    bool apply_state_raw(const WindowState& state) override;

   private:
    NSWindow* window_;
    __weak NSWindow* parent_ = nil;
    bool open_ = false;
    // 真实关闭通知（Runtime 槽位失效），经 delegate_.on_closed 触发。
    std::function<void()> closed_handler_;
    // 强引用保活：NSWindow.delegate 属性为 weak 赋值，仅靠它持有的话
    // delegate 会立即释放。无保留环（window_.delegate 是弱引用）。
    FnsWindowDelegate* delegate_ = nil;
};

}  // namespace fns::kernel
