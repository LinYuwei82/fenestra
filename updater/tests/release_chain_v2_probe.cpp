// WP-6 发布链↔客户端契约探针：读**真** gen_release_manifest.py ＋ **真** fns-sign 产出的信封，
// 走 v2 信任根，断言「发布链写的每一格，客户端都按同一口径读通」，并钉住三类必拒形态。
// 进程编排（跑脚本、造 latest.yml、验错退出）在 scripts/test_release_chain_v2.cmake。
#include <cstddef>
#include <cstdint>
#include <cstdio>
#include <filesystem>
#include <fstream>
#include <iterator>
#include <memory>
#include <span>
#include <string>
#include <string_view>
#include <vector>

#include "fns/crypto/sha512.h"
#include "fns/crypto/signature.h"
#include "fns/updater/feed.h"
#include "fns/updater/state.h"
#include "fns/updater/updater.h"
#include "base64.h"
#include "updater_test_support.h"

namespace fs = std::filesystem;
using namespace fns_updater_test;
using fns::updater::AutoUpdater;
using fns::updater::CursorKey;
using fns::updater::DownloadResult;
using fns::updater::KeyPurpose;
using fns::updater::Keyring;
using fns::updater::make_in_memory_release_state_store;
using fns::updater::make_static_feed_source;
using fns::updater::SigningKey;
using fns::updater::UpdateError;
using fns::updater::UpdaterOptions;
using fns::updater::Version;

int g_failures = 0;

namespace {

std::string read_text(const fs::path& path) {
    std::ifstream in(path, std::ios::binary);
    if (!in) {
        std::fprintf(stderr, "FAIL: 读不到 %s\n", path.string().c_str());
        ++g_failures;
        return {};
    }
    return std::string(std::istreambuf_iterator<char>(in), std::istreambuf_iterator<char>());
}

// 独立复算：摘要由探针自己按 FIPS 180-5 算，而不是把清单里的串再比一遍自己。
fns::crypto::Sha512 hash_of(const fs::path& path) {
    std::ifstream in(path, std::ios::binary);
    if (!in) {
        ++g_failures;
    }
    fns::crypto::Sha512 hasher;
    std::vector<char> chunk(4096);
    while (in.read(chunk.data(), static_cast<std::streamsize>(chunk.size())) || in.gcount() > 0) {
        const std::size_t got = static_cast<std::size_t>(in.gcount());
        hasher.update({reinterpret_cast<const std::byte*>(chunk.data()), got});
        if (got < chunk.size()) {
            break;
        }
    }
    return hasher;
}

std::string sha512_b64_of(const fs::path& path) {
    auto hasher = hash_of(path);
    const auto digest = hasher.finish();
    return fns::updater::base64_encode(std::span<const std::byte>(digest.data(), digest.size()));
}

std::string sha512_hex_of(const fs::path& path) {
    auto hasher = hash_of(path);
    const auto digest = hasher.finish();
    return fns::crypto::encode_hex(std::span<const std::byte>(digest.data(), digest.size()));
}

UpdaterOptions options_for(std::string_view product, const fs::path& download_dir,
                           const Keyring& keyring) {
    UpdaterOptions options;
    options.feed_url = "https://example.invalid/feed.json";
    options.product = std::string(product);
    options.current_version = Version{1, 0, 0};  // 低于清单版本＝本条是更新
    options.keyring = keyring;
    options.download_dir = (download_dir / "updates").string();
    options.state_path = (download_dir / "state.json").string();
    return options;
}

// 正向：发布链产出的信封被客户端读通，且清单摘要与盘上字节同源。
void check_release_chain(std::string_view envelope, std::string_view payload_path,
                         const fs::path& asset, std::string_view product,
                         std::string_view want_version, std::uint64_t want_seq,
                         std::string_view key_id, const fs::path& scratch) {
    const std::string body = read_text(fs::path(envelope));
    auto feed = make_static_feed_source(body);
    auto store = make_in_memory_release_state_store();
    auto options = options_for(product, scratch,
                               manifest_keyring(key_id));  // key_id 与信封同值
    AutoUpdater updater(options, nullptr, store, nullptr, feed);

    auto checked = updater.check_for_updates();
    if (!checked || !checked->has_value()) {
        std::fprintf(stderr, "FAIL: 发布链信封未被接受（%s）\n",
                     checked ? "<no value>" : std::string(to_string(checked.error())).c_str());
        ++g_failures;
        return;
    }
    const auto& info = **checked;
    CHECK(fns::updater::format_version(info.version) == want_version);
    CHECK(info.release_seq == want_seq);
    CHECK(info.artifacts.size() == 6);  // 三平台×双形态（安装器＋压缩包）

    auto picked = fns::updater::select_artifact(info, "windows", "x64");
    CHECK(picked.has_value());
    if (!picked) {
        return;
    }
    // files[] 顺序即选择顺序：安装器必须排在便携 zip 之前（客户端只取第一个匹配项）。
    CHECK(picked->url.ends_with(".exe"));
    CHECK(picked->sha512_b64 == sha512_b64_of(asset));
    CHECK(picked->size == static_cast<std::uint64_t>(fs::file_size(asset)));
    // 信封 payload 段解出来必须逐字节等于发布链写的 payload 文件：任何二次编码／换行差都会在此显形。
    auto decoded = fns::updater::decode_envelope(body);
    CHECK(decoded.has_value());
    if (decoded) {
        CHECK(decoded->payload_text == read_text(fs::path(payload_path)));
        CHECK(decoded->key_id == key_id);
    }

    // 取包：Fake 返回的正是清单指向的那段字节⇒边下边算的摘要必须与清单一致。
    // 本探针验的是「发布链写出的信封被 High 通路读通」⇒取包腿显式设 High：留在默认 Simple 时，
    // Windows 会把未签的桩 `.exe` 判 `PackageUntrusted`，把契约面混进档位面（包体证据门由
    // pkg_sign_test／security_level_test 各自钉住，不在这里复述）。
    const std::string asset_bytes = read_text(asset);
    auto client = std::make_shared<FakeClient>(asset_bytes);
    auto download_options = options;
    download_options.security_level = fns::updater::SecurityLevel::High;
    AutoUpdater downloader(download_options, client, store, nullptr,
                           make_static_feed_source(body));
    auto taken = downloader.download_update(info, "windows", "x64");
    CHECK(taken.has_value());
    if (taken) {
        CHECK(taken->bytes == static_cast<std::uint64_t>(asset_bytes.size()));
        // 下载器自己流式算的摘要＝探针复算值，也正是清单里那一格。
        const std::string want = sha512_hex_of(asset);
        CHECK(fns::crypto::encode_hex(std::span<const std::byte>(taken->digest.data(),
                                                                taken->digest.size())) == want);
        CHECK(fs::exists(taken->path));
    }
}

// 反向一：改 payload 不重签＝SignatureInvalid（信任根不因「字段都对」而放行）。
// 注意先过的是「选钥」：信封带 key_id 时，在册标签必须是同一个——本轮实测就是把标签写成
// 别的值时先报 key not found，正是 v2 的 select→verify 次序，故这里按发布链的标签建环。
void check_tampered(std::string_view envelope, std::string_view product, std::string_view key_id,
                    const fs::path& scratch) {
    const std::string body = read_text(fs::path(envelope));
    const std::string replacement = b64(payload_json("9.9.9", 999, "stable", product));
    auto options = options_for(product, scratch, manifest_keyring(key_id));
    AutoUpdater updater(options, nullptr, make_in_memory_release_state_store(), nullptr,
                        make_static_feed_source(tampered(body, replacement)));
    auto checked = updater.check_for_updates();
    CHECK_ERR(checked, UpdateError::SignatureInvalid, "改包不重签");
}

// 反向二：另一把钥签的同一段 payload＝同样拒（key_id 缺省时按用途唯一钥验，仍不过）。
void check_wrong_signer(std::string_view payload_path, std::string_view product,
                        const fs::path& scratch) {
    const std::string payload = read_text(fs::path(payload_path));
    auto options = options_for(product, scratch, manifest_keyring("k1"));
    AutoUpdater updater(options, nullptr, make_in_memory_release_state_store(), nullptr,
                        make_static_feed_source(signed_body(kOtherSecretHex, payload)));
    auto checked = updater.check_for_updates();
    CHECK_ERR(checked, UpdateError::SignatureInvalid, "他钥签署");
}

// 反向三：两把在册钥时，信封 key_id 决定选哪把；不认识的标签＝KeyNotFound。
void check_key_id(std::string_view payload_path, std::string_view product,
                  std::string_view key_id, const fs::path& scratch) {
    const std::string payload = read_text(fs::path(payload_path));
    Keyring ring;
    SigningKey backup;
    backup.key_id = "backup";
    backup.purpose = KeyPurpose::Manifest;
    backup.public_key_hex = public_hex_of(kOtherSecretHex);
    CHECK(ring.add(std::move(backup)).has_value());
    SigningKey live;
    live.key_id = std::string(key_id);
    live.purpose = KeyPurpose::Manifest;
    live.public_key_hex = public_hex_of(kSecretHex);
    CHECK(ring.add(std::move(live)).has_value());

    auto options = options_for(product, scratch,
 ring);
    AutoUpdater matched(options, nullptr, make_in_memory_release_state_store(), nullptr,
                        make_static_feed_source(signed_body(kSecretHex, payload, key_id)));
    auto hit = matched.check_for_updates();
    CHECK(hit.has_value() && hit->has_value());  // 标签指对＝用对钥

    AutoUpdater mismatched(options, nullptr, make_in_memory_release_state_store(), nullptr,
                           make_static_feed_source(signed_body(kSecretHex, payload, "unknown")));
    auto miss = mismatched.check_for_updates();
    CHECK_ERR(miss, UpdateError::KeyNotFound, "未登记 key_id");
}

// 反向四：v1 清单即使签名是真的，也在身份格被拒（不按 v2 语义解释旧形态）。
void check_v1_rejected(std::string_view product, const fs::path& scratch) {
    auto options = options_for(product, scratch, manifest_keyring("k1"));
    AutoUpdater updater(options, nullptr, make_in_memory_release_state_store(), nullptr,
                        make_static_feed_source(signed_body(kSecretHex, v1_payload_json())));
    auto checked = updater.check_for_updates();
    CHECK_ERR(checked, UpdateError::UnsupportedSchema, "v1 清单");
}

// 反向五：product 由发布链写入后即为契约——客户端产品名不同＝不认领，不是「宽容读取」。
void check_product(std::string_view envelope, std::string_view key_id, const fs::path& scratch) {
    auto options = options_for("some-other-product", scratch, manifest_keyring(key_id));
    AutoUpdater updater(options, nullptr, make_in_memory_release_state_store(), nullptr,
                        make_static_feed_source(read_text(fs::path(envelope))));
    auto checked = updater.check_for_updates();
    CHECK_ERR(checked, UpdateError::UnsupportedSchema, "product 不符");
}

}  // namespace

int main(int argc, char** argv) {
    if (argc < 9) {
        std::fprintf(stderr,
                     "usage: release_chain_v2_probe <envelope> <payload> <asset-exe> <product>"
                     " <version> <seq> <key-id> <scratch>\n");
        return 2;
    }
    const std::string envelope = argv[1];
    const std::string payload = argv[2];
    const fs::path asset = argv[3];
    const std::string product = argv[4];
    const std::string version = argv[5];
    const std::uint64_t seq = static_cast<std::uint64_t>(std::stoull(argv[6]));
    const std::string key_id = argv[7];
    const fs::path scratch = argv[8];
    std::error_code ec;
    fs::remove_all(scratch, ec);
    fs::create_directories(scratch, ec);

    check_release_chain(envelope, payload, asset, product, version, seq, key_id, scratch);
    check_tampered(envelope, product, key_id, scratch);
    check_wrong_signer(payload, product, scratch);
    check_key_id(payload, product, key_id, scratch);
    check_v1_rejected(product, scratch);
    check_product(envelope, key_id, scratch);

    std::printf("release_chain_v2_probe: %s\n", g_failures == 0 ? "ALL PASS" : "FAIL");
    return g_failures == 0 ? 0 : 1;
}
