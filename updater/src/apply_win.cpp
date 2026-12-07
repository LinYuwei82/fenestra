#if defined(_WIN32)

#include <algorithm>
#include <cctype>
#include <chrono>
#include <cstdio>
#include <cwctype>
#include <string>
#include <string_view>
#include <system_error>
#include <utility>

#define WIN32_LEAN_AND_MEAN
#define NOMINMAX
#include <windows.h>
#include <winver.h>

#include "apply_detail.h"

namespace fns::updater::detail {

std::wstring utf8_to_wide(std::string_view text) {
    if (text.empty()) {
        return {};
    }
    const int size =
        ::MultiByteToWideChar(CP_UTF8, 0, text.data(), static_cast<int>(text.size()), nullptr, 0);
    if (size <= 0) {
        return {};  // 非法 UTF-8 序列：交空串给调用方，由后续启动失败显形，不静默截断
    }
    std::wstring wide(static_cast<std::size_t>(size), L'\0');
    ::MultiByteToWideChar(CP_UTF8, 0, text.data(), static_cast<int>(text.size()), wide.data(),
                          size);
    return wide;
}

// MSVCRT 命令行引号规则，在宽字符域内完成（避免 ANSI 码页损伤非 ASCII 路径）：
// 不含空格/制表/引号的裸参数原样返回；否则包裹引号——引号前的连续反斜杠加倍，
// 内嵌引号前置一个反斜杠转义，串尾连续反斜杠加倍（否则收尾引号会被转义吃掉）。
std::wstring quote_windows_arg(std::wstring_view arg) {
    const bool bare = !arg.empty() && arg.find_first_of(L" \t\"") == std::wstring_view::npos;
    if (bare) {
        return std::wstring(arg);
    }
    std::wstring out = L"\"";
    std::size_t backslashes = 0;
    for (const wchar_t c : arg) {
        if (c == L'\\') {
            ++backslashes;
            continue;
        }
        if (c == L'"') {
            out.append(backslashes * 2 + 1, L'\\');
            out.push_back(L'"');
        } else {
            out.append(backslashes, L'\\');
            out.push_back(c);
        }
        backslashes = 0;
    }
    out.append(backslashes * 2, L'\\');
    out.push_back(L'"');
    return out;
}

std::expected<std::string, UpdateError> default_version_probe(const std::filesystem::path& exe) {
    const DWORD size = ::GetFileVersionInfoSizeW(exe.c_str(), nullptr);
    if (size == 0) {
        return std::unexpected(UpdateError::IoError);
    }
    std::string buffer(static_cast<std::size_t>(size), '\0');
    if (::GetFileVersionInfoW(exe.c_str(), 0, size, buffer.data()) == FALSE) {
        return std::unexpected(UpdateError::IoError);
    }
    VS_FIXEDFILEINFO* info = nullptr;
    UINT info_len = 0;
    if (::VerQueryValueW(buffer.data(), L"\\", reinterpret_cast<void**>(&info), &info_len) ==
            FALSE ||
        info == nullptr || info_len < sizeof(VS_FIXEDFILEINFO)) {
        return std::unexpected(UpdateError::IoError);
    }
    // FileVersion＝MS(major.minor)＋LS(patch.build)；build 段不参与判定。
    const DWORD ms = info->dwFileVersionMS;
    const DWORD ls = info->dwFileVersionLS;
    return std::to_string(HIWORD(ms)) + "." + std::to_string(LOWORD(ms)) + "." +
           std::to_string(HIWORD(ls));
}

std::expected<int, UpdateError> run_silent_installer(const std::filesystem::path& package,
                                                     std::string_view silent_args,
                                                     std::chrono::milliseconds wait_timeout) {
    // 执行前确定性拒绝：PE 字节为准。非 PE 一律 NotExecutable——杜绝「把包交给系统
    // 关联程序打开并返回 0」这种假成功；缓存名扩展不是合同项（下载落盘名由 URL 末段
    // 决定），非 .exe 只记 warn，不再误杀合法安装器。
    if (!is_pe_executable(package)) {
        return std::unexpected(UpdateError::NotExecutable);
    }
    std::wstring ext = package.extension().native();
    std::transform(ext.begin(), ext.end(), ext.begin(),
                   [](wchar_t c) { return static_cast<wchar_t>(std::towlower(c)); });
    if (ext != L".exe") {
        std::fprintf(stderr,
                     "fns_updater: warn: installer cache name lacks .exe extension "
                     "(PE bytes accepted): %s\n",
                     package.string().c_str());
    }

    std::wstring command_line = quote_windows_arg(package.native());
    if (!silent_args.empty()) {
        command_line += L' ';
        command_line += utf8_to_wide(silent_args);
    }
    STARTUPINFOW startup{};
    startup.cb = sizeof(startup);
    PROCESS_INFORMATION process{};
    if (::CreateProcessW(nullptr, command_line.data(), nullptr, nullptr, FALSE, 0, nullptr,
                         nullptr, &startup, &process) == FALSE) {
        // 193＝ERROR_BAD_EXE_FORMAT：字节判定过了但系统仍拒绝按映像启动，与上面同族归类。
        if (::GetLastError() == ERROR_BAD_EXE_FORMAT) {
            return std::unexpected(UpdateError::NotExecutable);
        }
        return std::unexpected(UpdateError::IoError);
    }
    ::CloseHandle(process.hThread);
    const DWORD wait_ms =
        wait_timeout.count() > 0
            ? static_cast<DWORD>(std::min<long long>(wait_timeout.count(), 0xFFFFFFFELL))
            : INFINITE;
    const DWORD waited = ::WaitForSingleObject(process.hProcess, wait_ms);
    DWORD exit_code = 0;
    const bool finished = waited == WAIT_OBJECT_0 &&
                          ::GetExitCodeProcess(process.hProcess, &exit_code) != FALSE &&
                          exit_code != STILL_ACTIVE;
    ::CloseHandle(process.hProcess);
    if (!finished) {
        return std::unexpected(UpdateError::IoError);
    }
    return static_cast<int>(exit_code);
}

}  // namespace fns::updater::detail

#endif  // defined(_WIN32)
