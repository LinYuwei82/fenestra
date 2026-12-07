// WP-5 落地层用例：绿色包整树替换、AppImage 原地替换、.app 交换（含 ditto 真解包）、
// 策略接线（pre_apply 闸门）与 relaunch 的参数拼装。
// Windows 默认执行路径与 ExitProcess 语义不在本机覆盖面（另由 windows 档／真机跑）。
#include <cerrno>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <expected>
#include <filesystem>
#include <fstream>
#include <iterator>
#include <memory>
#include <string>
#include <string_view>
#include <system_error>
#include <utility>
#include <vector>

#if !defined(_WIN32)
#include <sys/wait.h>
#include <unistd.h>
#endif

#include "apply_detail.h"
#include "fns/updater/apply.h"
#include "fns/updater/error.h"
#include "updater_test_support.h"

int g_failures = 0;

namespace fs = std::filesystem;
using namespace fns_updater_test;
using fns::updater::apply_update;
using fns::updater::UpdateError;

namespace {

fs::path old_of(const fs::path& p) { return fs::path(p.string() + ".old"); }
fs::path new_of(const fs::path& p) { return fs::path(p.string() + ".new"); }

void write_file(const fs::path& path, std::string_view text) {
    std::error_code ec;
    fs::create_directories(path.parent_path(), ec);
    std::ofstream out(path, std::ios::binary | std::ios::trunc);
    out.write(text.data(), static_cast<std::streamsize>(text.size()));
}

std::string read_file(const fs::path& path) {
    std::ifstream in(path, std::ios::binary);
    return std::string((std::istreambuf_iterator<char>(in)), std::istreambuf_iterator<char>());
}

#if defined(__APPLE__)
// 仅用于用例自己造 zip 的 shell 引号（被试路径已不走 shell）。
std::string shell_quote(const std::string& text) {
    std::string out = "'";
    for (char c : text) {
        out += (c == '\'') ? "'\\''" : std::string(1, c);
    }
    out += "'";
    return out;
}
#endif  // defined(__APPLE__)

// 记参数的探针策略：验证 apply_update 把哪个包交下来、错误码是否原样返回。
struct SpyStrategy final : fns::updater::ApplyStrategy {
    std::expected<fs::path, UpdateError> apply(const fs::path& package) override {
        ++apply_calls;
        applied_package = package;
        return outcome;
    }
    std::expected<fs::path, UpdateError> outcome;
    fs::path applied_package;
    int apply_calls = 0;
};

// pre_apply 计数的否决策略。
struct VetoStrategy final : fns::updater::ApplyStrategy {
    explicit VetoStrategy(bool allow) : allow(allow) {}
    bool pre_apply(const fs::path& package) override {
        ++pre_calls;
        pre_package = package;
        return allow;
    }
    std::expected<fs::path, UpdateError> apply(const fs::path&) override {
        ++apply_calls;
        return installed;
    }
    bool allow;
    fs::path installed;
    fs::path pre_package;
    int pre_calls = 0;
    int apply_calls = 0;
};

}  // namespace

int main() {
    const fs::path root = fs::temp_directory_path() / "fns-apply-test";
    std::error_code ec;
    fs::remove_all(root, ec);
    fs::create_directories(root, ec);

    // ---------- 绿色包：整树替换 ----------
    {
        const fs::path package = root / "pkg";
        const fs::path install = root / "AppRoot";
        write_file(package / "new.txt", "new-tree");
        write_file(package / "sub" / "nested.txt", "nested");
        write_file(install / "old.txt", "old");

        auto strategy = fns::updater::make_green_tree_strategy(install);
        auto applied = apply_update(package, *strategy);
        CHECK(applied.has_value());
        CHECK(applied && *applied == install);
        CHECK(!fs::exists(install / "old.txt"));
        CHECK(read_file(install / "new.txt") == "new-tree");
        CHECK(read_file(install / "sub" / "nested.txt") == "nested");
        CHECK(read_file(old_of(install) / "old.txt") == "old");  // 旧树保留为 .old
        CHECK(!fs::exists(new_of(install)));                     // 暂存目录不留残

        // 二次安装：备份轮换为上一版内容，不留 .new。
        write_file(package / "new.txt", "second");
        auto second = apply_update(package, *strategy);
        CHECK(second.has_value());
        CHECK(read_file(install / "new.txt") == "second");
        CHECK(read_file(old_of(install) / "new.txt") == "new-tree");
        CHECK(!fs::exists(new_of(install)));
    }

    // 首次安装（目标不存在）：直接落位，无 .old。
    {
        const fs::path package = root / "pkg2";
        const fs::path install = root / "Fresh" / "Deep";
        write_file(package / "a.txt", "a");
        auto applied = apply_update(package, *fns::updater::make_green_tree_strategy(install));
        CHECK(applied.has_value());
        CHECK(fs::exists(install / "a.txt"));
        CHECK(!fs::exists(old_of(install)));
    }

    // 包不是目录 ⇒ IoError，且旧树原封不动（无 .old／无 .new／内容未变）。
    {
        const fs::path file_pkg = root / "notadir";
        const fs::path install = root / "UntouchedRoot";
        write_file(file_pkg, "single file");
        write_file(install / "keep.txt", "keep");
        auto rejected = apply_update(file_pkg, *fns::updater::make_green_tree_strategy(install));
        CHECK_ERR(rejected, UpdateError::IoError, "绿色包要求目录");
        CHECK(read_file(install / "keep.txt") == "keep");
        CHECK(!fs::exists(old_of(install)));
        CHECK(!fs::exists(new_of(install)));
    }

#if !defined(_WIN32)
    // ---------- AppImage：原地替换（detail 面，Windows 无此路径） ----------
    {
        const fs::path appimage = root / "AppImage";
        const fs::path package = root / "new.appimage";
        write_file(appimage, "old-payload");
        write_file(package, "new-payload");
        fs::permissions(appimage, fs::perms::owner_read | fs::perms::owner_write, ec);

        auto applied = fns::updater::detail::replace_appimage(package, appimage);
        CHECK(applied.has_value());
        CHECK(applied && *applied == appimage);
        CHECK(read_file(appimage) == "new-payload");
        CHECK(read_file(old_of(appimage)) == "old-payload");
        CHECK(!fs::exists(new_of(appimage)));
        // 复制后补可执行位：源包是普通文件时也必须可执行。
        auto perms = fs::status(appimage, ec).permissions();
        CHECK((perms & fs::perms::owner_exec) != fs::perms::none);

        // 再次替换：备份轮换为上一版。
        write_file(package, "newer-payload");
        auto second = fns::updater::detail::replace_appimage(package, appimage);
        CHECK(second.has_value());
        CHECK(read_file(appimage) == "newer-payload");
        CHECK(read_file(old_of(appimage)) == "new-payload");

        // 当前映像不存在 ⇒ IoError，且不产出半成品落位。
        CHECK_ERR(fns::updater::detail::replace_appimage(package, root / "missing-bin"),
                  UpdateError::IoError, "AppImage 自身缺失");
    }
#endif  // !defined(_WIN32)

#if defined(__APPLE__)
    // ---------- .app bundle：真 zip 经 ditto 解包后交换 ----------
    // v2 把解包从 std::system＋shell 引号改成 posix_spawn 参数数组：
    // 本用例刻意把包路径写成含单引号／$／空格／反引号的形态，shell 路线在此必炸。
    {
        const fs::path base = root / "bundle_case";
        const fs::path current = base / "MyApp.app";
        write_file(current / "Contents/MacOS/MyApp", "old-binary");
        write_file(current / "Contents/Info.plist", "old-plist");

        const fs::path stage = base / "src" / "MyApp.app";
        write_file(stage / "Contents/MacOS/MyApp", "new-binary");
        write_file(stage / "Contents/Info.plist", "new-plist");

        const fs::path zip = base / "we ird '$`x.app.zip";
        const std::string pack = "/usr/bin/ditto -c -k --keepParent " + shell_quote(stage.string()) +
                                 " " + shell_quote(zip.string());
        CHECK(std::system(pack.c_str()) == 0);

        auto applied = fns::updater::detail::swap_app_bundle(zip, current);
        CHECK(applied.has_value());
        CHECK(applied && *applied == current);
        CHECK(read_file(current / "Contents/MacOS/MyApp") == "new-binary");
        CHECK(read_file(current / "Contents/Info.plist") == "new-plist");
        CHECK(read_file(old_of(current) / "Contents/MacOS/MyApp") == "old-binary");
        CHECK(!fs::exists(base / ".fns_update_staging"));

        // 坏 zip ⇒ IoError，旧 bundle 原位可用（不得出现「应用消失」中间态）。
        const fs::path junk = base / "junk.zip";
        write_file(junk, "not a zip at all");
        CHECK_ERR(fns::updater::detail::swap_app_bundle(junk, current), UpdateError::IoError,
                  "坏包判失败");
        CHECK(read_file(current / "Contents/MacOS/MyApp") == "new-binary");
        CHECK(!fs::exists(base / ".fns_update_staging"));

        // 目标不是 .app 目录 ⇒ 拒绝（防止把任意目录当 bundle 交换掉）。
        const fs::path not_bundle = base / "PlainDir";
        fs::create_directories(not_bundle, ec);
        CHECK_ERR(fns::updater::detail::swap_app_bundle(zip, not_bundle), UpdateError::IoError,
                  "非 bundle 目标");
    }
#endif  // defined(__APPLE__)

    // ---------- 策略接线 ----------
    {
        const fs::path package = root / "pkg";  // 上面造过，存在即可
        SpyStrategy spy;
        spy.outcome = fs::path("/custom/installed");
        auto applied = apply_update(package, spy);
        CHECK(applied.has_value());
        CHECK(applied && *applied == fs::path("/custom/installed"));  // 策略错误值/成功值原样透传
        CHECK(spy.apply_calls == 1);
        CHECK(spy.applied_package == package);

        // 策略自己判失败 ⇒ 错误码原样返回，apply_update 不改写。
        SpyStrategy failed;
        failed.outcome = std::unexpected(UpdateError::ApplyUnsupported);
        CHECK_ERR(apply_update(package, failed), UpdateError::ApplyUnsupported, "错误码原样");

        // 包不存在 ⇒ 在闸门之前短路，pre_apply 与 apply 都不该被调。
        VetoStrategy veto(true);
        veto.installed = package;
        CHECK_ERR(apply_update(root / "no-such-package", veto), UpdateError::IoError, "包缺失");
        CHECK(veto.pre_calls == 0);
        CHECK(veto.apply_calls == 0);
    }

    // ---------- pre_apply 闸门 ----------
    {
        const fs::path package = root / "pkg";
        VetoStrategy deny(false);
        deny.installed = package;
        CHECK_ERR(apply_update(package, deny), UpdateError::Cancelled, "否决＝不进入 apply");
        CHECK(deny.pre_calls == 1);
        CHECK(deny.pre_package == package);  // 闸门看到的就是本次的包
        CHECK(deny.apply_calls == 0);        // 反向锚：闸门挪到 apply 之后时此处为 1

        // 默认 pre_apply 放行：宿主不实现回调也能装（零改动接入）。
        SpyStrategy plain;
        plain.outcome = package;
        CHECK(apply_update(package, plain).has_value());
        CHECK(plain.apply_calls == 1);
    }

    // ---------- 跨平台工厂的拒绝面 ----------
    {
        const fs::path package = root / "pkg";
        auto appimage = fns::updater::make_appimage_strategy();
        auto bundle = fns::updater::make_app_bundle_strategy();
#if defined(__APPLE__)
        // macOS 无 AppImage 落地路径；bundle 路线要求当前映像就在 .app 里。
        CHECK_ERR(apply_update(package, *appimage), UpdateError::ApplyUnsupported, "mac AppImage");
        CHECK_ERR(apply_update(package, *bundle), UpdateError::ApplyUnsupported,
                  "测试进程不在 bundle 内");
#elif defined(_WIN32)
        CHECK_ERR(apply_update(package, *appimage), UpdateError::ApplyUnsupported, "win AppImage");
        CHECK_ERR(apply_update(package, *bundle), UpdateError::ApplyUnsupported, "win bundle");
#else
        // Linux：APPIMAGE 未设 ⇒ 拒绝（框架不猜自身路径）。
        ::unsetenv("APPIMAGE");
        CHECK_ERR(apply_update(package, *appimage), UpdateError::ApplyUnsupported, "APPIMAGE 缺失");
#endif
    }

#if !defined(_WIN32)
    // ---------- relaunch：参数拼装（成功不返回，故在子进程里验） ----------
    {
        const fs::path script = root / "show_args.sh";
        write_file(script, "#!/bin/sh\nprintf '%s\\n' \"$#\"\nfor a in \"$@\"; do printf '[%s]\\n' "
                           "\"$a\"; done\n");
        fs::permissions(script, fs::perms::owner_exec | fs::perms::group_exec | fs::perms::others_exec,
                        fs::perm_options::add, ec);

        int fds[2];
        CHECK(pipe(fds) == 0);
        pid_t child = fork();
        CHECK(child >= 0);
        if (child == 0) {
            close(fds[0]);
            dup2(fds[1], STDOUT_FILENO);
            close(fds[1]);
            // 含空格与引号的参数必须原样成为独立 argv 段（框架自己补 argv[0]＝exe）。
            fns::updater::relaunch(script, {"hello world", "--flag=\"x\""});
            _exit(127);  // 回到这里＝execv 失败
        }
        close(fds[1]);
        std::string out;
        char buf[256];
        ssize_t got = 0;
        while ((got = read(fds[0], buf, sizeof(buf))) > 0) {
            out.append(buf, static_cast<std::size_t>(got));
        }
        close(fds[0]);
        int status = 0;
        CHECK(waitpid(child, &status, 0) == child);
        CHECK(WIFEXITED(status));
        CHECK(WEXITSTATUS(status) == 0);  // 非 127＝execv 真的替换了映像
        CHECK(out == "2\n[hello world]\n[--flag=\"x\"]\n");

        // 映像不存在 ⇒ execv 失败：返回 false 且不退出进程（调用方要走自己的退出路径）。
        CHECK(!fns::updater::relaunch(root / "no-such-exe", {"a"}));
    }
#endif  // !defined(_WIN32)

    fs::remove_all(root, ec);
    std::printf("apply_test: %s\n", g_failures == 0 ? "ALL PASS" : "FAIL");
    return g_failures == 0 ? 0 : 1;
}
