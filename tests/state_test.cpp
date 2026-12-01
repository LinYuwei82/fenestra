// 状态持久化：键值读写、转义往返、原子保存与损坏文件拒绝。
#include <chrono>
#include <cstdio>
#include <filesystem>
#include <fstream>
#include <string>

#include "fns/kernel/state.h"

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

}  // namespace

int main() {
    using fns::kernel::StateStore;

    const auto stamp = std::chrono::steady_clock::now().time_since_epoch().count();
    const fs::path dir = fs::temp_directory_path() / ("fns-state-" + std::to_string(stamp));
    std::error_code ec;
    fs::create_directories(dir, ec);
    CHECK(!ec);

    const fs::path file = dir / "state.json";
    StateStore store(file);
    store.set("window.width", "1024");
    store.set("note", "a\"b\nc\\d");
    CHECK(store.size() == 2);
    CHECK(store.save());
    CHECK(fs::exists(file));

    StateStore loaded(file);
    CHECK(loaded.load());
    CHECK(loaded.size() == 2);
    CHECK(loaded.get("window.width") == "1024");
    CHECK(loaded.get("note") == "a\"b\nc\\d");
    CHECK(!loaded.get("missing").has_value());

    loaded.erase("note");
    CHECK(loaded.size() == 1);
    CHECK(loaded.save());
    StateStore reloaded(file);
    CHECK(reloaded.load());
    CHECK(reloaded.size() == 1);
    CHECK(!reloaded.get("note").has_value());

    // 文件不存在与内容损坏都应被拒绝，且不修改内存状态。
    StateStore missing(dir / "missing.json");
    CHECK(!missing.load());
    const fs::path broken = dir / "broken.json";
    {
        std::ofstream out(broken, std::ios::binary);
        out << "{oops}";
    }
    StateStore invalid(broken);
    CHECK(!invalid.load());

    fs::remove_all(dir, ec);

    std::printf("state_test: %s\n", g_failures == 0 ? "ALL PASS" : "FAIL");
    return g_failures == 0 ? 0 : 1;
}
