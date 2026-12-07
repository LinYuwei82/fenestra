#include "fns/updater/manifest.h"

#include <cstddef>
#include <string>
#include <utility>

#include "base64.h"
#include "json.h"

namespace fns::updater {
namespace {

std::string as_text(const std::vector<std::byte>& bytes) {
    std::string out;
    out.resize(bytes.size());
    for (std::size_t i = 0; i < bytes.size(); ++i) {
        out[i] = static_cast<char>(bytes[i]);
    }
    return out;
}

class V2Profile final : public ManifestProfile {
   public:
    explicit V2Profile(std::string product) : product_(std::move(product)) {}

    bool supports(const ManifestIdentity& identity) const override {
        if (identity.schema != kManifestSchema || identity.format != kManifestFormat) {
            return false;
        }
        // 清单声明了产品时按声明比对；未声明（空）视为通用清单。
        return product_.empty() || identity.product == product_;
    }

    std::expected<UpdateInfo, UpdateError> parse(std::string_view payload_json) const override {
        auto root = json::parse(payload_json);
        if (!root || root->type != json::Value::Type::Object) {
            return std::unexpected(UpdateError::InvalidManifest);
        }

        UpdateInfo info;
        bool invalid = false;

        auto version_text = json::required_string(*root, "version", invalid);
        if (!version_text) {
            return std::unexpected(UpdateError::InvalidManifest);
        }
        auto version = parse_version(*version_text);
        if (!version) {
            return std::unexpected(UpdateError::InvalidManifest);
        }
        info.version = *version;

        const auto* seq = root->find("release_seq");
        if (seq == nullptr) {
            return std::unexpected(UpdateError::InvalidManifest);
        }
        auto seq_value = json::as_uint(*seq);
        // seq==0 是本地游标「从未提交」的哨兵值，清单占用它会让首版永远判不出重放。
        if (!seq_value || *seq_value == 0) {
            return std::unexpected(UpdateError::InvalidManifest);
        }
        info.release_seq = *seq_value;

        if (const auto* channel = root->find("channel")) {
            auto channel_text = json::as_string(*channel);
            if (!channel_text) {
                return std::unexpected(UpdateError::InvalidManifest);
            }
            auto parsed = parse_channel(*channel_text);
            if (!parsed) {
                return std::unexpected(UpdateError::InvalidManifest);
            }
            info.channel = *parsed;
        }

        if (const auto* notes = root->find("releaseNotes")) {
            auto notes_text = json::as_string(*notes);
            if (!notes_text) {
                return std::unexpected(UpdateError::InvalidManifest);
            }
            info.notes = std::string(*notes_text);
        }

        const auto* files = root->find("files");
        if (files == nullptr || files->type != json::Value::Type::Array || files->items.empty()) {
            return std::unexpected(UpdateError::InvalidManifest);
        }
        for (const auto& item : files->items) {
            if (item.type != json::Value::Type::Object) {
                return std::unexpected(UpdateError::InvalidManifest);
            }
            Artifact artifact;
            auto url = json::required_string(item, "url", invalid);
            if (!url || url->empty()) {
                return std::unexpected(UpdateError::InvalidManifest);
            }
            artifact.url = std::string(*url);

            auto digest = json::required_string(item, "sha512", invalid);
            if (!digest) {
                return std::unexpected(UpdateError::InvalidManifest);
            }
            // 摘要在此就地校验形态：base64 可解且恰为 64 字节，避免把坏条目带到下载阶段。
            auto decoded = base64_decode(*digest);
            if (!decoded || decoded->size() != 64) {
                return std::unexpected(UpdateError::InvalidManifest);
            }
            artifact.sha512_b64 = std::string(*digest);

            auto size = json::optional_uint(item, "size", invalid);
            if (invalid) {
                return std::unexpected(UpdateError::InvalidManifest);
            }
            artifact.size = size.value_or(0);

            if (const auto platform = json::optional_string(item, "platform", invalid)) {
                artifact.platform = std::string(*platform);
            }
            if (const auto arch = json::optional_string(item, "arch", invalid)) {
                artifact.arch = std::string(*arch);
            }
            if (invalid) {
                return std::unexpected(UpdateError::InvalidManifest);
            }
            info.artifacts.push_back(std::move(artifact));
        }

        return info;
    }

   private:
    std::string product_;
};

}  // namespace

std::expected<SignedEnvelope, UpdateError> parse_envelope(std::string_view text) {
    auto root = json::parse(text);
    if (!root || root->type != json::Value::Type::Object) {
        return std::unexpected(UpdateError::InvalidEnvelope);
    }
    bool invalid = false;
    auto payload = json::required_string(*root, "payload", invalid);
    auto signature = json::required_string(*root, "signature", invalid);
    if (!payload || !signature) {
        return std::unexpected(UpdateError::InvalidEnvelope);
    }
    SignedEnvelope envelope;
    envelope.payload_b64 = std::string(*payload);
    envelope.signature_b64 = std::string(*signature);
    if (const auto key_id = json::optional_string(*root, "key_id", invalid)) {
        envelope.key_id = std::string(*key_id);
    }
    if (invalid) {
        return std::unexpected(UpdateError::InvalidEnvelope);
    }
    return envelope;
}

std::expected<DecodedEnvelope, UpdateError> decode_envelope(std::string_view text) {
    auto envelope = parse_envelope(text);
    if (!envelope) {
        return std::unexpected(envelope.error());
    }
    auto payload = base64_decode(envelope->payload_b64);
    if (!payload) {
        return std::unexpected(UpdateError::InvalidBase64);
    }
    auto signature = base64_decode(envelope->signature_b64);
    if (!signature) {
        return std::unexpected(UpdateError::InvalidBase64);
    }
    DecodedEnvelope decoded;
    decoded.payload = std::move(*payload);
    decoded.signature = std::move(*signature);
    decoded.key_id = std::move(envelope->key_id);
    decoded.payload_text = as_text(decoded.payload);
    return decoded;
}

std::expected<ManifestIdentity, UpdateError> parse_manifest_identity(std::string_view payload_json) {
    auto root = json::parse(payload_json);
    if (!root || root->type != json::Value::Type::Object) {
        return std::unexpected(UpdateError::InvalidManifest);
    }
    bool invalid = false;
    const auto* schema = root->find("schema");
    if (schema == nullptr) {
        return std::unexpected(UpdateError::InvalidManifest);
    }
    auto schema_value = json::as_uint(*schema);
    if (!schema_value || *schema_value > 0x7FFFFFFFull) {
        return std::unexpected(UpdateError::InvalidManifest);
    }
    ManifestIdentity identity;
    identity.schema = static_cast<int>(*schema_value);
    if (const auto format = json::optional_string(*root, "format", invalid)) {
        identity.format = std::string(*format);
    }
    if (const auto product = json::optional_string(*root, "product", invalid)) {
        identity.product = std::string(*product);
    }
    if (invalid) {
        return std::unexpected(UpdateError::InvalidManifest);
    }
    return identity;
}

std::shared_ptr<const ManifestProfile> make_v2_profile(std::string product) {
    return std::make_shared<V2Profile>(std::move(product));
}

std::optional<Artifact> select_artifact(const UpdateInfo& info, std::string_view platform,
                                        std::string_view arch) {
    std::optional<Artifact> fallback;  // 通用包（platform 留空）作为次选
    for (const auto& artifact : info.artifacts) {
        if (artifact.platform.empty()) {
            if (!fallback) {
                fallback = artifact;
            }
            continue;
        }
        if (artifact.platform != platform) {
            continue;
        }
        if (!arch.empty() && !artifact.arch.empty() && artifact.arch != arch) {
            continue;
        }
        return artifact;
    }
    return fallback;
}

}  // namespace fns::updater
