#pragma once

#include <cstdint>
#include <expected>
#include <memory>
#include <string>
#include <string_view>

#include "fns/updater_back/channel.h"
#include "fns/updater_back/error.h"
#include "fns/updater_back/version.h"

namespace fns::updater_back {

// 服务端外层结构：payload 为清单 JSON 原始字节的 base64，signature 为 64 字节签名。
// key_id 可选：多密钥 keyring 据此选择对应公钥；缺省时要求该用途下仅有一把密钥。
struct SignedEnvelope {
    std::string payload_b64;
    std::string signature_b64;
    std::string key_id;
};

// 签名并校验后得到的清单内容（v1 兼容视图；新编排代码只依赖 UpdateInfo）。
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

// 检查成功后的可用更新信息：与具体清单 schema 解耦的统一结构。
// 只承载编排需要的通用字段（版本、build 序号、产物、可选信息），
// 不随 schema 增加专有字段。
struct UpdateInfo {
    Version version{};
    std::uint64_t release_seq = 0;  // 发布/build 序号
    std::string url;
    std::string sha256_hex;
    std::uint64_t size = 0;  // 0 表示清单未提供，下载时跳过大小校验
    std::string notes;
    ReleaseChannel channel = ReleaseChannel::Stable;
};

// 清单身份：在解析任何 schema 专有字段之前，用顶层 schema/product 认领 profile。
struct ManifestIdentity {
    int schema = 0;
    std::string product;  // 可选；清单未声明时为空
};

// 解析外层 JSON；缺少 payload/signature 或类型不符时返回 InvalidEnvelope。
std::expected<SignedEnvelope, UpdateError> parse_envelope(std::string_view json);

// 解析清单 JSON；schema 不为 1 时返回 UnsupportedSchema。保留供旧调用方使用。
std::expected<Manifest, UpdateError> parse_manifest(std::string_view payload_json);

// 只读取 schema/product 身份字段，不触碰任何 schema 专有字段。
std::expected<ManifestIdentity, UpdateError> parse_manifest_identity(
    std::string_view payload_json);

// 清单 profile：最小职责只有认领与解析。
// 硬约束：profile 不验签、不比较版本、不做渠道/灰度/强制判定；这些语义留在编排层。
//
// 调用顺序约束（有意为之，不是实现细节）：
// 1. Updater 先解析外层信封并对 payload 原始字节验签；
// 2. 只有验签通过后，才会读取 schema/product 并调用 profile；
// 3. 签名信封本身不进入 profile；签名被篡改时 profile 不会被调用。
// 不要把「解析提前到验签之前」当成省一次解码的优化：这会让被篡改字段先进入解析器。
class ManifestProfile {
   public:
    virtual ~ManifestProfile() = default;

    // 是否认领该清单；product 为空表示清单未声明产品。
    virtual bool supports(int schema, std::string_view product) const = 0;

    // 将已验签的 payload 解析为统一 UpdateInfo；失败时返回 UpdateError。
    virtual std::expected<UpdateInfo, UpdateError> parse(
        std::string_view payload_json) const = 0;
};

// 内置 v1 profile：行为与既有 schema == 1 解析保持一致。
std::shared_ptr<const ManifestProfile> make_schema_v1_profile();

}  // namespace fns::updater_back
