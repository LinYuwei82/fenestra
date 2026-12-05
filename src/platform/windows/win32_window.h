#pragma once

#define WIN32_LEAN_AND_MEAN
#define NOMINMAX
#ifndef UNICODE
#define UNICODE
#endif
#ifndef _UNICODE
#define _UNICODE
#endif
#include <windows.h>

#include <functional>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

#include "fns/kernel/platform.h"
#include "fns/kernel/window.h"
#include "fns/kernel/window_frameless.h"
#include "win32_frameless.h"
#include "win32_util.h"

namespace fns::kernel::win32_detail {

constexpr wchar_t kWindowClass[] = L"FenestraWindow";

// 目标屏有效 DPI（跨 DPI 反推外框用）：shcore.GetDpiForMonitor 动态解析
// （缺导出的老系统回落到系统 DPI，姿势同 enable_dpi_awareness 的先例）。
inline UINT monitor_dpi_for_point(POINT pt) {
    using GetDpiForMonitorFn = HRESULT(WINAPI*)(HMONITOR, int, UINT*, UINT*);
    static const GetDpiForMonitorFn get_dpi = [] {
        HMODULE shcore = LoadLibraryW(L"shcore.dll");
        if (shcore == nullptr) {
            return static_cast<GetDpiForMonitorFn>(nullptr);
        }
        return reinterpret_cast<GetDpiForMonitorFn>(GetProcAddress(shcore, "GetDpiForMonitor"));
    }();
    const HMONITOR monitor = MonitorFromPoint(pt, MONITOR_DEFAULTTONEAREST);
    UINT dpi_x = 0;
    UINT dpi_y = 0;
    // MDT_EFFECTIVE_DPI = 0。
    if (get_dpi != nullptr && SUCCEEDED(get_dpi(monitor, 0, &dpi_x, &dpi_y)) && dpi_x > 0) {
        return dpi_x;
    }
    return GetDpiForSystem();
}

// 最小 Win32 窗口：只负责句柄生命周期、显示、标题与菜单命令转发。
class Win32Window final : public Window {
   public:
    Win32Window() = default;
    ~Win32Window() override {
        // 析构路径不触发 closed 回调（Runtime 正在拆槽位），与 cocoa 一致。
        closed_handler_ = nullptr;
        if (hwnd_ != nullptr) {
            DestroyWindow(hwnd_);
            hwnd_ = nullptr;
        }
    }

    // 由平台层在 CreateWindowExW 之后回填句柄。
    void attach(HWND hwnd) noexcept {
        hwnd_ = hwnd;
        open_ = true;
    }

    // WebView2 需要宿主窗口句柄；未创建时返回 nullptr。
    HWND hwnd() const noexcept { return hwnd_; }

    // 菜单命令（WM_COMMAND）转发；应用菜单栏由平台层安装。
    void set_menu_command_handler(std::function<void(UINT)> handler) {
        menu_command_ = std::move(handler);
    }

    void show() override {
        if (hwnd_ != nullptr) {
            ShowWindow(hwnd_, SW_SHOW);
        }
        open_ = true;
    }

    void hide() override {
        if (hwnd_ != nullptr) {
            ShowWindow(hwnd_, SW_HIDE);
        }
    }

    // 走标准关闭路径：WM_CLOSE -> DestroyWindow -> WM_DESTROY。
    // 拦截 armed 时置 closing_ 绕过 handler，否则确认关闭会再次被悬置。
    void close() override {
        if (hwnd_ != nullptr) {
            closing_ = true;
            SendMessageW(hwnd_, WM_CLOSE, 0, 0);
        }
    }

    // 关闭拦截（狗粮 #19）：armed 后用户发起的 WM_CLOSE 被悬置并回调；
    // handler 为空表示解除拦截。
    void set_close_request_handler(std::function<void()> handler) override {
        close_request_ = std::move(handler);
    }

    // 真实销毁通知（槽位失效）：WM_DESTROY 恰回调一次；程序化 close 与
    // 用户点 X 都经 DestroyWindow 到达这里，拦截被悬置时不会触发。
    void set_closed_handler(std::function<void()> handler) override {
        closed_handler_ = std::move(handler);
    }

    // 平台层存活窗登记回拨（狗粮 #21）：由 Win32Platform 在 create_window
    // 安装，WM_DESTROY 在 closed 墓碑之后调用；「末窗销毁才 PostQuitMessage」
    // 的判定归平台层。要求平台生命周期覆盖窗口（与 session_end_handler 同款前提）。
    void set_destroy_notify(std::function<void()> handler) { destroy_notify_ = std::move(handler); }

    void set_focus_handler(std::function<void()> handler) override {
        focus_handler_ = std::move(handler);
    }

    // 会话结束回调由 Platform 统一安装；每个顶层窗口的 Query 独立交给
    // Platform，是否去重/合并由 Platform 决定。
    void set_session_end_handler(SessionEndHandler handler) {
        session_end_request_ = std::move(handler);
    }

    bool is_open() const override { return open_; }

    Extent client_size() const override {
        if (hwnd_ == nullptr) {
            return {};
        }
        RECT area{};
        if (GetClientRect(hwnd_, &area) == FALSE) {
            return {};
        }
        return Extent{static_cast<int>(area.right - area.left),
                      static_cast<int>(area.bottom - area.top)};
    }

    void set_title(std::string_view title) override {
        if (hwnd_ == nullptr) {
            return;
        }
        const std::wstring wide = utf8_to_utf16(title);
        SetWindowTextW(hwnd_, wide.c_str());
    }

    // Win32 的 MSAA/UIA 从窗口标题派生可访问名称；这里同步写入标题。
    Status set_accessible_name(std::string_view name) override {
        if (hwnd_ == nullptr) {
            return Status::Failed;
        }
        if (name.empty()) {
            return Status::InvalidArgument;
        }
        SetWindowTextW(hwnd_, utf8_to_utf16(name).c_str());
        return Status::Ok;
    }

    // 顶层窗口的原生角色固定为 window；对话框/警告框语义没有公开设置入口。
    Status set_accessible_role(AccessibleRole role) override {
        return role == AccessibleRole::Window ? Status::Ok : Status::NotSupported;
    }

    void focus() override {
        if (hwnd_ != nullptr) {
            // 最小化时先还原，否则 SetForegroundWindow 不会把窗口带到前台。
            ShowWindow(hwnd_, IsIconic(hwnd_) != FALSE ? SW_RESTORE : SW_SHOW);
            SetForegroundWindow(hwnd_);
            open_ = true;
        }
    }

    // 窗口状态持久化（WP3）：物理像素，位置＝外框左上角（GetWindowRect），
    // 尺寸＝客户区（GetClientRect，#18 §4 口径）。最大化/最小化态下
    // GetWindowRect 给的是折叠框，取 GetWindowPlacement 的还原矩形换算为
    // 绝对像素（rcNormalPosition 相对所在屏工作区原点，需加回 rcWork 原点）。
    WindowState get_state() const override {
        WindowState state;
        if (hwnd_ == nullptr) {
            return state;
        }
        RECT frame{};
        if (GetWindowRect(hwnd_, &frame) == FALSE) {
            return state;
        }
        state.x = static_cast<int>(frame.left);
        state.y = static_cast<int>(frame.top);
        RECT client{};
        if (GetClientRect(hwnd_, &client) != FALSE) {
            state.width = static_cast<int>(client.right - client.left);
            state.height = static_cast<int>(client.bottom - client.top);
        }
        state.maximized = IsZoomed(hwnd_) != FALSE;
        if (state.maximized || IsIconic(hwnd_) != FALSE) {
            // 最大化/最小化下 GetWindowRect/GetClientRect 都不是还原态读数：
            // 统一换成 rcNormalPosition（还原外框），客户区尺寸按当前 DPI 的
            // NC 边框厚度反扣（同建窗路径的 AdjustWindowRectExForDpi 口径）。
            WINDOWPLACEMENT place{};
            place.length = sizeof(place);
            if (GetWindowPlacement(hwnd_, &place) != FALSE) {
                MONITORINFO info{};
                info.cbSize = sizeof(info);
                const HMONITOR monitor = MonitorFromWindow(hwnd_, MONITOR_DEFAULTTONEAREST);
                const BOOL has_info = GetMonitorInfoW(monitor, &info) != FALSE;
                state.x = static_cast<int>(place.rcNormalPosition.left) +
                          (has_info ? static_cast<int>(info.rcWork.left) : 0);
                state.y = static_cast<int>(place.rcNormalPosition.top) +
                          (has_info ? static_cast<int>(info.rcWork.top) : 0);
                const DWORD style = static_cast<DWORD>(GetWindowLongPtrW(hwnd_, GWL_STYLE));
                const DWORD ex_style = static_cast<DWORD>(GetWindowLongPtrW(hwnd_, GWL_EXSTYLE));
                // 空客户矩形 → 调整后即为纯边框增量（宽高即 NC 厚度合计）。
                RECT delta{0, 0, 0, 0};
                if (AdjustWindowRectExForDpi(&delta, style, FALSE, ex_style,
                                             GetDpiForWindow(hwnd_)) != FALSE) {
                    state.width = static_cast<int>(place.rcNormalPosition.right -
                                                   place.rcNormalPosition.left) -
                                  static_cast<int>(delta.right - delta.left);
                    state.height = static_cast<int>(place.rcNormalPosition.bottom -
                                                    place.rcNormalPosition.top) -
                                   static_cast<int>(delta.bottom - delta.top);
                }
            }
        }
        return state;
    }

    // 应用（已 clamp）矩形：先脱离最大化态让 SetWindowPos 生效，按目标屏
    // 有效 DPI 反推 NC 外框（客户区像素→窗口外框，姿势同建窗路径的
    // AdjustWindowRectExForDpi），最后按需重新最大化——最大化时保存的是
    // 还原矩形（get_state 同口径），恢复链对称。
    bool apply_state_raw(const WindowState& state) override {
        if (hwnd_ == nullptr || state.width <= 0 || state.height <= 0) {
            return false;
        }
        if (IsZoomed(hwnd_) != FALSE) {
            ShowWindow(hwnd_, SW_RESTORE);
        }
        const DWORD style = static_cast<DWORD>(GetWindowLongPtrW(hwnd_, GWL_STYLE));
        const DWORD ex_style = static_cast<DWORD>(GetWindowLongPtrW(hwnd_, GWL_EXSTYLE));
        const UINT dpi = monitor_dpi_for_point(POINT{state.x, state.y});
        RECT rect{0, 0, state.width, state.height};
        if (!AdjustWindowRectExForDpi(&rect, style, FALSE, ex_style, dpi)) {
            return false;
        }
        if (SetWindowPos(hwnd_, nullptr, state.x, state.y, static_cast<int>(rect.right - rect.left),
                         static_cast<int>(rect.bottom - rect.top),
                         SWP_NOZORDER | SWP_NOACTIVATE) == FALSE) {
            return false;
        }
        if (state.maximized) {
            ShowWindow(hwnd_, SW_SHOWMAXIMIZED);
        }
        return true;
    }

    // 无边框 WP4：拖拽/透明标记（建窗路径写入，命令面与 WebView 背景消费）。
    bool frameless() const noexcept { return frameless_; }
    bool transparent() const noexcept { return transparent_; }
    // 建窗路径回填标记（create_top_level_window 为自由函数，经公开口写入，
    // 不破私有面）。
    void mark_frameless() noexcept { frameless_ = true; }
    void mark_transparent() noexcept { transparent_ = true; }

    // 拖拽区表：基类已整体覆盖记账（替换语义），后端事件流经 drag_regions() 读取。

    // 前端 mousedown 兜底通道：等价按住标题栏拖动（SC_MOVE 模态环，见
    // win32_frameless.cpp）。右键语义不在此口径。
    Status start_drag() override {
        if (hwnd_ == nullptr) {
            return Status::Failed;
        }
        return post_move_loop(hwnd_);
    }

    Status maximize() override {
        if (hwnd_ == nullptr) {
            return Status::Failed;
        }
        return ShowWindow(hwnd_, SW_SHOWMAXIMIZED) || IsZoomed(hwnd_) != FALSE ? Status::Ok
                                                                               : Status::Failed;
    }

    Status unmaximize() override {
        if (hwnd_ == nullptr) {
            return Status::Failed;
        }
        if (IsZoomed(hwnd_) == FALSE) {
            return Status::Ok;  // 幂等：未最大化即成功。
        }
        return ShowWindow(hwnd_, SW_RESTORE) != FALSE ? Status::Ok : Status::Failed;
    }

    // 通过所有者窗口（GWLP_HWNDPARENT）建立父子层级。
    bool set_parent(Window* parent) override {
        if (hwnd_ == nullptr) {
            return false;
        }
        if (parent == nullptr) {
            SetWindowLongPtrW(hwnd_, GWLP_HWNDPARENT, 0);
            owner_ = nullptr;
            return true;
        }
        auto* other = dynamic_cast<Win32Window*>(parent);
        if (other == nullptr || other->hwnd() == nullptr) {
            return false;
        }
        SetWindowLongPtrW(hwnd_, GWLP_HWNDPARENT, reinterpret_cast<LONG_PTR>(other->hwnd()));
        owner_ = other->hwnd();
        return true;
    }

    // 模态：禁用/恢复所有者窗口，阻止其接收输入。
    bool set_modal(bool modal) override {
        if (owner_ == nullptr) {
            return false;
        }
        EnableWindow(owner_, modal ? FALSE : TRUE);
        if (!modal) {
            SetActiveWindow(owner_);
        }
        return true;
    }

    static LRESULT CALLBACK window_proc(HWND hwnd, UINT message, WPARAM wparam, LPARAM lparam) {
        auto* self = reinterpret_cast<Win32Window*>(GetWindowLongPtrW(hwnd, GWLP_USERDATA));

        switch (message) {
            case WM_NCCREATE: {
                const auto* create = reinterpret_cast<const CREATESTRUCTW*>(lparam);
                self = static_cast<Win32Window*>(create->lpCreateParams);
                SetWindowLongPtrW(hwnd, GWLP_USERDATA, reinterpret_cast<LONG_PTR>(self));
                if (self != nullptr) {
                    self->hwnd_ = hwnd;
                }
                break;
            }
            case WM_COMMAND:
                // lParam 为 0 表示来自菜单而非子控件。
                if (self != nullptr && lparam == 0 && self->menu_command_) {
                    self->menu_command_(LOWORD(wparam));
                    return 0;
                }
                break;
            case WM_SETFOCUS:
                if (self != nullptr && self->focus_handler_) {
                    self->focus_handler_();
                }
                break;
            case WM_QUERYENDSESSION: {
                if (self == nullptr || !self->session_end_request_) {
                    return TRUE;
                }
                SessionEndInfo info;
                info.phase = SessionEndPhase::Query;
                info.source = "wm_queryendsession";
                info.reason = (lparam & ENDSESSION_LOGOFF) != 0 ? SessionEndReason::Logoff
                                                                : SessionEndReason::Shutdown;
                info.cancelable = (lparam & ENDSESSION_CRITICAL) == 0;
                info.critical = (lparam & ENDSESSION_CRITICAL) != 0;
                const bool allow = self->session_end_request_(info);
                // CRITICAL 是强制结束：即使 dirty 确认返回 false 也不能否决。
                return allow || info.critical ? TRUE : FALSE;
            }
            case WM_ENDSESSION: {
                if (self != nullptr && self->session_end_request_) {
                    SessionEndInfo info;
                    info.phase = SessionEndPhase::End;
                    info.source = "wm_endsession";
                    info.reason = (lparam & ENDSESSION_LOGOFF) != 0 ? SessionEndReason::Logoff
                                                                    : SessionEndReason::Shutdown;
                    info.critical = (lparam & ENDSESSION_CRITICAL) != 0;
                    info.proceeding = wparam != FALSE;
                    (void)self->session_end_request_(info);
                }
                if (wparam != FALSE && self != nullptr) {
                    // 最终通知后系统可能仍向窗口发 WM_CLOSE；不能再次弹 dirty
                    // 确认框或把“已允许结束”变成悬置关闭。
                    self->closing_ = true;
                }
                return 0;
            }
            case WM_CLOSE:
                if (self != nullptr && self->close_request_ && !self->closing_) {
                    self->close_request_();
                    return 0;
                }
                DestroyWindow(hwnd);
                return 0;
            case WM_DESTROY:
                if (self != nullptr) {
                    self->open_ = false;
                    // 先摘再调，保证恰回调一次；Runtime 侧只做同步墓碑，
                    // 资源拆除经 post 延后，不嵌在销毁栈内。
                    std::function<void()> handler;
                    handler.swap(self->closed_handler_);
                    if (handler) {
                        handler();
                    }
                    // #21：退出判定交给平台层存活窗集合——无条件 PostQuitMessage
                    // 会让「关闭任意副窗」杀掉主消息循环（主窗全冻）。
                    std::function<void()> notify;
                    notify.swap(self->destroy_notify_);
                    if (notify) {
                        notify();
                    } else {
                        // 未经平台 create_window 装配的裸窗保持旧语义。
                        PostQuitMessage(0);
                    }
                } else {
                    PostQuitMessage(0);
                }
                return 0;
            case WM_NCDESTROY:
                // 句柄已失效，清空以免析构时重复 DestroyWindow。
                if (self != nullptr) {
                    self->hwnd_ = nullptr;
                }
                break;
            case WM_NCHITTEST: {
                // 无边框命中（WP4）：判据在 win32_frameless.cpp 与三端共用纯函数。
                if (self != nullptr && self->frameless()) {
                    const LRESULT hit = frameless_nc_hit_test(self, hwnd, lparam);
                    if (hit != 0) {
                        return hit;
                    }
                }
                break;
            }
            case WM_SIZE:
                // TODO(milestone-3): 按客户区尺寸同步 WebView。
                break;
            default:
                break;
        }
        return DefWindowProcW(hwnd, message, wparam, lparam);
    }

   private:
    HWND hwnd_ = nullptr;
    HWND owner_ = nullptr;
    bool open_ = false;
    bool closing_ = false;
    bool frameless_ = false;    // WP4：建窗路径按 options.frameless 写入。
    bool transparent_ = false;  // WP4：DWM 可用且 options.transparent 时为 true。
    std::function<void()> close_request_;
    std::function<void()> closed_handler_;
    std::function<void()> destroy_notify_;
    std::function<void()> focus_handler_;
    SessionEndHandler session_end_request_;
    std::function<void(UINT)> menu_command_;
};

// 进程内只注册一次窗口类；重复注册视为已就绪。
inline bool register_window_class() {
    WNDCLASSEXW wc{};
    wc.cbSize = sizeof(wc);
    wc.style = CS_HREDRAW | CS_VREDRAW;
    wc.lpfnWndProc = &Win32Window::window_proc;
    wc.hInstance = GetModuleHandleW(nullptr);
    wc.hCursor = LoadCursorW(nullptr, IDC_ARROW);
    wc.hbrBackground = GetSysColorBrush(COLOR_WINDOW);
    wc.lpszClassName = kWindowClass;

    if (RegisterClassExW(&wc) == 0) {
        return GetLastError() == ERROR_CLASS_ALREADY_EXISTS;
    }
    return true;
}

// 创建顶层窗口并把 Win32Window 作为 GPTR 挂上；失败返回 nullptr。
// 回填句柄仍由调用方在 CreateWindowExW 返回后执行 attach()。
inline HWND create_top_level_window(const WindowOptions& options, Win32Window& window) {
    const std::wstring title = utf8_to_utf16(options.title);
    const FramelessStyleBits bits = frameless_style_bits(options);
    // 按客户区尺寸反推窗口外框，保证内容区域与调用方要求一致。
    // DPI 显式取系统值：PMv2 进程下与 AdjustWindowRectEx 的线程默认上下文读数
    // 一致（H255 100%/150% 实测等价），改显式传参消除隐式线程上下文依赖，
    // 并为后续线程 DPI 上下文切换留正口（狗粮 #18③）。
    RECT rect{0, 0, options.width, options.height};
    AdjustWindowRectExForDpi(&rect, bits.style, FALSE, bits.ex_style, GetDpiForSystem());
    const int width = static_cast<int>(rect.right - rect.left);
    const int height = static_cast<int>(rect.bottom - rect.top);
    HWND hwnd = CreateWindowExW(bits.ex_style, kWindowClass, title.c_str(), bits.style,
                                CW_USEDEFAULT, CW_USEDEFAULT, width, height, nullptr, nullptr,
                                GetModuleHandleW(nullptr), &window);
    if (hwnd != nullptr) {
        if (bits.frameless_applied) {
            window.mark_frameless();
        }
        // layered 基座成功＝透明通道生效标记（WebView 背景与 get_state 消费）。
        if (bits.layered_applied && apply_layered_base(hwnd)) {
            window.mark_transparent();
        }
    }
    return hwnd;
}

}  // namespace fns::kernel::win32_detail
