// fs 命令内部共享声明（非公开头）：读写路径 TU 与命令集 TU 之间的接口。
#pragma once

#include <cstdint>
#include <expected>
#include <filesystem>
#include <optional>
#include <string>
#include <string_view>

#include "fns/command_runtime.h"
#include "fns/kernel/fs_commands.h"

namespace fns::kernel::fs_detail {

std::filesystem::path path_from_utf8(std::string_view raw);
std::string path_to_utf8(const std::filesystem::path& path);
// 文件修改时间（Unix 毫秒）；路径不存在或状态查询失败返回 0。
// fs.stat 与 fs.read 的 mtime 字段共用本实现（fs.write_guard 基线同口径）。
std::int64_t file_mtime_ms(const std::filesystem::path& path);
// 解析进白名单：返回 canonical 路径；越界/无法解析时返回 nullopt 并给出 detail。
std::optional<std::filesystem::path> resolve_path(const FsOptions& options, std::string_view raw,
                                                  std::string& detail);
CommandError invalid_payload(const std::string& why);
std::expected<std::filesystem::path, CommandError> parse_and_resolve(const FsOptions& options,
                                                                     std::string_view payload);
CommandResult fs_read(const FsOptions& options, std::string_view payload);
CommandResult fs_write(const FsOptions& options, std::string_view payload);
CommandResult fs_write_atomic(const FsOptions& options, std::string_view payload);

}  // namespace fns::kernel::fs_detail
