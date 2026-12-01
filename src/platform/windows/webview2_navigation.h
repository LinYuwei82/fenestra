#pragma once

#include <string_view>

#include "fns/kernel/url_policy.h"

namespace fns::kernel::win32_detail {

// WebView2 把 HTTP 404 主文档导航报告为 NavigationCompleted.IsSuccess=false，
// 但资源层已回退到站点自己的 404 页并完成渲染，应视为加载成功。
inline bool effective_navigation_success(bool is_success, bool document_used_404) noexcept {
    return is_success || document_used_404;
}

// target="_blank" / window.open 的目标处理：外链交给系统浏览器，其余拦截。
enum class NewWindowAction {
    OpenInSystemBrowser,
    Block,
};

inline NewWindowAction new_window_action(std::string_view url) noexcept {
    return should_open_in_system_browser(url) ? NewWindowAction::OpenInSystemBrowser
                                              : NewWindowAction::Block;
}

}  // namespace fns::kernel::win32_detail
