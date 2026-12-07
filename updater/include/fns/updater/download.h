#pragma once

#include <array>
#include <cstddef>
#include <cstdint>
#include <expected>
#include <filesystem>
#include <functional>
#include <memory>
#include <span>
#include <stop_token>
#include <string>
#include <string_view>

#include "fns/crypto/sha512.h"
#include "fns/updater/error.h"
#include "fns/updater/http.h"
#include "fns/updater/manifest.h"
#include "fns/updater/pkg_sign.h"

namespace fns::updater {

// 进度回调：received＝已落盘字节（含续传前已在盘上的前缀），total＝清单声明体积（0＝清单未给）。
// 终态语义（WP-4 验收项）：total!=0 时，received>=total 的这一次上报只在整包摘要校验通过之后
// 发出。校验不过＝调用方永远看不到「已完成」，也不会看到落盘成品。
using DownloadProgress = std::function<void(std::uint64_t received, std::uint64_t total)>;

// 取包侧的策略参数，由编排层按 SecurityLevel 注入（直接构造下载器的宿主可留默认值）。
//   • headers／auth＝清单之外的产物地址也要带鉴权头（私有源、短期 token 的签名 URL）；
//   • require_https＝Simple 档的传输闸门，产物地址非 HTTPS 即 InsecureTransport；
//   • trust＝成品落地前的包体证据要求，默认 DigestOnly（＝既有行为，不触碰磁盘签名）。
struct DownloadPolicy {
    std::vector<HttpHeaderEntry> headers;
    AuthChallenge auth;
    bool require_https = false;
    PackageTrustPolicy trust = PackageTrustPolicy::DigestOnly;
};

struct DownloadResult {
    std::filesystem::path path;  // 已原子落到 download_dir 的成品路径
    std::uint64_t bytes = 0;     // 实际落盘字节
    std::array<std::byte, fns::crypto::kSha512DigestSize> digest{};  // 与清单核对通过的摘要
};

// 下载器：只做「按已验签清单取包＋流式校验＋断点续传」。清单来自 AutoUpdater，
// 本类不接受未过信任根的信息，也不做任何版本／渠道判定。
class UpdateDownloader {
   public:
    UpdateDownloader(std::shared_ptr<HttpClient> client, std::filesystem::path download_dir,
                     DownloadPolicy policy = {});

    const std::filesystem::path& download_dir() const noexcept { return download_dir_; }
    const DownloadPolicy& policy() const noexcept { return policy_; }

    // platform／arch 由调用方显式给出（宿主探测放在编排层，便于用例注入）。
    // 无匹配产物＝InvalidManifest；落盘／校验失败按对应错误码返回，且不留成品。
    std::expected<DownloadResult, UpdateError> download(const UpdateInfo& info,
                                                        std::string_view platform,
                                                        std::string_view arch,
                                                        const DownloadProgress& progress = {},
                                                        std::stop_token stop = {}) const;

    // 续传中间件路径（同一摘要前缀唯一）：暴露给上层做清理与诊断，不参与判定。
    std::filesystem::path partial_path(const Artifact& artifact) const;

   private:
    std::shared_ptr<HttpClient> client_;
    std::filesystem::path download_dir_;
    DownloadPolicy policy_;
};

}  // namespace fns::updater
