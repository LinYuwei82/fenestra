// fs 写侧守卫：payload 守卫字段解析与打开前校验（契约见 docs/fs-write-guard.md §4）。
// 守卫是乐观并发检查，不是锁：校验通过到写入点之间仍有毫秒级窗口，该极限已在
// §4.4 文档口径披露；本文件只保证「闸门在框架内、任何文件系统变更之前」。
#include "fs_commands_guard.h"

#include <cstdint>
#include <filesystem>
#include <limits>
#include <string>

#include "fns/kernel/log.h"
#include "fs_commands_io.h"
#include "json_text.h"

namespace fns::kernel::fs_detail {

namespace fs = std::filesystem;

namespace {

CommandError invalid_guard_field(std::string_view name, std::string_view got) {
    return CommandError{Status::InvalidArgument,
                        std::string("fs 写守卫参数 '") + std::string(name) + "' 取值非法：'" +
                            std::string(got) +
                            "'。修复：if_exists 仅接受 \"overwrite\" / \"fail\"，"
                            "expect_mtime / expect_size 仅接受非负 JSON 整数。未写入。"};
}

// 仅接受无符号纯整数字面量：负数、小数、指数、引号串、溢出都拒绝。
// 调用方已确认 payload 是合法 JSON，这里不需要再做语法配平。
bool parse_nonneg_int64(std::string_view raw, std::int64_t& out) {
    if (raw.empty()) {
        return false;
    }
    constexpr std::int64_t kMax = std::numeric_limits<std::int64_t>::max();
    std::int64_t value = 0;
    for (const char c : raw) {
        if (c < '0' || c > '9') {
            return false;
        }
        const std::int64_t digit = c - '0';
        if (value > (kMax - digit) / 10) {
            return false;
        }
        value = value * 10 + digit;
    }
    out = value;
    return true;
}

std::expected<void, CommandError> parse_expect(std::string_view payload, std::string_view name,
                                               std::optional<std::int64_t>& slot) {
    std::string_view raw;
    if (!fns::detail::find_member(payload, name, raw)) {
        return {};
    }
    std::int64_t value = 0;
    if (!parse_nonneg_int64(raw, value)) {
        return std::unexpected(invalid_guard_field(name, raw));
    }
    slot = value;
    return {};
}

// 冲突 detail 的实际观测段（诊断三要素之「发生了什么」）。
std::string observed(const fs::path& target, bool exists, std::uintmax_t size, std::int64_t mtime) {
    if (!exists) {
        return "路径 '" + path_to_utf8(target) + "' 当前不存在";
    }
    return "路径 '" + path_to_utf8(target) + "' 实际 size=" + std::to_string(size) +
           "，mtime=" + std::to_string(mtime);
}

}  // namespace

std::expected<WriteGuard, CommandError> parse_write_guard(std::string_view payload) {
    WriteGuard guard;
    std::string_view raw;
    if (fns::detail::find_member(payload, "if_exists", raw)) {
        std::size_t pos = 0;
        std::string text;
        if (!fns::detail::parse_string(raw, pos, text) || (text != "overwrite" && text != "fail")) {
            return std::unexpected(invalid_guard_field("if_exists", raw));
        }
        guard.if_exists_fail = (text == "fail");
    }
    if (auto parsed = parse_expect(payload, "expect_mtime", guard.expect_mtime); !parsed) {
        return std::unexpected(parsed.error());
    }
    if (auto parsed = parse_expect(payload, "expect_size", guard.expect_size); !parsed) {
        return std::unexpected(parsed.error());
    }
    return guard;
}

std::optional<CommandError> check_write_guard(const fs::path& target, const WriteGuard& guard,
                                              std::string_view command_name) {
    std::error_code ec;
    const bool exists = fs::exists(target, ec);
    if (ec) {
        return CommandError{Status::Failed, std::string(command_name) + " 无法确认 '" +
                                                path_to_utf8(target) + "' 的文件状态（" +
                                                ec.message() +
                                                "），未写入。"
                                                "修复：确认进程对该路径及父目录有读取权限。"};
    }

    if (guard.if_exists_fail && exists) {
        return CommandError{
            Status::Conflict,
            std::string(command_name) + " 被写守卫拒绝：目标已存在（路径 '" + path_to_utf8(target) +
                "'），而请求带 if_exists=\"fail\"。修复：先 fs.read 取新基线并向用户确认；"
                "确需覆盖时去掉 if_exists 或改为 \"overwrite\"。未写入。"};
    }

    std::uintmax_t size = 0;
    std::int64_t mtime = 0;
    if (exists && guard.expect_size) {
        size = fs::file_size(target, ec);
        if (ec) {
            return CommandError{Status::Failed,
                                std::string(command_name) + " 无法读取 '" + path_to_utf8(target) +
                                    "' 的大小（" + ec.message() + "），守卫判定无法执行，未写入。"};
        }
    }
    if (exists && guard.expect_mtime) {
        mtime = file_mtime_ms(target);
        if (mtime == 0) {
            // file_mtime_ms 以 0 表达「取不到」；真·epoch 前文件按无法判定处理而非放行。
            return CommandError{
                Status::Failed,
                std::string(command_name) + " 无法读取 '" + path_to_utf8(target) +
                    "' 的修改时间戳，守卫判定无法执行，未写入。"
                    "修复：确认目标所在卷支持时间戳（个别网络/特殊文件系统不支持）。"};
        }
    }

    if (guard.expect_mtime && (!exists || mtime != *guard.expect_mtime)) {
        return CommandError{
            Status::Conflict,
            std::string(command_name) + " 被写守卫拒绝：基线校验失败，期望 mtime=" +
                std::to_string(*guard.expect_mtime) + "，" + observed(target, exists, size, mtime) +
                "。文件可能在基线读取后被外部改动，或删除后重建。"
                "修复：重新 fs.read 获取新基线，向用户提示冲突后决定覆盖或合并。未写入。"};
    }
    if (guard.expect_size && (!exists || size != static_cast<std::uintmax_t>(*guard.expect_size))) {
        return CommandError{
            Status::Conflict,
            std::string(command_name) + " 被写守卫拒绝：基线校验失败，期望 size=" +
                std::to_string(*guard.expect_size) + "，" + observed(target, exists, size, mtime) +
                "。文件可能在基线读取后被外部改动。"
                "修复：重新 fs.read 获取新基线，向用户提示冲突后决定覆盖或合并。未写入。"};
    }
    return std::nullopt;
}

}  // namespace fns::kernel::fs_detail
