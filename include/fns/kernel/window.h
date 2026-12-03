#pragma once

#include <functional>
#include <string>
#include <string_view>

#include "fns/kernel/accessibility.h"
#include "fns/kernel/status.h"

namespace fns::kernel {

// 窗口创建参数：宽高按窗口尺寸处理，具体客户区换算由平台层决定。
struct WindowOptions {
    std::string title = "Fenestra";
    int width = 1280;
    int height = 800;
    bool resizable = true;
};

// 客户区尺寸（像素）。
struct Extent {
    int width = 0;
    int height = 0;
};

// 窗口抽象：只暴露生命周期与标题等最小表面，具体实现由平台层提供。
class Window {
   public:
    virtual ~Window() = default;

    virtual void show() = 0;
    virtual void hide() = 0;
    virtual void close() = 0;
    virtual bool is_open() const = 0;
    virtual void set_title(std::string_view title) = 0;

    // 客户区尺寸；无头后端返回创建时配置的尺寸。
    virtual Extent client_size() const { return {}; }

    // 请求窗口获得焦点；无头后端静默忽略。
    virtual void focus() {}

    // 关闭拦截（狗粮 #19）：设置非空 handler 后，用户发起的原生关闭（macOS
    // 关闭按钮 / Cmd+W，Windows 标题栏 X / Alt+F4 / WM_CLOSE，Linux/GTK 标题栏
    // X / Alt+F4 / WM 删除协议 delete-event）被悬置，handler 在平台 UI 线程
    // 触发一次；应用确认后调用 close()（内部绕过拦截）完成关闭，不调用即视为
    // 取消，窗口保持打开。未设置 handler 时关闭行为完全不变。此 handler 只覆盖
    // 普通窗口关闭，不覆盖 Windows WM_QUERYENDSESSION（关机/注销）或 Linux
    // systemd 登出/关机；这些会话结束路径仍可能直接终止进程。
    virtual void set_close_request_handler(std::function<void()> handler) { (void)handler; }

    // 窗口成为关键/前台窗口时回调；空表示取消观察。Runtime 用它选择外部
    // 文件与第二实例 argv 的目标窗口。平台不支持时保持默认无操作。
    virtual void set_focus_handler(std::function<void()> handler) { (void)handler; }

    // 窗口真实关闭（windowWillClose / 等价的平台事件）时恰触发一次，
    // 在平台 UI 线程回调。Runtime 据此失效槽位；未实现的平台保持 no-op。
    virtual void set_closed_handler(std::function<void()> handler) { (void)handler; }

    // 父子层级：parent 为 nullptr 时解除关系；不支持时返回 false。
    virtual bool set_parent(Window* parent) {
        (void)parent;
        return false;
    }

    // 模态：需先建立父窗口；不支持时返回 false。
    virtual bool set_modal(bool modal) {
        (void)modal;
        return false;
    }

    // 可访问名称：屏幕阅读器朗读的窗口名。空名称视为非法参数。
    // 后端无独立名称机制时返回 NotSupported，调用方可回退到 set_title。
    virtual Status set_accessible_name(std::string_view name) {
        (void)name;
        return Status::NotSupported;
    }

    // 可访问角色：窗口 / 对话框 / 警告框。后端不支持该语义时返回 NotSupported。
    virtual Status set_accessible_role(AccessibleRole role) {
        (void)role;
        return Status::NotSupported;
    }
};

}  // namespace fns::kernel
