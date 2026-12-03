#pragma once

#include <cstdint>
#include <expected>
#include <string>
#include <string_view>

#include "fns/updater/channel.h"
#include "fns/updater/error.h"
#include "fns/updater/version.h"

namespace fns::updater {

// 服务端外层结构：payload 为清单 JSON 原始字节的 base64，signature 为 64 字节签名。
// key_id 可选：多密钥 keyring 据此选择对应公钥；缺省时要求该用途下仅有一把密钥。
struct SignedEnvelope {
    std::string payload_b64;
    std::string signature_b64;
    std::string key_id;
};

// 签名并校验后得到的清单内容。
struct Manifest {
    int schema = 0;
    Version version{};
    std::uint64_t release_seq = 0;
    std::string url;
    std::string sha256_hex;
    std::uint64_t size = 0;
    std::string notes;
    // 发布渠道；清单缺省为 stable，显式提供时必须为 stable/beta。
    ReleaseChannel channel = ReleaseChannel::Stable;
};

// 解析外层 JSON；缺少 payload/signature 或类型不符时返回 InvalidEnvelope。
std::expected<SignedEnvelope, UpdateError> parse_envelope(std::string_view json);

// 解析清单 JSON；schema 不为 1 时返回 UnsupportedSchema。
std::expected<Manifest, UpdateError> parse_manifest(std::string_view payload_json);

}  // namespace fns::updater
