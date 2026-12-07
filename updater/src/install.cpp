#include "fns/updater/install.h"

#include <algorithm>
#include <cstddef>
#include <cstdint>
#include <filesystem>
#include <fstream>
#include <ios>
#include <optional>
#include <string>
#include <system_error>
#include <utility>
#include <vector>

#include "base64.h"
#include "fns/crypto/sha512.h"
#include "fns/updater/error.h"
#include "json.h"

namespace fns::updater {

namespace fs = std::filesystem;

namespace {

constexpr const char* kPendingName = "pending-install.json";
constexpr std::size_t kDigestChunk = 64 * 1024;

std::string pending_text(const PendingInstall& entry) {
    return std::string("{\"package\":") + json::quote(entry.package.string()) +
           ",\"version\":" + json::quote(entry.version) + ",\"sha512\":" +
           json::quote(entry.sha512_b64) + "}\n";
}

}  // namespace

fs::path pending_install_path(const fs::path& download_dir) {
    return download_dir / kPendingName;
}

std::expected<void, UpdateError> write_pending_install(const fs::path& download_dir,
                                                       const PendingInstall& entry) {
    if (entry.package.empty() || entry.sha512_b64.empty()) {
        // 没包或没证据的标记＝「下次启动要装什么」无从判定，写下去只会造出一枚哑弹。
        return std::unexpected(UpdateError::InvalidManifest);
    }
    std::error_code ec;
    fs::create_directories(download_dir, ec);
    if (ec && !fs::is_directory(download_dir)) {
        return std::unexpected(UpdateError::IoError);
    }
    const fs::path target = pending_install_path(download_dir);
    const fs::path staged = target.string() + ".new";
    {
        std::ofstream out(staged, std::ios::binary | std::ios::trunc);
        if (!out) {
            return std::unexpected(UpdateError::IoError);
        }
        const std::string text = pending_text(entry);
        out.write(text.data(), static_cast<std::streamsize>(text.size()));
        out.flush();
        if (!out) {
            std::error_code cleanup;
            fs::remove(staged, cleanup);
            return std::unexpected(UpdateError::IoError);
        }
    }
    // 同一目录内 rename：待装标记不会以「半截 JSON」的形态被下一次启动读到。
    fs::rename(staged, target, ec);
    if (ec) {
        std::error_code cleanup;
        fs::remove(staged, cleanup);
        return std::unexpected(UpdateError::IoError);
    }
    return {};
}

std::expected<std::optional<PendingInstall>, UpdateError> read_pending_install(
    const fs::path& download_dir) {
    const fs::path target = pending_install_path(download_dir);
    std::error_code ec;
    if (!fs::exists(target, ec)) {
        return std::optional<PendingInstall>{};
    }
    std::ifstream in(target, std::ios::binary);
    if (!in) {
        return std::unexpected(UpdateError::IoError);
    }
    std::string text((std::istreambuf_iterator<char>(in)), std::istreambuf_iterator<char>());
    const auto root = json::parse(text);
    if (!root || root->type != json::Value::Type::Object) {
        return std::unexpected(UpdateError::InvalidManifest);
    }
    bool invalid = false;
    auto package = json::required_string(*root, "package", invalid);
    auto version = json::required_string(*root, "version", invalid);
    auto digest = json::required_string(*root, "sha512", invalid);
    if (invalid || !package || !version || !digest || package->empty() || digest->empty()) {
        return std::unexpected(UpdateError::InvalidManifest);
    }
    if (!base64_decode(*digest)) {
        return std::unexpected(UpdateError::InvalidBase64);
    }
    PendingInstall entry;
    entry.package = fs::path(std::string(*package));
    entry.version = std::string(*version);
    entry.sha512_b64 = std::string(*digest);
    return std::optional<PendingInstall>(std::move(entry));
}

std::expected<void, UpdateError> clear_pending_install(const fs::path& download_dir) {
    std::error_code ec;
    fs::remove(pending_install_path(download_dir), ec);
    if (ec && fs::exists(pending_install_path(download_dir), ec)) {
        return std::unexpected(UpdateError::IoError);
    }
    return {};
}

std::expected<bool, UpdateError> verify_package_digest(const fs::path& package,
                                                       std::string_view sha512_b64) {
    const auto want = base64_decode(sha512_b64);
    if (!want || want->size() != fns::crypto::kSha512DigestSize) {
        return std::unexpected(UpdateError::InvalidBase64);
    }
    std::ifstream in(package, std::ios::binary);
    if (!in) {
        return std::unexpected(UpdateError::IoError);
    }
    fns::crypto::Sha512 hasher;
    std::vector<char> buffer(kDigestChunk);
    for (;;) {
        in.read(buffer.data(), static_cast<std::streamsize>(buffer.size()));
        const std::streamsize got = in.gcount();
        if (got > 0) {
            hasher.update({reinterpret_cast<const std::byte*>(buffer.data()),
                           static_cast<std::size_t>(got)});
        }
        if (got == 0 || in.eof()) {
            break;
        }
        if (!in) {
            return std::unexpected(UpdateError::IoError);
        }
    }
    const auto digest = hasher.finish();
    return std::equal(digest.begin(), digest.end(), want->begin());
}

std::expected<DeferredInstallOutcome, UpdateError> install_pending_at_startup(
    const fs::path& download_dir, ApplyStrategy& strategy, const fs::path& relaunch_exe,
    const std::vector<std::string>& relaunch_argv) {
    auto entry = read_pending_install(download_dir);
    if (!entry) {
        return std::unexpected(entry.error());
    }
    if (!entry->has_value()) {
        return DeferredInstallOutcome{};  // 没有待装＝正常启动路径
    }
    const PendingInstall& pending = **entry;

    // 复算摘要：本地成品可能在两次运行之间被改动（人为、磁盘、别的安装器）。
    // 这一步之前不存在任何「安装」动作，坏包连 pre_apply 都进不去。
    auto ok = verify_package_digest(pending.package, pending.sha512_b64);
    if (!ok) {
        return std::unexpected(ok.error());
    }
    if (!*ok) {
        // 坏包留着只会被反复读到：连包带标记一起摘掉，本次启动按干净状态继续。
        std::error_code ec;
        fs::remove(pending.package, ec);
        auto cleared = clear_pending_install(download_dir);
        if (!cleared) {
            return std::unexpected(cleared.error());
        }
        return std::unexpected(UpdateError::HashMismatch);
    }

    auto applied = apply_update(pending.package, strategy);
    if (!applied) {
        // 失败保留标记：下次启动再试一次（DeferredAtStartup 的可重试性正是它的全部意义）。
        return std::unexpected(applied.error());
    }
    auto cleared = clear_pending_install(download_dir);
    if (!cleared) {
        return std::unexpected(cleared.error());
    }
    if (!relaunch_exe.empty()) {
        // relaunch 成功不返回；回到这里＝没重启起来，交给调用方按普通启动继续跑。
        if (!relaunch(relaunch_exe, relaunch_argv)) {
            return std::unexpected(UpdateError::IoError);
        }
    }
    DeferredInstallOutcome outcome;
    outcome.installed = true;
    outcome.path = *applied;
    return outcome;
}

}  // namespace fns::updater
