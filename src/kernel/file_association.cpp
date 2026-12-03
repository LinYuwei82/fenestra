#include "fns/kernel/file_association.h"

#include "fns/kernel/platform.h"

#include <algorithm>
#include <mutex>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

#if defined(_WIN32)
#define WIN32_LEAN_AND_MEAN
#define NOMINMAX
#include <windows.h>
// clang-format off：shellapi.h 依赖 windows.h 先行，不能按字母序提前。
#include <shellapi.h>
// clang-format on
#if defined(_MSC_VER)
#pragma comment(lib, "shell32.lib")
#endif
#endif

namespace fns::kernel {
namespace {

bool is_token_character(char c) noexcept {
    const auto raw = static_cast<unsigned char>(c);
    if (raw <= 0x20 || raw >= 0x7F) {
        return false;
    }
    switch (c) {
        case '\\':
        case '/':
        case ':':
        case '*':
        case '?':
        case '"':
        case '<':
        case '>':
        case '|':
            return false;
        default:
            return true;
    }
}

bool has_control_character(std::string_view text) noexcept {
    for (const char c : text) {
        if (static_cast<unsigned char>(c) < 0x20) {
            return true;
        }
    }
    return false;
}

#if defined(_WIN32)
// UTF-8 → UTF-16，注册表宽字符 API 的入参桥接。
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

// UTF-16 → UTF-8：宽字符命令行参数转回框架统一编码。
std::string from_wide(std::wstring_view text) {
    if (text.empty()) {
        return {};
    }
    const int size = WideCharToMultiByte(CP_UTF8, 0, text.data(), static_cast<int>(text.size()),
                                         nullptr, 0, nullptr, nullptr);
    if (size <= 0) {
        return {};
    }
    std::string utf8(static_cast<std::size_t>(size), '\0');
    WideCharToMultiByte(CP_UTF8, 0, text.data(), static_cast<int>(text.size()), utf8.data(), size,
                        nullptr, nullptr);
    return utf8;
}

// Windows 文件关联统一写入当前用户配置单元（HKCU），无需管理员权限。
std::wstring classes_key(const std::string& subkey) {
    return to_wide("Software\\Classes\\" + subkey);
}

Status write_registry_value(const RegistryValue& entry) {
    const std::wstring path = classes_key(entry.subkey);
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
    const std::wstring path = classes_key(subkey);
    const LONG result = RegDeleteTreeW(HKEY_CURRENT_USER, path.c_str());
    // 键不存在视为成功，保证注销幂等。
    return result == ERROR_SUCCESS || result == ERROR_FILE_NOT_FOUND ? Status::Ok : Status::Failed;
}
#endif

// 进程内已声明注册的文件关联扩展名登记表（带前导点、注册先后稳定序）。
// 单进程单实例作用域，供 Runtime 派生"可打开扩展名"（§10.2）。
std::mutex g_ext_mutex;
std::vector<std::string> g_registered_extensions;

void note_registered(std::string extension) {
    std::lock_guard<std::mutex> lock(g_ext_mutex);
    if (std::find(g_registered_extensions.begin(), g_registered_extensions.end(), extension) ==
        g_registered_extensions.end()) {
        g_registered_extensions.push_back(std::move(extension));
    }
}

void note_unregistered(const std::string& extension) {
    std::lock_guard<std::mutex> lock(g_ext_mutex);
    std::erase(g_registered_extensions, extension);
}

}  // namespace

Status validate_file_association(const FileAssociation& association) noexcept {
    if (association.extension.size() < 2 || association.extension.size() > 32 ||
        association.extension.front() != '.') {
        return Status::InvalidArgument;
    }
    for (std::size_t i = 1; i < association.extension.size(); ++i) {
        const char c = association.extension[i];
        if (c == '.' || !is_token_character(c)) {
            return Status::InvalidArgument;
        }
    }

    if (association.prog_id.empty() || association.prog_id.size() > 128 ||
        association.prog_id.find('.') == std::string::npos) {
        return Status::InvalidArgument;
    }
    for (const char c : association.prog_id) {
        const bool alnum =
            (c >= 'A' && c <= 'Z') || (c >= 'a' && c <= 'z') || (c >= '0' && c <= '9');
        if (!alnum && c != '.' && c != '_' && c != '-') {
            return Status::InvalidArgument;
        }
    }

    if (association.description.empty() || association.description.size() > 512 ||
        has_control_character(association.description)) {
        return Status::InvalidArgument;
    }
    if (association.command.empty() || has_control_character(association.command) ||
        association.command.find("%1") == std::string::npos) {
        return Status::InvalidArgument;
    }
    if (!association.icon.empty() && has_control_character(association.icon)) {
        return Status::InvalidArgument;
    }
    return Status::Ok;
}

std::vector<RegistryValue> plan_file_association(const FileAssociation& association) {
    std::vector<RegistryValue> plan;
    plan.push_back({association.extension, "", association.prog_id});
    plan.push_back({association.prog_id, "", association.description});
    if (!association.icon.empty()) {
        plan.push_back({association.prog_id + "\\DefaultIcon", "", association.icon});
    }
    plan.push_back({association.prog_id + "\\shell\\open\\command", "", association.command});
    return plan;
}

std::vector<std::string> plan_unregister_file_association(const FileAssociation& association) {
    return {association.prog_id, association.extension};
}

Result<AssociationResult> register_file_association(const FileAssociation& association,
                                                    bool dry_run) {
    if (validate_file_association(association) != Status::Ok) {
        return std::unexpected(Status::InvalidArgument);
    }

    AssociationResult result;
    result.writes = plan_file_association(association);
    if (dry_run) {
        note_registered(association.extension);
        return result;
    }

#if defined(_WIN32)
    for (const RegistryValue& entry : result.writes) {
        if (write_registry_value(entry) != Status::Ok) {
            return std::unexpected(Status::Failed);
        }
    }
    result.applied = true;
    note_registered(association.extension);
    return result;
#else
    // 非 Windows 平台暂不执行真实关联；调用方可用 dry_run 获取计划。
    return std::unexpected(Status::NotSupported);
#endif
}

Result<AssociationResult> unregister_file_association(const FileAssociation& association,
                                                      bool dry_run) {
    if (validate_file_association(association) != Status::Ok) {
        return std::unexpected(Status::InvalidArgument);
    }

    AssociationResult result;
    result.removals = plan_unregister_file_association(association);
    if (dry_run) {
        note_unregistered(association.extension);
        return result;
    }

#if defined(_WIN32)
    for (const std::string& subkey : result.removals) {
        if (delete_registry_tree(subkey) != Status::Ok) {
            return std::unexpected(Status::Failed);
        }
    }
    result.applied = true;
    note_unregistered(association.extension);
    return result;
#else
    return std::unexpected(Status::NotSupported);
#endif
}

std::vector<std::string> registered_file_extensions() {
    std::lock_guard<std::mutex> lock(g_ext_mutex);
    return g_registered_extensions;
}

std::vector<std::string> platform_command_line_args(int argc, char** argv) {
    std::vector<std::string> args;
#if defined(_WIN32)
    // Windows 标准 main 的 argv 是 ANSI 代码页（简中系统即 GBK），关联启动时
    // 中文文件名路径经它传递即损坏（狗粮 #25）。改从进程宽字符命令行取参，
    // CommandLineToArgvW 按 Windows 引用规则分词后逐个转回 UTF-8；
    // 解析失败时回退 ANSI argv（ASCII 路径仍可用）。
    int wide_argc = 0;
    LPWSTR* const wide_argv = CommandLineToArgvW(GetCommandLineW(), &wide_argc);
    if (wide_argv == nullptr) {
        for (int i = 0; i < argc && argv[i] != nullptr; ++i) {
            args.emplace_back(argv[i]);
        }
        return args;
    }
    for (int i = 0; i < wide_argc; ++i) {
        args.push_back(from_wide(wide_argv[i]));
    }
    LocalFree(wide_argv);
    (void)argc;
    (void)argv;
#else
    for (int i = 0; i < argc && argv[i] != nullptr; ++i) {
        args.emplace_back(argv[i]);
    }
#endif
    return args;
}

}  // namespace fns::kernel
