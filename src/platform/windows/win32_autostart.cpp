#include "win32_autostart.h"

#include <cwchar>

#include "win32_util.h"

namespace fns::kernel::win32_detail {
namespace {

constexpr wchar_t kRunKeyPath[] = L"Software\\Microsoft\\Windows\\CurrentVersion\\Run";

// 本进程 exe 全路径（宽字符）。GetModuleFileNameW 返回 0＝失败；返回值
// 等于缓冲区容量＝截断（长路径），翻倍容量重试，最多几轮兜底。
std::wstring current_exe_path() {
    std::wstring buffer(260, L'\0');
    for (int attempt = 0; attempt < 8; ++attempt) {
        const DWORD written =
            GetModuleFileNameW(nullptr, buffer.data(), static_cast<DWORD>(buffer.size()));
        if (written == 0) {
            return {};
        }
        if (written < buffer.size()) {
            buffer.resize(written);
            return buffer;
        }
        buffer.resize(buffer.size() * 2);
    }
    return {};
}

// 从 Run 值数据提取可执行文件路径：带引号取首对引号内内容（框架写入形态），
// 不带引号取首个空白前的 token（含空格未加引号的路径无法无歧义切分，
// 这种数据本就非框架写入，按不匹配处理）。
std::wstring command_exe_path(std::wstring_view data) {
    if (!data.empty() && data.front() == L'"') {
        const std::size_t closing = data.find(L'"', 1);
        if (closing == std::wstring_view::npos) {
            return {};
        }
        return std::wstring(data.substr(1, closing - 1));
    }
    const std::size_t space = data.find(L' ');
    return std::wstring(space == std::wstring_view::npos ? data : data.substr(0, space));
}

}  // namespace

Status AutostartRegistry::set(bool enable, std::string_view extra_args) const {
    if (app_id_.empty()) {
        return Status::InvalidArgument;  // 未注入应用标识，值名无从谈起。
    }
    const std::wstring value_name = utf8_to_utf16(app_id_);
    if (!enable) {
        // 键路径不存在时 RegDeleteKeyValueW 同样回 ERROR_FILE_NOT_FOUND＝幂等
        // 删除成功（注销无残余，设计 §3.2 卸载判据）。
        const LONG result = RegDeleteKeyValueW(HKEY_CURRENT_USER, kRunKeyPath, value_name.c_str());
        return result == ERROR_SUCCESS || result == ERROR_FILE_NOT_FOUND ? Status::Ok
                                                                         : Status::Failed;
    }
    const std::wstring exe = current_exe_path();
    if (exe.empty()) {
        return Status::Failed;  // 拿不到自身路径不写半截命令，不假装成功。
    }
    // Run 值按「拉起命令行」语义拼接：exe 全路径加引号（可含空格/中文），
    // extra_args 原样附加（UTF-8 → UTF-16，宽路径零损坏）。
    std::wstring command = L"\"" + exe + L"\"";
    if (!extra_args.empty()) {
        command += L' ';
        command += utf8_to_utf16(extra_args);
    }
    HKEY key = nullptr;
    if (RegCreateKeyExW(HKEY_CURRENT_USER, kRunKeyPath, 0, nullptr, 0, KEY_SET_VALUE, nullptr, &key,
                        nullptr) != ERROR_SUCCESS) {
        return Status::Failed;
    }
    const DWORD bytes = static_cast<DWORD>((command.size() + 1) * sizeof(wchar_t));
    const LONG result = RegSetValueExW(key, value_name.c_str(), 0, REG_SZ,
                                       reinterpret_cast<const BYTE*>(command.c_str()), bytes);
    RegCloseKey(key);
    return result == ERROR_SUCCESS ? Status::Ok : Status::Failed;
}

std::optional<bool> AutostartRegistry::enabled() const {
    if (app_id_.empty()) {
        return std::nullopt;
    }
    const std::wstring value_name = utf8_to_utf16(app_id_);
    DWORD type = 0;
    DWORD bytes = 0;
    LONG result = RegGetValueW(HKEY_CURRENT_USER, kRunKeyPath, value_name.c_str(), RRF_RT_REG_SZ,
                               &type, nullptr, &bytes);
    if (result == ERROR_FILE_NOT_FOUND) {
        return false;  // 值不存在＝未自启（真状态，不含缓存）。
    }
    if (result != ERROR_SUCCESS || bytes == 0 || (bytes % sizeof(wchar_t)) != 0) {
        return std::nullopt;  // 键树异常/类型意外：答不上来，不猜。
    }
    std::wstring data(bytes / sizeof(wchar_t), L'\0');
    DWORD actual = bytes;
    result = RegGetValueW(HKEY_CURRENT_USER, kRunKeyPath, value_name.c_str(), RRF_RT_REG_SZ, &type,
                          data.data(), &actual);
    if (result != ERROR_SUCCESS) {
        return std::nullopt;
    }
    const std::size_t chars = actual / sizeof(wchar_t);
    if (chars > 0 && data[chars - 1] == L'\0') {
        data.resize(chars - 1);
    } else if (chars < data.size()) {
        data.resize(chars);
    }
    const std::wstring exe = current_exe_path();
    if (exe.empty()) {
        return std::nullopt;
    }
    // 大小写不敏感：NTFS 路径比对按文件系统语义。指向他 exe 如实报 false。
    return _wcsicmp(command_exe_path(data).c_str(), exe.c_str()) == 0;
}

}  // namespace fns::kernel::win32_detail
