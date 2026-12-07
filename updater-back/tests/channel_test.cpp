// 发布渠道：解析/可见性、清单 channel 字段与 check_now 渠道过滤。
#include <cstddef>
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <filesystem>
#include <memory>
#include <optional>
#include <span>
#include <string>
#include <string_view>
#include <vector>

#include "base64.h"
#include "fns/updater_back/channel.h"
#include "fns/updater_back/http.h"
#include "fns/updater_back/manifest.h"
#include "fns/crypto/signature.h"
#include "fns/updater_back/state.h"
#include "fns/updater_back/updater.h"
#include "fns/updater_back/version.h"

namespace {

using namespace fns::updater_back;
using namespace fns::crypto;

int g_failures = 0;
std::filesystem::path g_temp;

#define CHECK(cond)                                                              \
    do {                                                                         \
        if (!(cond)) {                                                           \
            std::fprintf(stderr, "FAIL %s:%d: %s\n", __FILE__, __LINE__, #cond); \
            ++g_failures;                                                        \
        }                                                                        \
    } while (false)

// RFC 8032 §7.1 第 1 组私钥（seed || public_key），仅用于测试内动态签名。
constexpr std::string_view kSigningSecretHex =
    "9d61b19deffd5a60ba844af492ec2cc44449c5697b326919703bac031cae7f60"
    "d75a980182b10ab7d54bfed3c964073a0ee172f3daa62325af021a68f707511a";

constexpr std::string_view kSha256 =
    "9f86d081884c7d659a2feaa0c55ad015a3bf4f1b2b0b822cd15d6c15b0f00a08";

std::vector<std::byte> bytes_of(std::string_view text) {
    std::vector<std::byte> out(text.size());
    if (!text.empty()) {
        std::memcpy(out.data(), text.data(), text.size());
    }
    return out;
}

std::span<const std::byte> span_of(const std::vector<std::byte>& bytes) {
    return {bytes.data(), bytes.size()};
}

// 用测试私钥为任意清单生成签名信封，并回传对应公钥。
std::string sign_envelope(std::string_view payload, std::string& public_key_hex) {
    const auto secret = decode_hex(kSigningSecretHex);
    if (!secret) {
        return {};
    }
    const auto signature =
        sign_ed25519({reinterpret_cast<const std::byte*>(payload.data()), payload.size()},
                     std::span<const std::byte>(*secret));
    if (!signature) {
        return {};
    }
    public_key_hex = encode_hex(std::span<const std::byte>(*secret).subspan(32));
    return R"({"payload":")" + base64_encode(span_of(bytes_of(payload))) + R"(","signature":")" +
           base64_encode(span_of(*signature)) + R"("})";
}

class FakeHttpClient final : public HttpClient {
   public:
    std::expected<HttpResponse, UpdateError> get(std::string_view url) override {
        requested_url = std::string(url);
        if (!response) {
            return std::unexpected(UpdateError::Network);
        }
        return *response;
    }

    std::optional<HttpResponse> response;
    std::string requested_url;
};

std::string manifest_json(const char* version, std::uint64_t seq, const char* channel_field) {
    std::string json = R"({"schema":1,"version":")";
    json += version;
    json += R"(","release_seq":)";
    json += std::to_string(seq);
    json += R"(,"url":"https://example.com/app.exe","sha256":")";
    json += kSha256;
    json += R"(","size":4)";
    if (channel_field != nullptr) {
        json += R"(,"channel":")";
        json += channel_field;
        json += '"';
    }
    json += '}';
    return json;
}

struct Fixture {
    FakeHttpClient* fake = nullptr;
    Updater updater;
};

Fixture make_fixture(const UpdateConfig& config, std::string body) {
    auto client = std::make_unique<FakeHttpClient>();
    FakeHttpClient* raw = client.get();
    raw->response = HttpResponse{200, std::move(body)};
    return Fixture{raw, Updater(config, std::move(client))};
}

// ---------- 1) 渠道解析与可见性 ----------

void test_parse_channel() {
    ReleaseChannel channel = ReleaseChannel::Beta;
    CHECK(parse_channel("stable", channel));
    CHECK(channel == ReleaseChannel::Stable);
    CHECK(parse_channel("BETA", channel));
    CHECK(channel == ReleaseChannel::Beta);

    // 解析失败时保持原值不变。
    channel = ReleaseChannel::Stable;
    CHECK(!parse_channel("nightly", channel));
    CHECK(!parse_channel("", channel));
    CHECK(channel == ReleaseChannel::Stable);

    CHECK((channel_name(ReleaseChannel::Stable) == "stable"));
    CHECK((channel_name(ReleaseChannel::Beta) == "beta"));

    // stable 只接收正式版；beta 同时接收 beta 与 stable 发布。
    CHECK(channel_accepts(ReleaseChannel::Stable, ReleaseChannel::Stable));
    CHECK(!channel_accepts(ReleaseChannel::Stable, ReleaseChannel::Beta));
    CHECK(channel_accepts(ReleaseChannel::Beta, ReleaseChannel::Stable));
    CHECK(channel_accepts(ReleaseChannel::Beta, ReleaseChannel::Beta));
}

// ---------- 2) 清单 channel 字段 ----------

void test_manifest_channel() {
    auto default_channel = parse_manifest(manifest_json("1.2.0", 7, nullptr));
    CHECK(default_channel.has_value());
    CHECK(default_channel && default_channel->channel == ReleaseChannel::Stable);

    auto beta = parse_manifest(manifest_json("1.2.0", 7, "beta"));
    CHECK(beta.has_value());
    CHECK(beta && beta->channel == ReleaseChannel::Beta);

    auto uppercase = parse_manifest(manifest_json("1.2.0", 7, "STABLE"));
    CHECK(uppercase.has_value());
    CHECK(uppercase && uppercase->channel == ReleaseChannel::Stable);

    auto unknown = parse_manifest(manifest_json("1.2.0", 7, "nightly"));
    CHECK(!unknown.has_value());
    CHECK(unknown.error() == UpdateError::InvalidManifest);
}

// ---------- 3) check_now 渠道过滤 ----------

void test_check_filter() {
    std::string public_key_hex;
    const std::string stable_body =
        sign_envelope(manifest_json("1.2.0", 7, nullptr), public_key_hex);
    CHECK(!stable_body.empty());
    std::string beta_key_hex;
    const std::string beta_body = sign_envelope(manifest_json("1.3.0", 8, "beta"), beta_key_hex);
    CHECK(!beta_body.empty());
    CHECK(public_key_hex == beta_key_hex);

    const UpdateConfig base{"https://example.com/manifest.json", public_key_hex, Version{1, 0, 0},
                            g_temp / "state_stable.json", ReleaseChannel::Stable};

    // stable 订阅默认拒绝 beta 发布，且不写入防重放状态。
    auto rejected = make_fixture(base, beta_body).updater.check_now();
    CHECK(!rejected.has_value());
    CHECK(rejected.error() == UpdateError::ChannelNotAllowed);
    auto pristine = load_state(base.state_file);
    CHECK(pristine && pristine->last_seq == 0u);

    // stable 订阅接收正式版，并在结果中带出渠道。
    auto stable_info = make_fixture(base, stable_body).updater.check_now();
    CHECK(stable_info.has_value());
    CHECK(stable_info && stable_info->channel == ReleaseChannel::Stable);

    // beta 订阅可接收 beta 发布。
    UpdateConfig beta_config = base;
    beta_config.channel = ReleaseChannel::Beta;
    beta_config.state_file = g_temp / "state_beta.json";
    auto beta_info = make_fixture(beta_config, beta_body).updater.check_now();
    CHECK(beta_info.has_value());
    CHECK(beta_info && beta_info->channel == ReleaseChannel::Beta);

    // beta 订阅同样接收正式版发布。
    UpdateConfig beta_stable = beta_config;
    beta_stable.state_file = g_temp / "state_beta_stable.json";
    auto mixed = make_fixture(beta_stable, stable_body).updater.check_now();
    CHECK(mixed.has_value());
    CHECK(mixed && mixed->channel == ReleaseChannel::Stable);
}

}  // namespace

int main() {
    g_temp = std::filesystem::temp_directory_path() / "fns_channel_test";
    std::error_code ec;
    std::filesystem::remove_all(g_temp, ec);
    std::filesystem::create_directories(g_temp, ec);

    test_parse_channel();
    test_manifest_channel();
    test_check_filter();

    std::filesystem::remove_all(g_temp, ec);

    if (g_failures == 0) {
        std::printf("channel_test: ALL PASS\n");
        return 0;
    }
    std::fprintf(stderr, "channel_test: %d failure(s)\n", g_failures);
    return 1;
}
