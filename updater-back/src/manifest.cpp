#include "fns/updater_back/manifest.h"

#include <charconv>
#include <memory>
#include <optional>
#include <string>

#include "json.h"

namespace fns::updater_back {
namespace {

using json::Value;

std::unexpected<UpdateError> fail(UpdateError error) { return std::unexpected(error); }

// 从 JSON 数字取无符号整数；负数、小数或溢出视为非法。
std::optional<std::uint64_t> as_u64(const Value* value) {
    if (value == nullptr || value->type != Value::Type::Number) {
        return std::nullopt;
    }
    if (value->text.empty() || value->text.front() == '-') {
        return std::nullopt;
    }
    std::uint64_t out = 0;
    const auto [ptr, ec] =
        std::from_chars(value->text.data(), value->text.data() + value->text.size(), out);
    if (ec != std::errc{} || ptr != value->text.data() + value->text.size()) {
        return std::nullopt;
    }
    return out;
}

std::optional<int> as_int(const Value* value) {
    auto number = as_u64(value);
    if (!number || *number > 0x7FFF'FFFFull) {
        return std::nullopt;
    }
    return static_cast<int>(*number);
}

std::optional<std::string> as_string(const Value* value) {
    if (value == nullptr || value->type != Value::Type::String) {
        return std::nullopt;
    }
    return value->text;
}

bool is_hex_digit(char c) noexcept {
    return (c >= '0' && c <= '9') || (c >= 'a' && c <= 'f') || (c >= 'A' && c <= 'F');
}

}  // namespace

std::expected<SignedEnvelope, UpdateError> parse_envelope(std::string_view body) {
    auto root = json::parse(body);
    if (!root || root->type != Value::Type::Object) {
        return fail(UpdateError::InvalidEnvelope);
    }

    const Value* payload = root->find("payload");
    const Value* signature = root->find("signature");
    if (payload == nullptr || signature == nullptr || payload->type != Value::Type::String ||
        signature->type != Value::Type::String) {
        return fail(UpdateError::InvalidEnvelope);
    }

    SignedEnvelope envelope;
    envelope.payload_b64 = payload->text;
    envelope.signature_b64 = signature->text;
    // key_id 可选；显式提供时必须是字符串。
    if (const Value* key_id = root->find("key_id")) {
        auto text = as_string(key_id);
        if (!text) {
            return fail(UpdateError::InvalidEnvelope);
        }
        envelope.key_id = std::move(*text);
    }
    return envelope;
}

namespace {

std::expected<Manifest, UpdateError> parse_v1_manifest(std::string_view payload_json) {
    auto root = json::parse(payload_json);
    if (!root || root->type != Value::Type::Object) {
        return fail(UpdateError::InvalidManifest);
    }

    const auto schema = as_int(root->find("schema"));
    if (!schema) {
        return fail(UpdateError::InvalidManifest);
    }
    if (*schema != 1) {
        return fail(UpdateError::UnsupportedSchema);
    }

    const auto version_text = as_string(root->find("version"));
    if (!version_text) {
        return fail(UpdateError::InvalidManifest);
    }
    auto version = parse_version(*version_text);
    if (!version) {
        return fail(UpdateError::InvalidManifest);
    }

    const auto release_seq = as_u64(root->find("release_seq"));
    if (!release_seq) {
        return fail(UpdateError::InvalidManifest);
    }

    // size 可缺省（视为 0，表示服务端未提供）；显式提供时仍须为无符号整数。
    std::uint64_t size = 0;
    if (const Value* size_value = root->find("size")) {
        auto parsed = as_u64(size_value);
        if (!parsed) {
            return fail(UpdateError::InvalidManifest);
        }
        size = *parsed;
    }

    const auto url = as_string(root->find("url"));
    if (!url || url->empty()) {
        return fail(UpdateError::InvalidManifest);
    }

    auto sha256 = as_string(root->find("sha256"));
    if (!sha256 || sha256->size() != 64) {
        return fail(UpdateError::InvalidManifest);
    }
    for (char& c : *sha256) {
        if (!is_hex_digit(c)) {
            return fail(UpdateError::InvalidManifest);
        }
        if (c >= 'A' && c <= 'F') {
            c = static_cast<char>(c - 'A' + 'a');  // 统一小写便于比较
        }
    }

    std::string notes;
    if (const Value* notes_value = root->find("notes")) {
        if (notes_value->type != Value::Type::Null) {
            auto text = as_string(notes_value);
            if (!text) {
                return fail(UpdateError::InvalidManifest);
            }
            notes = std::move(*text);
        }
    }

    // 渠道字段可缺省（视为 stable）；显式提供时必须是已知渠道名。
    ReleaseChannel channel = ReleaseChannel::Stable;
    if (const Value* channel_value = root->find("channel")) {
        auto channel_text = as_string(channel_value);
        if (!channel_text || !parse_channel(*channel_text, channel)) {
            return fail(UpdateError::InvalidManifest);
        }
    }

    Manifest manifest;
    manifest.schema = *schema;
    manifest.version = *version;
    manifest.release_seq = *release_seq;
    manifest.url = std::move(*url);
    manifest.sha256_hex = std::move(*sha256);
    manifest.size = size;
    manifest.notes = std::move(notes);
    manifest.channel = channel;
    return manifest;
}

}  // namespace

std::expected<ManifestIdentity, UpdateError> parse_manifest_identity(
    std::string_view payload_json) {
    auto root = json::parse(payload_json);
    if (!root || root->type != Value::Type::Object) {
        return fail(UpdateError::InvalidManifest);
    }

    const auto schema = as_int(root->find("schema"));
    if (!schema) {
        return fail(UpdateError::InvalidManifest);
    }

    ManifestIdentity identity;
    identity.schema = *schema;
    if (const Value* product_value = root->find("product")) {
        auto product = as_string(product_value);
        if (!product) {
            return fail(UpdateError::InvalidManifest);
        }
        identity.product = std::move(*product);
    }
    return identity;
}

std::expected<Manifest, UpdateError> parse_manifest(std::string_view payload_json) {
    return parse_v1_manifest(payload_json);
}

namespace {

// v1 profile：只负责认领与解析，不验签、不比较版本、不做渠道判定。
class SchemaV1Profile final : public ManifestProfile {
   public:
    bool supports(int schema, std::string_view /*product*/) const override {
        return schema == 1;
    }

    std::expected<UpdateInfo, UpdateError> parse(
        std::string_view payload_json) const override {
        auto manifest = parse_v1_manifest(payload_json);
        if (!manifest) {
            return fail(manifest.error());
        }

        UpdateInfo info;
        info.version = manifest->version;
        info.release_seq = manifest->release_seq;
        info.url = std::move(manifest->url);
        info.sha256_hex = std::move(manifest->sha256_hex);
        info.size = manifest->size;
        info.notes = std::move(manifest->notes);
        info.channel = manifest->channel;
        return info;
    }
};

}  // namespace

std::shared_ptr<const ManifestProfile> make_schema_v1_profile() {
    static const auto profile = std::make_shared<const SchemaV1Profile>();
    return profile;
}

}  // namespace fns::updater_back
