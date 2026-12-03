#pragma once

#include <cstdint>
#include <filesystem>
#include <string>
#include <string_view>

namespace fns::kernel::fs_detail {

namespace fs = std::filesystem;

// 命令边界统一按 UTF-8 解释和输出路径；Windows 不使用窄字符串的 ACP 隐式转换。
fs::path path_from_utf8(std::string_view raw);
std::string path_to_utf8(const fs::path& path);

// 原子写临时文件与替换；失败时 detail 给出平台错误。
fs::path atomic_temp_path(const fs::path& target);
bool write_temp_synced(const fs::path& temp, std::string_view content, std::string& detail);
bool replace_with_temp(const fs::path& temp, const fs::path& target, std::string& detail);

// Unix 毫秒时间戳；路径不存在或状态查询失败时返回 0。
std::int64_t file_mtime_ms(const fs::path& path);

}  // namespace fns::kernel::fs_detail
