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

#include <shellapi.h>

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
#include "fns/kernel/url_policy.h"
#include "webview2_asset.h"
#include "win32_dpi.h"
#include "win32_system.h"
#include "win32_task_queue.h"
#include "win32_util.h"
#include "win32_window.h"

namespace fns::kernel {
namespace {

using win32_detail::kWindowClass;
using win32_detail::register_window_class;
using win32_detail::utf16_to_utf8;
using win32_detail::utf8_to_utf16;
using win32_detail::Win32Window;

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

    void on_crashed(CrashCallback callback) override { crash_cb_ = std::move(callback); }

    // 供平台层模拟渲染进程崩溃（诊断/测试），回调在 WebView 之外调用。
    CrashCallback crash_callback() const { return crash_cb_; }

    void post_text(std::string_view text) override {
        if (webview_ == nullptr) {
            return;
        }
        const std::wstring wide = utf8_to_utf16(text);
        (void)webview_->PostWebMessageAsString(wide.c_str());
    }

    void set_asset_provider(const AssetProvider* provider) override { assets_ = provider; }

    bool set_file_drop_enabled(bool enabled) override {
        if (controller_ == nullptr) {
            return false;
        }
        Microsoft::WRL::ComPtr<ICoreWebView2Controller4> controller4;
        if (FAILED(controller_.As(&controller4)) || controller4 == nullptr) {
            return false;
        }
        return SUCCEEDED(controller4->put_AllowExternalDrop(enabled ? TRUE : FALSE));
    }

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

        // 外链默认交给系统浏览器，避免 http(s) 页面顶掉应用界面。
        (void)webview_->add_NavigationStarting(
            Microsoft::WRL::Callback<ICoreWebView2NavigationStartingEventHandler>(
                [this](ICoreWebView2*, ICoreWebView2NavigationStartingEventArgs* args) -> HRESULT {
                    if (args == nullptr) {
                        return S_OK;
                    }
                    BOOL user_initiated = FALSE;
                    (void)args->get_IsUserInitiated(&user_initiated);
                    LPWSTR raw = nullptr;
                    if (FAILED(args->get_Uri(&raw)) || raw == nullptr) {
                        return S_OK;
                    }
                    const std::string uri = utf16_to_utf8(raw);
                    CoTaskMemFree(raw);
                    if (user_initiated != FALSE &&
                        fns::kernel::should_open_in_system_browser(uri)) {
                        (void)args->put_Cancel(TRUE);
                        const std::wstring wide = utf8_to_utf16(uri);
                        (void)ShellExecuteW(nullptr, L"open", wide.c_str(), nullptr, nullptr,
                                            SW_SHOWNORMAL);
                    }
                    return S_OK;
                })
                .Get(),
            &navigation_starting_token_);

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

        // 渲染/浏览器进程异常退出时上报崩溃，交由 Runtime 决定隔离与重启。
        (void)webview_->add_ProcessFailed(
            Microsoft::WRL::Callback<ICoreWebView2ProcessFailedEventHandler>(
                [this](ICoreWebView2*, ICoreWebView2ProcessFailedEventArgs* args) -> HRESULT {
                    COREWEBVIEW2_PROCESS_FAILED_KIND kind{};
                    if (args != nullptr && SUCCEEDED(args->get_ProcessFailedKind(&kind))) {
                        switch (kind) {
                            case COREWEBVIEW2_PROCESS_FAILED_KIND_BROWSER_PROCESS_EXITED:
                            case COREWEBVIEW2_PROCESS_FAILED_KIND_RENDER_PROCESS_EXITED:
                            case COREWEBVIEW2_PROCESS_FAILED_KIND_RENDER_PROCESS_UNRESPONSIVE:
                            case COREWEBVIEW2_PROCESS_FAILED_KIND_FRAME_RENDER_PROCESS_EXITED:
                                notify_crash();
                                break;
                            default:
                                break;
                        }
                    }
                    return S_OK;
                })
                .Get(),
            &process_failed_token_);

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

    void notify_crash() {
        if (crash_cb_) {
            crash_cb_();
        }
    }

    HWND hwnd_ = nullptr;
    bool ready_ = false;
    std::string pending_html_;
    std::string pending_url_;
    NavigationCallback nav_cb_;
    MessageCallback message_cb_;
    CrashCallback crash_cb_;
    const AssetProvider* assets_ = nullptr;
    EventRegistrationToken navigation_token_{};
    EventRegistrationToken navigation_starting_token_{};
    EventRegistrationToken message_token_{};
    EventRegistrationToken process_failed_token_{};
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
        win32_detail::enable_dpi_awareness();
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

    bool simulate_webview_crash(WebView& view) override {
        auto* win32_view = dynamic_cast<Win32WebView*>(&view);
        if (win32_view == nullptr) {
            return false;
        }
        const CrashCallback callback = win32_view->crash_callback();
        if (!callback) {
            return false;
        }
        callback();
        return true;
    }

    bool tray_supported() const override { return system_.tray_supported(); }
    bool tray_show(const TrayOptions& options) override { return system_.tray_show(options); }
    void tray_hide() override { system_.tray_hide(); }
    bool tray_set_tooltip(std::string_view tooltip) override {
        return system_.tray_set_tooltip(tooltip);
    }
    bool tray_set_menu(const Menu& menu) override { return system_.tray_set_menu(menu); }
    void tray_set_handlers(std::function<void()> activate,
                           std::function<void(std::string_view)> command) override {
        system_.tray_set_handlers(std::move(activate), std::move(command));
    }
    bool notify(const Notification& notification) override { return system_.notify(notification); }
    bool clipboard_set_text(std::string_view text) override {
        return system_.clipboard_set_text(text);
    }
    std::optional<std::string> clipboard_get_text() const override {
        return system_.clipboard_get_text();
    }
    bool secret_write(const Secret& secret) override { return system_.secret_write(secret); }
    std::optional<std::string> secret_read(std::string_view service,
                                           std::string_view account) const override {
        return system_.secret_read(service, account);
    }
    bool secret_delete(std::string_view service, std::string_view account) override {
        return system_.secret_delete(service, account);
    }
    bool set_menu_bar(Window& window, const Menu& menu,
                      std::function<void(std::string_view)> command) override {
        auto* win32_window = dynamic_cast<Win32Window*>(&window);
        if (win32_window == nullptr) {
            return false;
        }
        if (!system_.set_menu_bar(win32_window->hwnd(), menu, std::move(command))) {
            return false;
        }
        win32_window->set_menu_command_handler(
            [this](UINT command_id) { (void)system_.dispatch_menu_command(command_id); });
        return true;
    }

   private:
    HRESULT com_hr_ = E_FAIL;
    win32_detail::TaskQueue tasks_;
    win32_detail::SystemIntegration system_;
};

}  // namespace

std::unique_ptr<Platform> make_win32_platform() { return std::make_unique<Win32Platform>(); }

}  // namespace fns::kernel
