#pragma once

#include <condition_variable>
#include <cstddef>
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <future>
#include <iterator>
#include <memory>
#include <mutex>
#include <optional>
#include <span>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

#include "base64.h"
#include "fns/updater_back/http.h"
#include "fns/updater_back/keyring.h"
#include "fns/updater_back/manifest.h"
#include "fns/crypto/signature.h"
#include "fns/updater_back/state.h"
#include "fns/updater_back/updater.h"
#include "fns/updater_back/version.h"
#include "sha256.h"

namespace updater_test {

namespace fs = std::filesystem;
using namespace fns::updater_back;
using namespace fns::crypto;

extern int g_failures;
extern fs::path g_temp;

#define CHECK(cond)                                                              \
    do {                                                                         \
        if (!(cond)) {                                                           \
            std::fprintf(stderr, "FAIL %s:%d: %s\n", __FILE__, __LINE__, #cond); \
            ++::updater_test::g_failures;                                        \
        }                                                                        \
    } while (false)

// 固定签名向量（Ed25519 预生成，测试内不依赖文件/网络）。
inline constexpr std::string_view kPayloadJson =
    R"({"schema":1,"version":"1.4.2","release_seq":42,"url":"https://example.com/setup.exe",)"
    R"("sha256":"9f86d081884c7d659a2feaa0c55ad015a3bf4f1b2b0b822cd15d6c15b0f00a08",)"
    R"("size":4,"notes":"test build"})";

inline constexpr std::string_view kPayloadB64 =
    "eyJzY2hlbWEiOjEsInZlcnNpb24iOiIxLjQuMiIsInJlbGVhc2Vfc2VxIjo0MiwidXJsIjoiaHR0cHM6Ly9leGFt"
    "cGxlLmNvbS9zZXR1cC5leGUiLCJzaGEyNTYiOiI5Zjg2ZDA4MTg4NGM3ZDY1OWEyZmVhYTBjNTVhZDAxNWEzYmY0"
    "ZjFiMmIwYjgyMmNkMTVkNmMxNWIwZjAwYTA4Iiwic2l6ZSI6NCwibm90ZXMiOiJ0ZXN0IGJ1aWxkIn0=";

inline constexpr std::string_view kSignatureB64 =
    "G+NWNFm6ebQ6oKB322j++zLLq7PvPyMltw5c+hiW8FVd804kVoEy+NuDq1ST52D42nxpgzYqJNBPSr04MLubDg==";

inline constexpr std::string_view kPublicKeyHex =
    "cf9a54dbe68d41be793c6ace2d95b08d88ecf677dc89b9fac3e7418255e75023";

inline constexpr std::string_view kTestSha256 =
    "9f86d081884c7d659a2feaa0c55ad015a3bf4f1b2b0b822cd15d6c15b0f00a08";

// RFC 8032 §7.1 第 1 组私钥（seed || public_key），用于动态构造非 v1 清单。
inline constexpr std::string_view kSigningSecretHex =
    "9d61b19deffd5a60ba844af492ec2cc44449c5697b326919703bac031cae7f60"
    "d75a980182b10ab7d54bfed3c964073a0ee172f3daa62325af021a68f707511a";

std::vector<std::byte> bytes_of(std::string_view text);
std::span<const std::byte> span_of(const std::vector<std::byte>& bytes);
std::string sign_envelope_for(std::string_view payload, std::string& public_key_hex);
std::string tamper_envelope(std::string_view body);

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

// 可控分块流：按 chunks 依次交付；pause_at 指定在交付该块前阻塞，便于测试时序。
class StreamingHttpClient final : public HttpClient {
   public:
    StreamingHttpClient(std::vector<std::string> chunks, int pause_at = -1)
        : chunks_(std::move(chunks)), pause_at_(pause_at) {}

    std::expected<HttpResponse, UpdateError> get(std::string_view) override {
        return std::unexpected(UpdateError::Network);
    }

    std::expected<void, UpdateError> get_stream(std::string_view, const HttpChunkSink& sink,
                                                std::stop_token stop) override {
        for (std::size_t i = 0; i < chunks_.size(); ++i) {
            if (static_cast<int>(i) == pause_at_) {
                std::unique_lock<std::mutex> lock(mutex_);
                paused_ = true;
                cv_.notify_all();
                cv_.wait(lock, [this] { return released_; });
            }
            if (stop.stop_requested()) {
                return std::unexpected(UpdateError::Cancelled);
            }
            const std::string& piece = chunks_[i];
            const std::span<const std::byte> chunk(reinterpret_cast<const std::byte*>(piece.data()),
                                                   piece.size());
            if (!sink(chunk)) {
                return std::unexpected(UpdateError::Cancelled);
            }
        }
        return {};
    }

    void wait_paused() {
        std::unique_lock<std::mutex> lock(mutex_);
        cv_.wait(lock, [this] { return paused_; });
    }

    void release() {
        {
            std::lock_guard<std::mutex> lock(mutex_);
            released_ = true;
        }
        cv_.notify_all();
    }

   private:
    std::vector<std::string> chunks_;
    int pause_at_ = -1;
    std::mutex mutex_;
    std::condition_variable cv_;
    bool paused_ = false;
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

Fixture make_fixture(const UpdateConfig& config);
UpdateConfig make_config(const std::string& state_name, const Version& current);
UpdateConfig make_config_with_key(const std::string& state_name, const std::string& public_key,
                                  const Version& current);
std::string envelope_body(std::string_view signature = kSignatureB64);
std::string envelope_body_with_key_id(std::string_view key_id);
HttpResponse ok_response(std::string body);
std::string read_file(const fs::path& path);

// 测试用例：由 updater_test.cpp 按原顺序调用。
void test_version();
void test_sha256();
void test_base64();
void test_manifest_parse();
void test_check_success();
void test_downgrade_rejected();
void test_replay_rejected();
void test_signature_invalid();
void test_download();
void test_state_persistence();
void test_download_size_zero();
void test_async_download_progress();
void test_async_download_cancel();
void test_async_download_cancel_before_callback();
void test_async_download_no_full_progress_on_failure();
void test_async_download_retry();
void test_async_download_retry_exhausted();
void test_async_download_size_zero();
void test_check_keyring();
void test_schema_v1_profile();
void test_custom_profile_injection();
void test_state_store_equivalence();
void test_state_store_orchestration_boundaries();

}  // namespace updater_test
