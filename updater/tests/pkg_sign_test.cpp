// WP-9 包体操作系统签名面：判定表＋各平台分类＋Simple 档的下载门。
// 分类结论来自 2026-12-07 macOS 本机探针（docs/updater-v2-rebuild-plan.md §20）：
//   未签名 → 签名信息字典没有 flags 键；链接期 ad-hoc → flags 带 CS_ADHOC(0x2)；
//   有效签名 → flags 无 CS_ADHOC 且校验返回 0；bundle 缺资源／被篡改 → 校验非 0。
#include <cstddef>
#include <cstdio>
#include <cstdlib>
#include <filesystem>
#include <fstream>
#include <memory>
#include <span>
#include <stop_token>
#include <string>
#include <vector>

#include "base64.h"
#include "fns/crypto/sha512.h"
#include "fns/updater/download.h"
#include "fns/updater/error.h"
#include "fns/updater/pkg_sign.h"

int g_failures = 0;

namespace {

namespace fs = std::filesystem;
using fns::updater::Artifact;
using fns::updater::DownloadPolicy;
using fns::updater::DownloadResult;
using fns::updater::HttpClient;
using fns::updater::HttpChunkSink;
using fns::updater::HttpResponse;
using fns::updater::PackageTrust;
using fns::updater::PackageTrustPolicy;
using fns::updater::StreamRequest;
using fns::updater::UpdateError;
using fns::updater::UpdateInfo;
using fns::updater::Version;

#define CHECK(cond)                                                              \
    do {                                                                         \
        if (!(cond)) {                                                           \
            std::fprintf(stderr, "FAIL %s:%d: %s\n", __FILE__, __LINE__, #cond); \
            ++g_failures;                                                        \
        }                                                                        \
    } while (false)

// 失败态才读 error()：成功态下 expected 的 error() 未定义。
#define CHECK_ERR(expr, want)                                                         \
    do {                                                                              \
        const auto outcome = (expr);                                                  \
        if (outcome.has_value() || outcome.error() != (want)) {                       \
            std::fprintf(stderr, "FAIL %s:%d: 期望 %s，实际 %s\n", __FILE__, __LINE__, \
                         std::string(fns::updater::to_string(want)).c_str(),           \
                         outcome.has_value() ? "<value>"                              \
                                             : std::string(fns::updater::to_string(     \
                                                   outcome.error()))                    \
                                                   .c_str());                           \
            ++g_failures;                                                             \
        }                                                                             \
    } while (false)

void write_file(const fs::path& path, std::string_view text) {
    std::error_code ec;
    fs::create_directories(path.parent_path(), ec);
    std::ofstream out(path, std::ios::binary | std::ios::trunc);
    out.write(text.data(), static_cast<std::streamsize>(text.size()));
}

std::string b64_digest(std::string_view text) {
    const auto digest = fns::crypto::sha512(
        std::span<const std::byte>(reinterpret_cast<const std::byte*>(text.data()), text.size()));
    return fns::updater::base64_encode(std::span<const std::byte>(digest.data(), digest.size()));
}

// 1) 放行判据＝一张表，五格全钉（Simple 档的安全水位只由这张表定义）。
void test_decision_table() {
    CHECK(fns::updater::package_trust_allowed(PackageTrust::Trusted));
    CHECK(fns::updater::package_trust_allowed(PackageTrust::Unsupported));
    CHECK(!fns::updater::package_trust_allowed(PackageTrust::AdHoc));
    CHECK(!fns::updater::package_trust_allowed(PackageTrust::Unsigned));
    CHECK(!fns::updater::package_trust_allowed(PackageTrust::Untrusted));
    // 文案互不相同：宿主按字符串记账时不能撞车。
    CHECK(std::string(fns::updater::to_string(PackageTrust::AdHoc)) == "ad-hoc");
    CHECK(std::string(fns::updater::to_string(PackageTrust::Unsupported)) == "unsupported");
    CHECK(std::string(fns::updater::to_string(PackageTrust::Trusted)) !=
          std::string(fns::updater::to_string(PackageTrust::Unsigned)));
}

// 2) DigestOnly 完全不碰磁盘：指向不存在的路径也放行（High 档既有行为）。
void test_digest_policy_is_inert() {
    const auto missing = fs::temp_directory_path() / "fns-pkgsign-absent-xyz.bin";
    std::error_code ec;
    fs::remove(missing, ec);
    CHECK(fns::updater::verify_package_trust(missing, PackageTrustPolicy::DigestOnly).has_value());
    CHECK_ERR(fns::updater::verify_package_signature(missing), UpdateError::IoError);
}

// 3) 不带签名方案的包形态一律 Unsupported（我们的 mac 包＝zip，Linux 全形态＝无方案）。
void test_container_forms_are_unsupported() {
    const auto dir = fs::temp_directory_path() / "fns-pkgsign-forms";
    std::error_code ec;
    fs::remove_all(dir, ec);
    for (const char* name : {"pkg.zip", "pkg.tar.gz", "pkg.AppImage", "notes.txt", "pkg.dmg"}) {
        const auto path = dir / name;
        write_file(path, "placeholder-bytes");
        const auto trust = fns::updater::verify_package_signature(path);
        CHECK(trust.has_value());
        CHECK(trust.has_value() && *trust == PackageTrust::Unsupported);
        // Unsupported 在 Simple 档下放行＝「本形态无此证据」，不是放水：判据来自上面那张表。
        CHECK(fns::updater::verify_package_trust(path, PackageTrustPolicy::RequirePlatformSignature)
                  .has_value());
    }
    fs::remove_all(dir, ec);
}

#if defined(__APPLE__)
// 造一个 bundle 骨架，主可执行文件按 source 复制；ad_hoc_sign＝用系统 codesign 整包自签。
fs::path make_bundle(const fs::path& root, const char* name, const std::string& exec_source,
                     bool ad_hoc_sign) {
    const fs::path app = root / name;
    std::error_code ec;
    fs::remove_all(app, ec);
    fs::create_directories(app / "Contents/MacOS", ec);
    write_file(app / "Contents/Info.plist",
               R"(<?xml version="1.0" encoding="UTF-8"?>
<plist version="1.0"><dict><key>CFBundleExecutable</key><string>real</string>
<key>CFBundleIdentifier</key><string>test.pkgsign</string>
<key>CFBundlePackageType</key><string>APPL</string></dict></plist>)");
    fs::copy_file(exec_source, app / "Contents/MacOS/real", fs::copy_options::overwrite_existing,
                  ec);
    if (ec) {
        std::fprintf(stderr, "FAIL: 夹具可执行文件复制失败: %s\n", ec.message().c_str());
        ++g_failures;
        return {};
    }
    fs::permissions(app / "Contents/MacOS/real",
                    fs::perms::owner_all | fs::perms::group_read | fs::perms::group_exec |
                        fs::perms::others_read | fs::perms::others_exec,
                    fs::perm_options::replace, ec);
    if (ad_hoc_sign) {
        // 夹具用产品同款系统工具（apply 层本就直调 /usr/bin/ditto）；造不出必须红，不许静默跳过。
        CHECK(std::system(("/usr/bin/codesign -s - -f '" + app.string() + "' >/dev/null 2>&1").c_str()) == 0);
    }
    return app;
}

// 4) macOS 分类面：未签名／ad-hoc／签名但不可验证／系统已签应用，四格各有落点。
void test_macos_classification() {
    const fs::path dir = fs::temp_directory_path() / "fns-pkgsign-macos";
    std::error_code ec;
    fs::remove_all(dir, ec);
    fs::create_directories(dir, ec);

    // (a) 现编一个二进制再剥掉签名 → Unsigned（签名信息里没有 flags 键）。
    const std::string scratch_exe = (dir / "unsigned.bin").string();
    CHECK(std::system(("cc -o '" + scratch_exe + "' -x c - >/dev/null 2>&1 <<'EOF'\n"
                       "int main(void){return 0;}\nEOF")
                          .c_str()) == 0);
    CHECK(std::system(("codesign --remove-signature '" + scratch_exe + "' >/dev/null 2>&1").c_str()) ==
          0);
    const auto unsigned_app = make_bundle(dir, "Unsigned.app", scratch_exe, false);
    CHECK(!unsigned_app.empty());
    const auto unsigned_trust = fns::updater::verify_package_signature(unsigned_app);
    CHECK(unsigned_trust.has_value() && *unsigned_trust == PackageTrust::Unsigned);
    CHECK_ERR(fns::updater::verify_package_trust(unsigned_app,
                                                PackageTrustPolicy::RequirePlatformSignature),
              UpdateError::PackageUntrusted);

    // (b) 整包 ad-hoc 重签 → AdHoc（完整性有、作者性无，Simple 不放行）。
    const auto adhoc = make_bundle(dir, "Adhoc.app", "/bin/cat", true);
    CHECK(!adhoc.empty());
    const auto adhoc_trust = fns::updater::verify_package_signature(adhoc);
    CHECK(adhoc_trust.has_value() && *adhoc_trust == PackageTrust::AdHoc);
    CHECK_ERR(fns::updater::verify_package_trust(adhoc, PackageTrustPolicy::RequirePlatformSignature),
              UpdateError::PackageUntrusted);

    // (c) 系统已签二进制塞进缺 _CodeSignature 的骨架 → 签名在但校验不过 → Untrusted。
    const auto broken = make_bundle(dir, "Broken.app", "/bin/cat", false);
    CHECK(!broken.empty());
    const auto broken_trust = fns::updater::verify_package_signature(broken);
    CHECK(broken_trust.has_value() && *broken_trust == PackageTrust::Untrusted);

    // (d) 正向格：系统应用必须判成 Trusted——不跑这一格，判定表整个写反也测不出来。
    const fs::path system_app = "/System/Applications/Calculator.app";
    if (!fs::exists(system_app)) {
        std::fprintf(stderr, "FAIL: 本机没有 Calculator.app，Trusted 正向格没跑\n");
        ++g_failures;
    } else {
        const auto trusted = fns::updater::verify_package_signature(system_app);
        CHECK(trusted.has_value() && *trusted == PackageTrust::Trusted);
        CHECK(fns::updater::verify_package_trust(system_app,
                                                PackageTrustPolicy::RequirePlatformSignature)
                  .has_value());
    }
    fs::remove_all(dir, ec);
}
#endif

// 只过一次取包门的最小网络桩：整块交付，不玩续传（续传面由 WP-4 用例钉）。
class SingleShotClient final : public HttpClient {
   public:
    explicit SingleShotClient(std::string body) : body_(std::move(body)) {}

    std::expected<HttpResponse, UpdateError> get(std::string_view) override {
        HttpResponse response;
        response.status = 200;
        response.body = body_;
        return response;
    }

    std::expected<void, UpdateError> get_stream(const StreamRequest& request, const HttpChunkSink& sink,
                                                std::stop_token stop) override {
        ++calls;
        last_url = request.url;
        if (stop.stop_requested()) {
            return std::unexpected(UpdateError::Cancelled);
        }
        const std::span<const std::byte> bytes{
            reinterpret_cast<const std::byte*>(body_.data()), body_.size()};
        if (!sink(bytes)) {
            return std::unexpected(UpdateError::Cancelled);
        }
        return {};
    }

    int calls = 0;
    std::string last_url;

   private:
    std::string body_;
};

// Simple 档被拒的包名（各平台都落在「可核验但内容不可信」那一格）。
#if defined(__APPLE__)
constexpr const char* kRejectedPackageUrl = "https://example.test/Payload.app";
constexpr const char* kRejectedPackageFile = "Payload.app";
#elif defined(_WIN32)
constexpr const char* kRejectedPackageUrl = "https://example.test/Payload.exe";
constexpr const char* kRejectedPackageFile = "Payload.exe";
#else
constexpr const char* kRejectedPackageUrl = "https://example.test/Payload.zip";
constexpr const char* kRejectedPackageFile = "Payload.zip";
#endif

// 5) 下载门的接线：包体证据落在「成品落地之后、返回之前」，不通过＝成品不留在盘上；
//    DigestOnly 同一条包必须放行。Linux 无签名方案＝Unsupported 放行（如实记，不假装更严）。
void test_download_gate() {
    const fs::path dir = fs::temp_directory_path() / "fns-pkgsign-gate";
    std::error_code ec;
    fs::remove_all(dir, ec);

    const std::string payload = "package-bytes-not-a-signed-image";
    Artifact artifact;
    artifact.url = kRejectedPackageUrl;
    artifact.sha512_b64 = b64_digest(payload);
    artifact.size = payload.size();
    UpdateInfo info;
    info.version = Version{1, 4, 2};
    info.release_seq = 7;
    info.artifacts.push_back(artifact);

    DownloadPolicy strict;
    strict.trust = PackageTrustPolicy::RequirePlatformSignature;
    fns::updater::UpdateDownloader strict_client(std::make_shared<SingleShotClient>(payload),
                                                dir.string(), strict);
#if defined(__linux__)
    CHECK(strict_client.download(info, "windows", "x64").has_value());
#else
    CHECK_ERR(strict_client.download(info, "windows", "x64"), UpdateError::PackageUntrusted);
    CHECK(!fs::exists(dir / kRejectedPackageFile));  // 反向锚：不留可被误装的成品
#endif

    DownloadPolicy loose;
    loose.trust = PackageTrustPolicy::DigestOnly;
    fns::updater::UpdateDownloader loose_client(std::make_shared<SingleShotClient>(payload),
                                               dir.string(), loose);
    const auto allowed = loose_client.download(info, "windows", "x64");
    CHECK(allowed.has_value());

    // require_https＝Simple 的产物地址门：非 HTTPS 时连流都不发起，也不落盘。
    DownloadPolicy https;
    https.require_https = true;
    Artifact plain;
    plain.url = "http://example.test/Payload.bin";
    plain.sha512_b64 = artifact.sha512_b64;
    plain.size = payload.size();
    UpdateInfo plain_info;
    plain_info.version = Version{1, 4, 2};
    plain_info.release_seq = 8;
    plain_info.artifacts.push_back(plain);
    auto counting = std::make_shared<SingleShotClient>(payload);
    fns::updater::UpdateDownloader gated(counting, dir.string(), https);
    CHECK_ERR(gated.download(plain_info, "windows", "x64"), UpdateError::InsecureTransport);
    CHECK(counting->calls == 0);
    CHECK(counting->last_url.empty());

    fs::remove_all(dir, ec);
}

}  // namespace

int main() {
    test_decision_table();
    test_digest_policy_is_inert();
    test_container_forms_are_unsupported();
#if defined(__APPLE__)
    test_macos_classification();
#endif
    test_download_gate();
    std::printf("pkg_sign_test: %s\n", g_failures == 0 ? "ALL PASS" : "FAIL");
    return g_failures == 0 ? 0 : 1;
}
