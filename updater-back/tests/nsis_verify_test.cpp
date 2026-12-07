#include <cstdio>
#include <cstdlib>
#include <filesystem>
#include <fstream>
#include <optional>
#include <string>
#include <string_view>
#include <system_error>
#include <vector>

#include "apply_detail.h"
#include "fns/updater_back/apply.h"
#include "fns/updater_back/error.h"

// fenestra#17 WP2：NSIS 装后校验契约矩阵（docs/updater-win-apply.md §8 自动验证）。
// 注入 runner 与 version_probe，三平台可跑；默认执行路径与真 PE 回读在真机档验收。

namespace {

using namespace fns::updater_back;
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

void write_file(const fs::path& path, std::string_view content) {
    std::ofstream out(path, std::ios::binary | std::ios::trunc);
    out << content;
}

// 场景 4：rc=0、已落地、版本相符 → 成功且返回 installed_path。
void test_verify_pass() {
    const fs::path package = g_temp / "setup-pass.exe";
    write_file(package, "installer");
    const fs::path installed = g_temp / "installed-pass";
    write_file(installed, "app-exe");

    int probe_calls = 0;
    NsisOptions options;
    options.installed_path = installed;
    options.expected_version = "0.3.1";
    options.runner = [](const std::string&) { return 0; };
    options.version_probe = [&probe_calls](const fs::path& exe) -> std::expected<std::string, UpdateError> {
        ++probe_calls;
        if (exe.filename() != "installed-pass") {
            return std::unexpected(UpdateError::IoError);
        }
        return std::string("0.3.1");
    };
    auto strategy = make_nsis_strategy(options);
    auto applied = apply_update(package, *strategy);
    CHECK(applied.has_value());
    CHECK(applied.value_or(fs::path{}) == installed);
    CHECK(probe_calls == 1);
}

// 场景 1（假成功母题）：rc=0 但未落地 → ApplyVerifyFailed。
void test_verify_missing_install() {
    const fs::path package = g_temp / "setup-missing.exe";
    write_file(package, "installer");

    NsisOptions options;
    options.installed_path = g_temp / "never-created";
    options.runner = [](const std::string&) { return 0; };
    auto strategy = make_nsis_strategy(options);
    auto applied = apply_update(package, *strategy);
    CHECK(!applied.has_value());
    CHECK(applied.error() == UpdateError::ApplyVerifyFailed);
}

// 场景 2：已落地但版本不符 → ApplyVerifyFailed。
void test_verify_version_mismatch() {
    const fs::path package = g_temp / "setup-oldver.exe";
    write_file(package, "installer");
    const fs::path installed = g_temp / "installed-oldver";
    write_file(installed, "app-exe");

    NsisOptions options;
    options.installed_path = installed;
    options.expected_version = "0.3.1";
    options.runner = [](const std::string&) { return 0; };
    options.version_probe = [&installed](const fs::path&) -> std::expected<std::string, UpdateError> {
        (void)installed;
        return std::string("0.3.0");
    };
    auto strategy = make_nsis_strategy(options);
    auto applied = apply_update(package, *strategy);
    CHECK(!applied.has_value());
    CHECK(applied.error() == UpdateError::ApplyVerifyFailed);
}

// 场景 3：probe 读不到 / 读出非法串 → ApplyVerifyFailed（M-D 与 M-E 解析失败分支）。
void test_verify_version_unreadable() {
    const fs::path package = g_temp / "setup-novver.exe";
    write_file(package, "installer");
    const fs::path installed = g_temp / "installed-novver";
    write_file(installed, "app-exe");

    NsisOptions broken_probe;
    broken_probe.installed_path = installed;
    broken_probe.expected_version = "0.3.1";
    broken_probe.runner = [](const std::string&) { return 0; };
    broken_probe.version_probe = [](const fs::path&) -> std::expected<std::string, UpdateError> {
        return std::unexpected(UpdateError::IoError);
    };
    auto strategy = make_nsis_strategy(broken_probe);
    auto applied = apply_update(package, *strategy);
    CHECK(!applied.has_value());
    CHECK(applied.error() == UpdateError::ApplyVerifyFailed);

    NsisOptions garbage_probe = broken_probe;
    garbage_probe.version_probe = [](const fs::path&) -> std::expected<std::string, UpdateError> {
        return std::string("not-a-version");
    };
    auto garbage = make_nsis_strategy(garbage_probe);
    auto garbage_result = apply_update(package, *garbage);
    CHECK(!garbage_result.has_value());
    CHECK(garbage_result.error() == UpdateError::ApplyVerifyFailed);
}

// M-E 语义比对（#28 口径）：规范化差异不误杀。
void test_verify_version_normalized() {
    const fs::path package = g_temp / "setup-normalized.exe";
    write_file(package, "installer");
    const fs::path installed = g_temp / "installed-normalized";
    write_file(installed, "app-exe");

    NsisOptions options;
    options.installed_path = installed;
    options.expected_version = "1.2.3";
    options.runner = [](const std::string&) { return 0; };
    options.version_probe = [](const fs::path&) -> std::expected<std::string, UpdateError> {
        return std::string("1.02.3");
    };
    auto strategy = make_nsis_strategy(options);
    auto applied = apply_update(package, *strategy);
    CHECK(applied.has_value());
}

// 场景 5：expected_version 为空 → 仅存在性判定，probe 不调用。
void test_verify_presence_only() {
    const fs::path package = g_temp / "setup-presence.exe";
    write_file(package, "installer");
    const fs::path installed = g_temp / "installed-presence";
    write_file(installed, "app-exe");

    int probe_calls = 0;
    NsisOptions options;
    options.installed_path = installed;
    options.runner = [](const std::string&) { return 0; };
    options.version_probe = [&probe_calls](const fs::path&) -> std::expected<std::string, UpdateError> {
        ++probe_calls;
        return std::string("9.9.9");
    };
    auto strategy = make_nsis_strategy(options);
    auto applied = apply_update(package, *strategy);
    CHECK(applied.has_value());
    CHECK(applied.value_or(fs::path{}) == installed);
    CHECK(probe_calls == 0);
}

// 场景 6（M-A 收紧）：installed_path 为空 → ApplyVerifyFailed，不再返回包路径。
void test_verify_requires_installed_path() {
    const fs::path package = g_temp / "setup-nopath.exe";
    write_file(package, "installer");

    NsisOptions options;
    options.runner = [](const std::string&) { return 0; };
    auto strategy = make_nsis_strategy(options);
    auto applied = apply_update(package, *strategy);
    CHECK(!applied.has_value());
    CHECK(applied.error() == UpdateError::ApplyVerifyFailed);
}

// 场景 7（闸门顺序）：rc≠0 → IoError，校验与 probe 均不触发。
void test_failure_skips_verify() {
    const fs::path package = g_temp / "setup-rc7.exe";
    write_file(package, "installer");

    int probe_calls = 0;
    NsisOptions options;
    options.installed_path = g_temp / "installed-rc7";
    options.expected_version = "0.3.1";
    options.runner = [](const std::string&) { return 7; };
    options.version_probe = [&probe_calls](const fs::path&) -> std::expected<std::string, UpdateError> {
        ++probe_calls;
        return std::string("0.3.1");
    };
    auto strategy = make_nsis_strategy(options);
    auto applied = apply_update(package, *strategy);
    CHECK(!applied.has_value());
    CHECK(applied.error() == UpdateError::IoError);
    CHECK(probe_calls == 0);
}

// 既有口径回归：注入 runner 捕获命令串（引号与 silent_args 原样透传）。
void test_runner_command_capture() {
    const fs::path package = g_temp / "setup with space.exe";
    write_file(package, "installer");
    const fs::path installed = g_temp / "installed-capture";
    write_file(installed, "app-exe");

    std::string captured;
    NsisOptions options;
    options.silent_args = "/S /D=C:\\Program Files\\App";
    options.installed_path = installed;
    options.runner = [&captured](const std::string& command) {
        captured = command;
        return 0;
    };
    auto strategy = make_nsis_strategy(options);
    auto applied = apply_update(package, *strategy);
    CHECK(applied.has_value());
    const bool has_package = captured.find(package.string()) != std::string::npos;
    CHECK(has_package);
    const bool has_silent = captured.find("/S") != std::string::npos;
    CHECK(has_silent);
    const bool has_quote = captured.find('"') != std::string::npos;
    CHECK(has_quote);
}

// installed_exe：回读目标与存在性目标分离（目录 installed_path＋exe 子路径）。
void test_installed_exe_target() {
    const fs::path package = g_temp / "setup-exedir.exe";
    write_file(package, "installer");
    const fs::path install_dir = g_temp / "installed-dir";
    fs::create_directories(install_dir);
    const fs::path app_exe = install_dir / "mdpad.exe";
    write_file(app_exe, "app-exe");

    fs::path probed;
    NsisOptions options;
    options.installed_path = install_dir;
    options.installed_exe = app_exe;
    options.expected_version = "0.3.1";
    options.runner = [](const std::string&) { return 0; };
    options.version_probe = [&probed](const fs::path& exe) -> std::expected<std::string, UpdateError> {
        probed = exe;
        return std::string("0.3.1");
    };
    auto strategy = make_nsis_strategy(options);
    auto applied = apply_update(package, *strategy);
    CHECK(applied.has_value());
    CHECK(applied.value_or(fs::path{}) == install_dir);
    CHECK(probed == app_exe);
}

#if !defined(_WIN32)
// 非 Windows 未注入 runner → ApplyUnsupported（既有断言维持）。
void test_non_windows_default_unsupported() {
    const fs::path package = g_temp / "setup-default.exe";
    write_file(package, "installer");

    auto strategy = make_nsis_strategy();
    auto applied = apply_update(package, *strategy);
    CHECK(!applied.has_value());
    CHECK(applied.error() == UpdateError::ApplyUnsupported);
}

// 非 Windows 注入 runner＋期望版本但未注入 probe → ApplyVerifyFailed
// （无默认回读能力时不得误通过）。
void test_non_windows_probe_required() {
    const fs::path package = g_temp / "setup-noprobe.exe";
    write_file(package, "installer");
    const fs::path installed = g_temp / "installed-noprobe";
    write_file(installed, "app-exe");

    NsisOptions options;
    options.installed_path = installed;
    options.expected_version = "0.3.1";
    options.runner = [](const std::string&) { return 0; };
    auto strategy = make_nsis_strategy(options);
    auto applied = apply_update(package, *strategy);
    CHECK(!applied.has_value());
    CHECK(applied.error() == UpdateError::ApplyVerifyFailed);
}
#endif

}  // namespace

int main(int argc, char** argv) {
    (void)argc;
    (void)argv;
    g_temp = fs::temp_directory_path() / "fns_nsis_verify_test";
    std::error_code ec;
    fs::remove_all(g_temp, ec);
    fs::create_directories(g_temp, ec);

    test_verify_pass();
    test_verify_missing_install();
    test_verify_version_mismatch();
    test_verify_version_unreadable();
    test_verify_version_normalized();
    test_verify_presence_only();
    test_verify_requires_installed_path();
    test_failure_skips_verify();
    test_runner_command_capture();
    test_installed_exe_target();
#if !defined(_WIN32)
    test_non_windows_default_unsupported();
    test_non_windows_probe_required();
#endif

    fs::remove_all(g_temp, ec);

    if (g_failures == 0) {
        std::printf("nsis_verify_test: ALL PASS\n");
        return 0;
    }
    std::fprintf(stderr, "nsis_verify_test: %d failure(s)\n", g_failures);
    return 1;
}
