#include "fs_file_utils.h"

#include <algorithm>
#include <atomic>
#include <cerrno>
#include <cstdio>
#include <cstring>
#include <string>

#if defined(_WIN32)
#define WIN32_LEAN_AND_MEAN
#define NOMINMAX
#include <windows.h>
#else
#include <fcntl.h>
#include <sys/stat.h>
#include <unistd.h>
#endif

namespace fns::kernel::fs_detail {

fs::path path_from_utf8(std::string_view raw) {
#if defined(_WIN32)
    if (raw.empty()) {
        return {};
    }
    const int size =
        MultiByteToWideChar(CP_UTF8, 0, raw.data(), static_cast<int>(raw.size()), nullptr, 0);
    if (size <= 0) {
        return fs::path(std::string(raw));
    }
    std::wstring wide(static_cast<std::size_t>(size), L'\0');
    MultiByteToWideChar(CP_UTF8, 0, raw.data(), static_cast<int>(raw.size()), wide.data(), size);
    return fs::path(wide);
#else
    return fs::path(std::string(raw));
#endif
}

std::string path_to_utf8(const fs::path& path) {
#if defined(_WIN32)
    const std::wstring& wide = path.native();
    if (wide.empty()) {
        return {};
    }
    const int size = WideCharToMultiByte(CP_UTF8, 0, wide.data(), static_cast<int>(wide.size()),
                                         nullptr, 0, nullptr, nullptr);
    if (size <= 0) {
        return {};
    }
    std::string utf8(static_cast<std::size_t>(size), '\0');
    WideCharToMultiByte(CP_UTF8, 0, wide.data(), static_cast<int>(wide.size()), utf8.data(), size,
                        nullptr, nullptr);
    // 显式长度查询返回的字节数不含结尾 NUL，无需截尾。
    return utf8;
#else
    return path.string();
#endif
}

fs::path atomic_temp_path(const fs::path& target) {
    static std::atomic<std::uint64_t> counter{0};
    const std::uint64_t seq = counter.fetch_add(1, std::memory_order_relaxed);
    fs::path temp = target;
    temp += fs::path(".fns-tmp-" + std::to_string(seq));
    return temp;
}

bool write_temp_synced(const fs::path& temp, std::string_view content, std::string& detail) {
    const std::string temp_utf8 = path_to_utf8(temp);
#if defined(_WIN32)
    HANDLE handle = CreateFileW(temp.c_str(), GENERIC_WRITE, 0, nullptr, CREATE_ALWAYS,
                                FILE_ATTRIBUTE_NORMAL, nullptr);
    if (handle == INVALID_HANDLE_VALUE) {
        detail = "无法创建临时文件 '" + temp_utf8 + "'：Windows 错误 " +
                 std::to_string(GetLastError()) + "。";
        return false;
    }
    bool ok = true;
    std::size_t offset = 0;
    while (offset < content.size()) {
        const DWORD chunk =
            static_cast<DWORD>(std::min<std::size_t>(content.size() - offset, 1024 * 1024));
        DWORD written = 0;
        if (!WriteFile(handle, content.data() + offset, chunk, &written, nullptr) || written == 0) {
            detail = "写入临时文件 '" + temp_utf8 + "' 失败：Windows 错误 " +
                     std::to_string(GetLastError()) + "。";
            ok = false;
            break;
        }
        offset += written;
    }
    if (ok && !FlushFileBuffers(handle)) {
        detail = "刷新临时文件 '" + temp_utf8 + "' 失败：Windows 错误 " +
                 std::to_string(GetLastError()) + "。";
        ok = false;
    }
    CloseHandle(handle);
    return ok;
#else
    const int fd = ::open(temp.c_str(), O_WRONLY | O_CREAT | O_TRUNC, 0644);
    if (fd < 0) {
        detail = "无法创建临时文件 '" + temp_utf8 + "'：" + std::strerror(errno) + "。";
        return false;
    }
    bool ok = true;
    std::size_t offset = 0;
    while (offset < content.size()) {
        const ssize_t written = ::write(fd, content.data() + offset, content.size() - offset);
        if (written < 0) {
            if (errno == EINTR) {
                continue;
            }
            detail = "写入临时文件 '" + temp_utf8 + "' 失败：" + std::strerror(errno) + "。";
            ok = false;
            break;
        }
        offset += static_cast<std::size_t>(written);
    }
    if (ok && ::fsync(fd) != 0) {
        detail = "刷新临时文件 '" + temp_utf8 + "' 失败：" + std::strerror(errno) + "。";
        ok = false;
    }
    if (::close(fd) != 0 && ok) {
        detail = "关闭临时文件 '" + temp_utf8 + "' 失败：" + std::strerror(errno) + "。";
        ok = false;
    }
    return ok;
#endif
}

bool replace_with_temp(const fs::path& temp, const fs::path& target, std::string& detail) {
#if defined(_WIN32)
    if (!MoveFileExW(temp.c_str(), target.c_str(),
                     MOVEFILE_REPLACE_EXISTING | MOVEFILE_WRITE_THROUGH)) {
        detail = "替换 '" + path_to_utf8(target) + "' 失败：Windows 错误 " +
                 std::to_string(GetLastError()) + "。";
        return false;
    }
    return true;
#else
    if (::rename(temp.c_str(), target.c_str()) != 0) {
        detail = "替换 '" + path_to_utf8(target) + "' 失败：" + std::strerror(errno) + "。";
        return false;
    }
    return true;
#endif
}

std::int64_t file_mtime_ms(const fs::path& path) {
#if defined(_WIN32)
    WIN32_FILE_ATTRIBUTE_DATA data{};
    if (!GetFileAttributesExW(path.c_str(), GetFileExInfoStandard, &data)) {
        return 0;
    }
    ULARGE_INTEGER stamp;
    stamp.LowPart = data.ftLastWriteTime.dwLowDateTime;
    stamp.HighPart = data.ftLastWriteTime.dwHighDateTime;
    // FILETIME 从 1601-01-01 起、单位 100ns；换到 Unix 纪元后转毫秒。
    constexpr std::uint64_t kUnixEpoch100ns = 116444736000000000ULL;
    if (stamp.QuadPart < kUnixEpoch100ns) {
        return 0;
    }
    return static_cast<std::int64_t>((stamp.QuadPart - kUnixEpoch100ns) / 10000ULL);
#else
    struct ::stat info{};
    if (::stat(path.c_str(), &info) != 0) {
        return 0;
    }
#if defined(__APPLE__)
    const auto& mtime = info.st_mtimespec;
#else
    const auto& mtime = info.st_mtim;
#endif
    return static_cast<std::int64_t>(mtime.tv_sec) * 1000 +
           static_cast<std::int64_t>(mtime.tv_nsec) / 1000000;
#endif
}

}  // namespace fns::kernel::fs_detail
