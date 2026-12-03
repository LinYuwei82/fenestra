#pragma once

// WebView2 用户数据目录解析：默认按应用隔离到 %LOCALAPPDATA%\<app-id>\WebView2。
// 这里只做纯字符串/路径运算，不依赖 Win32，便于三平台单元测试；
// Win32 侧用宽字符读取 %LOCALAPPDATA% 与配置覆盖值，避免经 string() 往返。

#include <cstddef>
#include <filesystem>
#include <string>
#include <string_view>

namespace fns::kernel::win32_detail {

// 应用标识合法化：仅保留 ASCII 字母、数字与 . _ -，其余字符折叠为单个 '_'；
// 去掉首尾 '_' / '.'，空串回退 "fenestra"，并避开 Windows 保留设备名。
inline std::string sanitize_app_id(std::string_view app_id) {
    std::string out;
    out.reserve(app_id.size());
    bool pending_underscore = false;
    for (const char ch : app_id) {
        const unsigned char c = static_cast<unsigned char>(ch);
        const bool allowed = (c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') ||
                             (c >= '0' && c <= '9') || c == '.' || c == '_' || c == '-';
        if (allowed) {
            out.push_back(static_cast<char>(c));
            pending_underscore = false;
        } else if (!pending_underscore) {
            out.push_back('_');
            pending_underscore = true;
        }
    }

    // Windows 目录名不能以点结尾；首尾的 '_' / '.' 也没有信息量。
    std::size_t begin = 0;
    while (begin < out.size() && (out[begin] == '_' || out[begin] == '.')) {
        ++begin;
    }
    std::size_t end = out.size();
    while (end > begin && (out[end - 1] == '_' || out[end - 1] == '.')) {
        --end;
    }
    out = out.substr(begin, end - begin);

    // 目录名过长会放大 MAX_PATH 风险；截断后再次去掉尾部保留字符。
    constexpr std::size_t kMaxAppIdLength = 64;
    if (out.size() > kMaxAppIdLength) {
        out.resize(kMaxAppIdLength);
        while (!out.empty() && (out.back() == '_' || out.back() == '.')) {
            out.pop_back();
        }
    }
    if (out.empty()) {
        return "fenestra";
    }

    std::string lower;
    lower.reserve(out.size());
    for (const char ch : out) {
        lower.push_back(ch >= 'A' && ch <= 'Z' ? static_cast<char>(ch + ('a' - 'A')) : ch);
    }
    static constexpr std::string_view kReserved[] = {
        "con",  "prn",  "aux",  "nul",  "com1", "com2", "com3", "com4", "com5", "com6", "com7",
        "com8", "com9", "lpt1", "lpt2", "lpt3", "lpt4", "lpt5", "lpt6", "lpt7", "lpt8", "lpt9"};
    for (const std::string_view reserved : kReserved) {
        if (lower == reserved) {
            out.insert(out.begin(), '_');
            break;
        }
    }
    return out;
}

// 解析用户数据目录：override 为空时 root/<sanitized app-id>/WebView2；
// 相对 override 相对 root 解析；绝对 override 原样使用。
inline std::filesystem::path resolve_webview_user_data_dir(
    std::string_view app_id, const std::filesystem::path& override_path,
    const std::filesystem::path& app_data_root) {
    if (!override_path.empty()) {
        return override_path.is_absolute() ? override_path : app_data_root / override_path;
    }
    return app_data_root / sanitize_app_id(app_id) / L"WebView2";
}

}  // namespace fns::kernel::win32_detail
