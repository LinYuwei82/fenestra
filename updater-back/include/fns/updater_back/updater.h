#pragma once

#include <cstdint>
#include <expected>
#include <filesystem>
#include <functional>
#include <future>
#include <memory>
#include <stop_token>
#include <string>

#include "fns/updater_back/channel.h"
#include "fns/updater_back/error.h"
#include "fns/updater_back/http.h"
#include "fns/updater_back/keyring.h"
#include "fns/updater_back/manifest.h"
#include "fns/updater_back/state.h"
#include "fns/updater_back/version.h"

namespace fns::updater_back {

struct UpdateConfig {
    std::string manifest_url;          // 外层签名 JSON 的地址
    std::string public_key_hex;        // 单一清单公钥（64 个十六进制字符）；keyring 非空时忽略
    Version current_version{};         // 当前已安装版本，用于拒绝降级
    std::filesystem::path state_file;  // 防重放状态文件路径
    // 订阅渠道：stable 仅接收正式版，beta 同时接收 beta 与 stable 发布。
    ReleaseChannel channel = ReleaseChannel::Stable;
    // 多密钥；非空时按清单 key_id 选择 Manifest 用途密钥，public_key_hex 不再参与。
    // 追加在末尾，保证既有聚合初始化（4/5 个字段）源码兼容。
    Keyring keyring;
    // 可选清单 profile；为空时使用内置 SchemaV1Profile。
    // 注入 v2 profile 时仍复用同一套验签（keyring/public_key_hex）与编排判定。
    std::shared_ptr<const ManifestProfile> profile;
    // 可选发布状态存储；为空时使用默认文件实现（state_file）。
    // 判重语义留在 Updater，store 只负责存取。
    std::shared_ptr<ReleaseStateStore> state_store;
};

using DownloadResult = std::expected<std::filesystem::path, UpdateError>;

// 进度回调：downloaded 为已完成字节；total 为清单声明大小，清单缺省（size=0）时为 0。
// 回调频率约为每块一次（沿用网络库 8–64 KB 缓冲区，框架不节流）；
// 需要限制 UI 更新频率请调用方自行节流。
using DownloadProgressCallback = std::function<void(std::uint64_t downloaded, std::uint64_t total)>;

// 完成回调：在最后一次进度回调之后触发一次，携带成功/失败/取消结果。
using DownloadCompleteCallback = std::function<void(const DownloadResult& result)>;

struct DownloadOptions {
    // 总尝试次数（>=1）；>1 时仅对 Network / HttpStatus 重试。
    int max_attempts = 1;
    // 在后台线程按块触发。
    DownloadProgressCallback on_progress;
    // 追加在末尾：整个异步任务结束时触发一次（重试中间失败不触发）。
    DownloadCompleteCallback on_complete;
};

// 异步下载句柄：future 取结果；cancel() 置位停止令牌，后台在检查点退出并返回 Cancelled。
// 句柄析构会请求取消；future 析构仍会等待后台线程收尾（网络请求本身不可中断）。
struct AsyncDownload {
    std::stop_source stop_source;
    std::future<DownloadResult> future;

    AsyncDownload() = default;
    AsyncDownload(AsyncDownload&&) noexcept = default;
    AsyncDownload& operator=(AsyncDownload&&) noexcept = default;
    ~AsyncDownload() { stop_source.request_stop(); }

    void cancel() noexcept { stop_source.request_stop(); }
    bool valid() const { return future.valid(); }
    // 阻塞等待结果；只能调用一次。
    DownloadResult wait() { return future.get(); }
};

// 手动触发的更新检查与下载；不包含自动轮询，也不执行安装器。
// 对外只暴露流程（check / download / apply）；哈希与大小校验是 download 编排的内部步骤，
// 不能脱离编排单独使用（脱离编排无法保证「先验签、后解析、再校验、原子落盘」的顺序）。
class Updater {
   public:
    // http 为空时使用系统网络实现（测试可注入 Fake）。
    explicit Updater(UpdateConfig config, std::unique_ptr<HttpClient> http = nullptr);

    // 拉取 → 验签 → profile 解析 → 渠道过滤 → 防重放/防降级判定 → 必要时提交状态。
    // profile 在验签之后调用；签名信封不进入 profile，签名被篡改时 profile 不会被调用。
    // 验签与判定始终在编排层完成，不因注入自定义 profile 而改变。
    std::expected<UpdateInfo, UpdateError> check_now();

    // 下载并校验安装包，原子写入 dest；不执行安装器。
    // 大小与 SHA-256 校验是内部步骤，不提供可单独调用的公共 API。
    std::expected<std::filesystem::path, UpdateError> download_now(
        const UpdateInfo& info, const std::filesystem::path& dest);

    // 非阻塞下载：立即返回句柄，网络与校验在后台线程执行。
    // 支持进度回调、取消与按 max_attempts 重试；info.size 为 0 时跳过大小校验。
    // 校验同样属于编排内部步骤，不单独暴露。
    AsyncDownload download_async(UpdateInfo info, std::filesystem::path dest,
                                 DownloadOptions options = {});

   private:
    UpdateConfig config_;
    std::shared_ptr<HttpClient> http_;
    std::shared_ptr<ReleaseStateStore> state_store_;
};

}  // namespace fns::updater_back
