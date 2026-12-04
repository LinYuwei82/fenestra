// fs 写侧守卫（非公开头）：fs.write / fs.write_atomic 可选守卫字段的解析与
// 打开前校验。契约见 docs/fs-write-guard.md §4；声明实现在同名 cpp。
#pragma once

#include <cstdint>
#include <expected>
#include <filesystem>
#include <optional>
#include <string_view>

#include "fns/kernel/command.h"

namespace fns::kernel::fs_detail {

// payload 可选守卫字段，任一带出即激活，同带多个按 AND 判定；全缺省＝今日行为。
struct WriteGuard {
    bool if_exists_fail = false;               // if_exists: "fail"
    std::optional<std::int64_t> expect_mtime;  // Unix 毫秒（fs.read/fs.stat 的 mtime 口径）
    std::optional<std::int64_t> expect_size;   // 字节
    bool empty() const { return !if_exists_fail && !expect_mtime && !expect_size; }
};

// 从已确认合法的 JSON 文本顶层提取守卫字段；值非法（非枚举、非整数、负数、
// 小数、引号串、溢出）→ InvalidArgument（未写盘）。未知字段维持今日忽略口径。
std::expected<WriteGuard, CommandError> parse_write_guard(std::string_view payload);

// 写点之前的闸门：不满足 → Conflict（detail 三要素，未写盘）；
// 文件状态读不出或 mtime 取不到（守卫判定无法执行）→ Failed（未写盘）。
// command_name 仅用于 detail 前缀（"fs.write" / "fs.write_atomic"）。
std::optional<CommandError> check_write_guard(const std::filesystem::path& target,
                                              const WriteGuard& guard,
                                              std::string_view command_name);

}  // namespace fns::kernel::fs_detail
