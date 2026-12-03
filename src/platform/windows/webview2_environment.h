#pragma once

// 进程级 WebView2 环境宿主：同一用户数据目录只创建一个浏览器进程。
// 反复创建/销毁 WebView（崩溃重启、页面重建）时复用该环境，
// 避免每轮重新拉起浏览器进程并遗留 msedgewebview2 子进程与句柄。

#define WIN32_LEAN_AND_MEAN
#define NOMINMAX
#ifndef UNICODE
#define UNICODE
#endif
#ifndef _UNICODE
#define _UNICODE
#endif
#include <windows.h>
// objbase.h 定义 WebView2.h 依赖的 interface 宏；LEAN_AND_MEAN 的 windows.h
// 不带 ole2/objbase，缺它则 WebView2.h 全量 C2146。
#include <objbase.h>

#include <WebView2.h>
#include <WebView2EnvironmentOptions.h>
#include <wrl/client.h>
#include <wrl/event.h>
#include <wrl/implements.h>

#include <filesystem>
#include <functional>
#include <string>
#include <system_error>
#include <utility>
#include <vector>

#include "webview2_user_data.h"
#include "win32_util.h"

namespace fns::kernel::win32_detail {

class EnvironmentHost {
   public:
    using Ready = std::function<void(ICoreWebView2Environment*)>;

    // 在首次 with_environment 之前设置用户数据目录：
    // app_id 为空时回退 "fenestra"；override_utf8 为空时默认
    // %LOCALAPPDATA%\<app-id>\WebView2，非空相对路径相对 %LOCALAPPDATA% 解析。
    // 环境已创建后调用不再生效（同一进程只应配置一次）。
    void configure_user_data_dir(std::string app_id, std::string override_utf8) {
        if (state_ != State::Idle) {
            return;
        }
        app_id_ = std::move(app_id);
        override_utf8_ = std::move(override_utf8);
    }

    // 环境创建失败时的诊断 detail（含 HRESULT 与完整性级别提示）；未失败时为空。
    const std::string& failure_detail() const noexcept { return failure_detail_; }

    // 必须在 UI 线程调用；环境就绪后回调（失败时传 nullptr），顺序与请求一致。
    void with_environment(Ready ready) {
        if (state_ == State::Ready) {
            ready(environment_.Get());
            return;
        }
        if (state_ == State::Failed) {
            ready(nullptr);
            return;
        }
        pending_.push_back(std::move(ready));
        if (state_ == State::Idle) {
            state_ = State::Creating;
            start();
        }
    }

   private:
    enum class State { Idle, Creating, Ready, Failed };

    void start() {
        failure_detail_.clear();
        std::error_code ec;
        const std::filesystem::path user_data_folder = resolve_user_data_dir();
        std::filesystem::create_directories(user_data_folder, ec);
        // path 自始至终由宽字符构造，只有这里转成 API 需要的 wstring。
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
                    finish(SUCCEEDED(result) && environment != nullptr ? environment : nullptr,
                           result);
                    return S_OK;
                })
                .Get());
        if (FAILED(hr)) {
            finish(nullptr, hr);
        }
    }

    // 解析默认/覆盖目录：仅在这里把 UTF-8 覆盖值转成宽字符 path。
    std::filesystem::path resolve_user_data_dir() const {
        std::filesystem::path override_path;
        if (!override_utf8_.empty()) {
            const std::wstring wide = utf8_to_utf16(override_utf8_);
            if (!wide.empty()) {
                override_path = std::filesystem::path(wide);
            }
        }
        const std::filesystem::path root = local_app_data_dir();
        if (!root.empty()) {
            return resolve_webview_user_data_dir(app_id_, override_path, root);
        }
        // 极少数环境拿不到 %LOCALAPPDATA%：退回临时目录，但仍按应用隔离。
        std::error_code ec;
        return resolve_webview_user_data_dir(app_id_, override_path,
                                             std::filesystem::temp_directory_path(ec));
    }

    static std::filesystem::path local_app_data_dir() {
        std::wstring buffer(MAX_PATH, L'\0');
        for (;;) {
            const DWORD length = GetEnvironmentVariableW(L"LOCALAPPDATA", buffer.data(),
                                                         static_cast<DWORD>(buffer.size()));
            if (length == 0) {
                return {};
            }
            if (length < static_cast<DWORD>(buffer.size())) {
                buffer.resize(length);
                return std::filesystem::path(buffer);
            }
            buffer.resize(length);
        }
    }

    void finish(ICoreWebView2Environment* environment, HRESULT result) {
        if (state_ != State::Creating) {
            // 同步失败与异步回调可能先后到达，只处理一次。
            return;
        }
        if (environment != nullptr) {
            environment_ = environment;
            state_ = State::Ready;
        } else {
            state_ = State::Failed;
            failure_detail_ = describe_webview_init_error(static_cast<std::uint32_t>(result));
        }
        std::vector<Ready> waiters = std::move(pending_);
        pending_.clear();
        for (auto& waiter : waiters) {
            waiter(environment_ != nullptr ? environment_.Get() : nullptr);
        }
    }

    State state_ = State::Idle;
    // 空 app_id 由 resolve_webview_user_data_dir 侧的合法化函数回退 "fenestra"。
    std::string app_id_;
    std::string override_utf8_;
    std::string failure_detail_;
    std::vector<Ready> pending_;
    Microsoft::WRL::ComPtr<ICoreWebView2EnvironmentOptions4> environment_options_;
    Microsoft::WRL::ComPtr<ICoreWebView2CustomSchemeRegistration> scheme_registration_;
    Microsoft::WRL::ComPtr<ICoreWebView2Environment> environment_;
};

inline EnvironmentHost& environment_host() {
    // 进程级单例故意不析构：环境与浏览器进程随进程退出由系统回收，
    // 同时避免静态析构顺序问题（COM 对象晚于 CRT 析构）。
    static EnvironmentHost* host = new EnvironmentHost();
    return *host;
}

}  // namespace fns::kernel::win32_detail
