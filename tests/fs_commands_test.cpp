#include <cstdio>
#include <filesystem>
#include <fstream>
#include <string>
#include <string_view>
#include <system_error>

#if defined(_WIN32)
#define WIN32_LEAN_AND_MEAN
#define NOMINMAX
#include <windows.h>
#endif

#include "fns/command_runtime.h"
#include "fns/kernel/fs_commands.h"
#include "fns/kernel/log.h"

namespace {

using namespace fns::kernel;
namespace fs = std::filesystem;

int g_failures = 0;
fs::path g_temp;

// UTF-8 → 原生路径：Windows 的 fs::path(std::string) 按 ACP 解读，直接用
// UTF-8 字节构造会把中文名落到另一个文件；测试侧构造期望路径同样必须
// 显式按 UTF-8 转换，否则失败会误报成命令实现的问题。
fs::path path_from_utf8(std::string_view text) {
#if defined(_WIN32)
    if (text.empty()) {
        return {};
    }
    const int size =
        MultiByteToWideChar(CP_UTF8, 0, text.data(), static_cast<int>(text.size()), nullptr, 0);
    if (size <= 0) {
        return fs::path(std::string(text));
    }
    std::wstring wide(static_cast<std::size_t>(size), L'\0');
    MultiByteToWideChar(CP_UTF8, 0, text.data(), static_cast<int>(text.size()), wide.data(), size);
    return fs::path(wide);
#else
    return fs::path(std::string(text));
#endif
}

// 原生路径 → UTF-8：Windows 的 path::string() 按 ACP 窄化，直接拼进 JSON
// 会让被测命令按 UTF-8 解读时失真（用户名等含中文时必现）。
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

// 判定 Error 信封 detail 是否包含子串。
bool detail_contains(const CommandResult& result, std::string_view needle) {
    return result && result->find(needle) != std::string::npos;
}

void test_registration_and_capabilities() {
    CommandRegistry registry;
    const int registered = register_fs_commands(registry, FsOptions{{g_temp}});
    CHECK(registered == 5);
    CHECK(registry.size() == 5);

    // capability 与命令名一一对应，网关据此接 CapabilityPolicy。
    for (const char* name :
         {"fs.read", "fs.write", "fs.write_atomic", "fs.stat", "fs.list"}) {
        const CommandDescriptor* descriptor = registry.find(name);
        CHECK(descriptor != nullptr);
        if (descriptor) {
            CHECK(descriptor->capability == name);
            CHECK(descriptor->exec_on == ExecOn::Worker);
            CHECK(descriptor->serial);
        }
    }

    // 重名注册被拒绝，返回数量减少；字段写全避免 GCC missing-initializers 警告。
    CommandRegistry again;
    (void)again.add(
        CommandDescriptor{.name = "fs.read",
                          .capability = "",
                          .exec_on = ExecOn::Worker,
                          .timeout_ms = 30000,
                          .one_way = false,
                          .serial = false,
                          .sync_ok = false,
                          .handler = [](std::string_view) { return std::string("dup"); }});
    CHECK(register_fs_commands(again, FsOptions{{g_temp}}) == 4);
}

void test_read_write_roundtrip() {
    CommandRegistry registry;
    const fs::path root = g_temp / "rw";
    fs::create_directories(root);
    (void)register_fs_commands(registry, FsOptions{{root}});

    auto written = registry.invoke("fs.write", R"({"path":"notes/a.txt","content":"hello"})");
    CHECK(written.has_value());
    CHECK(read_file(root / "notes/a.txt") == "hello");

    auto read_back = registry.invoke("fs.read", R"({"path":"notes/a.txt"})");
    CHECK(detail_contains(read_back, "\"content\":\"hello\""));
    CHECK(detail_contains(read_back, "\"size\":5"));

    // 绝对路径（白名单内）同样可用；路径进 JSON 须经转义（Windows 反斜杠）。
    const std::string abs = utf8_from_path(root / "notes/a.txt");
    auto abs_read = registry.invoke("fs.read", "{\"path\":\"" + json_escape(abs) + "\"}");
    CHECK(detail_contains(abs_read, "\"content\":\"hello\""));

    // 覆盖写。
    auto overwrite = registry.invoke("fs.write", R"({"path":"notes/a.txt","content":"v2"})");
    CHECK(overwrite.has_value());
    CHECK(read_file(root / "notes/a.txt") == "v2");
}

void test_list() {
    CommandRegistry registry;
    const fs::path root = g_temp / "list";
    fs::create_directories(root / "sub");
    write_file(root / "a.txt", "12345");
    (void)register_fs_commands(registry, FsOptions{{root}});

    auto listed = registry.invoke("fs.list", R"({"path":"."})");
    CHECK(listed.has_value());
    if (listed) {
        CHECK(listed->find("\"name\":\"a.txt\"") != std::string::npos);
        CHECK(listed->find("\"name\":\"sub\"") != std::string::npos);
        CHECK(listed->find("\"type\":\"dir\"") != std::string::npos);
        CHECK(listed->find("\"size\":5") != std::string::npos);
        CHECK(listed->find("\"truncated\":false") != std::string::npos);
    }
}

// 目录内是否残留原子写的临时文件。
bool has_temp_file(const fs::path& directory) {
    std::error_code ec;
    for (const fs::directory_entry& entry : fs::directory_iterator(directory, ec)) {
        if (entry.path().filename().string().find(".fns-tmp-") != std::string::npos) {
            return true;
        }
    }
    return false;
}

// fs.stat：单路径存在性/类型/大小/mtime；不能顺带枚举目录内容。
void test_stat() {
    CommandRegistry registry;
    const fs::path root = g_temp / "stat";
    fs::create_directories(root / "sub");
    write_file(root / "a.txt", "12345");
    (void)register_fs_commands(registry, FsOptions{{root}});

    auto file = registry.invoke("fs.stat", R"({"path":"a.txt"})");
    CHECK(detail_contains(file, "\"exists\":true"));
    CHECK(detail_contains(file, "\"type\":\"file\""));
    CHECK(detail_contains(file, "\"size\":5"));
    // mtime 必须是非零的 Unix 毫秒时间戳（自动保存基线用）。
    CHECK(file && file->find("\"mtime\":0") == std::string::npos);
    CHECK(detail_contains(file, "\"mtime\":"));

    auto dir = registry.invoke("fs.stat", R"({"path":"sub"})");
    CHECK(detail_contains(dir, "\"exists\":true"));
    CHECK(detail_contains(dir, "\"type\":\"dir\""));
    // 目录查询只回类型/元数据，不返回任何子项。
    CHECK(dir && dir->find("\"entries\"") == std::string::npos);

    auto missing = registry.invoke("fs.stat", R"({"path":"nope.txt"})");
    CHECK(detail_contains(missing, "\"exists\":false"));
    CHECK(detail_contains(missing, "\"type\":\"none\""));
    CHECK(detail_contains(missing, "\"size\":0"));
    CHECK(detail_contains(missing, "\"mtime\":0"));

    // 白名单边界与 fs.read 一致：越界一律 Forbidden。
    auto outside = registry.invoke("fs.stat", R"({"path":"../../outside.txt"})");
    CHECK(!outside.has_value());
    if (!outside) {
        CHECK(outside.error().code == Status::Forbidden);
    }

    // 枚举请求必须被拒绝：payload 只允许 path，附加字段即 invalid_argument。
    for (const char* payload : {R"({"path":".","list":true})",
                                R"({"path":".","entries":true})",
                                R"({"path":".","recursive":true})"}) {
        auto denied = registry.invoke("fs.stat", payload);
        CHECK(!denied.has_value());
        if (!denied) {
            CHECK(denied.error().code == Status::InvalidArgument);
            CHECK(denied.error().detail.find("fs.stat 只接受单路径查询") !=
                  std::string::npos);
            CHECK(denied.error().detail.find("fs.list") != std::string::npos);
        }
    }

    // 语法错误沿用统一的 invalid_argument 形态。
    auto bad = registry.invoke("fs.stat", "not json");
    CHECK(!bad.has_value() && bad.error().code == Status::InvalidArgument);
}

// fs.write_atomic：临时文件 + rename；失败时目标不变、临时文件不残留。
void test_atomic_write() {
    CommandRegistry registry;
    const fs::path root = g_temp / "atomic";
    fs::create_directories(root);
    (void)register_fs_commands(registry, FsOptions{{root}});

    // 成功路径：内容正确，且不留下临时文件。
    auto written = registry.invoke("fs.write_atomic", R"({"path":"a.txt","content":"v1"})");
    CHECK(written.has_value());
    CHECK(read_file(root / "a.txt") == "v1");
    CHECK(!has_temp_file(root));

    // 覆盖已有文件：整体替换为新内容。
    auto replaced = registry.invoke("fs.write_atomic", R"({"path":"a.txt","content":"v2"})");
    CHECK(replaced.has_value());
    CHECK(read_file(root / "a.txt") == "v2");
    CHECK(!has_temp_file(root));

    // 替换阶段失败：目标是目录，rename 必然失败。
    // 断言目录内原文件字节不变，且临时文件已被清理。
    const fs::path dir_target = root / "dir-target";
    fs::create_directories(dir_target);
    write_file(dir_target / "keep.txt", "keep");
    auto failed =
        registry.invoke("fs.write_atomic", R"({"path":"dir-target","content":"boom"})");
    CHECK(!failed.has_value());
    if (!failed) {
        CHECK(failed.error().code == Status::Failed);
        CHECK(failed.error().detail.find("目标文件保持原样") != std::string::npos);
    }
    CHECK(read_file(dir_target / "keep.txt") == "keep");
    CHECK(!has_temp_file(root));

    // 超过写入上限：在落临时文件前拒绝，目标保持原字节。
    FsOptions small;
    small.roots = {root};
    small.max_write_bytes = 2;
    CommandRegistry limited;
    (void)register_fs_commands(limited, small);
    auto too_big =
        limited.invoke("fs.write_atomic", R"({"path":"a.txt","content":"12345"})");
    CHECK(!too_big.has_value() && too_big.error().code == Status::InvalidArgument);
    CHECK(read_file(root / "a.txt") == "v2");
    CHECK(!has_temp_file(root));

    // 参数缺失沿用统一的 invalid_argument 形态。
    auto missing = registry.invoke("fs.write_atomic", R"({"path":"x.txt"})");
    CHECK(!missing.has_value() && missing.error().code == Status::InvalidArgument);
}

void test_path_escaping() {
    CommandRegistry registry;
    const fs::path root = g_temp / "escape";
    fs::create_directories(root);
    (void)register_fs_commands(registry, FsOptions{{root}});

    // 相对路径穿越：canonical 后越界，拒绝且 detail 指向白名单配置。
    auto escape = registry.invoke("fs.read", R"({"path":"../../outside.txt"})");
    CHECK(!escape.has_value());
    if (!escape) {
        CHECK(escape.error().code == Status::Forbidden);
        CHECK(escape.error().detail.find("fs.roots") != std::string::npos);
    }

    // 白名单外的绝对路径：拒绝。
    const std::string outside = utf8_from_path(g_temp / "outside.txt");
    write_file(g_temp / "outside.txt", "secret");
    auto abs_escape = registry.invoke("fs.read", "{\"path\":\"" + json_escape(outside) + "\"}");
    CHECK(!abs_escape.has_value());
    if (!abs_escape) {
        CHECK(abs_escape.error().code == Status::Forbidden);
    }

    // 空白名单 fail-closed：路径类拒绝统一归 Forbidden，detail 指向修复字段。
    CommandRegistry closed;
    (void)register_fs_commands(closed, FsOptions{});
    auto denied = closed.invoke("fs.read", R"({"path":"a.txt"})");
    CHECK(!denied.has_value());
    if (!denied) {
        CHECK(denied.error().code == Status::Forbidden);
        CHECK(denied.error().detail.find("FsOptions::roots") != std::string::npos);
    }
}

void test_limits_and_errors() {
    CommandRegistry registry;
    const fs::path root = g_temp / "limits";
    fs::create_directories(root);
    write_file(root / "big.txt", "0123456789");
    FsOptions options;
    options.roots = {root};
    options.max_read_bytes = 4;
    options.max_write_bytes = 4;
    (void)register_fs_commands(registry, options);

    auto too_big = registry.invoke("fs.read", R"({"path":"big.txt"})");
    CHECK(!too_big.has_value());
    if (!too_big) {
        CHECK(too_big.error().code == Status::InvalidArgument);
        CHECK(too_big.error().detail.find("max_read_bytes") != std::string::npos);
    }

    auto write_too_big = registry.invoke("fs.write", R"({"path":"out.txt","content":"12345"})");
    CHECK(!write_too_big.has_value());
    if (!write_too_big) {
        CHECK(write_too_big.error().detail.find("max_write_bytes") != std::string::npos);
    }
    CHECK(!fs::exists(root / "out.txt"));  // 超限不应产生半成品文件

    // 参数不合法：JSON 损坏 / 缺字段 / 文件不存在。
    auto bad_json = registry.invoke("fs.read", "not json");
    CHECK(!bad_json.has_value() && bad_json.error().code == Status::InvalidArgument);
    auto missing_field = registry.invoke("fs.write", R"({"path":"x.txt"})");
    CHECK(!missing_field.has_value() && missing_field.error().code == Status::InvalidArgument);
    auto not_found = registry.invoke("fs.read", R"({"path":"nope.txt"})");
    CHECK(!not_found.has_value() && not_found.error().code == Status::NotFound);
}

// 非 ASCII 路径往返：命令行路径约定是 UTF-8，Windows 的 fs::path(std::string)
// 按 ACP 解读会直接抛异常（狗粮 #25 后续 H255 实测裸 failed），边界必须显式转换。
void test_utf8_path_roundtrip() {
    CommandRegistry registry;
    const fs::path root = g_temp / "utf8";
    fs::create_directories(root);
    (void)register_fs_commands(registry, FsOptions{{root}});

    const std::string name = "scada13周学习对话存档.md";
    const std::string rel = "{\"path\":\"" + json_escape(name) + "\",\"content\":\"中文内容\"}";
    auto written = registry.invoke("fs.write", rel);
    CHECK(written.has_value());
    CHECK(read_file(root / path_from_utf8(name)) == "中文内容");

    auto read_back = registry.invoke("fs.read", "{\"path\":\"" + json_escape(name) + "\"}");
    CHECK(read_back.has_value());
    if (read_back) {
        CHECK(read_back->find("\"content\":\"中文内容\"") != std::string::npos);
    }

    // fs.list 回传的 UTF-8 文件名不应被 ACP 窄化成乱码。
    auto listed = registry.invoke("fs.list", R"({"path":"."})");
    CHECK(listed.has_value());
    if (listed) {
        CHECK(listed->find(json_escape(name)) != std::string::npos);
    }
}

}  // namespace

int main() {
    g_temp = fs::temp_directory_path() / "fns_fs_test";
    std::error_code ec;
    fs::remove_all(g_temp, ec);
    fs::create_directories(g_temp, ec);
    write_file(g_temp / "outside.txt", "secret");

    test_registration_and_capabilities();
    test_read_write_roundtrip();
    test_list();
    test_stat();
    test_atomic_write();
    test_path_escaping();
    test_limits_and_errors();
    test_utf8_path_roundtrip();

    fs::remove_all(g_temp, ec);

    if (g_failures == 0) {
        std::printf("fs_commands_test: ALL PASS\n");
        return 0;
    }
    std::fprintf(stderr, "fs_commands_test: %d failure(s)\n", g_failures);
    return 1;
}
