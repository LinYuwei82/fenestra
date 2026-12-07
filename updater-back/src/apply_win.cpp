#if defined(_WIN32)

#include <algorithm>
#include <cctype>
#include <chrono>
#include <cstdio>
#include <cwctype>
#include <string>
#include <system_error>
#include <utility>

#define WIN32_LEAN_AND_MEAN
#define NOMINMAX
#include <windows.h>
#include <winver.h>

#include "apply_detail.h"

namespace fns::updater_back::detail {

std::wstring utf8_to_wide(const std::string& text) {
    if (text.empty()) {
        return {};
    }
    const int size =
        ::MultiByteToWideChar(CP_UTF8, 0, text.data(), static_cast<int>(text.size()), nullptr, 0);
    std::wstring wide(static_cast<std::size_t>(size), L'\0');
    ::MultiByteToWideChar(CP_UTF8, 0, text.data(), static_cast<int>(text.size()), wide.data(),
                          size);
    return wide;
}

// MSVCRT 命令行引号规则（宽字符域内处理，避免 ANSI 码页损伤中文路径，#25 教训）：
// 含空格/制表/引号（或空串）时包裹引号；引号前的连续反斜杠加倍，内嵌引号前置反斜杠转义。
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
    // FileVersion = MS(major.minor) + LS(patch.build)；build 段不参与判定。
    const DWORD ms = info->dwFileVersionMS;
    const DWORD ls = info->dwFileVersionLS;
    return std::to_string(HIWORD(ms)) + "." + std::to_string(LOWORD(ms)) + "." +
           std::to_string(HIWORD(ls));
}

std::expected<int, UpdateError> run_silent_installer(const std::filesystem::path& package,
                                                     std::string_view silent_args,
                                                     std::chrono::milliseconds wait_timeout) {
    // 执行前确定性拒绝（fenestra#17 门、#23 放宽）：PE 字节为准——非 PE 一律
    // NotExecutable，杜绝把包交给系统关联程序打开并返回 0；本地缓存名扩展
    // 不再是合同项，非 .exe 仅记 warn 行（调用方 dest 任选名的陷阱消除）。
    if (!is_pe_executable(package)) {
        return std::unexpected(UpdateError::NotExecutable);
    }
    std::wstring ext = package.extension().native();
    std::transform(ext.begin(), ext.end(), ext.begin(),
                   [](wchar_t c) { return static_cast<wchar_t>(std::towlower(c)); });
    if (ext != L".exe") {
        std::fprintf(stderr, "fns_updater_back: warn: installer cache name lacks .exe extension "
                             "(PE bytes accepted per fenestra#23): %s\n",
                     package.string().c_str());
    }

    std::wstring command_line = quote_windows_arg(package.native());
    if (!silent_args.empty()) {
        command_line += L' ';
        command_line += utf8_to_wide(std::string(silent_args));
    }
    STARTUPINFOW startup{};
    startup.cb = sizeof(startup);
    PROCESS_INFORMATION process{};
    if (::CreateProcessW(nullptr, command_line.data(), nullptr, nullptr, FALSE, 0, nullptr,
                         nullptr, &startup, &process) == FALSE) {
        // 193 = ERROR_BAD_EXE_FORMAT：字节判定通过但系统仍拒绝按映像启动，同族归类。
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

}  // namespace fns::updater_back::detail

#endif  // defined(_WIN32)
