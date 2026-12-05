#include "fns/kernel/system.h"

#include <algorithm>
#include <chrono>
#include <cstdlib>
#include <string>
#include <string_view>
#include <thread>
#include <utility>

#if defined(_WIN32)
#define WIN32_LEAN_AND_MEAN
#define NOMINMAX
#include <windows.h>
#elif defined(__APPLE__)
// work area（visibleFrame）需要 AppKit；枚举实现走 ObjC++ TU，本 TU 只留声明。
namespace fns::kernel::macos_detail {
std::vector<MonitorInfo> list_monitors_native();
}
#elif defined(__linux__) && !defined(FNS_NO_X11)
// XRandR 枚举走 X 连接（Xwayland 下同样可用）；构建期缺 x11/xrandr
// 开发库时定义 FNS_NO_X11，回退为空列表。
// Xlib 纪律（本仓 CI 真实教训）：本 TU 不得包含 fns/kernel/status.h——
// Xlib 的 `#define Status int` 会污染其后的一切；如需 status.h，收口序＝
// status.h 先 → Xlib → Xutil 吃守卫 → #undef Status（见记忆卡）。
#include <X11/Xatom.h>
#include <X11/Xlib.h>
#include <X11/extensions/Xrandr.h>
#else
#include <clocale>
#endif

namespace fns::kernel {
namespace {

char lower_ascii(char c) noexcept {
    return c >= 'A' && c <= 'Z' ? static_cast<char>(c - 'A' + 'a') : c;
}

bool starts_with_ignore_case(std::string_view text, std::string_view prefix) noexcept {
    if (text.size() < prefix.size()) {
        return false;
    }
    for (std::size_t i = 0; i < prefix.size(); ++i) {
        if (lower_ascii(text[i]) != lower_ascii(prefix[i])) {
            return false;
        }
    }
    return true;
}

int hex_value(char c) noexcept {
    if (c >= '0' && c <= '9') {
        return c - '0';
    }
    if (c >= 'a' && c <= 'f') {
        return c - 'a' + 10;
    }
    if (c >= 'A' && c <= 'F') {
        return c - 'A' + 10;
    }
    return -1;
}

// 百分号解码；非法转义按原样保留。
std::string percent_decode(std::string_view text) {
    std::string out;
    out.reserve(text.size());
    for (std::size_t i = 0; i < text.size(); ++i) {
        if (text[i] == '%' && i + 2 < text.size()) {
            const int high = hex_value(text[i + 1]);
            const int low = hex_value(text[i + 2]);
            if (high >= 0 && low >= 0) {
                out.push_back(static_cast<char>((high << 4) | low));
                i += 2;
                continue;
            }
        }
        if (text[i] == '+') {
            out.push_back(' ');
            continue;
        }
        out.push_back(text[i]);
    }
    return out;
}

std::string read_locale() {
#if defined(_WIN32)
    wchar_t buffer[LOCALE_NAME_MAX_LENGTH] = {};
    if (GetUserDefaultLocaleName(buffer, LOCALE_NAME_MAX_LENGTH) <= 0) {
        return "en";
    }
    const int size = WideCharToMultiByte(CP_UTF8, 0, buffer, -1, nullptr, 0, nullptr, nullptr);
    if (size <= 1) {
        return "en";
    }
    std::string utf8(static_cast<std::size_t>(size - 1), '\0');
    WideCharToMultiByte(CP_UTF8, 0, buffer, -1, utf8.data(), size - 1, nullptr, nullptr);
    return utf8;
#else
    const char* current = std::setlocale(LC_ALL, "");
    return current != nullptr ? std::string(current) : std::string("en");
#endif
}

bool read_dark_theme() {
#if defined(_WIN32)
    HKEY key = nullptr;
    if (RegOpenKeyExW(HKEY_CURRENT_USER,
                      L"Software\\Microsoft\\Windows\\CurrentVersion\\Themes\\Personalize", 0,
                      KEY_READ, &key) != ERROR_SUCCESS) {
        return false;
    }
    DWORD value = 1;
    DWORD size = static_cast<DWORD>(sizeof(value));
    DWORD type = 0;
    const LONG status = RegQueryValueExW(key, L"AppsUseLightTheme", nullptr, &type,
                                         reinterpret_cast<BYTE*>(&value), &size);
    RegCloseKey(key);
    return status == ERROR_SUCCESS && type == REG_DWORD && value == 0;
#else
    const char* theme = std::getenv("GTK_THEME");
    if (theme != nullptr) {
        return std::string_view(theme).find("dark") != std::string_view::npos;
    }
    return false;
#endif
}

#if defined(_WIN32)
BOOL CALLBACK collect_monitor(HMONITOR monitor, HDC, LPRECT, LPARAM data) {
    auto* monitors = reinterpret_cast<std::vector<MonitorInfo>*>(data);
    MONITORINFO info{};
    info.cbSize = sizeof(info);
    if (GetMonitorInfoW(monitor, &info) != FALSE) {
        const RECT& area = info.rcMonitor;
        // work area＝rcWork（GetMonitorInfo 提供的每显示器工作区，扣除任务栏；
        // 比 SPI_GETWORKAREA 只答主屏更准，主屏两者一致）。
        const RECT& work = info.rcWork;
        monitors->push_back(MonitorInfo{
            static_cast<int>(area.left), static_cast<int>(area.top),
            static_cast<int>(area.right - area.left), static_cast<int>(area.bottom - area.top),
            (info.dwFlags & MONITORINFOF_PRIMARY) != 0, static_cast<int>(work.left),
            static_cast<int>(work.top), static_cast<int>(work.right - work.left),
            static_cast<int>(work.bottom - work.top)});
    }
    return TRUE;
}
#endif

#if defined(__linux__) && !defined(FNS_NO_X11)
// _NET_WORKAREA（EWMH 根窗口属性，CARDINAL×4n，虚拟桌面物理像素，按 screen
// 序号分组）：写入方是 WM，部分 WM（无 WM 会话、Xvfb、老式非 EWMH WM）缺省
// → 保持 work 字段为 0，调用方回落全屏几何（如实，不猜）。screen 序号与
// XRandR CRTC 枚举顺序没有规范保证一一对应，因此只在条目数恰与显示器数
// 一致、或全局仅一组（多数单屏 WM）时采信，且逐项与 CRTC 几何求交兜底。
void fill_net_workarea(Display* display, std::vector<MonitorInfo>& monitors) {
    if (monitors.empty() || display == nullptr) {
        return;
    }
    Atom actual_type = 0;
    int actual_format = 0;
    unsigned long nitems = 0;
    unsigned long bytes_after = 0;
    unsigned char* data = nullptr;
    const Atom property = XInternAtom(display, "_NET_WORKAREA", False);
    const int status =
        XGetWindowProperty(display, DefaultRootWindow(display), property, 0, 4096, False,
                           XA_CARDINAL, &actual_type, &actual_format, &nitems, &bytes_after, &data);
    if (status != Success || data == nullptr || actual_format != 32 || nitems % 4 != 0) {
        if (data != nullptr) {
            XFree(data);
        }
        return;
    }
    const long* values = reinterpret_cast<const long*>(data);
    const std::size_t groups = nitems / 4;
    if (groups != 1 && groups != monitors.size()) {
        XFree(data);
        return;
    }
    for (std::size_t i = 0; i < monitors.size(); ++i) {
        const std::size_t group = groups == 1 ? 0 : i;
        const MonitorInfo full = monitors[i];
        const int wx = static_cast<int>(values[group * 4 + 0]);
        const int wy = static_cast<int>(values[group * 4 + 1]);
        const int ww = static_cast<int>(values[group * 4 + 2]);
        const int wh = static_cast<int>(values[group * 4 + 3]);
        if (ww <= 0 || wh <= 0) {
            continue;
        }
        // 与全屏几何求交兜底：WM 给出越界值时不放大 work area。
        const int left = wx > full.x ? wx : full.x;
        const int top = wy > full.y ? wy : full.y;
        const int right = wx + ww < full.x + full.width ? wx + ww : full.x + full.width;
        const int bottom = wy + wh < full.y + full.height ? wy + wh : full.y + full.height;
        if (right - left > 0 && bottom - top > 0) {
            MonitorInfo& monitor = monitors[i];
            monitor.work_x = left;
            monitor.work_y = top;
            monitor.work_width = right - left;
            monitor.work_height = bottom - top;
        }
    }
    XFree(data);
}
#endif

}  // namespace

std::string_view platform_name() noexcept {
#if defined(_WIN32)
    return "windows";
#elif defined(__APPLE__)
    return "macos";
#elif defined(__linux__)
    return "linux";
#else
    return "unknown";
#endif
}

SystemSnapshot system_snapshot() {
    SystemSnapshot snapshot;
    snapshot.dark_theme = read_dark_theme();
    snapshot.locale = read_locale();
    return snapshot;
}

std::vector<MonitorInfo> list_monitors() {
#if defined(_WIN32)
    std::vector<MonitorInfo> monitors;
    EnumDisplayMonitors(nullptr, nullptr, collect_monitor, reinterpret_cast<LPARAM>(&monitors));
    std::stable_partition(monitors.begin(), monitors.end(),
                          [](const MonitorInfo& monitor) { return monitor.primary; });
    if (monitors.empty()) {
        // 无物理显示器（远程会话/无头环境）时退回虚拟桌面度量；work area 取
        // SPI_GETWORKAREA（主屏工作区，物理像素）。
        const int width = GetSystemMetrics(SM_CXSCREEN);
        const int height = GetSystemMetrics(SM_CYSCREEN);
        if (width > 0 && height > 0) {
            RECT work{};
            const BOOL has_work = SystemParametersInfoW(SPI_GETWORKAREA, 0, &work, 0) != FALSE &&
                                  work.right > work.left && work.bottom > work.top;
            monitors.push_back(
                MonitorInfo{0, 0, width, height, true, has_work ? static_cast<int>(work.left) : 0,
                            has_work ? static_cast<int>(work.top) : 0,
                            has_work ? static_cast<int>(work.right - work.left) : 0,
                            has_work ? static_cast<int>(work.bottom - work.top) : 0});
        }
    }
    return monitors;
#elif defined(__APPLE__)
    // mac 显示器枚举需要 AppKit（work area＝visibleFrame，物理像素换算），
    // 实现拆到 ObjC++ TU src/kernel/system_monitors_macos.mm（CMake 在 APPLE
    // 下把它并入 fns_kernel）。
    return macos_detail::list_monitors_native();
#elif defined(__linux__) && !defined(FNS_NO_X11)
    // 每个 CRTC 对应一台物理显示器（多输出克隆共享 CRTC，天然去重）；
    // 主屏判定：CRTC 携带的输出包含根窗口的 primary output。
    Display* display = XOpenDisplay(nullptr);
    if (display == nullptr) {
        return {};
    }
    Window root = DefaultRootWindow(display);
    int event_base = 0;
    int error_base = 0;
    if (!XRRQueryExtension(display, &event_base, &error_base)) {
        XCloseDisplay(display);
        return {};
    }
    XRRScreenResources* resources = XRRGetScreenResourcesCurrent(display, root);
    if (resources == nullptr) {
        XCloseDisplay(display);
        return {};
    }
    const RROutput primary_output = XRRGetOutputPrimary(display, root);
    std::vector<MonitorInfo> monitors;
    for (int i = 0; i < resources->ncrtc; ++i) {
        XRRCrtcInfo* crtc = XRRGetCrtcInfo(display, resources, resources->crtcs[i]);
        if (crtc == nullptr) {
            continue;
        }
        if (crtc->mode != None && crtc->width > 0 && crtc->height > 0) {
            bool primary = false;
            for (int o = 0; o < crtc->noutput && !primary; ++o) {
                primary = crtc->outputs[o] == primary_output;
            }
            monitors.push_back(MonitorInfo{crtc->x, crtc->y, static_cast<int>(crtc->width),
                                           static_cast<int>(crtc->height), primary});
        }
        XRRFreeCrtcInfo(crtc);
    }
    // work area：趁连接在手读 _NET_WORKAREA（缺失保持 0，回落全屏几何）。
    fill_net_workarea(display, monitors);
    XRRFreeScreenResources(resources);
    XCloseDisplay(display);
    std::stable_partition(monitors.begin(), monitors.end(),
                          [](const MonitorInfo& monitor) { return monitor.primary; });
    return monitors;
#else
    // 平台暂未接入原生枚举，返回空列表由调用方回退。
    return {};
#endif
}

std::optional<DeepLink> parse_deep_link(std::string_view url, std::string_view scheme) {
    if (scheme.empty()) {
        return std::nullopt;
    }
    std::string prefix(scheme);
    prefix += "://";
    if (!starts_with_ignore_case(url, prefix)) {
        return std::nullopt;
    }

    const std::string_view rest = url.substr(prefix.size());
    const std::size_t query_start = rest.find('?');
    const std::string_view before_query = rest.substr(0, query_start);
    const std::string_view action = before_query.substr(0, before_query.find('/'));
    if (action.empty()) {
        return std::nullopt;
    }

    DeepLink link;
    link.action = percent_decode(action);
    if (link.action.empty()) {
        return std::nullopt;
    }
    if (query_start == std::string_view::npos) {
        return link;
    }

    std::string_view query = rest.substr(query_start + 1);
    while (!query.empty()) {
        const std::size_t ampersand = query.find('&');
        const std::string_view pair = query.substr(0, ampersand);
        query =
            ampersand == std::string_view::npos ? std::string_view{} : query.substr(ampersand + 1);
        if (pair.empty()) {
            continue;
        }
        const std::size_t equals = pair.find('=');
        const std::string_view key = pair.substr(0, equals);
        const std::string_view value =
            equals == std::string_view::npos ? std::string_view{} : pair.substr(equals + 1);
        if (!key.empty()) {
            link.params[percent_decode(key)] = percent_decode(value);
        }
    }
    return link;
}

std::optional<std::string> deep_link_from_arguments(const std::vector<std::string>& args,
                                                    std::string_view scheme) {
    if (scheme.empty()) {
        return std::nullopt;
    }
    for (const std::string& arg : args) {
        std::string_view candidate(arg);
        // 注册表 / desktop 文件展开命令时可能把 URL 整体加引号。
        if (candidate.size() >= 2 && candidate.front() == '"' && candidate.back() == '"') {
            candidate = candidate.substr(1, candidate.size() - 2);
        }
        if (parse_deep_link(candidate, scheme).has_value()) {
            return std::string(candidate);
        }
    }
    return std::nullopt;
}

class SystemWatcher::Impl {
   public:
    Impl(std::function<void(const SystemSnapshot&)> on_change, unsigned interval_ms,
         Sampler sampler)
        : on_change_(std::move(on_change)),
          sampler_(sampler ? std::move(sampler) : Sampler(&system_snapshot)),
          interval_ms_(interval_ms == 0 ? 1000u : interval_ms),
          thread_([this](std::stop_token token) { run(token); }) {}

    ~Impl() { stop(); }

    void stop() {
        if (thread_.joinable()) {
            thread_.request_stop();
            thread_.join();
        }
    }

   private:
    void run(std::stop_token token) {
        SystemSnapshot previous = sampler_();
        while (!token.stop_requested()) {
            std::this_thread::sleep_for(std::chrono::milliseconds(interval_ms_));
            if (token.stop_requested()) {
                return;
            }
            SystemSnapshot current = sampler_();
            if (current.dark_theme == previous.dark_theme && current.locale == previous.locale &&
                current.accessibility == previous.accessibility) {
                continue;
            }
            previous = std::move(current);
            if (on_change_) {
                on_change_(previous);
            }
        }
    }

    std::function<void(const SystemSnapshot&)> on_change_;
    Sampler sampler_;
    unsigned interval_ms_;
    std::jthread thread_;
};

SystemWatcher::SystemWatcher(std::function<void(const SystemSnapshot&)> on_change,
                             unsigned interval_ms, Sampler sampler)
    : impl_(std::make_unique<Impl>(std::move(on_change), interval_ms, std::move(sampler))) {}

SystemWatcher::~SystemWatcher() = default;

void SystemWatcher::stop() {
    if (impl_) {
        impl_->stop();
    }
}

}  // namespace fns::kernel
