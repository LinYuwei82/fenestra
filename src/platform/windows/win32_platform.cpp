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

#include <objbase.h>
#include <wrl.h>
#include <wrl/client.h>
#include <wrl/event.h>

#include <WebView2.h>
#include <WebView2EnvironmentOptions.h>

#include <filesystem>
#include <memory>
#include <string>
#include <string_view>
#include <utility>

#include "fns/kernel/platform.h"
#include "webview2_asset.h"
#include "win32_task_queue.h"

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

// UTF-16 → UTF-8：WebView2 回传的 JSON 为宽字符，需转换后再交给回调。
std::string utf16_to_utf8(std::wstring_view text) {
    if (text.empty()) {
        return {};
    }
    const int size = WideCharToMultiByte(CP_UTF8, 0, text.data(), static_cast<int>(text.size()),
                                         nullptr, 0, nullptr, nullptr);
    if (size <= 0) {
        return {};
    }
    std::string utf8(static_cast<std::size_t>(size), '\0');
    WideCharToMultiByte(CP_UTF8, 0, text.data(), static_cast<int>(text.size()), utf8.data(), size,
                        nullptr, nullptr);
    return utf8;
}

constexpr wchar_t kWindowClass[] = L"FenestraWindow";

// 每显示器 DPI 感知（Win10 1703+）：在创建窗口前设置，避免位图拉伸。
// 通过动态解析避免在缺少该导出的旧系统上加载失败。
void enable_dpi_awareness() {
#if defined(DPI_AWARENESS_CONTEXT_PER_MONITOR_AWARE_V2)
    using SetDpiContextFn = BOOL(WINAPI*)(DPI_AWARENESS_CONTEXT);
    HMODULE user32 = GetModuleHandleW(L"user32.dll");
    if (user32 == nullptr) {
        return;
    }
    const auto set_context =
        reinterpret_cast<SetDpiContextFn>(GetProcAddress(user32, "SetProcessDpiAwarenessContext"));
    if (set_context != nullptr) {
        (void)set_context(DPI_AWARENESS_CONTEXT_PER_MONITOR_AWARE_V2);
    }
#else
    (void)SetProcessDPIAware();
#endif
}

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

    // WebView2 需要宿主窗口句柄；未创建时返回 nullptr。
    HWND hwnd() const noexcept { return hwnd_; }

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
                // TODO(milestone-3): 按客户区尺寸同步 WebView。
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

// 真实 WebView2 后端：环境与控制器均异步创建，就绪前的导航先缓存。
class Win32WebView final : public WebView {
   public:
    explicit Win32WebView(HWND hwnd) : hwnd_(hwnd) {
        std::error_code ec;
        const std::filesystem::path user_data_folder =
            std::filesystem::temp_directory_path(ec) / "fenestra-webview2";
        std::filesystem::create_directories(user_data_folder, ec);
        const std::wstring folder = user_data_folder.wstring();

        // 注册 app:// 自定义协议：文档与子资源请求都会走 WebResourceRequested 拦截。
        Microsoft::WRL::ComPtr<ICoreWebView2EnvironmentOptions> options =
            Microsoft::WRL::Make<CoreWebView2EnvironmentOptions>();
        if (options != nullptr && SUCCEEDED(options.As(&environment_options_))) {
            scheme_registration_ =
                Microsoft::WRL::Make<CoreWebView2CustomSchemeRegistration>(L"app");
            if (scheme_registration_ != nullptr) {
                (void)scheme_registration_->put_TreatAsSecure(TRUE);
                (void)scheme_registration_->put_HasAuthorityComponent(TRUE);
                ICoreWebView2CustomSchemeRegistration* registrations[] = {
                    scheme_registration_.Get()};
                (void)environment_options_->SetCustomSchemeRegistrations(1, registrations);
            }
        }

        const HRESULT hr = CreateCoreWebView2EnvironmentWithOptions(
            nullptr, folder.c_str(), options.Get(),
            Microsoft::WRL::Callback<ICoreWebView2CreateCoreWebView2EnvironmentCompletedHandler>(
                [this](HRESULT result, ICoreWebView2Environment* environment) -> HRESULT {
                    if (FAILED(result) || environment == nullptr) {
                        notify_navigation(false);
                        return result;
                    }
                    environment_ = environment;
                    const HRESULT create_hr = environment_->CreateCoreWebView2Controller(
                        hwnd_, Microsoft::WRL::Callback<
                                   ICoreWebView2CreateCoreWebView2ControllerCompletedHandler>(
                                   [this](HRESULT controller_result,
                                          ICoreWebView2Controller* controller) -> HRESULT {
                                       if (FAILED(controller_result) || controller == nullptr) {
                                           notify_navigation(false);
                                           return controller_result;
                                       }
                                       attach(controller);
                                       return S_OK;
                                   })
                                   .Get());
                    if (FAILED(create_hr)) {
                        notify_navigation(false);
                    }
                    return S_OK;
                })
                .Get());
        if (FAILED(hr)) {
            // 运行时缺失等同步失败：回调尚未注册时静默，由调用方判断 WebView 状态。
            notify_navigation(false);
        }
    }

    ~Win32WebView() override {
        if (controller_ != nullptr) {
            controller_->Close();
            controller_.Reset();
        }
        webview_.Reset();
        environment_.Reset();
    }

    bool load_url(std::string_view url) override {
        if (!ready_) {
            pending_url_ = std::string(url);
            pending_html_.clear();
            return true;
        }
        return navigate_url(url);
    }

    bool load_html(std::string_view html) override {
        if (!ready_) {
            pending_html_ = std::string(html);
            pending_url_.clear();
            return true;
        }
        return navigate_html(html);
    }

    void eval(std::string_view script) override {
        if (webview_ == nullptr) {
            return;
        }
        const std::wstring wide = utf8_to_utf16(script);
        (void)webview_->ExecuteScript(wide.c_str(), nullptr);
    }

    void resize(int width, int height) override {
        if (controller_ == nullptr) {
            return;
        }
        RECT bounds{0, 0, width, height};
        (void)controller_->put_Bounds(bounds);
    }

    void on_navigation_completed(NavigationCallback callback) override {
        nav_cb_ = std::move(callback);
    }

    void on_message(MessageCallback callback) override { message_cb_ = std::move(callback); }

    void post_text(std::string_view text) override {
        if (webview_ == nullptr) {
            return;
        }
        const std::wstring wide = utf8_to_utf16(text);
        (void)webview_->PostWebMessageAsString(wide.c_str());
    }

    void set_asset_provider(const AssetProvider* provider) override { assets_ = provider; }

   private:
    // 控制器就绪：绑定 CoreWebView2、同步尺寸与可见性、挂接导航完成事件。
    void attach(ICoreWebView2Controller* controller) {
        controller_ = controller;
        if (FAILED(controller_->get_CoreWebView2(&webview_)) || webview_ == nullptr) {
            notify_navigation(false);
            return;
        }

        RECT bounds{};
        GetClientRect(hwnd_, &bounds);
        (void)controller_->put_Bounds(bounds);
        (void)controller_->put_IsVisible(TRUE);

        (void)webview_->add_NavigationCompleted(
            Microsoft::WRL::Callback<ICoreWebView2NavigationCompletedEventHandler>(
                [this](ICoreWebView2*, ICoreWebView2NavigationCompletedEventArgs* args) -> HRESULT {
                    BOOL success = FALSE;
                    if (args != nullptr) {
                        (void)args->get_IsSuccess(&success);
                    }
                    notify_navigation(success != FALSE);
                    return S_OK;
                })
                .Get(),
            &navigation_token_);

        // IPC 走纯文本通道；非字符串消息回退到 JSON 文本，便于调试旧页面。
        (void)webview_->add_WebMessageReceived(
            Microsoft::WRL::Callback<ICoreWebView2WebMessageReceivedEventHandler>(
                [this](ICoreWebView2*, ICoreWebView2WebMessageReceivedEventArgs* args) -> HRESULT {
                    LPWSTR raw = nullptr;
                    if (args == nullptr) {
                        return S_OK;
                    }
                    const bool plain =
                        SUCCEEDED(args->TryGetWebMessageAsString(&raw)) && raw != nullptr;
                    if (!plain) {
                        raw = nullptr;
                        (void)args->get_WebMessageAsJson(&raw);
                    }
                    if (raw != nullptr) {
                        const std::string text = utf16_to_utf8(raw);
                        CoTaskMemFree(raw);
                        if (message_cb_) {
                            message_cb_(text);
                        }
                    }
                    return S_OK;
                })
                .Get(),
            &message_token_);

        // 资源拦截需在首次导航前就绪，否则页面首帧的子资源请求会落空。
        if (assets_ != nullptr) {
            (void)win32_detail::attach_asset_interceptor(webview_.Get(), environment_.Get(),
                                                         *assets_, asset_token_);
        }

        ready_ = true;
        apply_pending();
    }

    // 就绪后补齐就绪前的导航请求。
    void apply_pending() {
        if (!pending_html_.empty()) {
            const std::string html = std::move(pending_html_);
            pending_html_.clear();
            (void)navigate_html(html);
        } else if (!pending_url_.empty()) {
            const std::string url = std::move(pending_url_);
            pending_url_.clear();
            (void)navigate_url(url);
        }
    }

    bool navigate_html(std::string_view html) {
        if (webview_ == nullptr) {
            return false;
        }
        const std::wstring wide = utf8_to_utf16(html);
        return SUCCEEDED(webview_->NavigateToString(wide.c_str()));
    }

    bool navigate_url(std::string_view url) {
        if (webview_ == nullptr) {
            return false;
        }
        const std::wstring wide = utf8_to_utf16(url);
        return SUCCEEDED(webview_->Navigate(wide.c_str()));
    }

    void notify_navigation(bool success) {
        if (nav_cb_) {
            nav_cb_(success);
        }
    }

    HWND hwnd_ = nullptr;
    bool ready_ = false;
    std::string pending_html_;
    std::string pending_url_;
    NavigationCallback nav_cb_;
    MessageCallback message_cb_;
    const AssetProvider* assets_ = nullptr;
    EventRegistrationToken navigation_token_{};
    EventRegistrationToken message_token_{};
    EventRegistrationToken asset_token_{};
    Microsoft::WRL::ComPtr<ICoreWebView2EnvironmentOptions4> environment_options_;
    Microsoft::WRL::ComPtr<ICoreWebView2CustomSchemeRegistration> scheme_registration_;
    Microsoft::WRL::ComPtr<ICoreWebView2Environment> environment_;
    Microsoft::WRL::ComPtr<ICoreWebView2Controller> controller_;
    Microsoft::WRL::ComPtr<ICoreWebView2> webview_;
};

class Win32Platform final : public Platform {
   public:
    // WebView2 要求 UI 线程以 STA 初始化；同一线程重复初始化会返回 RPC_E_CHANGED_MODE。
    Win32Platform() : com_hr_(CoInitializeEx(nullptr, COINIT_APARTMENTTHREADED)) {
        enable_dpi_awareness();
        tasks_.bind_thread();
    }

    ~Win32Platform() override {
        if (SUCCEEDED(com_hr_)) {
            CoUninitialize();
        }
    }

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

    Result<std::unique_ptr<WebView>> create_webview(Window& window) override {
        auto* win32_window = dynamic_cast<Win32Window*>(&window);
        if (win32_window == nullptr || win32_window->hwnd() == nullptr) {
            return std::unexpected(Status::InvalidArgument);
        }
        return std::make_unique<Win32WebView>(win32_window->hwnd());
    }

    int run() override {
        MSG msg{};
        while (GetMessageW(&msg, nullptr, 0, 0) > 0) {
            if (msg.message == win32_detail::kTaskMessage) {
                tasks_.drain();
                continue;
            }
            TranslateMessage(&msg);
            DispatchMessageW(&msg);
        }
        return static_cast<int>(msg.wParam);
    }

    void quit() override { PostQuitMessage(0); }

    void post(std::function<void()> task) override { tasks_.post(std::move(task)); }

   private:
    HRESULT com_hr_ = E_FAIL;
    win32_detail::TaskQueue tasks_;
};

}  // namespace

std::unique_ptr<Platform> make_win32_platform() { return std::make_unique<Win32Platform>(); }

}  // namespace fns::kernel
