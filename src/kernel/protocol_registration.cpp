#include "fns/kernel/protocol_registration.h"

#include <cstdlib>
#include <filesystem>
#include <fstream>
#include <string>
#include <string_view>
#include <system_error>
#include <utility>
#include <vector>

#if defined(_WIN32)
#define WIN32_LEAN_AND_MEAN
#define NOMINMAX
#include <windows.h>
#endif

namespace fns::kernel {
namespace {

bool has_control_character(std::string_view text) noexcept {
    for (const char c : text) {
        if (static_cast<unsigned char>(c) < 0x20) {
            return true;
        }
    }
    return false;
}

bool is_alpha(char c) noexcept { return (c >= 'A' && c <= 'Z') || (c >= 'a' && c <= 'z'); }

bool is_scheme_character(char c) noexcept {
    return is_alpha(c) || (c >= '0' && c <= '9') || c == '+' || c == '-' || c == '.';
}

bool is_valid_scheme(std::string_view scheme) noexcept {
    if (scheme.size() < 2 || scheme.size() > 64 || !is_alpha(scheme.front())) {
        return false;
    }
    for (const char c : scheme) {
        if (!is_scheme_character(c)) {
            return false;
        }
    }
    return true;
}

std::string xml_escape(std::string_view text) {
    std::string out;
    out.reserve(text.size());
    for (const char c : text) {
        switch (c) {
            case '&':
                out += "&amp;";
                break;
            case '<':
                out += "&lt;";
                break;
            case '>':
                out += "&gt;";
                break;
            default:
                out.push_back(c);
                break;
        }
    }
    return out;
}

std::string replace_placeholder(std::string_view command, std::string_view replacement) {
    std::string out;
    out.reserve(command.size());
    std::size_t pos = 0;
    while (pos < command.size()) {
        const std::size_t found = command.find("%1", pos);
        if (found == std::string_view::npos) {
            out.append(command.substr(pos));
            break;
        }
        out.append(command.substr(pos, found - pos));
        out.append(replacement);
        pos = found + 2;
    }
    return out;
}

#if defined(_WIN32)
std::wstring to_wide(std::string_view text) {
    if (text.empty()) {
        return {};
    }
    const int size =
        MultiByteToWideChar(CP_UTF8, 0, text.data(), static_cast<int>(text.size()), nullptr, 0);
    if (size <= 0) {
        return {};
    }
    std::wstring wide(static_cast<std::size_t>(size), L'\0');
    MultiByteToWideChar(CP_UTF8, 0, text.data(), static_cast<int>(text.size()), wide.data(), size);
    return wide;
}

Status write_registry_value(const RegistryValue& entry) {
    const std::wstring path = to_wide("Software\\Classes\\" + entry.subkey);
    HKEY key = nullptr;
    if (RegCreateKeyExW(HKEY_CURRENT_USER, path.c_str(), 0, nullptr, 0, KEY_SET_VALUE, nullptr,
                        &key, nullptr) != ERROR_SUCCESS) {
        return Status::Failed;
    }
    const std::wstring name = to_wide(entry.name);
    const std::wstring value = to_wide(entry.value);
    const DWORD bytes = static_cast<DWORD>((value.size() + 1) * sizeof(wchar_t));
    const LONG result = RegSetValueExW(key, entry.name.empty() ? nullptr : name.c_str(), 0, REG_SZ,
                                       reinterpret_cast<const BYTE*>(value.c_str()), bytes);
    RegCloseKey(key);
    return result == ERROR_SUCCESS ? Status::Ok : Status::Failed;
}

Status delete_registry_tree(const std::string& subkey) {
    const std::wstring path = to_wide("Software\\Classes\\" + subkey);
    const LONG result = RegDeleteTreeW(HKEY_CURRENT_USER, path.c_str());
    return result == ERROR_SUCCESS || result == ERROR_FILE_NOT_FOUND ? Status::Ok : Status::Failed;
}
#endif

#if defined(__linux__)
std::filesystem::path linux_applications_dir() {
    if (const char* data_home = std::getenv("XDG_DATA_HOME");
        data_home != nullptr && *data_home != '\0') {
        return std::filesystem::path(data_home) / "applications";
    }
    if (const char* home = std::getenv("HOME"); home != nullptr && *home != '\0') {
        return std::filesystem::path(home) / ".local" / "share" / "applications";
    }
    return {};
}
#endif

}  // namespace

Status validate_protocol_registration(const ProtocolRegistration& registration) noexcept {
    if (!is_valid_scheme(registration.scheme)) {
        return Status::InvalidArgument;
    }
    if (registration.app_name.empty() || registration.app_name.size() > 128 ||
        has_control_character(registration.app_name)) {
        return Status::InvalidArgument;
    }
    if (registration.command.empty() || registration.command.size() > 2048 ||
        has_control_character(registration.command) ||
        registration.command.find("%1") == std::string::npos) {
        return Status::InvalidArgument;
    }
    return Status::Ok;
}

ProtocolPlan plan_protocol_registration(const ProtocolRegistration& registration) {
    ProtocolPlan plan;

    plan.windows.push_back({registration.scheme, "", "URL:" + registration.app_name});
    plan.windows.push_back({registration.scheme, "URL Protocol", ""});
    plan.windows.push_back(
        {registration.scheme + "\\shell\\open\\command", "", registration.command});

    plan.macos_plist =
        "<key>CFBundleURLTypes</key>\n"
        "<array>\n"
        "  <dict>\n"
        "    <key>CFBundleURLName</key>\n"
        "    <string>" +
        xml_escape(registration.app_name) +
        "</string>\n"
        "    <key>CFBundleURLSchemes</key>\n"
        "    <array>\n"
        "      <string>" +
        xml_escape(registration.scheme) +
        "</string>\n"
        "    </array>\n"
        "  </dict>\n"
        "</array>\n";

    plan.linux_desktop_file = registration.scheme + "-handler.desktop";
    plan.linux_desktop_entry =
        "[Desktop Entry]\n"
        "Type=Application\n"
        "Name=" +
        registration.app_name + "\nExec=" + replace_placeholder(registration.command, "%u") +
        "\nMimeType=x-scheme-handler/" + registration.scheme +
        ";\nTerminal=false\nNoDisplay=true\n";
    plan.linux_commands.push_back("xdg-mime default " + plan.linux_desktop_file +
                                  " x-scheme-handler/" + registration.scheme);
    return plan;
}

Result<ProtocolResult> register_protocol(const ProtocolRegistration& registration, bool dry_run) {
    if (validate_protocol_registration(registration) != Status::Ok) {
        return std::unexpected(Status::InvalidArgument);
    }

    ProtocolResult result;
    result.plan = plan_protocol_registration(registration);
    if (dry_run) {
        return result;
    }

#if defined(_WIN32)
    for (const RegistryValue& entry : result.plan.windows) {
        if (write_registry_value(entry) != Status::Ok) {
            return std::unexpected(Status::Failed);
        }
    }
    result.applied = true;
    return result;
#elif defined(__linux__)
    const std::filesystem::path directory = linux_applications_dir();
    if (directory.empty()) {
        return std::unexpected(Status::Failed);
    }
    std::error_code code;
    std::filesystem::create_directories(directory, code);
    if (code) {
        return std::unexpected(Status::Failed);
    }
    const std::filesystem::path desktop_file = directory / result.plan.linux_desktop_file;
    {
        std::ofstream out(desktop_file, std::ios::binary);
        if (!out) {
            return std::unexpected(Status::Failed);
        }
        out << result.plan.linux_desktop_entry;
        if (!out) {
            return std::unexpected(Status::Failed);
        }
    }
    for (const std::string& command : result.plan.linux_commands) {
        if (std::system(command.c_str()) != 0) {
            return std::unexpected(Status::Failed);
        }
    }
    result.applied = true;
    return result;
#else
    // macOS 需要在应用包 Info.plist 中声明 CFBundleURLTypes，运行期无法安全改写。
    return std::unexpected(Status::NotSupported);
#endif
}

Result<ProtocolResult> unregister_protocol(const ProtocolRegistration& registration, bool dry_run) {
    if (validate_protocol_registration(registration) != Status::Ok) {
        return std::unexpected(Status::InvalidArgument);
    }

    ProtocolResult result;
    result.plan = plan_protocol_registration(registration);
    if (dry_run) {
        return result;
    }

#if defined(_WIN32)
    if (delete_registry_tree(registration.scheme) != Status::Ok) {
        return std::unexpected(Status::Failed);
    }
    result.applied = true;
    return result;
#elif defined(__linux__)
    const std::filesystem::path directory = linux_applications_dir();
    if (directory.empty()) {
        return std::unexpected(Status::Failed);
    }
    std::error_code code;
    std::filesystem::remove(directory / result.plan.linux_desktop_file, code);
    if (code) {
        return std::unexpected(Status::Failed);
    }
    result.applied = true;
    return result;
#else
    return std::unexpected(Status::NotSupported);
#endif
}

}  // namespace fns::kernel
