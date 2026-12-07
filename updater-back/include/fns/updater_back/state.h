#pragma once

#include <cstdint>
#include <expected>
#include <filesystem>
#include <memory>
#include <span>
#include <string>
#include <string_view>

#include "fns/updater_back/channel.h"
#include "fns/updater_back/error.h"

namespace fns::updater_back {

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

// 已提交的发布游标。seq 用于单调判重；version 是编排层判断「同序号是否同一版本」
// 所需的证据，store 只负责原样存取。
// 若 store 只返回 seq（version 为空），同序号检查返回 CursorVersionMissing；
// 这是 store 未持久化版本证据，不等同于检测到同序号不同版本的重放。
struct ReleaseCursor {
    std::uint64_t seq = 0;
    std::string version;  // 空字符串表示没有版本证据
};

// 发布状态存储：只做存取，不判断是否应该推进。
// 判重语义（seq 与 last_seen 的比较、同序号换版本）留在编排层。
class ReleaseStateStore {
   public:
    virtual ~ReleaseStateStore() = default;

    // 读取已提交的游标；从未提交时返回默认值 {0, ""}。
    virtual std::expected<ReleaseCursor, UpdateError> last_seen_seq(
        std::string_view product, ReleaseChannel channel) const = 0;

    // 记录游标；是否允许记录由调用方决定。
    virtual std::expected<void, UpdateError> commit_seq(
        std::string_view product, ReleaseChannel channel, const ReleaseCursor& cursor) = 0;
};

// 默认文件实现：沿用既有单记录 UpdateState 格式与原子写入。
// 为保持既有行为，默认实现只保存一条记录；product/channel 由调用方传入但暂不分区，
// 需要多产品/多渠道隔离的应用应注入自己的 ReleaseStateStore。
std::shared_ptr<ReleaseStateStore> make_file_release_state_store(
    std::filesystem::path path);

}  // namespace fns::updater_back
