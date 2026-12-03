#include <chrono>
#include <condition_variable>
#include <cstdio>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <future>
#include <iterator>
#include <memory>
#include <mutex>
#include <optional>
#include <string>
#include <string_view>
#include <thread>
#include <vector>

#include "base64.h"
#include "fns/updater/http.h"
#include "fns/updater/keyring.h"
#include "fns/updater/manifest.h"
#include "fns/updater/signature.h"
#include "fns/updater/state.h"
#include "fns/updater/updater.h"
#include "fns/updater/version.h"
#include "sha256.h"

namespace {

using namespace fns::updater;

int g_failures = 0;
std::filesystem::path g_temp;

#define CHECK(cond)                                                              \
    do {                                                                         \
        if (!(cond)) {                                                           \
            std::fprintf(stderr, "FAIL %s:%d: %s\n", __FILE__, __LINE__, #cond); \
            ++g_failures;                                                        \
        }                                                                        \
    } while (false)

// ---------- 固定签名向量（Ed25519 预生成，测试内不依赖文件/网络） ----------
// payload 原始 JSON：
// {"schema":1,"version":"1.4.2","release_seq":42,"url":"https://example.com/setup.exe",
//  "sha256":"9f86d081...f00a08","size":4,"notes":"test build"}
constexpr std::string_view kPayloadJson =
    R"({"schema":1,"version":"1.4.2","release_seq":42,"url":"https://example.com/setup.exe",)"
    R"("sha256":"9f86d081884c7d659a2feaa0c55ad015a3bf4f1b2b0b822cd15d6c15b0f00a08",)"
    R"("size":4,"notes":"test build"})";

constexpr std::string_view kPayloadB64 =
    "eyJzY2hlbWEiOjEsInZlcnNpb24iOiIxLjQuMiIsInJlbGVhc2Vfc2VxIjo0MiwidXJsIjoiaHR0cHM6Ly9leGFt"
    "cGxlLmNvbS9zZXR1cC5leGUiLCJzaGEyNTYiOiI5Zjg2ZDA4MTg4NGM3ZDY1OWEyZmVhYTBjNTVhZDAxNWEzYmY0"
    "ZjFiMmIwYjgyMmNkMTVkNmMxNWIwZjAwYTA4Iiwic2l6ZSI6NCwibm90ZXMiOiJ0ZXN0IGJ1aWxkIn0=";

constexpr std::string_view kSignatureB64 =
    "G+NWNFm6ebQ6oKB322j++zLLq7PvPyMltw5c+hiW8FVd804kVoEy+NuDq1ST52D42nxpgzYqJNBPSr04MLubDg==";

constexpr std::string_view kPublicKeyHex =
    "cf9a54dbe68d41be793c6ace2d95b08d88ecf677dc89b9fac3e7418255e75023";

constexpr std::string_view kTestSha256 =
    "9f86d081884c7d659a2feaa0c55ad015a3bf4f1b2b0b822cd15d6c15b0f00a08";

// ---------- 测试辅助 ----------

class FakeHttpClient final : public HttpClient {
   public:
    std::expected<HttpResponse, UpdateError> get(std::string_view url) override {
        ++request_count;
        requested_url = std::string(url);
        if (!response) {
            return std::unexpected(error);
        }
        return *response;
    }

    std::optional<HttpResponse> response;
    UpdateError error = UpdateError::Network;
    int request_count = 0;
    std::string requested_url;
};

// 可控阻塞的 HTTP：用于验证「进度回调先于完成」与取消语义。
class GatedHttpClient final : public HttpClient {
   public:
    explicit GatedHttpClient(std::string body) : body_(std::move(body)) {}

    std::expected<HttpResponse, UpdateError> get(std::string_view) override {
        std::unique_lock<std::mutex> lock(mutex_);
        in_flight_ = true;
        cv_.notify_all();
        cv_.wait(lock, [this] { return released_; });
        return HttpResponse{200, body_};
    }

    void wait_in_flight() {
        std::unique_lock<std::mutex> lock(mutex_);
        cv_.wait(lock, [this] { return in_flight_; });
    }

    void release() {
        {
            std::lock_guard<std::mutex> lock(mutex_);
            released_ = true;
        }
        cv_.notify_all();
    }

   private:
    std::string body_;
    std::mutex mutex_;
    std::condition_variable cv_;
    bool in_flight_ = false;
    bool released_ = false;
};

// 前 failures 次返回 Network，之后返回固定响应体。
class SequenceHttpClient final : public HttpClient {
   public:
    SequenceHttpClient(std::string body, int failures)
        : body_(std::move(body)), failures_(failures) {}

    std::expected<HttpResponse, UpdateError> get(std::string_view) override {
        ++calls_;
        if (calls_ <= failures_) {
            return std::unexpected(UpdateError::Network);
        }
        return HttpResponse{200, body_};
    }

    int calls() const { return calls_; }

   private:
    std::string body_;
    int failures_ = 0;
    int calls_ = 0;
};

struct Fixture {
    FakeHttpClient* fake = nullptr;
    Updater updater;
};

Fixture make_fixture(const UpdateConfig& config) {
    auto client = std::make_unique<FakeHttpClient>();
    FakeHttpClient* raw = client.get();
    return Fixture{raw, Updater(config, std::move(client))};
}

UpdateConfig make_config(const std::string& state_name, const Version& current) {
    return UpdateConfig{"https://example.com/manifest.json", std::string(kPublicKeyHex), current,
                        g_temp / state_name};
}

std::string envelope_body(std::string_view signature = kSignatureB64) {
    std::string body = R"({"payload":")";
    body += kPayloadB64;
    body += R"(","signature":")";
    body += signature;
    body += R"("})";
    return body;
}

std::string envelope_body_with_key_id(std::string_view key_id) {
    std::string body = R"({"payload":")";
    body += kPayloadB64;
    body += R"(","signature":")";
    body += kSignatureB64;
    body += R"(","key_id":")";
    body += key_id;
    body += R"("})";
    return body;
}

HttpResponse ok_response(std::string body) { return HttpResponse{200, std::move(body)}; }

std::string read_file(const std::filesystem::path& path) {
    std::ifstream in(path, std::ios::binary);
    return std::string((std::istreambuf_iterator<char>(in)), std::istreambuf_iterator<char>());
}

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

// ---------- 1) 版本解析与比较 ----------

void test_version() {
    auto version = parse_version("1.4.2");
    CHECK(version.has_value());
    if (version) {
        CHECK(version->major == 1u);
        CHECK(version->minor == 4u);
        CHECK(version->patch == 2u);
    }
    CHECK((format(Version{1, 4, 2}) == "1.4.2"));

    CHECK((Version{1, 4, 2} < Version{1, 10, 0}));
    CHECK((Version{2, 0, 0} > Version{1, 99, 99}));
    CHECK((Version{1, 4, 2} == Version{1, 4, 2}));

    CHECK(!parse_version("1.4").has_value());
    CHECK(!parse_version("1").has_value());
    CHECK(!parse_version("1.4.2.3").has_value());
    CHECK(!parse_version("1.x.2").has_value());
    CHECK(!parse_version("").has_value());
}

// ---------- 2) SHA-256 已知向量 ----------

void test_sha256() {
    CHECK(sha256_hex("") == "e3b0c44298fc1c149afbf4c8996fb92427ae41e4649b934ca495991b7852b855");
    CHECK(sha256_hex("abc") == "ba7816bf8f01cfea414140de5dae2223b00361a396177a9cb410ff61f20015ad");
    CHECK(sha256_hex("test") == kTestSha256);
}

// ---------- 3) base64 往返 ----------

void test_base64() {
    CHECK(base64_encode({}) == "");
    CHECK(base64_encode(span_of(bytes_of("test"))) == "dGVzdA==");
    CHECK(base64_encode(span_of(bytes_of("f"))) == "Zg==");
    CHECK(base64_encode(span_of(bytes_of("fo"))) == "Zm8=");

    std::vector<std::byte> all;
    for (int i = 0; i < 256; ++i) {
        all.push_back(static_cast<std::byte>(i));
    }
    for (const auto& sample : std::vector<std::vector<std::byte>>{
             {}, bytes_of("f"), bytes_of("fo"), bytes_of("hello world"), all}) {
        const std::string encoded = base64_encode(span_of(sample));
        auto decoded = base64_decode(encoded);
        CHECK(decoded.has_value());
        CHECK(decoded && *decoded == sample);
        CHECK(base64_encode(decoded ? span_of(*decoded) : span_of(sample)) == encoded);
    }

    CHECK(!base64_decode("!!!").has_value());
    CHECK(!base64_decode("Zg=").has_value());   // 长度不是 4 的倍数
    CHECK(!base64_decode("=Zg=").has_value());  // 填充位置非法
}

// ---------- 4) 清单/信封解析 ----------

void test_manifest_parse() {
    auto manifest = parse_manifest(kPayloadJson);
    CHECK(manifest.has_value());
    if (manifest) {
        CHECK(manifest->schema == 1);
        CHECK((manifest->version == Version{1, 4, 2}));
        CHECK(manifest->release_seq == 42u);
        CHECK(manifest->url == "https://example.com/setup.exe");
        CHECK(manifest->sha256_hex == kTestSha256);
        CHECK(manifest->size == 4u);
        CHECK(manifest->notes == "test build");
    }

    // 未知字段应被忽略。
    auto extended = parse_manifest(
        R"({"schema":1,"version":"1.4.2","release_seq":42,"url":"u",)"
        R"("sha256":"9f86d081884c7d659a2feaa0c55ad015a3bf4f1b2b0b822cd15d6c15b0f00a08",)"
        R"("size":4,"future":true})");
    CHECK(extended.has_value());

    // size 可缺省：视为 0（未知），由下载层跳过大小校验。
    auto no_size = parse_manifest(
        R"({"schema":1,"version":"1.4.2","release_seq":42,"url":"u",)"
        R"("sha256":"9f86d081884c7d659a2feaa0c55ad015a3bf4f1b2b0b822cd15d6c15b0f00a08"})");
    CHECK(no_size.has_value());
    if (no_size) {
        CHECK(no_size->size == 0u);
    }
    // 显式 size 类型非法仍需拒绝。
    CHECK(!parse_manifest(
               R"({"schema":1,"version":"1.4.2","release_seq":42,"url":"u",)"
               R"("sha256":"9f86d081884c7d659a2feaa0c55ad015a3bf4f1b2b0b822cd15d6c15b0f00a08",)"
               R"("size":"4"})")
               .has_value());

    auto schema2 = parse_manifest(
        R"({"schema":2,"version":"1.0.0","release_seq":1,"url":"u",)"
        R"("sha256":"9f86d081884c7d659a2feaa0c55ad015a3bf4f1b2b0b822cd15d6c15b0f00a08","size":4})");
    CHECK(!schema2.has_value());
    CHECK(schema2.error() == UpdateError::UnsupportedSchema);

    CHECK(!parse_manifest("{}").has_value());
    CHECK(!parse_manifest("{bad json").has_value());
    CHECK(!parse_manifest(R"({"schema":1,"version":"1.0","release_seq":1,"url":"u",)"
                          R"("sha256":"abc","size":4})")
               .has_value());

    auto envelope = parse_envelope(envelope_body());
    CHECK(envelope.has_value());
    if (envelope) {
        CHECK(envelope->payload_b64 == kPayloadB64);
        CHECK(envelope->signature_b64 == kSignatureB64);
    }
    CHECK(!parse_envelope("{}").has_value());
    CHECK(parse_envelope("{}").error() == UpdateError::InvalidEnvelope);
    CHECK(!parse_envelope(R"({"payload":1,"signature":"x"})").has_value());
}

// ---------- 5) check_now 成功 + 幂等 ----------

void test_check_success() {
    const auto config = make_config("state_success.json", Version{1, 0, 0});
    auto fixture = make_fixture(config);
    fixture.fake->response = ok_response(envelope_body());

    auto info = fixture.updater.check_now();
    CHECK(info.has_value());
    if (info) {
        CHECK((info->version == Version{1, 4, 2}));
        CHECK(info->release_seq == 42u);
        CHECK(info->url == "https://example.com/setup.exe");
        CHECK(info->sha256_hex == kTestSha256);
        CHECK(info->size == 4u);
        CHECK(info->notes == "test build");
        CHECK(info->channel == ReleaseChannel::Stable);
    }
    CHECK(fixture.fake->requested_url == "https://example.com/manifest.json");

    auto state = load_state(config.state_file);
    CHECK(state.has_value());
    if (state) {
        CHECK(state->last_seq == 42u);
        CHECK(state->last_version == "1.4.2");
    }

    // 相同 release_seq 的重复检查应幂等通过，且状态不变。
    auto second = fixture.updater.check_now();
    CHECK(second.has_value());
    auto state_again = load_state(config.state_file);
    CHECK(state_again && state_again->last_seq == 42u && state_again->last_version == "1.4.2");
}

// ---------- 6) 降级拒绝 ----------

void test_downgrade_rejected() {
    const auto config = make_config("state_downgrade.json", Version{2, 0, 0});
    auto fixture = make_fixture(config);
    fixture.fake->response = ok_response(envelope_body());

    auto info = fixture.updater.check_now();
    CHECK(!info.has_value());
    CHECK(info.error() == UpdateError::DowngradeRejected);

    // 被拒后不应持久化状态。
    auto state = load_state(config.state_file);
    CHECK(state && state->last_seq == 0u && state->last_version.empty());
}

// ---------- 7) 重放拒绝 ----------

void test_replay_rejected() {
    // 场景 A：release_seq 回退。
    const auto config_a = make_config("state_replay_a.json", Version{1, 0, 0});
    (void)save_state(config_a.state_file, UpdateState{43, "9.0.0"});
    auto fixture_a = make_fixture(config_a);
    fixture_a.fake->response = ok_response(envelope_body());
    auto info_a = fixture_a.updater.check_now();
    CHECK(!info_a.has_value());
    CHECK(info_a.error() == UpdateError::ReplayDetected);

    // 场景 B：同一 release_seq 但版本不同。
    const auto config_b = make_config("state_replay_b.json", Version{1, 0, 0});
    (void)save_state(config_b.state_file, UpdateState{42, "1.0.0"});
    auto fixture_b = make_fixture(config_b);
    fixture_b.fake->response = ok_response(envelope_body());
    auto info_b = fixture_b.updater.check_now();
    CHECK(!info_b.has_value());
    CHECK(info_b.error() == UpdateError::ReplayDetected);
}

// ---------- 8) 签名篡改拒绝 ----------

void test_signature_invalid() {
    auto decoded = base64_decode(kSignatureB64);
    CHECK(decoded.has_value());
    std::string tampered_b64;
    if (decoded) {
        auto tampered = *decoded;
        tampered.back() =
            static_cast<std::byte>(static_cast<std::uint8_t>(tampered.back()) ^ 0x01u);
        tampered_b64 = base64_encode(span_of(tampered));
    }

    const auto config = make_config("state_signature.json", Version{1, 0, 0});
    auto fixture = make_fixture(config);
    fixture.fake->response = ok_response(envelope_body(tampered_b64));

    auto info = fixture.updater.check_now();
    CHECK(!info.has_value());
    CHECK(info.error() == UpdateError::SignatureInvalid);

    // 合法签名但公钥不匹配，同样拒绝。
    auto wrong_key_config = config;
    wrong_key_config.public_key_hex = std::string(64, '0');
    auto wrong_key_fixture = make_fixture(wrong_key_config);
    wrong_key_fixture.fake->response = ok_response(envelope_body());
    auto wrong_key_info = wrong_key_fixture.updater.check_now();
    CHECK(!wrong_key_info.has_value());
    CHECK(wrong_key_info.error() == UpdateError::SignatureInvalid);
}

// ---------- 9) download_now 校验 ----------

UpdateInfo test_info() {
    UpdateInfo info;
    info.version = Version{1, 4, 2};
    info.release_seq = 42;
    info.url = "https://example.com/setup.exe";
    info.sha256_hex = kTestSha256;
    info.size = 4;
    info.notes = "test build";
    return info;
}

void test_download() {
    const auto dest = g_temp / "package.exe";
    const auto config = make_config("state_download.json", Version{1, 0, 0});

    // 大小与哈希都正确 → 写入文件。
    auto fixture = make_fixture(config);
    fixture.fake->response = ok_response("test");
    auto path = fixture.updater.download_now(test_info(), dest);
    CHECK(path.has_value());
    CHECK(read_file(dest) == "test");

    // 大小不符。
    auto size_fixture = make_fixture(config);
    size_fixture.fake->response = ok_response("test!");
    auto size_result = size_fixture.updater.download_now(test_info(), dest);
    CHECK(!size_result.has_value());
    CHECK(size_result.error() == UpdateError::SizeMismatch);

    // 大小相同但内容被篡改。
    auto hash_fixture = make_fixture(config);
    hash_fixture.fake->response = ok_response("tess");
    auto hash_result = hash_fixture.updater.download_now(test_info(), dest);
    CHECK(!hash_result.has_value());
    CHECK(hash_result.error() == UpdateError::HashMismatch);

    // HTTP 状态非 200。
    auto status_fixture = make_fixture(config);
    status_fixture.fake->response = HttpResponse{404, "not found"};
    auto status_result = status_fixture.updater.download_now(test_info(), dest);
    CHECK(!status_result.has_value());
    CHECK(status_result.error() == UpdateError::HttpStatus);
}

// ---------- 10) state 持久化 ----------

void test_state_persistence() {
    const auto path = g_temp / "nested" / "state.json";

    auto missing = load_state(path);
    CHECK(missing.has_value());
    if (missing) {
        CHECK(missing->last_seq == 0u);
        CHECK(missing->last_version.empty());
    }

    auto saved = save_state(path, UpdateState{7, "2.3.4"});
    CHECK(saved.has_value());
    auto loaded = load_state(path);
    CHECK(loaded.has_value());
    if (loaded) {
        CHECK(loaded->last_seq == 7u);
        CHECK(loaded->last_version == "2.3.4");
    }

    // 覆盖写入应原子替换旧内容。
    auto overwritten = save_state(path, UpdateState{8, "2.3.5"});
    CHECK(overwritten.has_value());
    auto loaded_again = load_state(path);
    CHECK(loaded_again && loaded_again->last_seq == 8u && loaded_again->last_version == "2.3.5");
    std::filesystem::path temp_path = path;
    temp_path += ".tmp";
    CHECK(!std::filesystem::exists(temp_path));

    // 损坏的状态文件应返回错误而不是静默接受。
    std::ofstream(path, std::ios::trunc) << "not json";
    auto corrupted = load_state(path);
    CHECK(!corrupted.has_value());
}

// ---------- 13) size 缺省为 0 时跳过大小校验 ----------

void test_download_size_zero() {
    const auto dest = g_temp / "package_size_zero.bin";
    const auto config = make_config("state_size_zero.json", Version{1, 0, 0});
    auto info = test_info();
    info.size = 0;

    auto fixture = make_fixture(config);
    fixture.fake->response = ok_response("test");
    auto path = fixture.updater.download_now(info, dest);
    CHECK(path.has_value());
    CHECK(read_file(dest) == "test");

    // 大小未知不代表哈希可跳过：内容被篡改仍须拒绝。
    auto tampered = make_fixture(config);
    tampered.fake->response = ok_response("tess");
    auto tampered_result = tampered.updater.download_now(info, dest);
    CHECK(!tampered_result.has_value());
    CHECK(tampered_result.error() == UpdateError::HashMismatch);
}

// ---------- 14) 异步下载：进度先于完成 ----------

void test_async_download_progress() {
    const auto config = make_config("state_async_progress.json", Version{1, 0, 0});
    auto client = std::make_unique<GatedHttpClient>("test");
    GatedHttpClient* gate = client.get();
    Updater updater(config, std::move(client));

    std::mutex events_mutex;
    std::vector<DownloadProgress> events;
    std::promise<void> first_progress;
    auto first = first_progress.get_future();
    DownloadOptions options;
    options.on_progress = [&](const DownloadProgress& progress) {
        std::lock_guard<std::mutex> lock(events_mutex);
        events.push_back(progress);
        if (events.size() == 1) {
            first_progress.set_value();
        }
    };

    const auto dest = g_temp / "async_progress.bin";
    auto task = updater.download_async(test_info(), dest, std::move(options));

    // 首次进度回调（0 字节）应在网络请求阻塞期间到达。
    CHECK(first.wait_for(std::chrono::seconds(2)) == std::future_status::ready);
    gate->wait_in_flight();
    CHECK(task.future.wait_for(std::chrono::milliseconds(0)) == std::future_status::timeout);

    gate->release();
    auto result = task.wait();
    CHECK(result.has_value());
    CHECK(read_file(dest) == "test");

    std::lock_guard<std::mutex> lock(events_mutex);
    CHECK(events.size() >= 2);
    if (events.size() >= 2) {
        CHECK(events.front().downloaded == 0u);
        CHECK(events.front().total == 4u);
        CHECK(events.front().attempt == 1);
        CHECK(events.back().downloaded == 4u);
        CHECK(events.back().total == 4u);
        CHECK(events.back().attempt == 1);
        for (std::size_t i = 1; i < events.size(); ++i) {
            CHECK(events[i].downloaded >= events[i - 1].downloaded);
        }
    }
}

// ---------- 15) 异步下载：取消 ----------

void test_async_download_cancel() {
    const auto config = make_config("state_async_cancel.json", Version{1, 0, 0});
    auto client = std::make_unique<GatedHttpClient>("test");
    GatedHttpClient* gate = client.get();
    Updater updater(config, std::move(client));

    std::promise<void> first_progress;
    auto first = first_progress.get_future();
    DownloadOptions options;
    std::once_flag once;
    options.on_progress = [&](const DownloadProgress&) {
        std::call_once(once, [&] { first_progress.set_value(); });
    };

    const auto dest = g_temp / "async_cancel.bin";
    auto task = updater.download_async(test_info(), dest, std::move(options));
    CHECK(first.wait_for(std::chrono::seconds(2)) == std::future_status::ready);
    gate->wait_in_flight();

    task.cancel();
    gate->release();
    auto result = task.wait();
    CHECK(!result.has_value());
    CHECK(result.error() == UpdateError::Cancelled);
    CHECK(!std::filesystem::exists(dest));
}

// ---------- 16) 异步下载：重试 ----------

void test_async_download_retry() {
    const auto config = make_config("state_async_retry.json", Version{1, 0, 0});
    auto client = std::make_unique<SequenceHttpClient>("test", 1);
    SequenceHttpClient* sequence = client.get();
    Updater updater(config, std::move(client));

    std::mutex events_mutex;
    std::vector<DownloadProgress> events;
    DownloadOptions options;
    options.max_attempts = 3;
    options.on_progress = [&](const DownloadProgress& progress) {
        std::lock_guard<std::mutex> lock(events_mutex);
        events.push_back(progress);
    };

    const auto dest = g_temp / "async_retry.bin";
    auto result = updater.download_async(test_info(), dest, std::move(options)).wait();
    CHECK(result.has_value());
    CHECK(sequence->calls() == 2);
    CHECK(read_file(dest) == "test");

    std::lock_guard<std::mutex> lock(events_mutex);
    // 第 1 次尝试只有起始进度（失败无完成态），第 2 次尝试起始 + 完成。
    CHECK(events.size() == 3u);
    if (events.size() == 3u) {
        CHECK(events[0].attempt == 1);
        CHECK(events[0].downloaded == 0u);
        CHECK(events[1].attempt == 2);
        CHECK(events[1].downloaded == 0u);
        CHECK(events[2].attempt == 2);
        CHECK(events[2].downloaded == 4u);
    }
}

void test_async_download_retry_exhausted() {
    const auto config = make_config("state_async_exhausted.json", Version{1, 0, 0});
    auto client = std::make_unique<SequenceHttpClient>("test", 99);
    SequenceHttpClient* sequence = client.get();
    Updater updater(config, std::move(client));

    DownloadOptions options;
    options.max_attempts = 2;
    const auto dest = g_temp / "async_exhausted.bin";
    auto result = updater.download_async(test_info(), dest, std::move(options)).wait();
    CHECK(!result.has_value());
    CHECK(result.error() == UpdateError::Network);
    CHECK(sequence->calls() == 2);
    CHECK(!std::filesystem::exists(dest));
}

// ---------- 17) 异步下载：size 未知仍可完成 ----------

void test_async_download_size_zero() {
    const auto config = make_config("state_async_size_zero.json", Version{1, 0, 0});
    auto fixture = make_fixture(config);
    fixture.fake->response = ok_response("test");

    auto info = test_info();
    info.size = 0;
    const auto dest = g_temp / "async_size_zero.bin";
    auto result = fixture.updater.download_async(info, dest).wait();
    CHECK(result.has_value());
    CHECK(read_file(dest) == "test");
}

// ---------- 18) keyring 集成：按 key_id 选钥，用途隔离 ----------

void test_check_keyring() {
    auto config = make_config("state_keyring.json", Version{1, 0, 0});
    config.keyring.add(SigningKey{"manifest-1", KeyPurpose::Manifest, std::string(kPublicKeyHex)});
    // appcast 密钥存在不应影响清单选钥。
    config.keyring.add(SigningKey{"appcast-1", KeyPurpose::Appcast, std::string(64, '0')});

    // 信封无 key_id：Manifest 用途只有一把密钥，可唯一命中；public_key_hex 被忽略。
    auto no_id = make_fixture(config);
    no_id.fake->response = ok_response(envelope_body());
    CHECK(no_id.updater.check_now().has_value());

    // 信封带正确 key_id。
    auto with_id = make_fixture(config);
    with_id.fake->response = ok_response(envelope_body_with_key_id("manifest-1"));
    CHECK(with_id.updater.check_now().has_value());

    // key_id 属于 appcast 用途 → 清单验签 KeyNotFound。
    auto wrong_purpose = make_fixture(config);
    wrong_purpose.fake->response = ok_response(envelope_body_with_key_id("appcast-1"));
    auto wrong_result = wrong_purpose.updater.check_now();
    CHECK(!wrong_result.has_value());
    CHECK(wrong_result.error() == UpdateError::KeyNotFound);

    // 未知 key_id。
    auto unknown = make_fixture(config);
    unknown.fake->response = ok_response(envelope_body_with_key_id("missing"));
    auto unknown_result = unknown.updater.check_now();
    CHECK(!unknown_result.has_value());
    CHECK(unknown_result.error() == UpdateError::KeyNotFound);
}

}  // namespace

int main() {
    g_temp = std::filesystem::temp_directory_path() / "fns_updater_test";
    std::error_code ec;
    std::filesystem::remove_all(g_temp, ec);
    std::filesystem::create_directories(g_temp, ec);

    test_version();
    test_sha256();
    test_base64();
    test_manifest_parse();
    test_check_success();
    test_downgrade_rejected();
    test_replay_rejected();
    test_signature_invalid();
    test_download();
    test_state_persistence();
    test_download_size_zero();
    test_async_download_progress();
    test_async_download_cancel();
    test_async_download_retry();
    test_async_download_retry_exhausted();
    test_async_download_size_zero();
    test_check_keyring();

    std::filesystem::remove_all(g_temp, ec);

    if (g_failures == 0) {
        std::printf("updater_test: ALL PASS\n");
        return 0;
    }
    std::fprintf(stderr, "updater_test: %d failure(s)\n", g_failures);
    return 1;
}
