#include "fns/updater/updater.h"

#include <string>
#include <utility>
#include <vector>

#include "fns/updater/error.h"
#include "fns/updater/keyring.h"
#include "fns/updater/version.h"

namespace fns::updater {
namespace {

// 配置 → 取包策略：两档的信任证据在这里一次性分叉，下载层不认识 SecurityLevel。
// Simple＝非 HTTPS 的产物地址不取，且成品落地前必须过包体证据；High＝清单签名已给出
// 作者性，包体证据沿用摘要（不改变既有行为）。
DownloadPolicy make_download_policy(const UpdaterOptions& options) {
    DownloadPolicy policy;
    policy.headers = options.headers;
    policy.auth = options.auth;
    if (options.security_level == SecurityLevel::Simple) {
        policy.require_https = true;
        policy.trust = PackageTrustPolicy::RequirePlatformSignature;
    }
    return policy;
}

}  // namespace

AutoUpdater::AutoUpdater(UpdaterOptions options, std::shared_ptr<HttpClient> client,
                         std::shared_ptr<ReleaseStateStore> store,
                         std::shared_ptr<const ManifestProfile> profile,
                         std::shared_ptr<FeedSource> feed)
    : options_(std::move(options)),
      client_(client ? std::move(client) : make_system_http_client()),
      store_(std::move(store)),
      // profile 的产品收窄取 options.product：清单声明了别的 product 时不认领。
      profile_(profile ? std::move(profile) : make_v2_profile(options_.product)),
      feed_(std::move(feed)),
      downloader_(std::make_shared<UpdateDownloader>(client_, options_.download_dir,
                                                     make_download_policy(options_))) {
    if (!store_) {
        store_ = make_file_release_state_store(options_.state_path);
    }
}

std::expected<std::optional<UpdateInfo>, UpdateError> AutoUpdater::check_for_updates() {
    const bool simple = options_.security_level == SecurityLevel::Simple;

    // 第一步：取清单。非 200 与网络失败都不进入解析；注入源与 HTTP 源在此同形。
    // Simple 档先把传输层闸门与鉴权头走完：明文地址不产生任何解析动作。
    std::string body;
    if (feed_) {
        auto fetched = feed_->fetch();
        if (!fetched) {
            return std::unexpected(fetched.error());
        }
        body = std::move(*fetched);
    } else {
        if (simple && !url_is_https(options_.feed_url)) {
            return std::unexpected(UpdateError::InsecureTransport);
        }
        std::vector<HttpHeaderEntry> headers;
        if (!compose_request_headers(options_.feed_url, options_.headers, options_.auth, headers)) {
            return std::unexpected(UpdateError::AuthFailed);
        }
        auto response = client_->get(options_.feed_url, headers);
        if (!response) {
            return std::unexpected(response.error());
        }
        if (response->status != 200) {
            return std::unexpected(UpdateError::HttpStatus);
        }
        body = std::move(response->body);
    }

    // 第二步：解外层信封并严格解码 base64。此处只碰外层两格，尚未读任何清单字段。
    // 两档共有的硬规则：**带签名的清单一律先验签**。Simple 只额外接受「外层连签名都没有」
    // 这一种形态（InvalidEnvelope），base64 坏掉（InvalidBase64）不算「无签名」。
    auto envelope = decode_envelope(body);
    std::string payload_text;
    if (envelope) {
        // 第三步：对 payload 原始字节验签。没有「未登记密钥就用裸公钥」的兜底——
        // 空 keyring 就是不可用，配置错了应当在第一次检查就报出来。
        if (options_.keyring.empty()) {
            return std::unexpected(UpdateError::KeyNotFound);
        }
        auto verified = verify_envelope(options_.keyring, KeyPurpose::Manifest, *envelope);
        if (!verified) {
            return std::unexpected(verified.error());
        }
        if (!*verified) {
            return std::unexpected(UpdateError::SignatureInvalid);
        }
        payload_text = std::move(envelope->payload_text);
    } else if (envelope.error() != UpdateError::InvalidEnvelope || !simple) {
        return std::unexpected(envelope.error());
    } else if (!options_.keyring.empty()) {
        // Simple 且宿主登记了密钥＝这份清单**本该**带签名。放行等于把「攻击者剥掉信封」
        // 当成合法降级，故这里照旧拒绝；要跑无签名分发就别登记密钥。
        return std::unexpected(UpdateError::InvalidEnvelope);
    } else {
        // 无签名清单体：身份判定仍然只发生在这里之后，顺序与 High 档逐格一致。
        payload_text = std::move(body);
    }

    // 第四步（验签之后才允许）：读身份 → 认领 → 解析。
    auto identity = parse_manifest_identity(payload_text);
    if (!identity) {
        return std::unexpected(identity.error());
    }
    if (!profile_->supports(*identity)) {
        return std::unexpected(UpdateError::UnsupportedSchema);
    }
    auto info = profile_->parse(payload_text);
    if (!info) {
        return std::unexpected(info.error());
    }

    // 渠道过滤先于状态判定：被渠道挡住的发布不得污染防重放游标。
    if (!channel_accepts(options_.channel, info->channel)) {
        return std::unexpected(UpdateError::ChannelNotAllowed);
    }

    // 游标按 product ＋ format ＋ channel 分键（Q3：v1／v2 序号彼此独立）。
    const CursorKey key{identity->product, identity->format, info->channel};
    auto cursor = store_->last_seen(key);
    if (!cursor) {
        return std::unexpected(cursor.error());
    }
    const std::string version_text = format_version(info->version);
    auto verdict = judge_release(*cursor, info->release_seq, version_text);
    if (!verdict) {
        return std::unexpected(verdict.error());
    }
    if (*verdict == ReplayVerdict::Rejected) {
        return std::unexpected(UpdateError::ReplayDetected);
    }
    if (options_.current_version && info->version < *options_.current_version) {
        return std::unexpected(UpdateError::DowngradeRejected);
    }

    // 仅序号前进时提交；写入失败必须报错，不能当作通过。
    if (*verdict == ReplayVerdict::Accept) {
        auto committed = store_->commit(key, ReleaseCursor{info->release_seq, version_text});
        if (!committed) {
            return std::unexpected(committed.error());
        }
    }

    // 已是当前版本＝无更新，但游标状态与判定都已走完（信任根不因「没必要下」而跳过）。
    if (options_.current_version && info->version == *options_.current_version) {
        return std::optional<UpdateInfo>{};
    }
    return std::optional<UpdateInfo>{std::move(*info)};
}

const UpdateDownloader& AutoUpdater::downloader() const { return *downloader_; }

std::expected<DownloadResult, UpdateError> AutoUpdater::download_update(
    const UpdateInfo& info, std::string_view platform, std::string_view arch,
    const DownloadProgress& progress, std::stop_token stop) const {
    return downloader_->download(info, platform, arch, progress, stop);
}

}  // namespace fns::updater
