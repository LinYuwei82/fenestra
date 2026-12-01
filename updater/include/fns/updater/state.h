#pragma once

#include <cstdint>
#include <expected>
#include <filesystem>
#include <span>
#include <string>

#include "fns/updater/error.h"

namespace fns::updater {

// 本地持久化的更新状态，用于防重放；默认值表示从未成功检查过。
struct UpdateState {
    std::uint64_t last_seq = 0;
    std::string last_version;  // 空字符串表示没有记录
};

// 读取状态文件；文件不存在视为默认值。
std::expected<UpdateState, UpdateError> load_state(const std::filesystem::path& path);

// 写入状态文件；采用临时文件 + rename 原子替换。
std::expected<void, UpdateError> save_state(const std::filesystem::path& path,
                                            const UpdateState& state);

// 模块内部复用的原子写入：先写临时文件再 rename 覆盖目标。
std::expected<void, UpdateError> write_file_atomic(const std::filesystem::path& path,
                                                   std::span<const std::byte> data);

}  // namespace fns::updater
