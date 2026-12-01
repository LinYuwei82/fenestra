#pragma once

#include <windows.h>

#include <WebView2.h>

#include <functional>
#include <string_view>

namespace fns::kernel {
class AssetProvider;
}

namespace fns::kernel::win32_detail {

// 主文档回退到 404 页面时回调请求 URI，供导航完成事件把 HTTP 404 视为成功。
using DocumentFallbackCallback = std::function<void(std::string_view uri)>;

// 为 WebView2 挂接 app:// 资源拦截：注册过滤器并把请求转给 provider。
// provider 的生命周期必须长于 WebView；environment 用于构造 WebResourceResponse。
bool attach_asset_interceptor(ICoreWebView2* webview, ICoreWebView2Environment* environment,
                              const AssetProvider& provider, EventRegistrationToken& token,
                              DocumentFallbackCallback on_document_404 = {});

}  // namespace fns::kernel::win32_detail
