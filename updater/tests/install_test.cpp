// WP-5 待装标记用例：DeferredAtStartup（Q1 默认档）的落盘件契约——
// 标记原子写／形态校验／成品复算摘要／复算不过时绝不进入 apply。
// 最后一条是本模块信任根在落地阶段的延伸：本地成品同样要自证身份，坏包连闸门都进不去。
#include <cstddef>
#include <cstdio>
#include <filesystem>
#include <fstream>
#include <optional>
#include <span>
#include <string>
#include <string_view>
#include <system_error>
#include <utility>
#include <vector>

#include "base64.h"
#include "fns/crypto/sha512.h"
#include "fns/updater/apply.h"
#include "fns/updater/error.h"
#include "fns/updater/install.h"
#include "updater_test_support.h"

int g_failures = 0;

namespace fs = std::filesystem;
using namespace fns_updater_test;
using fns::updater::PendingInstall;
using fns::updater::UpdateError;

namespace {

void write_file(const fs::path& path, std::string_view text) {
    std::error_code ec;
    fs::create_directories(path.parent_path(), ec);
    std::ofstream out(path, std::ios::binary | std::ios::trunc);
    out.write(text.data(), static_cast<std::streamsize>(text.size()));
}

std::string b64_sha512(std::string_view text) {
    std::vector<std::byte> bytes;
    bytes.resize(text.size());
    for (std::size_t i = 0; i < text.size(); ++i) {
        bytes[i] = static_cast<std::byte>(static_cast<unsigned char>(text[i]));
    }
    const auto digest = fns::crypto::sha512(std::span<const std::byte>(bytes));
    return fns::updater::base64_encode(std::span<const std::byte>(digest));
}

// 记账策略：apply 的入参与次数是「摘要复核先于落地」这条硬顺序的反向锚。
struct SpyStrategy final : fns::updater::ApplyStrategy {
    std::expected<fs::path, UpdateError> apply(const fs::path& package) override {
        ++apply_calls;
        applied = package;
        return outcome ? std::expected<fs::path, UpdateError>(*outcome)
                       : std::unexpected(UpdateError::ApplyUnsupported);
    }
    std::optional<fs::path> outcome;
    fs::path applied;
    int apply_calls = 0;
};

// 只否决 pre_apply 的策略：区分「没进 apply」与「进了 apply 被取消」。
struct VetoStrategy final : fns::updater::ApplyStrategy {
    bool pre_apply(const fs::path&) override { return false; }
    std::expected<fs::path, UpdateError> apply(const fs::path&) override {
        ++apply_calls;
        return fs::path("/never");
    }
    int apply_calls = 0;
};

PendingInstall entry_for(const fs::path& package, std::string_view content,
                         std::string_view version = "1.4.2") {
    PendingInstall entry;
    entry.package = package;
    entry.version = std::string(version);
    entry.sha512_b64 = b64_sha512(content);
    return entry;
}

}  // namespace

int main() {
    const fs::path dir = fs::temp_directory_path() / "fns-install-test";
    std::error_code ec;
    fs::remove_all(dir, ec);
    fs::create_directories(dir, ec);
    const fs::path dl = dir / "downloads";

    // ---------- 标记写读往返 ----------
    {
        const fs::path package = dl / "app-1.4.2.pkg";
        write_file(package, "payload");
        auto written = fns::updater::write_pending_install(dl, entry_for(package, "payload"));
        CHECK(written.has_value());
        CHECK(fns::updater::pending_install_path(dl) == dl / "pending-install.json");

        auto read = fns::updater::read_pending_install(dl);
        CHECK(read.has_value());
        CHECK(read && read->has_value());
        if (read && read->has_value()) {
            const PendingInstall& got = **read;
            CHECK(got.package == package);
            CHECK(got.version == "1.4.2");
            CHECK(got.sha512_b64 == b64_sha512("payload"));
        }
        // 原子写不留暂存件。
        CHECK(!fs::exists(fns::updater::pending_install_path(dl).string() + ".new"));

        auto cleared = fns::updater::clear_pending_install(dl);
        CHECK(cleared.has_value());
        auto none = fns::updater::read_pending_install(dl);
        CHECK(none.has_value());
        CHECK(none && !none->has_value());  // 无标记＝正常路径，不是错误
        // 清不存在的标记也是幂等成功。
        CHECK(fns::updater::clear_pending_install(dl).has_value());
    }

    // ---------- 标记形态 ----------
    {
        // 空包路径或空摘要＝哑弹，写阶段就拒。
        PendingInstall no_package;
        no_package.sha512_b64 = b64_sha512("x");
        CHECK_ERR(fns::updater::write_pending_install(dl, no_package), UpdateError::InvalidManifest,
                  "缺包路径");
        PendingInstall no_digest;
        no_digest.package = dl / "pkg";
        CHECK_ERR(fns::updater::write_pending_install(dl, no_digest), UpdateError::InvalidManifest,
                  "缺摘要");

        const fs::path marker = fns::updater::pending_install_path(dl);
        fs::create_directories(dl, ec);

        // 非 JSON／缺字段／摘要非 base64 三种坏形态：判错但**不擅自删**（可能是并发写坏）。
        write_file(marker, "}{ not json");
        CHECK_ERR(fns::updater::read_pending_install(dl), UpdateError::InvalidManifest, "非 JSON");
        CHECK(fs::exists(marker));  // 反向锚：读侧自动清理会掩盖磁盘问题

        write_file(marker, "{\"package\":\"/a\",\"version\":\"1.4.2\"}");
        CHECK_ERR(fns::updater::read_pending_install(dl), UpdateError::InvalidManifest, "缺字段");
        CHECK(fs::exists(marker));

        write_file(marker,
                   "{\"package\":\"/a\",\"version\":\"1.4.2\",\"sha512\":\"@@@not-base64@@@\"}");
        CHECK_ERR(fns::updater::read_pending_install(dl), UpdateError::InvalidBase64, "摘要非 base64");
    }

    // ---------- 摘要复算 ----------
    {
        const fs::path pkg = dir / "digest.bin";
        write_file(pkg, "abc");
        // RFC 6234 向量之外的一致性：与一次性 sha512 同值即通过（"abc" 是已知非空输入）。
        auto ok = fns::updater::verify_package_digest(pkg, b64_sha512("abc"));
        CHECK(ok.has_value());
        CHECK(ok && *ok);
        auto mismatch = fns::updater::verify_package_digest(pkg, b64_sha512("abd"));
        CHECK(mismatch.has_value());
        CHECK(mismatch && !*mismatch);  // 内容差异＝false，不是错误码
        CHECK_ERR(fns::updater::verify_package_digest(dir / "missing.bin", b64_sha512("abc")),
                  UpdateError::IoError, "包缺失");
        CHECK_ERR(fns::updater::verify_package_digest(pkg, "!!!"), UpdateError::InvalidBase64,
                  "摘要非 base64");
        // 长度不对的合法 base64（SHA-256 尺寸）不当作可比对摘要。
        CHECK_ERR(fns::updater::verify_package_digest(pkg, fns::updater::base64_encode(
                      std::vector<std::byte>(32))),
                  UpdateError::InvalidBase64, "摘要长度不符");
    }

    // ---------- 启动补装的顺序契约 ----------
    {
        // 上一节刻意在 dl 里留了坏标记（读侧不该自动清理），本节从干净目录开始。
        fs::remove_all(dl, ec);
        fs::create_directories(dl, ec);
        // 无标记：installed=false，策略一次都不碰。
        SpyStrategy spy;
        spy.outcome = fs::path("/installed");
        auto idle = fns::updater::install_pending_at_startup(dl, spy);
        CHECK(idle.has_value());
        CHECK(idle && !idle->installed);
        CHECK(spy.apply_calls == 0);
    }

    {
        // 正常补装：装成功才清标记。
        const fs::path pkg = dl / "good.pkg";
        write_file(pkg, "good-payload");
        CHECK(fns::updater::write_pending_install(dl, entry_for(pkg, "good-payload")).has_value());
        SpyStrategy spy;
        spy.outcome = fs::path("/installed/root");
        auto done = fns::updater::install_pending_at_startup(dl, spy);
        CHECK(done.has_value());
        CHECK(done && done->installed);
        CHECK(done && done->path == fs::path("/installed/root"));
        CHECK(spy.apply_calls == 1);
        CHECK(spy.applied == pkg);
        auto left = fns::updater::read_pending_install(dl);
        CHECK(left && !left->has_value());  // 装完不留标记，避免下次启动重复装
    }

    {
        // WP-5 信任根案（裁决 C）：成品在两次运行之间被改动 ⇒ 复算拦在 apply 之前。
        const fs::path pkg = dl / "tampered.pkg";
        write_file(pkg, "original");
        CHECK(fns::updater::write_pending_install(dl, entry_for(pkg, "original")).has_value());
        write_file(pkg, "tampered!");  // 落盘后被改动
        SpyStrategy spy;
        spy.outcome = fs::path("/installed/root");
        CHECK_ERR(fns::updater::install_pending_at_startup(dl, spy), UpdateError::HashMismatch,
                  "坏包不得进入 apply");
        CHECK(spy.apply_calls == 0);  // 反向锚：顺序写反（先装后验）时此处为 1
        CHECK(!fs::exists(pkg));      // 坏包摘掉，下次启动不会反复读到同一坏件
        auto left = fns::updater::read_pending_install(dl);
        CHECK(left && !left->has_value());  // 标记同步清除
    }

    {
        // 摘要对但落地失败 ⇒ 标记保留（DeferredAtStartup 的可重试性）。
        const fs::path pkg = dl / "retry.pkg";
        write_file(pkg, "retry-payload");
        CHECK(fns::updater::write_pending_install(dl, entry_for(pkg, "retry-payload")).has_value());
        SpyStrategy spy;  // outcome 空 ⇒ 返回 ApplyUnsupported
        CHECK_ERR(fns::updater::install_pending_at_startup(dl, spy), UpdateError::ApplyUnsupported,
                  "策略失败原样回传");
        CHECK(spy.apply_calls == 1);
        auto kept = fns::updater::read_pending_install(dl);
        CHECK(kept && kept->has_value());  // 反向锚：失败即清＝一次磁盘抖动把更新弄丢
        CHECK(fs::exists(pkg));

        // pre_apply 否决（用户取消）同样保留标记，错误码为 Cancelled。
        VetoStrategy veto;
        CHECK_ERR(fns::updater::install_pending_at_startup(dl, veto), UpdateError::Cancelled,
                  "取消不落地");
        CHECK(veto.apply_calls == 0);
        auto still = fns::updater::read_pending_install(dl);
        CHECK(still && still->has_value());
        CHECK(fns::updater::clear_pending_install(dl).has_value());
    }

#if !defined(_WIN32)
    {
        // 装完要求重启但映像不存在 ⇒ relaunch 返回 false，本层判 IoError；
        // 标记此时已清（安装本身已完成，不该下次启动重装修好的东西）。
        const fs::path pkg = dl / "relaunch.pkg";
        write_file(pkg, "relaunch-payload");
        CHECK(fns::updater::write_pending_install(dl, entry_for(pkg, "relaunch-payload")).has_value());
        SpyStrategy spy;
        spy.outcome = fs::path("/installed/root");
        CHECK_ERR(fns::updater::install_pending_at_startup(dl, spy, dir / "no-such-exe"),
                  UpdateError::IoError, "重启失败可见");
        auto left = fns::updater::read_pending_install(dl);
        CHECK(left && !left->has_value());
    }
#endif  // !defined(_WIN32)

    fs::remove_all(dir, ec);
    std::printf("install_test: %s\n", g_failures == 0 ? "ALL PASS" : "FAIL");
    return g_failures == 0 ? 0 : 1;
}
