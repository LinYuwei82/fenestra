#include "fns/updater/updater.h"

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

}  // namespace

Updater::Updater(UpdateConfig config, std::unique_ptr<HttpClient> http)
    : config_(std::move(config)), http_(http ? std::move(http) : make_system_http_client()) {}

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
    auto public_key = decode_hex(config_.public_key_hex);
    if (!public_key) {
        return std::unexpected(UpdateError::InvalidBase64);
    }

    // 第二步：先验签原始 payload 字节，再解析清单，杜绝篡改字段生效。
    auto verified = verify_ed25519(*payload, *signature, *public_key);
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

    auto response = http_->get(info.url);
    if (!response) {
        return std::unexpected(response.error());
    }
    if (response->status != 200) {
        return std::unexpected(UpdateError::HttpStatus);
    }

    if (static_cast<std::uint64_t>(response->body.size()) != info.size) {
        return std::unexpected(UpdateError::SizeMismatch);
    }

    const std::string digest = sha256_hex(response->body);
    if (digest != lower_hex(info.sha256_hex)) {
        return std::unexpected(UpdateError::HashMismatch);
    }

    auto written = write_file_atomic(dest, as_bytes(response->body));
    if (!written) {
        return std::unexpected(written.error());
    }
    return dest;
}

}  // namespace fns::updater
