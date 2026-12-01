#define WIN32_LEAN_AND_MEAN
#define NOMINMAX
// 统一走宽字符 Win32 API，避免 IDC_ARROW 等资源宏落到窄字符版本。
#ifndef UNICODE
#define UNICODE
#endif
#ifndef _UNICODE
#define _UNICODE
#endif
#include <windows.h>

#include <memory>
#include <string>
#include <string_view>
#include <utility>

#include "fns/kernel/platform.h"

namespace fns::kernel {
namespace {

// UTF-8 → UTF-16：Win32 宽字符 API 的入参桥接。
std::wstring utf8_to_utf16(std::string_view text) {
    if (text.empty()) {
        return {};
    }
    const int size =
        MultiByteToWideChar(CP_UTF8, 0, text.data(), static_cast<int>(text.size()), nullptr, 0);
    if (size <= 0) {
        return {};
    }
    std::wstring wide(static_cast<std::size_t>(size), L'\0');
    MultiByteToWideChar(CP_UTF8, 0, text.data(), static_cast<int>(text.size()), wide.data(), size);
    return wide;
}

constexpr wchar_t kWindowClass[] = L"FenestraWindow";

// 最小 Win32 窗口：只负责句柄生命周期、显示与标题。
class Win32Window final : public Window {
   public:
    Win32Window() = default;
    ~Win32Window() override {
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
    void close() override {
        if (hwnd_ != nullptr) {
            SendMessageW(hwnd_, WM_CLOSE, 0, 0);
        }
    }

    bool is_open() const override { return open_; }

    void set_title(std::string_view title) override {
        if (hwnd_ == nullptr) {
            return;
        }
        const std::wstring wide = utf8_to_utf16(title);
        SetWindowTextW(hwnd_, wide.c_str());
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
            case WM_CLOSE:
                DestroyWindow(hwnd);
                return 0;
            case WM_DESTROY:
                if (self != nullptr) {
                    self->open_ = false;
                }
                PostQuitMessage(0);
                return 0;
            case WM_NCDESTROY:
                // 句柄已失效，清空以免析构时重复 DestroyWindow。
                if (self != nullptr) {
                    self->hwnd_ = nullptr;
                }
                break;
            case WM_SIZE:
                // TODO(milestone-2): 按客户区尺寸同步 WebView。
                break;
            default:
                break;
        }
        return DefWindowProcW(hwnd, message, wparam, lparam);
    }

   private:
    HWND hwnd_ = nullptr;
    bool open_ = false;
};

// 进程内只注册一次窗口类；重复注册视为已就绪。
bool register_window_class() {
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

class Win32Platform final : public Platform {
   public:
    PlatformInfo info() const override { return {"win32", "webview2", true}; }

    Result<std::unique_ptr<Window>> create_window(const WindowOptions& options) override {
        static const bool registered = register_window_class();
        if (!registered) {
            return std::unexpected(Status::Failed);
        }

        auto window = std::make_unique<Win32Window>();
        const std::wstring title = utf8_to_utf16(options.title);

        DWORD style = WS_OVERLAPPEDWINDOW;
        if (!options.resizable) {
            style &= ~static_cast<DWORD>(WS_THICKFRAME | WS_MAXIMIZEBOX);
        }

        // 按客户区尺寸反推窗口外框，保证内容区域与调用方要求一致。
        RECT rect{0, 0, options.width, options.height};
        AdjustWindowRectEx(&rect, style, FALSE, 0);
        const int width = static_cast<int>(rect.right - rect.left);
        const int height = static_cast<int>(rect.bottom - rect.top);

        HWND hwnd = CreateWindowExW(0, kWindowClass, title.c_str(), style, CW_USEDEFAULT,
                                    CW_USEDEFAULT, width, height, nullptr, nullptr,
                                    GetModuleHandleW(nullptr), window.get());
        if (hwnd == nullptr) {
            return std::unexpected(Status::Failed);
        }

        window->attach(hwnd);
        return window;
    }

    // TODO(milestone-2): 接入 WebView2（ICoreWebView2）后端。
    Result<std::unique_ptr<WebView>> create_webview(Window&) override {
        return std::unexpected(Status::NotSupported);
    }

    int run() override {
        MSG msg{};
        while (GetMessageW(&msg, nullptr, 0, 0) > 0) {
            TranslateMessage(&msg);
            DispatchMessageW(&msg);
        }
        return static_cast<int>(msg.wParam);
    }

    void quit() override { PostQuitMessage(0); }
};

}  // namespace

std::unique_ptr<Platform> make_win32_platform() { return std::make_unique<Win32Platform>(); }

}  // namespace fns::kernel
