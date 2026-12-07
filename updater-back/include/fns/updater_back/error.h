#pragma once

#include <cstdint>
#include <string_view>

#include "fns/crypto/signature.h"

namespace fns::updater_back {

// 自动更新模块的错误码；所有对外接口统一用它表达失败原因。
enum class UpdateError : std::uint8_t {
    None = 0,
    Network,               // 系统网络请求失败（连接、发送、读取等）
    HttpStatus,            // 服务端返回非 200
    InvalidEnvelope,       // 外层 JSON 结构不合法
    InvalidManifest,       // 清单字段不合法（版本、哈希、数字等）
    InvalidBase64,         // payload/signature/公钥编码不合法
    SignatureInvalid,      // Ed25519 验签失败
    DowngradeRejected,     // 版本低于当前安装版本
    ReplayDetected,        // release_seq 回退或同一序号对应不同版本证据
    CryptoUnavailable,     // 加密后端不可用（验签实现返回了未知状态）
    InvalidKey,            // 密钥长度不合法（Ed25519 私钥固定 64 字节）
    IoError,               // 本地文件读写失败
    SizeMismatch,          // 下载包大小与清单不符
    HashMismatch,          // 下载包 SHA-256 与清单不符
    UnsupportedSchema,     // 清单 schema 版本不支持
    UnsupportedPlatform,   // 当前平台没有可用的网络实现
    ChannelNotAllowed,     // 清单发布渠道不在当前配置渠道的放行范围内
    ApplyUnsupported,      // 当前运行形态不支持安装更新（非 AppImage、无 .app bundle、Windows）
    Cancelled,             // 异步下载被调用方取消
    KeyNotFound,           // keyring 中没有匹配用途/key_id 的密钥
    KeyAmbiguous,          // key_id 缺省且同一用途下存在多把候选密钥
    CursorVersionMissing,  // 同序号游标缺少版本证据，store 实现不完整
    NotExecutable,         // 包不是可执行安装器（非 .exe / PE 判定失败 / 系统拒绝按映像启动）
    ApplyVerifyFailed,     // 安装器退出 0 但装后校验不过（fenestra#17，校验语义见 updater-win-apply.md）
};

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
        case UpdateError::CryptoUnavailable:
            return "crypto unavailable";
        case UpdateError::InvalidKey:
            return "invalid key";
        case UpdateError::IoError:
            return "io error";
        case UpdateError::SizeMismatch:
            return "size mismatch";
        case UpdateError::HashMismatch:
            return "hash mismatch";
        case UpdateError::UnsupportedSchema:
            return "unsupported schema";
        case UpdateError::UnsupportedPlatform:
            return "unsupported platform";
        case UpdateError::ChannelNotAllowed:
            return "channel not allowed";
        case UpdateError::ApplyUnsupported:
            return "apply unsupported";
        case UpdateError::Cancelled:
            return "cancelled";
        case UpdateError::KeyNotFound:
            return "key not found";
        case UpdateError::KeyAmbiguous:
            return "key ambiguous";
        case UpdateError::CursorVersionMissing:
            return "cursor version missing";
        case UpdateError::NotExecutable:
            return "not executable";
        case UpdateError::ApplyVerifyFailed:
            return "apply verify failed";
    }
    return "unknown";
}

// 面向排查的稳定诊断说明：补充 to_string(code) 未覆盖的具体值与修复动作。
// 其他错误码目前没有额外上下文，返回空字符串，调用方仍可使用 to_string。
constexpr std::string_view error_detail(UpdateError code) noexcept {
    switch (code) {
        case UpdateError::CursorVersionMissing:
            return "存储返回的游标缺少版本证据；需持久化 cursor.version 并在 commit_seq "
                   "时一并写入。";
        case UpdateError::NotExecutable:
            return "更新包不是可执行安装器（PE 判定失败）；核对清单里该平台条目指向的包形态"
                   "（如误投 zip 等非 .exe 包）。";
        case UpdateError::ApplyVerifyFailed:
            return "安装器退出码 0 但装后校验未通过；检查安装器是否实际落盘、"
                   "installed_path 与期望版本是否对齐清单条目，可重跑安装。";
        default:
            return {};
    }
}

// 加密后端错误映射进本模块错误码。crypto 层不感知更新语义，方向固定为 crypto → updater。
constexpr UpdateError from_crypto_error(fns::crypto::CryptoError error) noexcept {
    switch (error) {
        case fns::crypto::CryptoError::InvalidKey:
            return UpdateError::InvalidKey;
        case fns::crypto::CryptoError::CryptoUnavailable:
            return UpdateError::CryptoUnavailable;
    }
    return UpdateError::CryptoUnavailable;
}

}  // namespace fns::updater_back
