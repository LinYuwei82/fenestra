#pragma once

// Windows UI Automation 探针：从独立线程读取真实窗口与 WebView 的可访问名称。
// 只在 Windows 后端构建；调用前无需手动初始化 COM。
#include <string>
#include <string_view>
#include <vector>

namespace fns::examples::acceptance {

struct UiaProbeResult {
    bool ok = false;
    std::string error;
    std::string window_name;
    bool foreground = false;
    std::string document_name;
    bool webview_name_found = false;
    std::vector<std::string> sample_names;
};

// 查找当前进程的 FenestraWindow，读取窗口名并深度遍历子树，
// 确认 expected_webview_name 出现在可访问元素中。
UiaProbeResult probe_window(std::string_view expected_webview_name);

// 当前进程主窗口的激活状态；未找到窗口时 found 为 false。
struct MainWindowState {
    bool found = false;
    bool visible = false;
    bool iconic = false;
    bool foreground = false;
};

MainWindowState main_window_state();

}  // namespace fns::examples::acceptance
