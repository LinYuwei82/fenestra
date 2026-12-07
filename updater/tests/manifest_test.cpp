// v2 形态层回归：严格 base64／最小 JSON／信封与身份解析／v2 profile 字段校验／产物选择。
// 这些是「解析层不接受第二种说法」的落点，也是 WP-6 改发布链时的对照面。
#include <cstddef>
#include <cstdint>
#include <cstdio>
#include <optional>
#include <span>
#include <string>
#include <vector>

#include "base64.h"
#include "fns/updater/error.h"
#include "fns/updater/manifest.h"
#include "json.h"

namespace {

int g_failures = 0;

#define CHECK(cond)                                                              \
    do {                                                                         \
        if (!(cond)) {                                                           \
            std::fprintf(stderr, "FAIL %s:%d: %s\n", __FILE__, __LINE__, #cond); \
            ++g_failures;                                                        \
        }                                                                        \
    } while (false)

using fns::updater::Artifact;
using fns::updater::UpdateError;
using fns::updater::UpdateInfo;

std::vector<std::byte> bytes_of(std::string_view text) {
    std::vector<std::byte> out;
    out.resize(text.size());
    for (std::size_t i = 0; i < text.size(); ++i) {
        out[i] = static_cast<std::byte>(static_cast<unsigned char>(text[i]));
    }
    return out;
}

bool b64_round_trip(std::string_view text) {
    const auto bytes = bytes_of(text);
    const auto encoded = fns::updater::base64_encode(std::span<const std::byte>(bytes));
    const auto decoded = fns::updater::base64_decode(encoded);
    return decoded.has_value() && *decoded == bytes;
}

std::optional<std::uint64_t> number(std::string_view literal) {
    const std::string json = "{\"n\":" + std::string(literal) + "}";
    auto root = fns::updater::json::parse(json);
    if (!root) {
        return std::nullopt;
    }
    const auto* value = root->find("n");
    return value == nullptr ? std::nullopt : fns::updater::json::as_uint(*value);
}

// 清单文本直接构造（无需签名：本用例只管解析，不管信任根）。
std::string manifest_with(const std::string& body) { return "{" + body + "}"; }

std::string valid_manifest_body() {
    const std::string zeros = fns::updater::base64_encode(std::vector<std::byte>(64));
    return "\"schema\":2,\"format\":\"fns-v2\",\"product\":\"demo\",\"version\":\"1.4.2\","
           "\"release_seq\":42,\"channel\":\"beta\",\"releaseNotes\":\"n\","
           "\"files\":[{\"url\":\"https://e.test/a.exe\",\"sha512\":\"" +
           zeros + "\",\"size\":4096,\"platform\":\"windows\",\"arch\":\"x64\"},"
           "{\"url\":\"https://e.test/b.dmg\",\"sha512\":\"" + zeros +
           "\",\"size\":8192,\"platform\":\"macos\"},"
           "{\"url\":\"https://e.test/c.tar.zst\",\"sha512\":\"" + zeros + "\"}]";
}

std::expected<UpdateInfo, UpdateError> parse_body(const std::string& body) {
    auto parsed = fns::updater::json::parse(body);
    if (!parsed) {
        return std::unexpected(UpdateError::InvalidManifest);
    }
    return fns::updater::make_v2_profile()->parse(body);
}

}  // namespace

int main() {
    // ---------- base64：严格且可逆 ----------
    for (const auto* sample : {"", "a", "ab", "abc", "abcd", "fenestra/更新器"}) {
        CHECK(b64_round_trip(sample));
    }
    CHECK(fns::updater::base64_decode("YQ==").has_value());   // "a"
    CHECK(fns::updater::base64_decode("YWI=").has_value());   // "ab"
    CHECK(fns::updater::base64_decode("YWJj").has_value());   // "abc"
    CHECK(!fns::updater::base64_decode("Y").has_value());     // 非 4 倍数
    CHECK(!fns::updater::base64_decode("YQ=").has_value());   // 填充不足
    CHECK(!fns::updater::base64_decode("Y=Q=").has_value());  // 填充在中部
    CHECK(!fns::updater::base64_decode("====").has_value());  // 全填充
    CHECK(!fns::updater::base64_decode("ab*d").has_value());  // 字母表外
    CHECK(!fns::updater::base64_decode("YR==").has_value());  // 尾组残留位非零
    CHECK(fns::updater::base64_decode("YWJkYQ==").has_value());  // 多段合法填充
    CHECK(!fns::updater::base64_decode("YW-_").has_value());  // URL-safe 变体不接受

    // ---------- JSON：宁严勿宽 ----------
    CHECK(fns::updater::json::parse(R"({"a":1,"b":[true,null,"s"],"c":{"d":-2.5e3}})").has_value());
    // MSVC 将 raw 串里的 `\uD83D` 按通用字符名判（C3850），故这里用转义普通串：喂给解析器的字节序列不变。
    CHECK(fns::updater::json::parse("{\"a\":\"\\uD83D\\uDE00\"}").has_value());  // 合法代理对
    CHECK(fns::updater::json::parse(" \n\t{} ").has_value());
    CHECK(!fns::updater::json::parse("").has_value());
    CHECK(!fns::updater::json::parse("{}{}").has_value());      // 尾部残留
    CHECK(!fns::updater::json::parse("{").has_value());
    CHECK(!fns::updater::json::parse("[1,2,]").has_value());    // 尾逗号
    CHECK(!fns::updater::json::parse("{'a':1}").has_value());   // 单引号
    CHECK(!fns::updater::json::parse(R"({"a":NaN})").has_value());
    CHECK(!fns::updater::json::parse(R"({"a":01})").has_value());  // 前导零数字
    CHECK(!fns::updater::json::parse(R"({"a":1, "a":2})").has_value());  // 重复键
    CHECK(!fns::updater::json::parse(R"({"a"})").has_value());
    CHECK(!fns::updater::json::parse(R"({"a":"x})").has_value());  // 未闭合
    CHECK(!fns::updater::json::parse("{\"a\":\"a\x01b\"}").has_value());  // 裸控制字符
    CHECK(!fns::updater::json::parse("{\"a\":\"\\uD83D\"}").has_value());   // 落单前导代理
    CHECK(!fns::updater::json::parse(R"({"a":"\x41"})").has_value());     // 非法转义
    {
        const std::string deep(70, '[');
        CHECK(!fns::updater::json::parse(deep).has_value());  // 超深＝拒，而不是崩
    }
    {
        auto value = fns::updater::json::parse(R"({"s":"a\nb","u":"é"})");
        CHECK(value.has_value());
        const auto* s = value->find("s");
        CHECK(s != nullptr && s->text == "a\nb");
        const auto* u = value->find("u");
        CHECK(u != nullptr && u->text == "\xc3\xa9");
    }

    // ---------- as_uint：只认无符号十进制 ----------
    CHECK(number("0") == std::optional<std::uint64_t>(0));
    CHECK(number("18446744073709551615") ==
          std::optional<std::uint64_t>(0xFFFFFFFFFFFFFFFFull));
    CHECK(!number("007").has_value());
    CHECK(!number("-1").has_value());
    CHECK(!number("1.0").has_value());
    CHECK(!number("1e3").has_value());
    CHECK(!number("18446744073709551616").has_value());  // 溢出即拒，不回绕

    // ---------- 信封 ----------
    {
        const std::string zeros = fns::updater::base64_encode(std::vector<std::byte>(64));
        const std::string payload = fns::updater::base64_encode(bytes_of("{}"));
        const std::string good = "{\"payload\":\"" + payload + "\",\"signature\":\"" + zeros + "\"}";
        auto envelope = fns::updater::parse_envelope(good);
        CHECK(envelope.has_value());
        CHECK(envelope && envelope->key_id.empty());
        CHECK(!fns::updater::parse_envelope("{\"payload\":\"x\"}").has_value());
        CHECK(!fns::updater::parse_envelope("{\"signature\":\"x\"}").has_value());
        CHECK(!fns::updater::parse_envelope("[1]").has_value());
        CHECK(!fns::updater::parse_envelope(R"({"payload":1,"signature":"x"})").has_value());
        CHECK(!fns::updater::parse_envelope(R"({"payload":"x","signature":"y","key_id":7})")
                   .has_value());
        // key_id 可选且原样带出。
        auto with_id = fns::updater::parse_envelope("{\"payload\":\"" + payload + "\",\"signature\":\"" +
                                                    zeros + "\",\"key_id\":\"k9\"}");
        CHECK(with_id && with_id->key_id == "k9");
        // 解码：payload 非法 base64 ⇒ InvalidBase64。
        auto decoded = fns::updater::decode_envelope(
            "{\"payload\":\"!!!\",\"signature\":\"" + zeros + "\"}");
        CHECK(!decoded.has_value());
        if (!decoded) {
            CHECK(decoded.error() == UpdateError::InvalidBase64);
        }
        auto ok = fns::updater::decode_envelope(good);
        CHECK(ok && ok->payload_text == "{}");
        CHECK(ok && ok->signature.size() == 64);
    }

    // ---------- 身份：只读 schema／format／product ----------
    {
        auto identity = fns::updater::parse_manifest_identity(
            R"({"schema":2,"format":"fns-v2","product":"demo","version":"1.4.2"})");
        CHECK(identity.has_value());
        CHECK(identity && identity->schema == 2 && identity->format == "fns-v2" &&
              identity->product == "demo");
        // v1 清单没有 format：身份仍解析成功，由 profile 判不认领（职责分离）。
        auto v1 = fns::updater::parse_manifest_identity(R"({"schema":1,"version":"1.4.2"})");
        CHECK(v1.has_value());
        CHECK(v1 && v1->format.empty());
        CHECK(!fns::updater::parse_manifest_identity(R"({"version":"1.4.2"})").has_value());
        CHECK(!fns::updater::parse_manifest_identity(R"({"schema":"2"})").has_value());
        CHECK(!fns::updater::parse_manifest_identity(R"({"schema":-1})").has_value());
        CHECK(!fns::updater::parse_manifest_identity(R"({"schema":2,"format":3})").has_value());
        CHECK(!fns::updater::parse_manifest_identity("not json").has_value());
    }

    // ---------- profile 认领矩阵 ----------
    {
        auto profile = fns::updater::make_v2_profile("demo");
        const fns::updater::ManifestIdentity v2{2, "fns-v2", "demo"};
        const fns::updater::ManifestIdentity v2_other{2, "fns-v2", "other"};
        const fns::updater::ManifestIdentity v1{1, "", "demo"};
        const fns::updater::ManifestIdentity v2_format{2, "fns-v1", "demo"};
        CHECK(profile->supports(v2));
        CHECK(!profile->supports(v2_other));  // 产品不符＝不认领，不静默解析别家清单
        CHECK(!profile->supports(v1));
        CHECK(!profile->supports(v2_format));
        auto open = fns::updater::make_v2_profile();
        CHECK(open->supports(v2_other));  // product 留空＝不按产品收窄
    }

    // ---------- v2 字段校验 ----------
    {
        const std::string good = manifest_with(valid_manifest_body());
        auto full = parse_body(good);
        CHECK(full.has_value());
        CHECK(full && full->artifacts.size() == 3);
        CHECK(full && full->release_seq == 42);
        CHECK(full && full->notes == "n");
        CHECK(full && full->version.major == 1 && full->version.patch == 2);

        const std::string minimal =
            manifest_with("\"schema\":2,\"version\":\"0.2.1\",\"release_seq\":1,"
                          "\"files\":[{\"url\":\"https://e.test/a\",\"sha512\":\"" +
                          fns::updater::base64_encode(std::vector<std::byte>(64)) + "\"}]");
        auto parsed_min = parse_body(minimal);
        CHECK(parsed_min.has_value());
        CHECK(parsed_min && parsed_min->channel == fns::updater::ReleaseChannel::Stable);
        CHECK(parsed_min && parsed_min->artifacts.size() == 1);
        CHECK(parsed_min && parsed_min->artifacts[0].size == 0);  // 未给 size＝跳过体积校验

        for (const auto* bad :
             {
                 R"({"version":"1.4.2","release_seq":1,"files":[]})",
                 R"({"version":"1.4.2","release_seq":1})",
                 R"({"version":"1.4.2","files":[]})",
                 R"({"release_seq":1,"files":[]})",
                 R"({"version":"v1.4.2","release_seq":1,"files":[{"url":"u","sha512":"AAAA"}]})",
                 R"({"version":"1.4.2","release_seq":0,"files":[{"url":"u","sha512":"AAAA"}]})",
                 R"({"version":"1.4.2","release_seq":-1,"files":[{"url":"u","sha512":"AAAA"}]})",
                 R"({"version":"1.4.2","release_seq":1.5,"files":[{"url":"u","sha512":"AAAA"}]})",
                 R"({"version":"1.4.2","release_seq":1,"files":{}})",
                 R"({"version":"1.4.2","release_seq":1,"files":[{"sha512":"AAAA"}]})",
                 R"({"version":"1.4.2","release_seq":1,"files":[{"url":"","sha512":"AAAA"}]})",
                 R"({"version":"1.4.2","release_seq":1,"files":[{"url":"u"}]})",
                 R"({"version":"1.4.2","release_seq":1,"files":[{"url":"u","sha512":"!!!="}]})",
                 R"({"version":"1.4.2","release_seq":1,"files":[{"url":"u","sha512":"AAAA"}]})",
                 R"({"version":"1.4.2","release_seq":1,"channel":"latest","files":[{"url":"u","sha512":"AAAA"}]})",
                 R"({"version":"1.4.2","release_seq":1,"releaseNotes":7,"files":[{"url":"u","sha512":"AAAA"}]})",
                 R"({"version":"1.4.2","release_seq":1,"files":[{"url":"u","sha512":"AAAA","size":-3}]})",
                 R"({"version":"1.4.2","release_seq":1,"files":[{"url":"u","sha512":"AAAA","platform":5}]})",
             }) {
            auto result = parse_body(bad);
            if (result.has_value()) {
                std::fprintf(stderr, "FAIL 非法清单被接受: %s\n", bad);
                ++g_failures;
            } else {
                CHECK(result.error() == UpdateError::InvalidManifest);
            }
        }
        // 未知附加字段不影响解析（发布链后续加格不破坏客户端）。
        auto extra = parse_body(manifest_with(valid_manifest_body() + ",\"future\":\"x\""));
        CHECK(extra.has_value());
    }

    // ---------- 产物选择 ----------
    {
        auto info = parse_body(manifest_with(valid_manifest_body()));
        CHECK(info.has_value());
        if (info) {
            const auto win = fns::updater::select_artifact(*info, "windows", "x64");
            CHECK(win && win->url == "https://e.test/a.exe");
            const auto win_arm = fns::updater::select_artifact(*info, "windows", "arm64");
            // 条目 arch=x64 与宿主 arm64 不符：跳过专属包，落到通用包（第三格无 platform）。
            CHECK(win_arm && win_arm->url == "https://e.test/c.tar.zst");
            const auto mac = fns::updater::select_artifact(*info, "macos");
            CHECK(mac && mac->url == "https://e.test/b.dmg");
            const auto none_info = UpdateInfo{};
            CHECK(!fns::updater::select_artifact(none_info, "linux").has_value());
        }
    }

    std::printf("manifest_test: %s\n", g_failures == 0 ? "ALL PASS" : "FAIL");
    return g_failures == 0 ? 0 : 1;
}
