#pragma once

#include <cstdint>
#include <expected>
#include <memory>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

#include "fns/updater/channel.h"
#include "fns/updater/error.h"
#include "fns/updater/version.h"

namespace fns::updater {

// 外层信封：payload 为清单 JSON 原始字节的 base64，signature 为 Ed25519 64 字节的 base64。
// key_id 可选——缺省时要求该用途下恰好只登记一把公钥（见 Keyring::select）。
// 这三格与 v1 同源，是信任根的一部分，重建期间一格未动。
struct SignedEnvelope {
    std::string payload_b64;
    std::string signature_b64;
    std::string key_id;
};

// 解析外层 JSON。缺 payload／signature 或类型不符＝InvalidEnvelope。本步只看外层结构，
// 不校验 base64 内容——解码与验签的先后由 decode_envelope／编排层负责。
std::expected<SignedEnvelope, UpdateError> parse_envelope(std::string_view json);

// 已解码的信封：payload 为清单 JSON 原始字节，payload_text 是同一段字节的文本视图宿主。
// 顺序纪律的载体：编排层拿到的就是这个，验签只允许对 payload 原始字节做。
struct DecodedEnvelope {
    std::vector<std::byte> payload;
    std::vector<std::byte> signature;
    std::string key_id;
    std::string payload_text;
};

// parse_envelope ＋ 严格 base64 解码；解码失败＝InvalidBase64。
std::expected<DecodedEnvelope, UpdateError> decode_envelope(std::string_view json);

// 清单身份：在读取任何 schema 专有字段之前，用这三格决定「本模块是否认领这份清单」。
// v2 只认领 schema==2 且 format=="fns-v2"；v1 清单（无 format）在此被判定不认领，
// 最终错误码是 UnsupportedSchema——绝不按 v2 语义解释旧清单。
struct ManifestIdentity {
    int schema = 0;
    std::string format;
    std::string product;  // 空＝清单未声明产品
};

// 只读身份字段，不触碰产物字段。身份字段缺失或类型不符＝InvalidManifest。
std::expected<ManifestIdentity, UpdateError> parse_manifest_identity(std::string_view payload_json);

// v2 认领的 format 值（公开常量，发布链与测试共用同一真源）。
inline constexpr std::string_view kManifestFormat = "fns-v2";
inline constexpr int kManifestSchema = 2;

// 单个安装包产物：对应 electron `files[]` 的一格。
// sha512_b64 为 64 字节摘要的 base64（与 latest.yml 同形）；size 为 0 表示清单未给，跳过体积校验。
struct Artifact {
    std::string url;
    std::string sha512_b64;
    std::uint64_t size = 0;
    std::string platform;  // "windows"／"macos"／"linux"；空＝不限
    std::string arch;      // "x64"／"arm64"；空＝不限
};

// 验签并解析后可用的更新信息：编排层只依赖本结构，不依赖具体清单字段名。
struct UpdateInfo {
    Version version{};
    std::uint64_t release_seq = 0;
    ReleaseChannel channel = ReleaseChannel::Stable;
    std::string notes;  // releaseNotes（可空）
    std::vector<Artifact> artifacts;
};

// 清单 profile：最小职责只有「认领」与「解析」。
// 硬约束（有意为之，不是实现细节）：profile 不验签、不比较版本、不做渠道判定，
// 且只在验签通过之后被调用——篡改 payload 时它一次都不会被调用。
class ManifestProfile {
   public:
    virtual ~ManifestProfile() = default;

    virtual bool supports(const ManifestIdentity& identity) const = 0;

    virtual std::expected<UpdateInfo, UpdateError> parse(
        std::string_view payload_json) const = 0;
};

// 内置 v2 profile（schema 2 ＋ format "fns-v2"）。product 为空表示不按产品名再收窄。
std::shared_ptr<const ManifestProfile> make_v2_profile(std::string product = {});

// 从 artifacts[] 里按宿主平台挑选产物；platform 与 arch 均留空的条目视为通用包。
// 无匹配＝nullopt（编排层据此报 InvalidManifest，而不是回退到第一个条目瞎下）。
std::optional<Artifact> select_artifact(const UpdateInfo& info, std::string_view platform,
                                        std::string_view arch = {});

}  // namespace fns::updater
