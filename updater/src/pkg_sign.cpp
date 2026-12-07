// 包体的操作系统签名核验：Simple 档的「作者性证据」落点。
// 判定实据（2026-12-07 macOS 本机探针，见 docs/updater-v2-rebuild-plan.md §20）：
//   • 已签名且有效 → 签名信息含 flags 键，校验返回 0；
//   • 链接期 ad-hoc 自签 → flags 带 CS_ADHOC(0x2)（完整性有、作者性无）；
//   • 完全未签名 → 签名信息字典里**没有** flags 键（不是 flags==0）；
//   • 非代码对象（zip／脚本／目录）→ 与未签名同形，故先按扩展名挡在门外，不靠 API 猜。
#include <algorithm>
#include <cctype>
#include <cstdint>
#include <expected>
#include <filesystem>
#include <string>

#include "fns/updater/pkg_sign.h"

#if defined(_WIN32)
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#include <windows.h>
#include <softpub.h>
#include <wintrust.h>
#elif defined(__APPLE__)
#include <CoreFoundation/CoreFoundation.h>
#include <Security/Security.h>
#endif

namespace fns::updater {
namespace {

// 只有 Windows／macOS 两支按扩展名判「可签名形态」，Linux 恒不判⇒助手随之条件编译，
// 免得在 Linux 侧成为无人使用的静态函数（`-Werror` 下 unused-function 直接红）。
#if defined(_WIN32) || defined(__APPLE__)
std::string extension_of(const std::filesystem::path& package) {
    std::string ext = package.extension().string();
    if (!ext.empty() && ext.front() == '.') {
        ext.erase(0, 1);
    }
    std::transform(ext.begin(), ext.end(), ext.begin(),
                   [](unsigned char c) { return static_cast<char>(std::tolower(c)); });
    return ext;
}
#endif

#if defined(_WIN32)
// Windows：.exe／.msi 是更新包仅有的两种可签名形态。
bool code_bearing(const std::filesystem::path& package) {
    const std::string ext = extension_of(package);
    return ext == "exe" || ext == "msi";
}

constexpr long kTrustNoSignature = static_cast<long>(0x800B0100L);       // TRUST_E_NOSIGNATURE
constexpr long kTrustFormUnknown = static_cast<long>(0x800B0103L);       // TRUST_E_SUBJECT_FORM_UNKNOWN
constexpr long kTrustProviderUnknown = static_cast<long>(0x800B0104L);   // TRUST_E_PROVIDER_UNKNOWN

PackageTrust verify_platform_signature(const std::filesystem::path& package) {
    WINTRUST_FILE_INFO file = {};
    file.cbStruct = sizeof(file);
    file.pcwszFilePath = package.c_str();
    file.hFile = nullptr;
    file.pgKnownSubject = nullptr;

    WINTRUST_DATA data = {};
    data.cbStruct = sizeof(data);
    data.dwUIChoice = WTD_UI_NONE;
    // 离线优先：吊销查询会把「更新检查」变成一次必须联网到 CA 的动作，失败形态与包本身无关。
    data.fdwRevocationChecks = WTD_REVOKE_NONE;
    data.dwUnionChoice = WTD_CHOICE_FILE;
    data.pFile = &file;
    data.dwStateAction = WTD_STATEACTION_IGNORE;
    // WTD_SAFER_FLAG＝不采纳机器／用户级的信任策略例外，只认 Authenticode 本身。
    data.dwProvFlags = WTD_SAFER_FLAG;

    GUID action = WINTRUST_ACTION_GENERIC_VERIFY_V2;
    const LONG status = WinVerifyTrust(nullptr, &action, &data);
    if (status == ERROR_SUCCESS) {
        return PackageTrust::Trusted;
    }
    if (status == kTrustNoSignature) {
        return PackageTrust::Unsigned;
    }
    if (status == kTrustFormUnknown || status == kTrustProviderUnknown) {
        return PackageTrust::Unsupported;
    }
    return PackageTrust::Untrusted;
}
#elif defined(__APPLE__)
// macOS：只有 .app bundle 能在不挂载的前提下核验；.dmg／.pkg 需先挂载，首轮如实记为不支持。
bool code_bearing(const std::filesystem::path& package) {
    return extension_of(package) == "app";
}

// Apple 的 CS 标志位（<kern/cs_blobs.h> 的 CS_ADHOC），链接期自签的判据。
constexpr std::uint32_t kCsAdhoc = 0x2U;

PackageTrust verify_platform_signature(const std::filesystem::path& package) {
    const std::string path_text = package.string();
    CFStringRef path_string =
        CFStringCreateWithCString(kCFAllocatorDefault, path_text.c_str(), kCFStringEncodingUTF8);
    if (path_string == nullptr) {
        return PackageTrust::Untrusted;
    }
    CFURLRef url = CFURLCreateWithFileSystemPath(kCFAllocatorDefault, path_string,
                                                 kCFURLPOSIXPathStyle, true);
    CFRelease(path_string);
    if (url == nullptr) {
        return PackageTrust::Untrusted;
    }
    SecStaticCodeRef code = nullptr;
    const OSStatus created = SecStaticCodeCreateWithPath(url, kSecCSDefaultFlags, &code);
    CFRelease(url);
    if (created != errSecSuccess || code == nullptr) {
        // bundle 连代码对象都读不出来：要么被破坏，要么根本不是应用包。
        return PackageTrust::Untrusted;
    }

    CFDictionaryRef info = nullptr;
    const OSStatus read = SecCodeCopySigningInformation(code, kSecCSSigningInformation, &info);
    std::uint32_t flags = 0;
    bool has_flags = false;
    if (read == errSecSuccess && info != nullptr) {
        if (const CFNumberRef raw =
                static_cast<CFNumberRef>(CFDictionaryGetValue(info, kSecCodeInfoFlags));
            raw != nullptr) {
            SInt32 value = 0;
            if (CFNumberGetValue(raw, kCFNumberSInt32Type, &value)) {
                flags = static_cast<std::uint32_t>(value);
                has_flags = true;
            }
        }
        CFRelease(info);
    }
    if (!has_flags) {
        CFRelease(code);
        return PackageTrust::Unsigned;
    }
    if ((flags & kCsAdhoc) != 0U) {
        CFRelease(code);
        return PackageTrust::AdHoc;
    }

    CFErrorRef error = nullptr;
    const OSStatus valid =
        SecStaticCodeCheckValidityWithErrors(code, kSecCSDefaultFlags, nullptr, &error);
    if (error != nullptr) {
        CFRelease(error);
    }
    CFRelease(code);
    return valid == errSecSuccess ? PackageTrust::Trusted : PackageTrust::Untrusted;
}
#else
// Linux／其它：deb／rpm 由系统包管理器负责签名策略，AppImage 没有可核验的签名方案。
// 如实返回 Unsupported＝Simple 档在该平台上等价于「TLS＋摘要」，与 electron 同水位。
bool code_bearing(const std::filesystem::path& package) {
    (void)package;
    return false;
}

PackageTrust verify_platform_signature(const std::filesystem::path& package) {
    (void)package;
    return PackageTrust::Unsupported;
}
#endif

}  // namespace

std::expected<PackageTrust, UpdateError> verify_package_signature(
    const std::filesystem::path& package) {
    std::error_code ec;
    if (!std::filesystem::exists(package, ec)) {
        (void)ec;
        return std::unexpected(UpdateError::IoError);
    }
    if (!code_bearing(package)) {
        return PackageTrust::Unsupported;
    }
    return verify_platform_signature(package);
}

std::expected<void, UpdateError> verify_package_trust(const std::filesystem::path& package,
                                                      PackageTrustPolicy policy) {
    if (policy == PackageTrustPolicy::DigestOnly) {
        return {};
    }
    auto trust = verify_package_signature(package);
    if (!trust) {
        return std::unexpected(trust.error());
    }
    if (!package_trust_allowed(*trust)) {
        return std::unexpected(UpdateError::PackageUntrusted);
    }
    return {};
}

}  // namespace fns::updater
