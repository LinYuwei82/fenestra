#pragma once

#include <windows.h>

#include <WebView2.h>

namespace fns::kernel {
class AssetProvider;
}

namespace fns::kernel::win32_detail {

// 为 WebView2 挂接 app:// 资源拦截：注册过滤器并把请求转给 provider。
// provider 的生命周期必须长于 WebView；environment 用于构造 WebResourceResponse。
bool attach_asset_interceptor(ICoreWebView2* webview, ICoreWebView2Environment* environment,
                              const AssetProvider& provider, EventRegistrationToken& token);

}  // namespace fns::kernel::win32_detail
