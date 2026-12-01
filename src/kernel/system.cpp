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

bool same_accessibility(const AccessibilityPreferences& left,
                        const AccessibilityPreferences& right) noexcept {
    return left.supported == right.supported && left.screen_reader == right.screen_reader &&
           left.high_contrast == right.high_contrast &&
           left.reduce_motion == right.reduce_motion;
}

#if defined(_WIN32)
BOOL CALLBACK collect_monitor(HMONITOR monitor, HDC, LPRECT, LPARAM data) {
    auto* monitors = reinterpret_cast<std::vector<MonitorInfo>*>(data);
    MONITORINFO info{};
    info.cbSize = sizeof(info);
    if (GetMonitorInfoW(monitor, &info) != FALSE) {
        const RECT& area = info.rcMonitor;
        monitors->push_back(MonitorInfo{static_cast<int>(area.left), static_cast<int>(area.top),
                                        static_cast<int>(area.right - area.left),
                                        static_cast<int>(area.bottom - area.top),
                                        (info.dwFlags & MONITORINFOF_PRIMARY) != 0});
    }
    return TRUE;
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

SystemSnapshot system_snapshot() { return SystemSnapshot{read_dark_theme(), read_locale()}; }

std::vector<MonitorInfo> list_monitors() {
#if defined(_WIN32)
    std::vector<MonitorInfo> monitors;
    EnumDisplayMonitors(nullptr, nullptr, collect_monitor, reinterpret_cast<LPARAM>(&monitors));
    std::stable_partition(monitors.begin(), monitors.end(),
                          [](const MonitorInfo& monitor) { return monitor.primary; });
    if (monitors.empty()) {
        // 无物理显示器（远程会话/无头环境）时退回虚拟桌面度量。
        const int width = GetSystemMetrics(SM_CXSCREEN);
        const int height = GetSystemMetrics(SM_CYSCREEN);
        if (width > 0 && height > 0) {
            monitors.push_back(MonitorInfo{0, 0, width, height, true});
        }
    }
    return monitors;
#else
    // 其他平台暂未接入原生枚举，返回空列表由调用方回退。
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
                same_accessibility(current.accessibility, previous.accessibility)) {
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
