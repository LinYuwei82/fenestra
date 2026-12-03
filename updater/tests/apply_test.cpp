#include <cstdio>
#include <cstdlib>
#include <filesystem>
#include <fstream>
#include <functional>
#include <memory>
#include <string>
#include <string_view>
#include <system_error>
#include <vector>

#if !defined(_WIN32)
#include <sys/wait.h>
#include <unistd.h>
#endif

#include "apply_detail.h"
#include "fns/updater/apply.h"
#include "fns/updater/error.h"

// 本文件专门覆盖已弃用的平台自动分发重载；生产代码不得调用，
// 由 scripts/check_deprecated_apply.py 在 CI 中做静态闸门。
#if defined(__GNUC__) || defined(__clang__)
#pragma GCC diagnostic ignored "-Wdeprecated-declarations"
#elif defined(_MSC_VER)
#pragma warning(disable : 4996)
#endif

namespace {

using namespace fns::updater;
namespace fs = std::filesystem;

int g_failures = 0;
fs::path g_temp;
[[maybe_unused]] fs::path g_self;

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

// ---------- 可插拔策略 ----------

class FakeStrategy final : public ApplyStrategy {
   public:
    explicit FakeStrategy(std::expected<fs::path, UpdateError> result)
        : result_(std::move(result)) {}

    std::expected<fs::path, UpdateError> apply(const fs::path& package) override {
        applied_package = package;
        return result_;
    }

    fs::path applied_package;
    std::expected<fs::path, UpdateError> result_;
};

void test_strategy_dispatch() {
    const fs::path package = g_temp / "fake-package.bin";
    write_file(package, "data");

    FakeStrategy ok(fs::path("/custom/installed"));
    auto applied = apply_update(package, ok);
    CHECK(applied.has_value());
    if (applied) {
        CHECK(*applied == fs::path("/custom/installed"));
    }
    CHECK(ok.applied_package == package);

    FakeStrategy failing{std::unexpected(UpdateError::ApplyUnsupported)};
    auto failed = apply_update(package, failing);
    CHECK(!failed.has_value());
    CHECK(failed.error() == UpdateError::ApplyUnsupported);

    // 包不存在时不进入策略。
    FakeStrategy untouched(fs::path("/nope"));
    auto missing = apply_update(g_temp / "missing.bin", untouched);
    CHECK(!missing.has_value());
    CHECK(missing.error() == UpdateError::IoError);
    CHECK(untouched.applied_package.empty());
}

void test_green_tree_strategy() {
    const fs::path root = g_temp / "green_root";
    fs::create_directories(root / "sub");
    write_file(root / "old.txt", "old");

    const fs::path package = g_temp / "green_pkg";
    fs::create_directories(package / "sub");
    write_file(package / "new.txt", "new-tree");
    write_file(package / "sub" / "nested.txt", "nested");

    auto strategy = make_green_tree_strategy(root);
    auto applied = apply_update(package, *strategy);
    CHECK(applied.has_value());
    if (applied) {
        CHECK(*applied == root);
    }
    CHECK(!fs::exists(root / "old.txt"));
    CHECK(read_file(root / "new.txt") == "new-tree");
    CHECK(read_file(root / "sub" / "nested.txt") == "nested");
    CHECK(read_file(fs::path(root.string() + ".old") / "old.txt") == "old");
    CHECK(!fs::exists(fs::path(root.string() + ".new")));

    // 包必须是目录。
    const fs::path file_package = g_temp / "green_file.pkg";
    write_file(file_package, "not-a-dir");
    auto file_strategy = make_green_tree_strategy(g_temp / "green_root_2");
    auto rejected = apply_update(file_package, *file_strategy);
    CHECK(!rejected.has_value());
    CHECK(rejected.error() == UpdateError::IoError);
}

void test_nsis_strategy() {
    const fs::path package = g_temp / "setup with space.exe";
    write_file(package, "installer");

    std::string captured;
    NsisOptions options;
    options.silent_args = "/S /D=C:\\Program Files\\App";
    options.installed_path = g_temp / "installed";
    options.runner = [&captured](const std::string& command) {
        captured = command;
        return 0;
    };
    auto strategy = make_nsis_strategy(options);
    auto applied = apply_update(package, *strategy);
    CHECK(applied.has_value());
    if (applied) {
        CHECK(*applied == g_temp / "installed");
    }
    CHECK(captured.find(package.string()) != std::string::npos);
    CHECK(captured.find("/S") != std::string::npos);
    CHECK(captured.find('"') != std::string::npos);

    // 安装器非零退出码 → IoError。
    NsisOptions failing_options;
    failing_options.runner = [](const std::string&) { return 7; };
    auto failing = make_nsis_strategy(failing_options);
    auto failed = apply_update(package, *failing);
    CHECK(!failed.has_value());
    CHECK(failed.error() == UpdateError::IoError);

#if !defined(_WIN32)
    // 未注入 runner 时，非 Windows 平台不执行安装器。
    auto default_strategy = make_nsis_strategy();
    auto unsupported = apply_update(package, *default_strategy);
    CHECK(!unsupported.has_value());
    CHECK(unsupported.error() == UpdateError::ApplyUnsupported);
#endif
}

void test_platform_strategy_unsupported() {
    const fs::path package = g_temp / "platform.pkg";
    write_file(package, "data");

#if !defined(__linux__)
    auto appimage = make_appimage_strategy();
    auto image_result = apply_update(package, *appimage);
    CHECK(!image_result.has_value());
    CHECK(image_result.error() == UpdateError::ApplyUnsupported);
#endif
#if !defined(__APPLE__)
    auto bundle = make_app_bundle_strategy();
    auto bundle_result = apply_update(package, *bundle);
    CHECK(!bundle_result.has_value());
    CHECK(bundle_result.error() == UpdateError::ApplyUnsupported);
#endif
}

// ---------- §13.2 pre_apply 回调点 ----------

class PreApplyStrategy final : public ApplyStrategy {
   public:
    explicit PreApplyStrategy(bool allow) : allow_(allow) {}

    bool pre_apply(const fs::path& package) override {
        ++pre_calls;
        pre_package = package;
        return allow_;
    }

    std::expected<fs::path, UpdateError> apply(const fs::path& package) override {
        ++apply_calls;
        applied_package = package;
        return package;
    }

    int pre_calls = 0;
    int apply_calls = 0;
    fs::path pre_package;
    fs::path applied_package;
    bool allow_ = true;
};

void test_pre_apply() {
    const fs::path package = g_temp / "pre-apply.pkg";
    write_file(package, "data");

    PreApplyStrategy veto(false);
    auto cancelled = apply_update(package, veto);
    CHECK(!cancelled.has_value());
    CHECK(cancelled.error() == UpdateError::Cancelled);
    CHECK(veto.pre_calls == 1);
    CHECK(veto.pre_package == package);
    CHECK(veto.apply_calls == 0);  // 否决即中止，不得进入 apply。

    PreApplyStrategy allow(true);
    auto done = apply_update(package, allow);
    CHECK(done.has_value());
    CHECK(allow.pre_calls == 1);
    CHECK(allow.apply_calls == 1);

    // 默认实现放行：存量策略零改动。
    FakeStrategy legacy(fs::path("/installed"));
    auto legacy_result = apply_update(package, legacy);
    CHECK(legacy_result.has_value());

    // 包不存在先短路 IoError，pre_apply 不被调用。
    PreApplyStrategy untouched(true);
    auto missing = apply_update(g_temp / "missing-pre.pkg", untouched);
    CHECK(!missing.has_value());
    CHECK(missing.error() == UpdateError::IoError);
    CHECK(untouched.pre_calls == 0);
}

#if !defined(_WIN32)
// ---------- §13.1 relaunch(argv)：execv 后 argv 完整往返 ----------

// --relaunched 探针：被 relaunch 的新映像把收到的 argv（含 argv[0]）NUL 分隔
// 写入标记文件后立即退出。
bool handle_relaunch_probe(int argc, char** argv) {
    if (argc < 3 || std::string(argv[1]) != "--relaunched") {
        return false;
    }
    std::string body = argv[0];
    body.push_back('\0');
    for (int i = 3; i < argc; ++i) {
        body += argv[i];
        body.push_back('\0');
    }
    write_file(argv[2], body);
    _exit(0);
    return true;
}

std::vector<std::string> split_nul(std::string_view raw) {
    std::vector<std::string> out;
    std::size_t start = 0;
    for (std::size_t i = 0; i < raw.size(); ++i) {
        if (raw[i] == '\0') {
            out.emplace_back(raw.substr(start, i - start));
            start = i + 1;
        }
    }
    return out;
}

void test_relaunch_argv() {
    const fs::path marker = g_temp / "relaunch-argv.bin";
    const std::vector<std::string> args = {"--relaunched", marker.string(), "has space",
                                           "中文-名.md", "--flag=1"};
    const pid_t child = ::fork();
    CHECK(child >= 0);
    if (child == 0) {
        fns::updater::relaunch(g_self, args);
        _exit(127);  // 仅 relaunch 失败时可达。
    }
    int status = -1;
    ::waitpid(child, &status, 0);
    CHECK(WIFEXITED(status));
    CHECK(WEXITSTATUS(status) == 0);
    const auto got = split_nul(read_file(marker));
    // 落盘 = argv[0]（框架补的 exe）+ 探针业务参数（--relaunched 与 marker 路径被消耗）。
    CHECK(got.size() == args.size() - 1);
    if (got.size() == args.size() - 1) {
        CHECK(got[0] == g_self.string());
        for (std::size_t i = 1; i < got.size(); ++i) {
            CHECK(got[i] == args[i + 1]);
        }
    }

    // 不存在的二进制：relaunch 返回 false，调用方继续。
    CHECK(!fns::updater::relaunch(g_self.parent_path() / "no-such-binary-fns", {}));
}
#endif  // !defined(_WIN32)

}  // namespace

int main(int argc, char** argv) {
#if defined(_WIN32)
    (void)argc;
    (void)argv;  // argv 消费路径（relaunch 探针/自身路径）仅存在于 POSIX 分支。
#else
    // relaunch 探针模式：execv 后的新映像走这里，只落 argv 快照。
    if (handle_relaunch_probe(argc, argv)) {
        return 0;
    }
    std::error_code self_ec;
    g_self = fs::canonical(argv[0], self_ec);
    if (self_ec) {
        g_self = fs::path(argv[0]);
    }
#endif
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
    test_strategy_dispatch();
    test_green_tree_strategy();
    test_nsis_strategy();
    test_platform_strategy_unsupported();
    test_pre_apply();
#if !defined(_WIN32)
    test_relaunch_argv();
#endif

    fs::remove_all(g_temp, ec);

    if (g_failures == 0) {
        std::printf("apply_test: ALL PASS\n");
        return 0;
    }
    std::fprintf(stderr, "apply_test: %d failure(s)\n", g_failures);
    return 1;
}
