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

#include "fns/kernel/platform.h"
#include "fns/kernel/window.h"
#include "win32_util.h"

namespace fns::kernel::win32_detail {

constexpr wchar_t kWindowClass[] = L"FenestraWindow";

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
    void set_destroy_notify(std::function<void()> handler) {
        destroy_notify_ = std::move(handler);
    }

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
    DWORD style = WS_OVERLAPPEDWINDOW;
    if (!options.resizable) {
        style &= ~static_cast<DWORD>(WS_THICKFRAME | WS_MAXIMIZEBOX);
    }
    // 按客户区尺寸反推窗口外框，保证内容区域与调用方要求一致。
    // DPI 显式取系统值：PMv2 进程下与 AdjustWindowRectEx 的线程默认上下文读数
    // 一致（H255 100%/150% 实测等价），改显式传参消除隐式线程上下文依赖，
    // 并为后续线程 DPI 上下文切换留正口（狗粮 #18③）。
    RECT rect{0, 0, options.width, options.height};
    AdjustWindowRectExForDpi(&rect, style, FALSE, 0, GetDpiForSystem());
    const int width = static_cast<int>(rect.right - rect.left);
    const int height = static_cast<int>(rect.bottom - rect.top);
    return CreateWindowExW(0, kWindowClass, title.c_str(), style, CW_USEDEFAULT, CW_USEDEFAULT,
                           width, height, nullptr, nullptr, GetModuleHandleW(nullptr), &window);
}

}  // namespace fns::kernel::win32_detail
