#pragma once

#include <cstdint>
#include <expected>
#include <filesystem>
#include <functional>
#include <future>
#include <memory>
#include <stop_token>
#include <string>

#include "fns/updater/channel.h"
#include "fns/updater/error.h"
#include "fns/updater/http.h"
#include "fns/updater/keyring.h"
#include "fns/updater/version.h"

namespace fns::updater {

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
};

// 检查成功后的可用更新信息。
struct UpdateInfo {
    Version version{};
    std::uint64_t release_seq = 0;
    std::string url;
    std::string sha256_hex;
    std::uint64_t size = 0;  // 0 表示清单未提供，下载时跳过大小校验
    std::string notes;
    ReleaseChannel channel = ReleaseChannel::Stable;
};

// 异步下载进度：downloaded 为已完成字节，total 为清单声明大小（0 表示未知）。
struct DownloadProgress {
    std::uint64_t downloaded = 0;
    std::uint64_t total = 0;
    int attempt = 1;  // 从 1 开始的尝试序号
};

struct DownloadOptions {
    // 总尝试次数（>=1）；>1 时仅对 Network / HttpStatus 重试。
    int max_attempts = 1;
    // 进度回调在后台线程触发；初始 0 与完成态各一次，重试时每次尝试重新从 0 开始。
    std::function<void(const DownloadProgress&)> on_progress;
};

// 异步下载句柄：future 取结果；cancel() 置位停止令牌，后台在检查点退出并返回 Cancelled。
// 句柄析构会请求取消；future 析构仍会等待后台线程收尾（网络请求本身不可中断）。
struct AsyncDownload {
    std::stop_source stop_source;
    std::future<std::expected<std::filesystem::path, UpdateError>> future;

    AsyncDownload() = default;
    AsyncDownload(AsyncDownload&&) noexcept = default;
    AsyncDownload& operator=(AsyncDownload&&) noexcept = default;
    ~AsyncDownload() { stop_source.request_stop(); }

    void cancel() noexcept { stop_source.request_stop(); }
    bool valid() const { return future.valid(); }
    // 阻塞等待结果；只能调用一次。
    std::expected<std::filesystem::path, UpdateError> wait() { return future.get(); }
};

// 手动触发的更新检查与下载；不包含自动轮询，也不执行安装器。
class Updater {
   public:
    // http 为空时使用系统网络实现（测试可注入 Fake）。
    explicit Updater(UpdateConfig config, std::unique_ptr<HttpClient> http = nullptr);

    // 拉取并验签清单，依次执行防重放/防降级判定，必要时持久化状态。
    std::expected<UpdateInfo, UpdateError> check_now();

    // 下载并校验安装包，原子写入 dest；不执行安装器。
    std::expected<std::filesystem::path, UpdateError> download_now(
        const UpdateInfo& info, const std::filesystem::path& dest);

    // 非阻塞下载：立即返回句柄，网络与校验在后台线程执行。
    // 支持进度回调、取消与按 max_attempts 重试；info.size 为 0 时跳过大小校验。
    AsyncDownload download_async(UpdateInfo info, std::filesystem::path dest,
                                 DownloadOptions options = {});

   private:
    UpdateConfig config_;
    std::shared_ptr<HttpClient> http_;
};

}  // namespace fns::updater
