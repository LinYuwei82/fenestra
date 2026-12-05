#pragma once

#include <functional>
#include <string>
#include <string_view>
#include <vector>

#include "fns/kernel/accessibility.h"
#include "fns/kernel/status.h"
#include "fns/kernel/window_frameless.h"
#include "fns/kernel/window_state.h"

namespace fns::kernel {

// 窗口创建参数：宽高按窗口尺寸处理，具体客户区换算由平台层决定。
struct WindowOptions {
    std::string title = "Fenestra";
    int width = 1280;
    int height = 800;
    bool resizable = true;
    // 无边框（#8 WP4）：默认 false＝今日行为逐字节不变。true＝去系统装饰；
    // 拖拽/缩放由 set_drag_regions + hit-test 判据接管。
    bool frameless = false;
    // 透明镂空（#8 WP4）：默认 false。true＝窗口背景按平台透明能力呈现；
    // 无合成/DWM 关闭等场景平台侧不透明回落（可观察、不崩，语义见各后端）。
    bool transparent = false;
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

    // 窗口状态持久化（WP3）：读取当前几何（物理像素，#18 §4 客户区口径；
    // x/y＝外框左上角，主屏原点锚定）。默认实现用 client_size 派生尺寸、
    // 位置回退 (0,0)；真实后端覆写取原生几何。
    virtual WindowState get_state() const {
        const Extent size = client_size();
        WindowState state;
        state.width = size.width;
        state.height = size.height;
        return state;
    }

    // 统一应用入口（实现在 src/kernel/window_state.cpp）：先 clamp_window_state
    // （多屏 work area 可抓条判据，见 fns/kernel/window_state.h），再把收敛后的
    // 矩形交后端 apply_state_raw 执行 Move/Resize；跨 DPI 由后端按目标屏反推
    // 外框。后端不支持时 applied=false。
    WindowStateApplyResult apply_state(const WindowState& state);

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

    // 拖拽区矩形表（#8 WP4，客户区物理像素，命中判据＝window_frameless.h 纯
    // 函数）。替换语义：每次调用整体覆盖。空表＝全客户区不可拖。默认后端
    // 只记账（hit-test 判据在无原生通道的后端仍可单测），real 后端覆写接
    // 原生事件流。
    virtual Status set_drag_regions(std::vector<Rect> regions) {
        drag_regions_ = std::move(regions);
        return Status::Ok;
    }

    // 前端 mousedown 兜底拖拽通道（裁决 D②：WebView 吞事件时由 JS 显式发起）。
    // 不支持的后端返回 NotSupported，不假装成功。
    virtual Status start_drag() { return Status::NotSupported; }

    // 最大化/还原（WP4 命令面依赖，默认不支持由后端覆写）。
    virtual Status maximize() { return Status::NotSupported; }
    virtual Status unmaximize() { return Status::NotSupported; }

    // 当前拖拽区表（命令面回读与后端 hit-test 事件流共用）。
    const std::vector<Rect>& drag_regions() const { return drag_regions_; }

   protected:
    // apply_state 的后端落点：把（已 clamp 的）矩形 Move/Resize 到原生窗口。
    // 默认不支持（无头/占位后端）；三实后端覆写。state.width/height 为
    // 客户区物理像素，外框换算与跨 DPI 反推归后端。
    virtual bool apply_state_raw(const WindowState& state) {
        (void)state;
        return false;
    }

    // 拖拽区表存储（默认 set_drag_regions 落这里；后端事件流经 drag_regions()
    // 读取后做 hit-test）。
    std::vector<Rect> drag_regions_;
};

}  // namespace fns::kernel
