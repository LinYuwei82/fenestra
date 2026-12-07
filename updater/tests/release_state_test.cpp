// v2 状态层回归：判重纯函数全表、游标只增不回、按 product+format+channel 分键隔离。
// 其中「format 进键」是 Q3（新谱系不复用 v1 游标）的直接验收。
#include <cstdint>
#include <cstdio>
#include <filesystem>
#include <fstream>
#include <random>
#include <string>
#include <string_view>

#include "fns/updater/error.h"
#include "fns/updater/state.h"

namespace {

namespace fs = std::filesystem;

int g_failures = 0;

#define CHECK(cond)                                                              \
    do {                                                                         \
        if (!(cond)) {                                                           \
            std::fprintf(stderr, "FAIL %s:%d: %s\n", __FILE__, __LINE__, #cond); \
            ++g_failures;                                                        \
        }                                                                        \
    } while (false)

using fns::updater::CursorKey;
using fns::updater::judge_release;
using fns::updater::ReleaseChannel;
using fns::updater::ReleaseCursor;
using fns::updater::ReleaseStateStore;
using fns::updater::ReplayVerdict;
using fns::updater::UpdateError;

// 游标量先落成具名对象再进 CHECK：花括号里的逗号会被函数式宏当成参数分隔。
ReleaseCursor cur(std::uint64_t seq, std::string_view version) {
    ReleaseCursor out;
    out.seq = seq;
    out.version = std::string(version);
    return out;
}

CursorKey key(std::string_view product, std::string_view format,
              ReleaseChannel channel = ReleaseChannel::Stable) {
    CursorKey out;
    out.product = std::string(product);
    out.format = std::string(format);
    out.channel = channel;
    return out;
}

void expect_verdict(std::uint64_t cursor_seq, std::string_view cursor_version,
                    std::uint64_t seq, std::string_view version, ReplayVerdict want) {
    auto result = judge_release(cur(cursor_seq, cursor_version), seq, version);
    if (!result.has_value() || *result != want) {
        std::fprintf(stderr, "FAIL judge(%llu,%s) vs (%llu,%s): got error/other verdict\n",
                     static_cast<unsigned long long>(cursor_seq), std::string(cursor_version).c_str(),
                     static_cast<unsigned long long>(seq), std::string(version).c_str());
        ++g_failures;
    }
}

void expect_judge_error(std::uint64_t cursor_seq, std::string_view cursor_version,
                        std::uint64_t seq, std::string_view version, UpdateError want) {
    auto result = judge_release(cur(cursor_seq, cursor_version), seq, version);
    const std::string got =
        result.has_value() ? std::string("<value>")
                           : std::string(fns::updater::to_string(result.error()));
    if (!result.has_value() && result.error() == want) {
        return;
    }
    std::fprintf(stderr, "FAIL judge(%llu,%s) vs (%llu,%s): 期望 %s，实际 %s\n",
                 static_cast<unsigned long long>(cursor_seq),
                 std::string(cursor_version).c_str(), static_cast<unsigned long long>(seq),
                 std::string(version).c_str(), std::string(fns::updater::to_string(want)).c_str(),
                 got.c_str());
    ++g_failures;
}

void expect_store_error(const std::shared_ptr<ReleaseStateStore>& store, const CursorKey& k,
                        std::uint64_t seq, std::string_view version, UpdateError want) {
    auto result = store->commit(k, cur(seq, version));
    if (result.has_value() || result.error() != want) {
        std::fprintf(stderr, "FAIL commit(%llu,%s): 期望 %s\n",
                     static_cast<unsigned long long>(seq), std::string(version).c_str(),
                     std::string(fns::updater::to_string(want)).c_str());
        ++g_failures;
    }
}

fs::path unique_state_path(const char* tag) {
    std::random_device device;
    const std::string suffix = std::to_string(device());
    return fs::temp_directory_path() / ("fns-state-" + std::string(tag) + "-" + suffix + ".json");
}

bool write_raw(const fs::path& path, std::string_view text) {
    std::ofstream out(path, std::ios::binary | std::ios::trunc);
    if (!out) {
        return false;
    }
    out.write(text.data(), static_cast<std::streamsize>(text.size()));
    return static_cast<bool>(out);
}

}  // namespace

int main() {
    // 1) 判重纯函数全表。
    expect_verdict(0, "", 1, "1.0.0", ReplayVerdict::Accept);       // 无历史＝首版直接接受
    expect_verdict(5, "1.0.0", 6, "1.1.0", ReplayVerdict::Accept);  // 序号前进
    expect_verdict(5, "1.0.0", 4, "0.9.0", ReplayVerdict::Rejected);  // 序号回退
    expect_verdict(5, "1.0.0", 5, "1.0.0", ReplayVerdict::AlreadySeen);  // 同序号同版本＝幂等放行
    expect_verdict(5, "1.0.0", 5, "1.0.1", ReplayVerdict::Rejected);      // 同序号换包＝重放
    expect_verdict(5, "1.0.0", 7, "1.2.0", ReplayVerdict::Accept);        // 前进时不要求版本证据
    expect_judge_error(0, "", 0, "1.0.0", UpdateError::InvalidManifest);  // 清单占用哨兵值
    expect_judge_error(5, "", 5, "1.0.0", UpdateError::CursorVersionMissing);  // 游标缺版本证据

    // 2) 内存实现：只增不回＋分键隔离。
    {
        auto store = fns::updater::make_in_memory_release_state_store();
        const auto stable = key("demo", "fns-v2");
        auto initial = store->last_seen(stable);
        CHECK(initial.has_value());
        CHECK(initial->seq == 0 && initial->version.empty());

        CHECK(store->commit(stable, cur(5, "1.0.0")).has_value());
        auto seen = store->last_seen(stable);
        CHECK(seen.has_value() && seen->seq == 5 && seen->version == "1.0.0");

        expect_store_error(store, stable, 4, "0.9.0", UpdateError::ReplayDetected);  // 回退
        expect_store_error(store, stable, 5, "1.0.1", UpdateError::ReplayDetected);  // 同序号换包
        CHECK(store->commit(stable, cur(5, "1.0.0")).has_value());                   // 同序号同版本
        CHECK(store->commit(stable, cur(6, "1.1.0")).has_value());

        // 别的键不受影响：游标按 product+format+channel 独立。
        auto other_product = store->last_seen(key("other", "fns-v2"));
        CHECK(other_product.has_value() && other_product->seq == 0);
        auto beta = store->last_seen(key("demo", "fns-v2", ReleaseChannel::Beta));
        CHECK(beta.has_value() && beta->seq == 0);

        // Q3 验收：同 product/channel 下 v1 谱系的 seq 不得压制 v2 谱系。
        CHECK(store->commit(key("demo", "fns-v1"), cur(9, "0.2.1")).has_value());
        auto v2 = store->last_seen(stable);
        CHECK(v2.has_value() && v2->seq == 6);
        auto fresh = judge_release(*v2, 5, "1.2.0");
        CHECK(fresh.has_value() && *fresh == ReplayVerdict::Rejected);  // v2 自己已见 6
        auto v1_cursor = store->last_seen(key("demo", "fns-v1"));
        CHECK(v1_cursor.has_value() && v1_cursor->seq == 9);
    }

    // 3) 文件实现：往返＋跨实例持久＋损坏显形＋无临时件残留。
    {
        const auto path = unique_state_path("round");
        auto store = fns::updater::make_file_release_state_store(path);
        const auto k = key("demo", "fns-v2");
        CHECK(store->last_seen(k)->seq == 0);  // 文件不存在＝空状态
        CHECK(store->commit(k, cur(7, "1.3.0")).has_value());

        auto reopened = fns::updater::make_file_release_state_store(path);
        auto seen = reopened->last_seen(k);
        CHECK(seen.has_value() && seen->seq == 7 && seen->version == "1.3.0");
        expect_store_error(reopened, k, 6, "1.2.0", UpdateError::ReplayDetected);
        CHECK(!fs::exists(path.string() + ".tmp"));  // 原子写不留残件

        // 多键落盘后重组键仍能读回（product/format/channel 三段不串位）。
        CHECK(reopened->commit(key("demo", "fns-v1"), cur(2, "0.1.0")).has_value());
        auto again = fns::updater::make_file_release_state_store(path);
        CHECK(again->last_seen(key("demo", "fns-v1"))->seq == 2);
        CHECK(again->last_seen(key("demo", "fns-v2"))->seq == 7);

        std::error_code ignored;
        fs::remove(path, ignored);
    }

    // 4) 文件损坏＝报错而非静默当空（否则会把「已见高序号」打成「从未更新」）。
    {
        const auto path = unique_state_path("corrupt");
        CHECK(write_raw(path, "{ this is not json"));
        auto store = fns::updater::make_file_release_state_store(path);
        auto result = store->last_seen(key("demo", "fns-v2"));
        CHECK(!result.has_value());
        if (!result.has_value()) {
            CHECK(result.error() == UpdateError::InvalidManifest);
        }

        CHECK(write_raw(path, R"({"cursors":[{"product":"demo","format":"fns-v2",)"
                              R"("channel":"stable","seq":"7","version":"1.3.0"}]})"));
        auto typed = store->last_seen(key("demo", "fns-v2"));  // seq 写成字符串
        CHECK(!typed.has_value());

        CHECK(write_raw(path, R"({"cursors":[{"seq":7}]})"));
        auto missing = store->last_seen(key("demo", "fns-v2"));  // 缺 version
        CHECK(!missing.has_value());

        CHECK(write_raw(path, R"({"cursors":[]})"));
        auto empty = store->last_seen(key("demo", "fns-v2"));  // 合法空表
        CHECK(empty.has_value() && empty->seq == 0);

        std::error_code ignored;
        fs::remove(path, ignored);
    }

    // 5) write_file_atomic：自动建父目录、覆盖写、内容为整份新数据。
    {
        const auto path =
            fs::temp_directory_path() / ("fns-state-nested-" + std::to_string(std::random_device{}())) /
            "sub" / "state.json";
        CHECK(fns::updater::write_file_atomic(path, "{\"a\":1}").has_value());
        CHECK(fs::exists(path));
        CHECK(fns::updater::write_file_atomic(path, "{\"b\":2}").has_value());
        std::ifstream in(path, std::ios::binary);
        std::string text((std::istreambuf_iterator<char>(in)), std::istreambuf_iterator<char>());
        CHECK(text == "{\"b\":2}");

        std::error_code ignored;
        fs::remove_all(path.parent_path().parent_path(), ignored);
    }

    std::printf("release_state_test: %s\n", g_failures == 0 ? "ALL PASS" : "FAIL");
    return g_failures == 0 ? 0 : 1;
}
