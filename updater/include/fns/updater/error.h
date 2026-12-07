#pragma once

#include <cstdint>
#include <string_view>

#include "fns/crypto/signature.h"

namespace fns::updater {

// v2 自动更新模块的错误码。两档信任根共用同一张表（High＝Ed25519 信封验签＋release_seq
// 防重放；Simple＝HTTPS＋包体摘要＋操作系统签名），档位差异体现在「哪些码可能在该档出现」，
// 不另立枚举。本枚举是重建后的独立集合：不含任何 v1 兼容面，也不预留未实现的行为。
// 新增条目必须同时进 to_string 的 switch（-Wswitch＋-Werror 保证不遗漏）。
enum class UpdateError : std::uint8_t {
    None = 0,
    Network,              // 系统网络请求失败（连接、发送、读取等）
    HttpStatus,           // 服务端返回非预期状态码
    InvalidEnvelope,      // 外层 JSON 结构不合法
    InvalidManifest,      // 清单字段不合法（版本、摘要、数字、files[] 形态）
    InvalidBase64,        // payload/signature/公钥编码不合法
    SignatureInvalid,     // Ed25519 验签失败
    DowngradeRejected,    // 版本低于当前安装版本
    ReplayDetected,       // release_seq 回退，或同序号对应不同版本证据
    UnsupportedSchema,    // 清单 schema／format 不在本模块认领范围内（含 v1 清单）
    ChannelNotAllowed,    // 清单渠道不在当前订阅渠道的放行范围内
    CryptoUnavailable,    // 加密后端返回未知状态
    InvalidKey,           // 密钥长度或格式非法
    KeyNotFound,          // keyring 中没有匹配用途／key_id 的密钥
    KeyAmbiguous,         // key_id 缺省且同一用途下存在多把候选密钥
    CursorVersionMissing, // 同序号游标缺少版本证据，状态存储实现不完整
    IoError,              // 本地文件读写失败
    SizeMismatch,         // 下载包大小与清单不符
    HashMismatch,         // 下载包摘要与清单不符
    Cancelled,            // 异步下载被调用方取消
    UnsupportedPlatform,  // 当前平台没有可用的网络实现
    ApplyUnsupported,     // 当前运行形态不支持安装更新
    NotExecutable,        // 包不是可执行安装器（非 .exe／PE 判定失败）
    ApplyVerifyFailed,    // 安装器退出 0 但装后校验不过
    InsecureTransport,    // Simple 档下的明文取数（非 HTTPS 的清单地址或产物地址）
    AuthFailed,           // 鉴权回调否决本次请求（私有仓库／token 失效）
    PackageUntrusted,     // Simple 档下安装包的操作系统签名核验不通过
    kLast = PackageUntrusted,
};

// to_string 的 switch 不写 default：漏掉任何条目都在编译期失败。
constexpr std::string_view to_string(UpdateError code) noexcept {
    switch (code) {
        case UpdateError::None:
            return "none";
        case UpdateError::Network:
            return "network";
        case UpdateError::HttpStatus:
            return "http status";
        case UpdateError::InvalidEnvelope:
            return "invalid envelope";
        case UpdateError::InvalidManifest:
            return "invalid manifest";
        case UpdateError::InvalidBase64:
            return "invalid base64";
        case UpdateError::SignatureInvalid:
            return "signature invalid";
        case UpdateError::DowngradeRejected:
            return "downgrade rejected";
        case UpdateError::ReplayDetected:
            return "replay detected";
        case UpdateError::UnsupportedSchema:
            return "unsupported schema";
        case UpdateError::ChannelNotAllowed:
            return "channel not allowed";
        case UpdateError::CryptoUnavailable:
            return "crypto unavailable";
        case UpdateError::InvalidKey:
            return "invalid key";
        case UpdateError::KeyNotFound:
            return "key not found";
        case UpdateError::KeyAmbiguous:
            return "key ambiguous";
        case UpdateError::CursorVersionMissing:
            return "cursor version missing";
        case UpdateError::IoError:
            return "io error";
        case UpdateError::SizeMismatch:
            return "size mismatch";
        case UpdateError::HashMismatch:
            return "hash mismatch";
        case UpdateError::Cancelled:
            return "cancelled";
        case UpdateError::UnsupportedPlatform:
            return "unsupported platform";
        case UpdateError::ApplyUnsupported:
            return "apply unsupported";
        case UpdateError::NotExecutable:
            return "not executable";
        case UpdateError::ApplyVerifyFailed:
            return "apply verify failed";
        case UpdateError::InsecureTransport:
            return "insecure transport";
        case UpdateError::AuthFailed:
            return "auth failed";
        case UpdateError::PackageUntrusted:
            return "package untrusted";
    }
    return "unknown";
}

// 面向排查的稳定诊断说明：只补充 to_string 说清的具体值与修复动作；
// 其余错误码没有额外上下文，返回空字符串。
constexpr std::string_view error_detail(UpdateError code) noexcept {
    switch (code) {
        case UpdateError::CursorVersionMissing:
            return "游标同序号缺版本证据：需持久化 cursor.version，"
                   "随 ReleaseStateStore::commit 一并写入。";
        case UpdateError::UnsupportedSchema:
            return "清单身份不在认领范围：v2 模块只接受 schema 2 ＋ format \"fns-v2\"；"
                   "v1 清单一律拒绝，绝不按 v2 语义解释。";
        case UpdateError::NotExecutable:
            return "更新包不是可执行安装器（PE 判定失败）：核对清单条目指向的包形态。";
        case UpdateError::ApplyVerifyFailed:
            return "安装器退出码 0 但装后校验未通过：核对落盘路径与期望版本是否对齐清单条目。";
        case UpdateError::InsecureTransport:
            return "Simple 档只在 HTTPS 上取清单与取包：明文地址可被任意改写，摘要不构成作者性证据。"
                   "改用 https 地址，或切到 SecurityLevel::High 由清单签名承担完整性。";
        case UpdateError::AuthFailed:
            return "鉴权回调返回否决：本次请求未发起。检查 token 是否过期或该地址是否在白名单内。";
        case UpdateError::PackageUntrusted:
            return "Simple 档的包体操作系统签名核验不通过（Windows Authenticode／macOS codesign）："
                   "该包不可信，未进入安装器。切到 High 档由清单签名授权时可放行未签名包。";
        default:
            return {};
    }
}

// 加密后端错误映射进本模块错误码；方向固定 crypto → updater。
constexpr UpdateError from_crypto_error(fns::crypto::CryptoError error) noexcept {
    switch (error) {
        case fns::crypto::CryptoError::InvalidKey:
            return UpdateError::InvalidKey;
        case fns::crypto::CryptoError::CryptoUnavailable:
            return UpdateError::CryptoUnavailable;
    }
    return UpdateError::CryptoUnavailable;
}

}  // namespace fns::updater
