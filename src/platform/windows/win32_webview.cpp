#include "win32_webview.h"

#include <functional>
#include <memory>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

#include <wrl/event.h>

#include "fns/kernel/log.h"
#include "webview2_asset.h"
#include "webview2_csp.h"
#include "webview2_environment.h"
#include "webview2_navigation.h"
#include "webview2_new_window.h"
#include "win32_util.h"

namespace fns::kernel::detail {
namespace {

using win32_detail::environment_host;
using win32_detail::utf8_to_utf16;

// 初始化/创建失败统一落结构化日志：保留原始 HRESULT，并附带可诊断的 detail。
void log_webview_init_failure(std::string_view event, HRESULT hr) {
    const std::string detail =
        win32_detail::describe_webview_init_error(static_cast<std::uint32_t>(hr));
    log_warn(event, "\"hr\":" + std::to_string(hr) + ",\"detail\":\"" + json_escape(detail) + "\"");
}

}  // namespace

Win32WebView::Win32WebView(HWND hwnd, bool transparent) : hwnd_(hwnd), transparent_(transparent) {
    environment_host().with_environment([this, life = life_](ICoreWebView2Environment* env) {
        // 环境回调异步到达：析构可能已经发生，先确认对象仍存活再访问成员。
        if (!life->alive.load()) {
            return;
        }
        if (env == nullptr) {
            const std::string& detail = environment_host().failure_detail();
            log_warn("webview.environment_failed", "\"detail\":\"" + json_escape(detail) + "\"");
            notify_navigation(false);
            return;
        }
        environment_ = env;
        const HRESULT create_hr = environment_->CreateCoreWebView2Controller(
            hwnd_,
            Microsoft::WRL::Callback<ICoreWebView2CreateCoreWebView2ControllerCompletedHandler>(
                [this, life](HRESULT controller_result,
                             ICoreWebView2Controller* controller) -> HRESULT {
                    if (!life->alive.load()) {
                        // 对象已销毁：显式关闭控制器，避免遗留控制器与页面。
                        if (controller != nullptr) {
                            controller->Close();
                        }
                        return S_OK;
                    }
                    if (FAILED(controller_result) || controller == nullptr) {
                        log_webview_init_failure("webview.controller_failed", controller_result);
                        notify_navigation(false);
                        return controller_result;
                    }
                    attach(controller);
                    return S_OK;
                })
                .Get());
        if (FAILED(create_hr)) {
            log_webview_init_failure("webview.controller_failed", create_hr);
            notify_navigation(false);
        }
    });
}

Win32WebView::~Win32WebView() { teardown(); }

bool Win32WebView::load_url(std::string_view url) {
    if (!ready_) {
        pending_url_ = std::string(url);
        pending_html_.clear();
        return true;
    }
    return navigate_url(url);
}

bool Win32WebView::load_html(std::string_view html) {
    if (!ready_) {
        pending_html_ = std::string(html);
        pending_url_.clear();
        return true;
    }
    return navigate_html(html);
}

void Win32WebView::eval(std::string_view script) {
    if (webview_ == nullptr) {
        return;
    }
    const std::wstring wide = utf8_to_utf16(script);
    (void)webview_->ExecuteScript(wide.c_str(), nullptr);
}

void Win32WebView::resize(int width, int height) {
    if (controller_ == nullptr) {
        return;
    }
    RECT bounds{0, 0, width, height};
    (void)controller_->put_Bounds(bounds);
}

void Win32WebView::on_navigation_completed(NavigationCallback callback) {
    nav_cb_ = std::move(callback);
}

void Win32WebView::on_message(MessageCallback callback) { message_cb_ = std::move(callback); }

void Win32WebView::on_crashed(CrashCallback callback) { crash_cb_ = std::move(callback); }

void Win32WebView::on_diagnostic(DiagnosticSink callback) { diagnostic_cb_ = std::move(callback); }

void Win32WebView::post_text(std::string_view text) {
    if (webview_ == nullptr) return;
    const std::wstring wide = utf8_to_utf16(text);
    (void)webview_->PostWebMessageAsString(wide.c_str());
}

void Win32WebView::set_asset_provider(const AssetProvider* provider) { assets_ = provider; }

Status Win32WebView::focus_webview_impl() {
    return controller_ != nullptr &&
                   SUCCEEDED(controller_->MoveFocus(COREWEBVIEW2_MOVE_FOCUS_REASON_PROGRAMMATIC))
               ? Status::Ok
               : Status::Failed;
}

void Win32WebView::teardown() {
    life_->alive.store(false);
    eval_waiters_.clear();
    disable_file_drop();
    if (webview_ != nullptr) {
        if (navigation_token_.value != 0) {
            (void)webview_->remove_NavigationCompleted(navigation_token_);
            navigation_token_ = {};
        }
        if (navigation_starting_token_.value != 0) {
            (void)webview_->remove_NavigationStarting(navigation_starting_token_);
            navigation_starting_token_ = {};
        }
        if (new_window_token_.value != 0) {
            (void)webview_->remove_NewWindowRequested(new_window_token_);
            new_window_token_ = {};
        }
        if (message_token_.value != 0) {
            (void)webview_->remove_WebMessageReceived(message_token_);
            message_token_ = {};
        }
        if (process_failed_token_.value != 0) {
            (void)webview_->remove_ProcessFailed(process_failed_token_);
            process_failed_token_ = {};
        }
        if (asset_token_.value != 0) {
            (void)webview_->remove_WebResourceRequested(asset_token_);
            asset_token_ = {};
            (void)webview_->RemoveWebResourceRequestedFilter(L"app://*",
                                                             COREWEBVIEW2_WEB_RESOURCE_CONTEXT_ALL);
        }
    }
    if (controller_ != nullptr) {
        (void)controller_->put_IsVisible(FALSE);
        controller_->Close();
    }
    webview_.Reset();
    controller_.Reset();
    environment_.Reset();
}

void Win32WebView::attach(ICoreWebView2Controller* controller) {
    controller_ = controller;
    const HRESULT core_hr = controller_->get_CoreWebView2(&webview_);
    if (FAILED(core_hr) || webview_ == nullptr) {
        log_webview_init_failure("webview.controller_failed", core_hr);
        notify_navigation(false);
        return;
    }

    RECT bounds{};
    GetClientRect(hwnd_, &bounds);
    (void)controller_->put_Bounds(bounds);
    (void)controller_->put_IsVisible(TRUE);

    // 透明窗（WP4）：宿主 layered 通道已开时，控制器默认背景改全透 alpha，
    // 页面未绘区域透出桌面；Controller2 缺失（老 Runtime）保持默认不透明。
    if (transparent_) {
        Microsoft::WRL::ComPtr<ICoreWebView2Controller2> controller2;
        if (SUCCEEDED(controller_->QueryInterface(IID_PPV_ARGS(&controller2)))) {
            const COREWEBVIEW2_COLOR clear{0, 0, 0, 0};
            (void)controller2->put_DefaultBackgroundColor(clear);
        }
    }

    // 外链默认交给系统浏览器，避免 http(s) 页面顶掉应用界面。
    (void)win32_detail::install_external_navigation_guard(
        webview_.Get(), navigation_starting_token_, &document_404_uri_, diagnostic_cb_);

    // CSP 违规采集：文档创建时注入 securitypolicyviolation 监听。
    win32_detail::install_csp_collector(webview_.Get());

    (void)webview_->add_NavigationCompleted(
        Microsoft::WRL::Callback<ICoreWebView2NavigationCompletedEventHandler>(
            [this](ICoreWebView2*, ICoreWebView2NavigationCompletedEventArgs* args) -> HRESULT {
                BOOL success = FALSE;
                if (args != nullptr) {
                    (void)args->get_IsSuccess(&success);
                }
                // 主文档回退到站点 404 页时 WebView2 会报 IsSuccess=false，但页面已渲染。
                const bool document_used_404 = !document_404_uri_.empty();
                document_404_uri_.clear();
                reapply_accessibility();  // 先恢复名称，避免订阅者读到旧值
                notify_navigation(win32_detail::effective_navigation_success(success != FALSE,
                                                                             document_used_404));
                return S_OK;
            })
            .Get(),
        &navigation_token_);

    // IPC 走纯文本通道，fnsCsp: 前缀归一化为 CSP 诊断事件（webview2_csp.h）。
    // fnsEval: 前缀是 eval_with_result 的回传，不进入 IPC。
    inbound_cb_ = [this](std::string_view text) {
        if (handle_eval_message(text)) {
            return;
        }
        if (message_cb_) {
            message_cb_(text);
        }
    };
    win32_detail::install_message_channel(webview_.Get(), message_token_, inbound_cb_,
                                          diagnostic_cb_);

    // target="_blank" / window.open：外链交给系统浏览器，其余一律拦截。
    (void)win32_detail::install_new_window_interception(webview_.Get(), new_window_token_,
                                                        diagnostic_cb_);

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
        (void)win32_detail::attach_asset_interceptor(
            webview_.Get(), environment_.Get(), *assets_, asset_token_,
            [this](std::string_view uri) { document_404_uri_.assign(uri); }, diagnostic_cb_);
    }

    ready_ = true;
    apply_pending();
}

void Win32WebView::apply_pending() {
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

bool Win32WebView::navigate_html(std::string_view html) {
    if (webview_ == nullptr) {
        return false;
    }
    const std::wstring wide = utf8_to_utf16(html);
    return SUCCEEDED(webview_->NavigateToString(wide.c_str()));
}

bool Win32WebView::navigate_url(std::string_view url) {
    if (webview_ == nullptr) {
        return false;
    }
    const std::wstring wide = utf8_to_utf16(url);
    return SUCCEEDED(webview_->Navigate(wide.c_str()));
}

void Win32WebView::notify_navigation(bool success) {
    if (nav_cb_) {
        nav_cb_(success);
    }
}

void Win32WebView::notify_crash() {
    if (crash_cb_) {
        crash_cb_();
    }
}

}  // namespace fns::kernel::detail
