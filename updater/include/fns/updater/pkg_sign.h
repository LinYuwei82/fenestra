#pragma once

#include <expected>
#include <filesystem>
#include <string_view>

#include "fns/updater/error.h"

namespace fns::updater {

// 安装包自带的**操作系统级**签名核验结论（作者性证据，与清单的 Ed25519 签名彼此独立）。
// 判定按平台，逐格含义：
//   • Trusted   ：存在有效平台签名（Windows Authenticode／macOS 非 ad-hoc 的 Developer ID 等）。
//   • AdHoc     ：macOS 链接期自签（CS_ADHOC）——只证完整性，不证作者，故与「未签名」同等处置。
//   • Unsigned  ：包形态本身可携带签名，但这份没有。
//   • Untrusted ：存在签名但校验不通过（被篡改／证书失效／绑定不符）。
//   • Unsupported：当前平台或当前包形态没有可核验的签名方案（zip／tar.gz／AppImage、Linux 全部）。
enum class PackageTrust : std::uint8_t {
    Trusted,
    AdHoc,
    Unsigned,
    Untrusted,
    Unsupported,
};

constexpr std::string_view to_string(PackageTrust trust) noexcept {
    switch (trust) {
        case PackageTrust::Trusted:
            return "trusted";
        case PackageTrust::AdHoc:
            return "ad-hoc";
        case PackageTrust::Unsigned:
            return "unsigned";
        case PackageTrust::Untrusted:
            return "untrusted";
        case PackageTrust::Unsupported:
            return "unsupported";
    }
    return "unknown";
}

// Simple 档的包体放行判据（真源，用例直测）：
//   Trusted／Unsupported＝放行；AdHoc／Unsigned／Untrusted＝拒绝。
// Unsupported 放行不是让步而是「本形态无此证据可取」——zip／AppImage 在 Linux 上与
// electron-updater 同水位（只有 TLS＋摘要），文档必须照此写，不得宣称「Simple 全平台校验包签名」。
constexpr bool package_trust_allowed(PackageTrust trust) noexcept {
    return trust == PackageTrust::Trusted || trust == PackageTrust::Unsupported;
}

// 下载阶段的包体证据要求。默认 DigestOnly＝只按清单摘要定判（High 档既有行为，
// 清单签名已经提供作者性）；RequirePlatformSignature 用于 Simple 档，落地前必须过 OS 签名。
enum class PackageTrustPolicy : std::uint8_t {
    DigestOnly,
    RequirePlatformSignature,
};

// 核验包体的操作系统签名。永不抛异常；平台／形态不支持＝Unsupported（不是错误）。
// 文件不存在或读不了＝IoError。本函数不做任何放行判定，判定在 package_trust_allowed。
std::expected<PackageTrust, UpdateError> verify_package_signature(
    const std::filesystem::path& package);

// 按策略执行核验。DigestOnly＝直接通过（不触碰磁盘）。
// RequirePlatformSignature 下不通过＝PackageUntrusted；需要向用户解释具体判定值时，
// 单独调 verify_package_signature（本函数只回错误码，不带动态文案）。
std::expected<void, UpdateError> verify_package_trust(const std::filesystem::path& package,
                                                      PackageTrustPolicy policy);

}  // namespace fns::updater
