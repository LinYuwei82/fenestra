#include "fns/updater/updater.h"

#include <string>
#include <utility>

#include "fns/updater/error.h"
#include "fns/updater/keyring.h"
#include "fns/updater/version.h"

namespace fns::updater {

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
      downloader_(std::make_shared<UpdateDownloader>(client_, options_.download_dir)) {
    if (!store_) {
        store_ = make_file_release_state_store(options_.state_path);
    }
}

std::expected<std::optional<UpdateInfo>, UpdateError> AutoUpdater::check_for_updates() {
    // 第一步：取清单。非 200 与网络失败都不进入解析；注入源与 HTTP 源在此同形。
    std::string body;
    if (feed_) {
        auto fetched = feed_->fetch();
        if (!fetched) {
            return std::unexpected(fetched.error());
        }
        body = std::move(*fetched);
    } else {
        auto response = client_->get(options_.feed_url);
        if (!response) {
            return std::unexpected(response.error());
        }
        if (response->status != 200) {
            return std::unexpected(UpdateError::HttpStatus);
        }
        body = std::move(response->body);
    }

    // 第二步：解外层信封并严格解码 base64。此处只碰外层两格，尚未读任何清单字段。
    auto envelope = decode_envelope(body);
    if (!envelope) {
        return std::unexpected(envelope.error());
    }

    // 第三步：先对 payload 原始字节验签。首轮没有「未登记密钥就用裸公钥」的兜底——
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

    // 第四步（验签之后才允许）：读身份 → 认领 → 解析。
    auto identity = parse_manifest_identity(envelope->payload_text);
    if (!identity) {
        return std::unexpected(identity.error());
    }
    if (!profile_->supports(*identity)) {
        return std::unexpected(UpdateError::UnsupportedSchema);
    }
    auto info = profile_->parse(envelope->payload_text);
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
