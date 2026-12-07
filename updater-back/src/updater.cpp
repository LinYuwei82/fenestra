#include "fns/updater_back/updater.h"

#include <fstream>
#include <future>
#include <memory>
#include <stop_token>
#include <string>
#include <system_error>
#include <utility>
#include <vector>

#include "base64.h"
#include "fns/updater_back/manifest.h"
#include "fns/crypto/signature.h"
#include "fns/updater_back/state.h"
#include "sha256.h"

namespace fns::updater_back {
namespace {

namespace fs = std::filesystem;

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

// 同步下载：完整取回后校验（大小/哈希）再原子写入。
std::expected<std::uint64_t, UpdateError> download_and_write(HttpClient& http,
                                                             const UpdateInfo& info,
                                                             const fs::path& dest,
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

// 流式下载：边读边写、边更新哈希，每块触发一次进度。
// 已知总大小时，最后一块的 100% 进度延后到哈希校验与落盘成功之后，
// 避免出现「进度 100% 但实际失败」。
std::expected<std::uint64_t, UpdateError> stream_download_to_file(
    HttpClient& http, const UpdateInfo& info, const fs::path& dest, std::stop_token stop,
    const DownloadProgressCallback& on_progress) {
    if (stop.stop_requested()) {
        return std::unexpected(UpdateError::Cancelled);
    }

    std::error_code ec;
    if (!dest.parent_path().empty()) {
        fs::create_directories(dest.parent_path(), ec);
        if (ec) {
            return std::unexpected(UpdateError::IoError);
        }
    }
    fs::path temp = dest;
    temp += ".tmp";

    std::ofstream out(temp, std::ios::binary | std::ios::trunc);
    if (!out) {
        return std::unexpected(UpdateError::IoError);
    }

    Sha256Stream hasher;
    std::uint64_t downloaded = 0;
    bool final_deferred = false;
    UpdateError abort_error = UpdateError::None;

    const auto discard = [&]() {
        out.close();
        std::error_code ignored;
        fs::remove(temp, ignored);
    };

    auto sink = [&](std::span<const std::byte> chunk) -> bool {
        // 取消检查先于进度回调：已取消就不再通知调用方。
        if (stop.stop_requested()) {
            abort_error = UpdateError::Cancelled;
            return false;
        }
        if (!chunk.empty()) {
            out.write(reinterpret_cast<const char*>(chunk.data()),
                      static_cast<std::streamsize>(chunk.size()));
            if (!out) {
                abort_error = UpdateError::IoError;
                return false;
            }
            hasher.update(chunk);
            downloaded += chunk.size();
        }
        if (info.size != 0 && downloaded > info.size) {
            abort_error = UpdateError::SizeMismatch;
            return false;
        }
        // 达到声明大小时暂缓最终进度，待哈希与落盘成功后再报 100%。
        if (info.size != 0 && downloaded == info.size) {
            final_deferred = true;
            return true;
        }
        if (on_progress) {
            on_progress(downloaded, info.size);
        }
        return true;
    };

    auto streamed = http.get_stream(info.url, sink, stop);
    if (abort_error != UpdateError::None) {
        discard();
        return std::unexpected(abort_error);
    }
    if (!streamed) {
        discard();
        return std::unexpected(streamed.error());
    }
    if (stop.stop_requested()) {
        discard();
        return std::unexpected(UpdateError::Cancelled);
    }

    out.flush();
    if (!out) {
        discard();
        return std::unexpected(UpdateError::IoError);
    }
    out.close();
    if (!out) {
        discard();
        return std::unexpected(UpdateError::IoError);
    }

    if (info.size != 0 && downloaded != info.size) {
        std::error_code ignored;
        fs::remove(temp, ignored);
        return std::unexpected(UpdateError::SizeMismatch);
    }
    if (hasher.hex_digest() != lower_hex(info.sha256_hex)) {
        std::error_code ignored;
        fs::remove(temp, ignored);
        return std::unexpected(UpdateError::HashMismatch);
    }

    fs::rename(temp, dest, ec);
    if (ec) {
        std::error_code ignored;
        fs::remove(temp, ignored);
        return std::unexpected(UpdateError::IoError);
    }

    // 最终进度只有在哈希与落盘都成功后才会出现。
    if (final_deferred && on_progress) {
        on_progress(downloaded, info.size);
    }
    return downloaded;
}

}  // namespace

Updater::Updater(UpdateConfig config, std::unique_ptr<HttpClient> http)
    : config_(std::move(config)),
      http_(http ? std::shared_ptr<HttpClient>(std::move(http)) : make_system_http_client()),
      state_store_(config_.state_store
                       ? config_.state_store
                       : make_file_release_state_store(config_.state_file)) {}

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
        auto public_key = crypto::decode_hex(config_.public_key_hex);
        if (!public_key) {
            return std::unexpected(UpdateError::InvalidBase64);
        }
        auto direct = crypto::verify_ed25519(*payload, *signature, *public_key);
        if (!direct) {
            return std::unexpected(from_crypto_error(direct.error()));
        }
        verified = *direct;
    }
    if (!verified) {
        return std::unexpected(verified.error());
    }
    if (!*verified) {
        return std::unexpected(UpdateError::SignatureInvalid);
    }

    // 第三步：读取通用身份字段（schema/product），认领 profile。
    // 身份读取不触碰任何 schema 专有字段；未知 schema 由 profile 拒绝。
    const std::string payload_text = as_text(*payload);
    auto identity = parse_manifest_identity(payload_text);
    if (!identity) {
        return std::unexpected(identity.error());
    }

    std::shared_ptr<const ManifestProfile> profile = config_.profile;
    if (!profile || !profile->supports(identity->schema, identity->product)) {
        profile = make_schema_v1_profile();
    }
    if (!profile->supports(identity->schema, identity->product)) {
        return std::unexpected(UpdateError::UnsupportedSchema);
    }

    // 第四步：profile 只解析为统一结构；验签与所有判定仍留在本层。
    auto parsed = profile->parse(payload_text);
    if (!parsed) {
        return std::unexpected(parsed.error());
    }
    const UpdateInfo& info = *parsed;

    // 渠道过滤先于状态判定：被渠道挡住发布不应污染防重放状态。
    if (!channel_accepts(config_.channel, info.channel)) {
        return std::unexpected(UpdateError::ChannelNotAllowed);
    }

    // 第五步：防重放/防降级判定；store 只提供 last_seen 游标，不做判断。
    auto cursor = state_store_->last_seen_seq(identity->product, info.channel);
    if (!cursor) {
        return std::unexpected(cursor.error());
    }

    if (info.release_seq < cursor->seq) {
        return std::unexpected(UpdateError::ReplayDetected);
    }
    if (info.version < config_.current_version) {
        return std::unexpected(UpdateError::DowngradeRejected);
    }
    // 同序号只有「版本证据也一致」才允许幂等通过。
    // 缺 version 是 store 未持久化约定字段，单独报告以指引应用升级 store；
    // 有 version 但与清单不一致才是同一序号对应不同发布，按重放拒绝。
    if (info.release_seq == cursor->seq && cursor->version.empty()) {
        return std::unexpected(UpdateError::CursorVersionMissing);
    }
    if (info.release_seq == cursor->seq && cursor->version != format(info.version)) {
        return std::unexpected(UpdateError::ReplayDetected);
    }

    // 第六步：仅在新序号推进时提交；写入失败视为 IoError，不得视为通过。
    if (info.release_seq > cursor->seq) {
        ReleaseCursor next;
        next.seq = info.release_seq;
        next.version = format(info.version);
        auto committed = state_store_->commit_seq(identity->product, info.channel, next);
        if (!committed) {
            return std::unexpected(committed.error());
        }
    }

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
        const DownloadResult result = std::unexpected(UpdateError::UnsupportedPlatform);
        if (options.on_complete) {
            options.on_complete(result);
        }
        std::promise<DownloadResult> ready;
        ready.set_value(result);
        task.future = ready.get_future();
        return task;
    }

    const int attempts = options.max_attempts < 1 ? 1 : options.max_attempts;
    auto http = http_;
    std::stop_token stop = task.stop_source.get_token();
    task.future = std::async(std::launch::async,
                             [http, info = std::move(info), dest = std::move(dest),
                              options = std::move(options), stop, attempts]() -> DownloadResult {
                                 DownloadResult result = std::unexpected(UpdateError::Network);
                                 for (int attempt = 1; attempt <= attempts; ++attempt) {
                                     if (stop.stop_requested()) {
                                         result = std::unexpected(UpdateError::Cancelled);
                                         break;
                                     }

                                     auto streamed = stream_download_to_file(
                                         *http, info, dest, stop, options.on_progress);
                                     if (streamed) {
                                         result = dest;
                                         break;
                                     }

                                     result = std::unexpected(streamed.error());
                                     if (stop.stop_requested()) {
                                         result = std::unexpected(UpdateError::Cancelled);
                                         break;
                                     }
                                     if (!is_retryable(result.error()) || attempt == attempts) {
                                         break;
                                     }
                                 }

                                 if (options.on_complete) {
                                     options.on_complete(result);
                                 }
                                 return result;
                             });
    return task;
}

}  // namespace fns::updater_back
