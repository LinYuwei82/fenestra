#include "fns/updater/updater.h"

#include <future>
#include <memory>
#include <stop_token>
#include <string>
#include <utility>
#include <vector>

#include "base64.h"
#include "fns/updater/manifest.h"
#include "fns/updater/signature.h"
#include "fns/updater/state.h"
#include "sha256.h"

namespace fns::updater {
namespace {

std::span<const std::byte> as_bytes(std::string_view text) {
    return {reinterpret_cast<const std::byte*>(text.data()), text.size()};
}

std::string as_text(std::span<const std::byte> bytes) {
    return std::string(reinterpret_cast<const char*>(bytes.data()), bytes.size());
}

// 逐字节转小写，用于十六进制摘要比较。
std::string lower_hex(std::string text) {
    for (char& c : text) {
        if (c >= 'A' && c <= 'F') {
            c = static_cast<char>(c - 'A' + 'a');
        }
    }
    return text;
}

// 仅网络类错误值得重试；验签/哈希/大小不一致重试也不会改变结果。
constexpr bool is_retryable(UpdateError error) noexcept {
    return error == UpdateError::Network || error == UpdateError::HttpStatus;
}

// 下载 → 校验（大小/哈希）→ 原子写入；返回写入字节数。
// stop 在请求返回后、写入前各检查一次，使取消不留下半成品文件。
std::expected<std::uint64_t, UpdateError> download_and_write(HttpClient& http,
                                                             const UpdateInfo& info,
                                                             const std::filesystem::path& dest,
                                                             std::stop_token stop) {
    if (stop.stop_requested()) {
        return std::unexpected(UpdateError::Cancelled);
    }

    auto response = http.get(info.url);
    if (!response) {
        return std::unexpected(response.error());
    }
    if (stop.stop_requested()) {
        return std::unexpected(UpdateError::Cancelled);
    }
    if (response->status != 200) {
        return std::unexpected(UpdateError::HttpStatus);
    }

    const auto body = as_bytes(response->body);
    // size 为 0 表示清单未声明大小，跳过大小校验（哈希仍必须匹配）。
    if (info.size != 0 && static_cast<std::uint64_t>(body.size()) != info.size) {
        return std::unexpected(UpdateError::SizeMismatch);
    }

    if (sha256_hex(response->body) != lower_hex(info.sha256_hex)) {
        return std::unexpected(UpdateError::HashMismatch);
    }

    if (stop.stop_requested()) {
        return std::unexpected(UpdateError::Cancelled);
    }

    auto written = write_file_atomic(dest, body);
    if (!written) {
        return std::unexpected(written.error());
    }
    return static_cast<std::uint64_t>(body.size());
}

}  // namespace

Updater::Updater(UpdateConfig config, std::unique_ptr<HttpClient> http)
    : config_(std::move(config)),
      http_(http ? std::shared_ptr<HttpClient>(std::move(http)) : make_system_http_client()) {}

std::expected<UpdateInfo, UpdateError> Updater::check_now() {
    if (!http_) {
        return std::unexpected(UpdateError::UnsupportedPlatform);
    }

    auto response = http_->get(config_.manifest_url);
    if (!response) {
        return std::unexpected(response.error());
    }
    if (response->status != 200) {
        return std::unexpected(UpdateError::HttpStatus);
    }

    // 第一步：解析外层信封并解码 base64。
    auto envelope = parse_envelope(response->body);
    if (!envelope) {
        return std::unexpected(envelope.error());
    }

    auto payload = base64_decode(envelope->payload_b64);
    if (!payload) {
        return std::unexpected(payload.error());
    }
    auto signature = base64_decode(envelope->signature_b64);
    if (!signature) {
        return std::unexpected(signature.error());
    }

    // 第二步：先验签原始 payload 字节，再解析清单，杜绝篡改字段生效。
    // keyring 非空时按用途 + 信封 key_id 选钥；否则沿用单一 public_key_hex。
    std::expected<bool, UpdateError> verified = std::unexpected(UpdateError::InvalidKey);
    if (!config_.keyring.empty()) {
        verified =
            config_.keyring.verify(KeyPurpose::Manifest, envelope->key_id, *payload, *signature);
    } else {
        auto public_key = decode_hex(config_.public_key_hex);
        if (!public_key) {
            return std::unexpected(UpdateError::InvalidBase64);
        }
        verified = verify_ed25519(*payload, *signature, *public_key);
    }
    if (!verified) {
        return std::unexpected(verified.error());
    }
    if (!*verified) {
        return std::unexpected(UpdateError::SignatureInvalid);
    }

    auto manifest = parse_manifest(as_text(*payload));
    if (!manifest) {
        return std::unexpected(manifest.error());
    }

    // 渠道过滤先于状态判定：被渠道挡住发布不应污染防重放状态。
    if (!channel_accepts(config_.channel, manifest->channel)) {
        return std::unexpected(UpdateError::ChannelNotAllowed);
    }

    // 第三步：防重放/防降级判定。
    auto state = load_state(config_.state_file);
    if (!state) {
        return std::unexpected(state.error());
    }

    if (manifest->release_seq < state->last_seq) {
        return std::unexpected(UpdateError::ReplayDetected);
    }
    if (manifest->version < config_.current_version) {
        return std::unexpected(UpdateError::DowngradeRejected);
    }
    if (manifest->release_seq == state->last_seq && !state->last_version.empty() &&
        state->last_version != format(manifest->version)) {
        return std::unexpected(UpdateError::ReplayDetected);
    }

    // 第四步：仅在新序号推进时持久化；写入失败视为 IoError。
    if (manifest->release_seq > state->last_seq) {
        UpdateState next;
        next.last_seq = manifest->release_seq;
        next.last_version = format(manifest->version);
        auto saved = save_state(config_.state_file, next);
        if (!saved) {
            return std::unexpected(saved.error());
        }
    }

    UpdateInfo info;
    info.version = manifest->version;
    info.release_seq = manifest->release_seq;
    info.url = manifest->url;
    info.sha256_hex = lower_hex(manifest->sha256_hex);
    info.size = manifest->size;
    info.notes = manifest->notes;
    info.channel = manifest->channel;
    return info;
}

std::expected<std::filesystem::path, UpdateError> Updater::download_now(
    const UpdateInfo& info, const std::filesystem::path& dest) {
    if (!http_) {
        return std::unexpected(UpdateError::UnsupportedPlatform);
    }

    auto written = download_and_write(*http_, info, dest, std::stop_token{});
    if (!written) {
        return std::unexpected(written.error());
    }
    return dest;
}

AsyncDownload Updater::download_async(UpdateInfo info, std::filesystem::path dest,
                                      DownloadOptions options) {
    AsyncDownload task;
    if (!http_) {
        std::promise<std::expected<std::filesystem::path, UpdateError>> ready;
        ready.set_value(std::unexpected(UpdateError::UnsupportedPlatform));
        task.future = ready.get_future();
        return task;
    }

    const int attempts = options.max_attempts < 1 ? 1 : options.max_attempts;
    auto http = http_;
    std::stop_token stop = task.stop_source.get_token();
    task.future = std::async(
        std::launch::async,
        [http, info = std::move(info), dest = std::move(dest), options = std::move(options), stop,
         attempts]() -> std::expected<std::filesystem::path, UpdateError> {
            UpdateError last = UpdateError::Network;
            for (int attempt = 1; attempt <= attempts; ++attempt) {
                if (stop.stop_requested()) {
                    return std::unexpected(UpdateError::Cancelled);
                }
                if (options.on_progress) {
                    options.on_progress(DownloadProgress{0, info.size, attempt});
                }

                auto result = download_and_write(*http, info, dest, stop);
                if (result) {
                    if (options.on_progress) {
                        options.on_progress(DownloadProgress{
                            *result, info.size != 0 ? info.size : *result, attempt});
                    }
                    return dest;
                }

                last = result.error();
                if (stop.stop_requested()) {
                    return std::unexpected(UpdateError::Cancelled);
                }
                if (!is_retryable(last) || attempt == attempts) {
                    return std::unexpected(last);
                }
            }
            return std::unexpected(last);
        });
    return task;
}

}  // namespace fns::updater
