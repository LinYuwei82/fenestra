#pragma once

#include <functional>
#include <map>
#include <memory>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

#include "fns/kernel/accessibility.h"

namespace fns::kernel {

// 系统快照：主题、语言与辅助功能偏好。
// 主题变化通常由系统事件触发，这里用轮询收敛跨平台差异。
struct SystemSnapshot {
    bool dark_theme = false;
    std::string locale;
    AccessibilityPreferences accessibility;
};

// 平台名（windows / macos / linux / unknown）。
std::string_view platform_name() noexcept;

// 当前系统快照。
SystemSnapshot system_snapshot();

// 显示器几何信息（物理像素）。主屏排在首位。
// work_*＝工作区（扣除任务栏/菜单栏/Dock 的可放窗区域）；后端答不上时
// work_width/work_height 保持 0，调用方回落全屏几何（见 window_state.h
// work_area_of——X11 部分 WM 不写 _NET_WORKAREA，如实回落不硬造）。
struct MonitorInfo {
    int x = 0;
    int y = 0;
    int width = 0;
    int height = 0;
    bool primary = false;
    int work_x = 0;
    int work_y = 0;
    int work_width = 0;
    int work_height = 0;
};

// 枚举显示器；平台暂不支持时返回空列表。
std::vector<MonitorInfo> list_monitors();

// 深链接：fenestra://<action>[/<path>]?key=value
// 仅接受与 scheme 匹配的 URL；action 为空视为非法。
struct DeepLink {
    std::string action;
    std::map<std::string, std::string, std::less<>> params;
};

std::optional<DeepLink> parse_deep_link(std::string_view url, std::string_view scheme);

// 从命令行参数中提取首个匹配 scheme 的深链接 URL。
// Windows/Linux 的协议启动会把 URL 作为 argv 传入；参数被整体引号包裹时同样识别。
std::optional<std::string> deep_link_from_arguments(const std::vector<std::string>& args,
                                                    std::string_view scheme);

// 轮询系统快照并在主题或语言变化时回调；回调运行在轮询线程。
class SystemWatcher {
   public:
    using Sampler = std::function<SystemSnapshot()>;

    // sampler 为空时使用 system_snapshot；便于测试注入假数据。
    explicit SystemWatcher(std::function<void(const SystemSnapshot&)> on_change,
                           unsigned interval_ms = 1000, Sampler sampler = {});
    ~SystemWatcher();

    SystemWatcher(const SystemWatcher&) = delete;
    SystemWatcher& operator=(const SystemWatcher&) = delete;

    void stop();

   private:
    class Impl;
    std::unique_ptr<Impl> impl_;
};

}  // namespace fns::kernel
