#include <cstdio>
#include <cstdlib>
#include <filesystem>
#include <fstream>
#include <string>
#include <string_view>
#include <system_error>

#include "apply_detail.h"
#include "fns/updater/apply.h"
#include "fns/updater/error.h"

namespace {

using namespace fns::updater;
namespace fs = std::filesystem;

int g_failures = 0;
fs::path g_temp;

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

#if !defined(_WIN32)
fs::path old_path_of(const fs::path& current) { return fs::path(current.string() + ".old"); }
fs::path new_path_of(const fs::path& current) { return fs::path(current.string() + ".new"); }

// ---------- AppImage 原地替换 ----------

void test_appimage_replace() {
    const fs::path appimage = g_temp / "MyApp.AppImage";
    write_file(appimage, "old-payload");
    const fs::path package = g_temp / "new.AppImage";
    write_file(package, "new-payload");

    auto applied = fns::updater::detail::replace_appimage(package, appimage);
    CHECK(applied.has_value());
    if (applied) {
        CHECK(*applied == appimage);
    }
    CHECK(read_file(appimage) == "new-payload");
    CHECK(read_file(old_path_of(appimage)) == "old-payload");
    CHECK(!fs::exists(new_path_of(appimage)));

    // 可执行位继承。
    const auto perms = fs::status(appimage).permissions();
    CHECK((perms & fs::perms::owner_exec) != fs::perms::none);

    // 再次安装：先清理上次备份，再交换。
    write_file(package, "newer-payload");
    auto second = fns::updater::detail::replace_appimage(package, appimage);
    CHECK(second.has_value());
    CHECK(read_file(appimage) == "newer-payload");
    CHECK(read_file(old_path_of(appimage)) == "new-payload");
}

void test_appimage_missing_current() {
    auto applied = fns::updater::detail::replace_appimage(g_temp / "pkg", g_temp / "nope");
    CHECK(!applied.has_value());
    CHECK(applied.error() == UpdateError::IoError);
}
#endif  // !defined(_WIN32)

#if defined(__linux__)
// ---------- apply_update 分发（经 APPIMAGE 环境变量） ----------

void test_apply_dispatch_linux() {
    const fs::path appimage = g_temp / "Dispatch.AppImage";
    write_file(appimage, "old");
    const fs::path package = g_temp / "dispatch-new.AppImage";
    write_file(package, "new");

    setenv("APPIMAGE", appimage.c_str(), 1);
    auto applied = apply_update(package);
    CHECK(applied.has_value());
    if (applied) {
        CHECK(*applied == appimage);
    }
    CHECK(read_file(appimage) == "new");
    unsetenv("APPIMAGE");
}

void test_apply_dispatch_no_self_location() {
    unsetenv("APPIMAGE");
    write_file(g_temp / "whatever.pkg", "data");
    auto applied = apply_update(g_temp / "whatever.pkg");
    CHECK(!applied.has_value());
    CHECK(applied.error() == UpdateError::ApplyUnsupported);
}
#endif  // defined(__linux__)

#if defined(__APPLE__)
// ---------- .app bundle 交换（真实 zip，ditto 打包/解包） ----------

void test_app_bundle_swap() {
    // 构造当前 bundle。
    const fs::path root = g_temp / "bundle_case";
    fs::create_directories(root / "MyApp.app/Contents/MacOS");
    write_file(root / "MyApp.app/Contents/MacOS/MyApp", "old-binary");
    write_file(root / "MyApp.app/Contents/Info.plist", "old-plist");

    // 构造新 bundle 并打成 zip（--keepParent 保留顶层 MyApp.app）。
    const fs::path new_root = g_temp / "new_bundle";
    fs::create_directories(new_root / "MyApp.app/Contents/MacOS");
    write_file(new_root / "MyApp.app/Contents/MacOS/MyApp", "new-binary");
    write_file(new_root / "MyApp.app/Contents/Info.plist", "new-plist");
    const fs::path package = g_temp / "MyApp.zip";
    // 测试路径不含空格/单引号，直接拼命令。
    const std::string cmd = "/usr/bin/ditto -c -k --keepParent '" +
                            (new_root / "MyApp.app").string() + "' '" + package.string() + "'";
    CHECK(std::system(cmd.c_str()) == 0);

    auto applied = fns::updater::detail::swap_app_bundle(package, root / "MyApp.app");
    CHECK(applied.has_value());
    if (applied) {
        CHECK(*applied == root / "MyApp.app");
    }
    CHECK(read_file(root / "MyApp.app/Contents/MacOS/MyApp") == "new-binary");
    CHECK(read_file(root / "MyApp.app/Contents/Info.plist") == "new-plist");
    CHECK(read_file(old_path_of(root / "MyApp.app") / "Contents/MacOS/MyApp") == "old-binary");
    CHECK(!fs::exists(root / ".fns_update_staging"));
}

void test_app_bundle_rejects_non_bundle() {
    auto applied = fns::updater::detail::swap_app_bundle(g_temp / "x.zip", g_temp / "not_bundle");
    CHECK(!applied.has_value());
    CHECK(applied.error() == UpdateError::IoError);
}
#endif  // defined(__APPLE__)

#if defined(_WIN32)
void test_windows_unsupported() {
    write_file(g_temp / "pkg.exe", "data");
    auto applied = apply_update(g_temp / "pkg.exe");
    CHECK(!applied.has_value());
    CHECK(applied.error() == UpdateError::ApplyUnsupported);
}
#endif

}  // namespace

int main() {
    g_temp = fs::temp_directory_path() / "fns_apply_test";
    std::error_code ec;
    fs::remove_all(g_temp, ec);
    fs::create_directories(g_temp, ec);

#if !defined(_WIN32)
    test_appimage_replace();
    test_appimage_missing_current();
#endif
#if defined(__linux__)
    test_apply_dispatch_linux();
    test_apply_dispatch_no_self_location();
#endif
#if defined(__APPLE__)
    test_app_bundle_swap();
    test_app_bundle_rejects_non_bundle();
#endif
#if defined(_WIN32)
    test_windows_unsupported();
#endif

    fs::remove_all(g_temp, ec);

    if (g_failures == 0) {
        std::printf("apply_test: ALL PASS\n");
        return 0;
    }
    std::fprintf(stderr, "apply_test: %d failure(s)\n", g_failures);
    return 1;
}
