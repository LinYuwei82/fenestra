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

#include <WebView2.h>
#include <WebView2EnvironmentOptions.h>
#include <wrl/client.h>
#include <wrl/implements.h>

#include <filesystem>
#include <functional>
#include <string>
#include <utility>
#include <vector>

namespace fns::kernel::win32_detail {

class EnvironmentHost {
   public:
    using Ready = std::function<void(ICoreWebView2Environment*)>;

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
                    finish(SUCCEEDED(result) && environment != nullptr ? environment : nullptr);
                    return S_OK;
                })
                .Get());
        if (FAILED(hr)) {
            finish(nullptr);
        }
    }

    void finish(ICoreWebView2Environment* environment) {
        if (state_ != State::Creating) {
            // 同步失败与异步回调可能先后到达，只处理一次。
            return;
        }
        if (environment != nullptr) {
            environment_ = environment;
            state_ = State::Ready;
        } else {
            state_ = State::Failed;
        }
        std::vector<Ready> waiters = std::move(pending_);
        pending_.clear();
        for (auto& waiter : waiters) {
            waiter(environment_ != nullptr ? environment_.Get() : nullptr);
        }
    }

    State state_ = State::Idle;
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
