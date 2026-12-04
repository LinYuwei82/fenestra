// #19 写侧守卫契约测试：基线下发、if_exists、expect_mtime/expect_size、
// 冲突可辨识与 legacy 逐字节回归锚。设计见 docs/fs-write-guard.md §8。
// 自 fs_commands_test.cpp 拆出独立成文件（500 行闸门），不缩减既有测试面。
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <filesystem>
#include <fstream>
#include <iterator>
#include <string>
#include <string_view>
#include <system_error>

#if defined(_WIN32)
#define WIN32_LEAN_AND_MEAN
#define NOMINMAX
#include <windows.h>
#endif

#include "fns/kernel/fs_commands.h"
#include "fns/kernel/log.h"

namespace {

using namespace fns::kernel;
namespace fs = std::filesystem;

int g_failures = 0;
fs::path g_temp;

// UTF-8 ↔ 原生路径转换与 fs_commands_test.cpp 同口径（Windows ACP 教训）。
std::string utf8_from_path(const fs::path& path) {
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
    return utf8;
#else
    return path.string();
#endif
}

#define CHECK(cond)                                                              \
    do {                                                                         \
        if (!(cond)) {                                                           \
            std::fprintf(stderr, "FAIL %s:%d: %s\n", __FILE__, __LINE__, #cond); \
            ++g_failures;                                                        \
        }                                                                        \
    } while (false)

std::string read_file(const fs::path& path) {
    std::ifstream in(path, std::ios::binary);
    return std::string((std::istreambuf_iterator<char>(in)), std::istreambuf_iterator<char>());
}

void write_file(const fs::path& path, std::string_view content) {
    std::ofstream out(path, std::ios::binary | std::ios::trunc);
    out << content;
}

bool failed_with(const CommandResult& result, Status code) {
    return !result.has_value() && result.error().code == code;
}

bool detail_has(const CommandResult& result, std::string_view needle) {
    return !result.has_value() && result.error().detail.find(needle) != std::string::npos;
}

// 从 fs.read 返回文本中提取 mtime（Unix 毫秒）；缺失返回 -1。
std::int64_t mtime_of(const std::string& json) {
    const auto pos = json.find("\"mtime\":");
    if (pos == std::string::npos) {
        return -1;
    }
    return std::strtoll(json.c_str() + pos + 8, nullptr, 10);
}

bool has_temp_file(const fs::path& directory) {
    std::error_code ec;
    for (const fs::directory_entry& entry : fs::directory_iterator(directory, ec)) {
        if (entry.path().filename().string().find(".fns-tmp-") != std::string::npos) {
            return true;
        }
    }
    return false;
}

// 回归锚：不带守卫参数时写侧输出逐字节一致；读侧仅新增 mtime 字段，
// 既有 {path,size,content} 值与相对顺序不变。
void test_legacy_byte_identical() {
    CommandRegistry registry;
    const fs::path root = g_temp / "legacy";
    fs::create_directories(root);
    (void)register_fs_commands(registry, FsOptions{{root}});

    // 期望串按 canonical 构造：resolve_path 回写的是 weakly_canonical 结果，
    // macOS 的 /var 临时目录是 /private/var 符号链接，两侧必须同口径。
    auto written = registry.invoke("fs.write", R"({"path":"a.txt","content":"hello"})");
    CHECK(written.has_value());
    const std::string abs = json_escape(utf8_from_path(fs::canonical(root / "a.txt")));
    const std::string expected_write = "{\"path\":\"" + abs + "\",\"size\":5}";
    CHECK(written.has_value() && *written == expected_write);

    auto atomic = registry.invoke("fs.write_atomic", R"({"path":"b.txt","content":"hello"})");
    CHECK(atomic.has_value());
    const std::string abs_b = json_escape(utf8_from_path(fs::canonical(root / "b.txt")));
    const std::string expected_atomic = "{\"path\":\"" + abs_b + "\",\"size\":5}";
    CHECK(atomic.has_value() && *atomic == expected_atomic);

    auto read_back = registry.invoke("fs.read", R"({"path":"a.txt"})");
    CHECK(read_back.has_value());
    const std::string prefix = "{\"path\":\"" + abs + "\",\"size\":5,\"mtime\":";
    CHECK(read_back.has_value() && read_back->rfind(prefix, 0) == 0);
    CHECK(read_back.has_value() && read_back->find("\"content\":\"hello\"") != std::string::npos);
}

// if_exists:"fail"：命中已存在 → conflict 且目标字节不变；不存在时放行创建。
// 原子写拒绝路径不得留下 .fns-tmp-* 残留。
void test_if_exists_fail() {
    CommandRegistry registry;
    const fs::path root = g_temp / "ifexists";
    fs::create_directories(root);
    (void)register_fs_commands(registry, FsOptions{{root}});

    CHECK(registry.invoke("fs.write", R"({"path":"a.txt","content":"original"})").has_value());

    auto blocked =
        registry.invoke("fs.write", R"({"path":"a.txt","content":"clobber","if_exists":"fail"})");
    CHECK(failed_with(blocked, Status::Conflict));
    CHECK(detail_has(blocked, "已存在"));
    CHECK(detail_has(blocked, "未写入"));
    CHECK(read_file(root / "a.txt") == "original");

    auto created =
        registry.invoke("fs.write", R"({"path":"new.txt","content":"fresh","if_exists":"fail"})");
    CHECK(created.has_value());
    CHECK(read_file(root / "new.txt") == "fresh");

    auto blocked_atomic = registry.invoke(
        "fs.write_atomic", R"({"path":"a.txt","content":"clobber","if_exists":"fail"})");
    CHECK(failed_with(blocked_atomic, Status::Conflict));
    CHECK(read_file(root / "a.txt") == "original");
    CHECK(!has_temp_file(root));
}

// expect_mtime：fs.read 基线回传可用；过期基线必拒且不动文件；目标不存在按冲突。
void test_expect_mtime() {
    CommandRegistry registry;
    const fs::path root = g_temp / "mtime";
    fs::create_directories(root);
    (void)register_fs_commands(registry, FsOptions{{root}});

    CHECK(registry.invoke("fs.write", R"({"path":"a.txt","content":"v1"})").has_value());
    auto read_back = registry.invoke("fs.read", R"({"path":"a.txt"})");
    CHECK(read_back.has_value());
    const std::int64_t baseline = read_back ? mtime_of(*read_back) : -1;
    CHECK(baseline > 0);

    // 外部改动后旧基线必拒（+123456789 毫秒的确定错位，不依赖时间粒度）。
    const std::string stale = "{\"path\":\"a.txt\",\"content\":\"clobber\",\"expect_mtime\":" +
                              std::to_string(baseline + 123456789LL) + "}";
    auto blocked = registry.invoke("fs.write", stale);
    CHECK(failed_with(blocked, Status::Conflict));
    CHECK(detail_has(blocked, "基线校验失败"));
    CHECK(read_file(root / "a.txt") == "v1");

    // 基线一致（外部未动）→ 放行。
    const std::string fresh =
        "{\"path\":\"a.txt\",\"content\":\"v2\",\"expect_mtime\":" + std::to_string(baseline) + "}";
    auto ok = registry.invoke("fs.write", fresh);
    CHECK(ok.has_value());
    CHECK(read_file(root / "a.txt") == "v2");

    auto missing = registry.invoke("fs.write_atomic",
                                   R"({"path":"ghost.txt","content":"x","expect_mtime":123})");
    CHECK(failed_with(missing, Status::Conflict));
    CHECK(detail_has(missing, "不存在"));
    CHECK(!fs::exists(root / "ghost.txt"));
}

// expect_size：等值放行、错值必拒；与 expect_mtime 同带时按 AND。
void test_expect_size() {
    CommandRegistry registry;
    const fs::path root = g_temp / "size";
    fs::create_directories(root);
    (void)register_fs_commands(registry, FsOptions{{root}});

    CHECK(registry.invoke("fs.write", R"({"path":"a.txt","content":"12345"})").has_value());

    auto mismatch =
        registry.invoke("fs.write", R"({"path":"a.txt","content":"clobber","expect_size":4})");
    CHECK(failed_with(mismatch, Status::Conflict));
    CHECK(read_file(root / "a.txt") == "12345");

    auto match = registry.invoke("fs.write", R"({"path":"a.txt","content":"v2","expect_size":5})");
    CHECK(match.has_value());
    CHECK(read_file(root / "a.txt") == "v2");

    // AND 语义：size 对、mtime 错 → 仍拒。
    auto read_back = registry.invoke("fs.read", R"({"path":"a.txt"})");
    const std::int64_t baseline = read_back ? mtime_of(*read_back) : -1;
    const std::string and_mix =
        "{\"path\":\"a.txt\",\"content\":\"v3\",\"expect_size\":2,"
        "\"expect_mtime\":" +
        std::to_string(baseline + 123456789LL) + "}";
    auto blocked = registry.invoke("fs.write", and_mix);
    CHECK(failed_with(blocked, Status::Conflict));
    CHECK(read_file(root / "a.txt") == "v2");
}

// 守卫字段值非法 → invalid_argument（与冲突分流），且不落盘。
void test_invalid_guard_values() {
    CommandRegistry registry;
    const fs::path root = g_temp / "invalid";
    fs::create_directories(root);
    (void)register_fs_commands(registry, FsOptions{{root}});
    CHECK(registry.invoke("fs.write", R"({"path":"a.txt","content":"keep"})").has_value());

    CHECK(failed_with(
        registry.invoke("fs.write", R"({"path":"a.txt","content":"x","if_exists":"yes"})"),
        Status::InvalidArgument));
    CHECK(
        failed_with(registry.invoke("fs.write", R"({"path":"a.txt","content":"x","if_exists":5})"),
                    Status::InvalidArgument));
    CHECK(failed_with(
        registry.invoke("fs.write", R"({"path":"a.txt","content":"x","expect_mtime":-1})"),
        Status::InvalidArgument));
    CHECK(failed_with(
        registry.invoke("fs.write", R"({"path":"a.txt","content":"x","expect_mtime":"123"})"),
        Status::InvalidArgument));
    CHECK(failed_with(
        registry.invoke("fs.write", R"({"path":"a.txt","content":"x","expect_size":1.5})"),
        Status::InvalidArgument));
    CHECK(failed_with(
        registry.invoke("fs.write_atomic",
                        R"({"path":"a.txt","content":"x","expect_size":99999999999999999999})"),
        Status::InvalidArgument));
    CHECK(read_file(root / "a.txt") == "keep");
    CHECK(!has_temp_file(root));
}

// 判定顺序钉死（设计稿 §4.2）：守卫字段类型错误先于路径白名单；
// 白名单越界先于守卫内容判定（守卫不但不白名单越权）。
void test_decision_order() {
    CommandRegistry registry;
    const fs::path root = g_temp / "order";
    fs::create_directories(root);
    (void)register_fs_commands(registry, FsOptions{{root}});
    write_file(g_temp / "outside.txt", "secret");

    const std::string escaped = R"({"path":"../outside.txt","content":"x","expect_mtime":1})";
    auto forbidden = registry.invoke("fs.write", escaped);
    CHECK(failed_with(forbidden, Status::Forbidden));
    CHECK(read_file(g_temp / "outside.txt") == "secret");

    const std::string bad_guard = R"({"path":"../outside.txt","content":"x","if_exists":"nope"})";
    auto invalid = registry.invoke("fs.write", bad_guard);
    CHECK(failed_with(invalid, Status::InvalidArgument));

    auto forbidden_atomic = registry.invoke("fs.write_atomic", escaped);
    CHECK(failed_with(forbidden_atomic, Status::Forbidden));
    CHECK(read_file(g_temp / "outside.txt") == "secret");
    CHECK(!has_temp_file(root));
}

// 冲突 detail 三要素：期望值、实际观测、改法齐备，供前端分流展示。
void test_conflict_detail_elements() {
    CommandRegistry registry;
    const fs::path root = g_temp / "detail";
    fs::create_directories(root);
    (void)register_fs_commands(registry, FsOptions{{root}});

    CHECK(registry.invoke("fs.write", R"({"path":"a.txt","content":"12345"})").has_value());
    auto blocked = registry.invoke("fs.write", R"({"path":"a.txt","content":"x","expect_size":4})");
    CHECK(failed_with(blocked, Status::Conflict));
    CHECK(detail_has(blocked, "期望 size=4"));
    CHECK(detail_has(blocked, "实际 size=5"));
    CHECK(detail_has(blocked, "修复"));
    CHECK(detail_has(blocked, "fs.write"));
}

}  // namespace

int main() {
    g_temp = fs::temp_directory_path() / "fns_fs_guard_test";
    std::error_code ec;
    fs::remove_all(g_temp, ec);
    fs::create_directories(g_temp, ec);

    test_legacy_byte_identical();
    test_if_exists_fail();
    test_expect_mtime();
    test_expect_size();
    test_invalid_guard_values();
    test_decision_order();
    test_conflict_detail_elements();

    fs::remove_all(g_temp, ec);

    if (g_failures == 0) {
        std::printf("fs_write_guard_test: ALL PASS\n");
        return 0;
    }
    std::fprintf(stderr, "fs_write_guard_test: %d failure(s)\n", g_failures);
    return 1;
}
