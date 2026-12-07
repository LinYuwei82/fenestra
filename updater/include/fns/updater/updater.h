#pragma once

#include <expected>
#include <memory>
#include <optional>
#include <utility>

#include "fns/updater/config.h"
#include "fns/updater/download.h"
#include "fns/updater/feed.h"
#include "fns/updater/http.h"
#include "fns/updater/manifest.h"
#include "fns/updater/state.h"

namespace fns::updater {

// v2 编排入口。首轮只做「检查」：下载与退出安装在 WP-4／WP-5 随各自逻辑一起进。
//
// 信任根顺序（本类的硬约束，WP-3 用例逐条钉住）：
//   取清单 → 解信封 → 对 payload 原始字节验签 → 读身份 → profile 解析 → 渠道 → 游标判定 → 推进游标
// 任何把「解析提前到验签之前」的写法都会让被篡改字段先进入解析器，即使最终不采用也算越界。
class AutoUpdater {
   public:
    // client／store／profile 留空即取默认实现（系统网络、state_path 文件游标、内置 v2 profile）。
    // 注入面同时是给单测挂 Fake 与计数探针的口子。
    // feed 非空＝清单改由该来源取得（离线演练／缓存清单），此时 options.feed_url 不参与取数。
    explicit AutoUpdater(UpdaterOptions options, std::shared_ptr<HttpClient> client = nullptr,
                         std::shared_ptr<ReleaseStateStore> store = nullptr,
                         std::shared_ptr<const ManifestProfile> profile = nullptr,
                         std::shared_ptr<FeedSource> feed = nullptr);

    const UpdaterOptions& options() const noexcept { return options_; }

    // 返回 nullopt＝服务端没有比当前更新的版本（同版本幂等重取仍返回该条，见 state.h）。
    // error＝网络／信封／验签／身份／渠道／重放／游标写入失败，一律不返回部分结果。
    std::expected<std::optional<UpdateInfo>, UpdateError> check_for_updates();

    // 下载已确认的更新（信任根在 check_for_updates 里已走完，这里只取包）。
    // 便捷面：等价于用同一 HttpClient 构造 UpdateDownloader。
    std::expected<DownloadResult, UpdateError> download_update(
        const UpdateInfo& info, std::string_view platform, std::string_view arch,
        const DownloadProgress& progress = {}, std::stop_token stop = {}) const;

    // 下载器本体（需自定义进度／取消时直接使用）。
    const UpdateDownloader& downloader() const;

   private:
    UpdaterOptions options_;
    std::shared_ptr<HttpClient> client_;
    std::shared_ptr<ReleaseStateStore> store_;
    std::shared_ptr<const ManifestProfile> profile_;
    std::shared_ptr<FeedSource> feed_;
    std::shared_ptr<UpdateDownloader> downloader_;
};

}  // namespace fns::updater
