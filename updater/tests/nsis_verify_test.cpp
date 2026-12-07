// WP-5 安装层之二：NSIS 装后校验契约矩阵（M-A～M-E 的 v2 重写）。
// 走公共入口 apply_update(package, *make_nsis_strategy(opts))，注入 runner 与
// version_probe，因此三平台同口径可跑；Windows 默认执行路径（PE 门＋CreateProcessW）
// 由真机／windows runner 覆盖。
#include <cstdio>
#include <filesystem>
#include <fstream>
#include <functional>
#include <optional>
#include <string>
#include <system_error>
#include <utility>

#include "fns/updater/apply.h"
#include "fns/updater/error.h"
#include "updater_test_support.h"

int g_failures = 0;

namespace fs = std::filesystem;
using namespace fns_updater_test;
using fns::updater::apply_update;
using fns::updater::NsisOptions;
using fns::updater::UpdateError;

namespace {

// 运行器桩：记下收到的命令串与调用次数——命令拼装形态是要被钉住的契约。
// 桩必须**具名**：`hook()` 返回的 lambda 捕获 `this`，而 `options.runner` 活到 apply_update
// 之内，写成 `Runner{}.hook()`＝临时量在全表达式结束即销毁＝use-after-scope（ASan 实测栈读越界）。
struct Runner {
    int rc = 0;
    std::string seen_command;
    int calls = 0;
    std::function<int(const std::string&)> hook() {
        return [this](const std::string& command) {
            ++calls;
            seen_command = command;
            return rc;
        };
    }
};

// 版本回读桩：调用次数与目标路径都记下来，用于「未要求版本就不该回读」这类反向锚。
struct Probe {
    std::optional<std::string> value;
    fs::path seen_path;
    int calls = 0;
    std::function<std::expected<std::string, UpdateError>(const fs::path&)> hook() {
        return [this](const fs::path& exe) -> std::expected<std::string, UpdateError> {
            ++calls;
            seen_path = exe;
            if (!value) {
                return std::unexpected(UpdateError::IoError);
            }
            return std::expected<std::string, UpdateError>(*value);
        };
    }
};

// pre_apply 否决桩：apply 一次都不该被调。
struct VetoStrategy final : fns::updater::ApplyStrategy {
    bool pre_apply(const fs::path&) override { return false; }
    std::expected<fs::path, UpdateError> apply(const fs::path&) override {
        ++apply_calls;
        return installed;
    }
    fs::path installed;
    int apply_calls = 0;
};

}  // namespace

int main() {
    const fs::path dir = fs::temp_directory_path() / "fns-nsis-verify-test";
    std::error_code ec;
    fs::remove_all(dir, ec);
    fs::create_directories(dir, ec);

    // 安装包本体必须是普通文件；内容无关（runner 是桩，不会真跑安装器）。
    const fs::path package = dir / "installer.exe";
    {
        std::ofstream out(package, std::ios::binary);
        out << "stub";
    }
    // 装后目标：已存在的目录，代表「安装确实落地」的证据。
    const fs::path installed = dir / "AppRoot";
    fs::create_directories(installed, ec);

    // 基线：rc=0 ＋ installed_path 存在 ＋ 未要求版本 ⇒ 通过（M-C 放行）。
    {
        NsisOptions options;
        Runner runner;
        options.runner = runner.hook();
        options.installed_path = installed;
        auto strategy = fns::updater::make_nsis_strategy(options);
        auto result = apply_update(package, *strategy);
        CHECK(result.has_value());
        CHECK(result && *result == installed);
        CHECK(runner.calls == 1);
        // 命令形态＝引号包住的可执行路径 ＋ 空格 ＋ silent_args 原样。
        CHECK(runner.seen_command == "\"" + package.string() + "\" /S");
    }

    // silent_args 置空 ⇒ 不追加尾随空格（透传不是「随便拼」）。
    {
        NsisOptions options;
        Runner runner;
        options.runner = runner.hook();
        options.silent_args.clear();
        options.installed_path = installed;
        auto result = apply_update(package, *fns::updater::make_nsis_strategy(options));
        CHECK(result.has_value());
        CHECK(runner.seen_command == "\"" + package.string() + "\"");
    }

    // M-A：installed_path 为空 ⇒ 即使 rc=0 也判 ApplyVerifyFailed。
    {
        NsisOptions options;
        Runner runner;
        options.runner = runner.hook();
        options.installed_path.clear();
        auto result = apply_update(package, *fns::updater::make_nsis_strategy(options));
        CHECK_ERR(result, UpdateError::ApplyVerifyFailed, "M-A 缺校验目标");
        CHECK(runner.calls == 1);  // 确实跑过安装器：失败判在校验层，不是提前短路
    }

    // M-B：rc=0 但目标不存在 ⇒ ApplyVerifyFailed。
    {
        NsisOptions options;
        Runner runner;
        options.runner = runner.hook();
        options.installed_path = dir / "never_created";
        CHECK_ERR(apply_update(package, *fns::updater::make_nsis_strategy(options)),
                  UpdateError::ApplyVerifyFailed, "M-B 未落地");
        CHECK(runner.calls == 1);  // 失败判在「装完复核」层，不是没跑安装器
    }

    // M-D：要求版本却读不到（probe 失败）⇒ ApplyVerifyFailed。
    {
        NsisOptions options;
        Runner runner;
        Probe probe;
        options.runner = runner.hook();
        options.installed_path = installed;
        options.expected_version = "1.4.2";
        options.version_probe = probe.hook();
        CHECK_ERR(apply_update(package, *fns::updater::make_nsis_strategy(options)),
                  UpdateError::ApplyVerifyFailed, "M-D 回读失败");
        CHECK(runner.calls == 1);
        CHECK(probe.calls == 1);
        CHECK(probe.seen_path == installed);  // installed_exe 留空 ⇒ 回读目标即 installed_path
    }

    // 未要求版本 ⇒ 一次都不回读（M-C 的口径是「跳过」，不是「读到了再忽略」）。
    {
        NsisOptions options;
        Runner runner;
        Probe probe;
        probe.value = "9.9.9";
        options.runner = runner.hook();
        options.installed_path = installed;
        options.version_probe = probe.hook();
        auto result = apply_update(package, *fns::updater::make_nsis_strategy(options));
        CHECK(result.has_value());
        CHECK(runner.calls == 1);
        CHECK(probe.calls == 0);
    }

    // M-E：版本按 parse_version 语义比对，不按字符串等值。
    {
        struct Case {
            std::string want;
            std::string got;
            bool expect_ok;
        };
        const Case cases[] = {
            {"1.4.2", "1.4.2", true},
            {"1.4.2", "01.4.2", true},   // 前导零属规范化差异，不该误杀
            {"1.4.2", "1.4.02", true},   // 段内前导零同上
            {"1.4.2", "1.4.3", false},
            {"1.4.2", "1.10.2", false},  // 段按数值比：1.10 与 1.4 不同（字典序会另判）
            {"1.4.2", "1.4.2.0", false}, // 段数是 Version 的契约：多一段判失败，不由本层归一
            {"1.4.2", " 1.4.2 ", false}, // 不做 trim
            {"1.4.2", "v1.4.2", false},  // 带前缀不是本模块的规范串
            {"1.4.2", "nope", false},
        };
        for (const Case& item : cases) {
            NsisOptions options;
            Runner runner;
            Probe probe;
            probe.value = item.got;
            options.runner = runner.hook();
            options.installed_path = installed;
            options.expected_version = item.want;
            options.version_probe = probe.hook();
            auto result = apply_update(package, *fns::updater::make_nsis_strategy(options));
            CHECK(runner.calls == 1);  // 每个分支都真跑了安装器：红因落在版本判定，不是短路
            if (item.expect_ok) {
                CHECK(result.has_value());
            } else {
                CHECK(!result);
                CHECK(!result && result.error() == UpdateError::ApplyVerifyFailed);
            }
        }
    }

    // installed_exe 单独指定 ⇒ 存在性看 installed_path，版本读 installed_exe。
    {
        const fs::path exe = installed / "app.exe";
        {
            std::ofstream out(exe, std::ios::binary);
            out << "MZ";
        }
        NsisOptions options;
        Runner runner;
        Probe probe;
        probe.value = "2.0.1";
        options.runner = runner.hook();
        options.installed_path = installed;
        options.installed_exe = exe;
        options.expected_version = "2.0.1";
        options.version_probe = probe.hook();
        auto result = apply_update(package, *fns::updater::make_nsis_strategy(options));
        CHECK(result.has_value());
        CHECK(runner.calls == 1);
        CHECK(probe.seen_path == exe);
    }

    // rc≠0 ⇒ IoError，且不进装后校验（probe 一次都不该被调）。
    {
        NsisOptions options;
        Runner runner;
        runner.rc = 7;
        Probe probe;
        probe.value = "1.4.2";
        options.runner = runner.hook();
        options.installed_path = installed;
        options.expected_version = "1.4.2";
        options.version_probe = probe.hook();
        auto result = apply_update(package, *fns::updater::make_nsis_strategy(options));
        CHECK_ERR(result, UpdateError::IoError, "安装器非零退出");
        CHECK(probe.calls == 0);
    }

    // 包是目录／不存在 ⇒ IoError，且 runner 一次都没跑。
    {
        NsisOptions options;
        Runner runner;
        options.runner = runner.hook();
        options.installed_path = installed;
        CHECK_ERR(apply_update(dir, *fns::updater::make_nsis_strategy(options)),
                  UpdateError::IoError, "包是目录");
        CHECK_ERR(apply_update(dir / "nope.exe", *fns::updater::make_nsis_strategy(options)),
                  UpdateError::IoError, "包不存在");
        CHECK(runner.calls == 0);
    }

    // pre_apply 否决 ⇒ Cancelled，且 apply 根本没进。
    {
        VetoStrategy veto;
        veto.installed = installed;
        CHECK_ERR(apply_update(package, veto), UpdateError::Cancelled, "pre_apply 否决");
        CHECK(veto.apply_calls == 0);  // 反向锚：闸门挪到 apply 之后时此处为 1
    }

    // 未注入 runner 的默认执行路径。
    {
        NsisOptions options;
        options.installed_path = installed;
        auto result = apply_update(package, *fns::updater::make_nsis_strategy(options));
#if defined(_WIN32)
        // 真机面：stub 不是 PE 映像 ⇒ NotExecutable 确定性拒绝（绝不误当「装好了」）。
        CHECK_ERR(result, UpdateError::NotExecutable, "非 PE 安装器");
#else
        CHECK_ERR(result, UpdateError::ApplyUnsupported, "非 Windows 默认路径");
#endif
    }

    fs::remove_all(dir, ec);
    std::printf("nsis_verify_test: %s\n", g_failures == 0 ? "ALL PASS" : "FAIL");
    return g_failures == 0 ? 0 : 1;
}
