#pragma once

#include <cstdint>
#include <expected>
#include <filesystem>
#include <memory>
#include <span>
#include <string>
#include <string_view>

#include "fns/updater/channel.h"
#include "fns/updater/error.h"

namespace fns::updater {

// 已提交的发布游标。seq 用于单调判重；version 是「同序号是否同一版本」的证据，
// store 只负责原样存取，不判断是否应该推进。
// version 为空表示该 store 没有持久化版本证据——同序号检查此时报 CursorVersionMissing，
// 这属于存储实现不完整，不等同于检测到重放。
struct ReleaseCursor {
    std::uint64_t seq = 0;
    std::string version;
};

// 游标分键：按 product ＋ format ＋ channel 三条隔离。
// format 进键是 Q3 的硬要求——v1 与 v2 的 release_seq 各自成谱系，
// 否则「见过 v1 seq=5」会被当成「见过 v2 seq=5」，把新谱系的头几版直接判成重放。
struct CursorKey {
    std::string product;  // 空＝未分产品
    std::string format;   // 与清单 format 同值，如 "fns-v2"
    ReleaseChannel channel = ReleaseChannel::Stable;
};

// 判重结果。
enum class ReplayVerdict {
    Accept,       // 更新：序号前进，可下载并可推进游标
    AlreadySeen,  // 同序号同版本＝幂等放行（照常返回更新信息，但不再推进游标）；
                  // 下载失败后重查同一版本必须仍可行，故这不是「无更新」也不是错误
    Rejected,     // 序号回退或同序号换包＝ReplayDetected
};

// 纯函数判定，便于把信任根语义单独立用例（store 只提供证据，不参与决策）。
// 入参 cursor 为已提交游标（seq==0 表示从未成功检查过）。
std::expected<ReplayVerdict, UpdateError> judge_release(const ReleaseCursor& cursor,
                                                        std::uint64_t seq,
                                                        std::string_view version);

// 发布状态存储：只做存取。
class ReleaseStateStore {
   public:
    virtual ~ReleaseStateStore() = default;

    // 读取已提交游标；从未提交时返回默认值 {0, ""}。
    virtual std::expected<ReleaseCursor, UpdateError> last_seen(const CursorKey& key) const = 0;

    // 记录游标；是否允许记录由调用方决定。游标只增不回是这里的硬约束：
    // 传入更小的 seq 会被拒绝（ReplayDetected），防止调用方顺序写错把状态打回。
    virtual std::expected<void, UpdateError> commit(const CursorKey& key,
                                                    const ReleaseCursor& cursor) = 0;
};

// 进程内实现：测试与「不落盘」的宿主使用。
std::shared_ptr<ReleaseStateStore> make_in_memory_release_state_store();

// 文件实现：JSON 多记录，写＝临时文件＋rename 原子替换；读不到文件＝空状态。
// 文件存在但形态非法＝InvalidManifest（不静默当空，避免把损坏误判成「从未更新过」）。
std::shared_ptr<ReleaseStateStore> make_file_release_state_store(std::filesystem::path path);

// 模块内复用的原子写入：先写同目录临时文件再 rename 覆盖目标。
std::expected<void, UpdateError> write_file_atomic(const std::filesystem::path& path,
                                                   std::string_view data);

}  // namespace fns::updater
