#pragma once

#include <cstdint>
#include <expected>
#include <filesystem>
#include <memory>
#include <string>

#include "fns/updater/channel.h"
#include "fns/updater/error.h"
#include "fns/updater/http.h"
#include "fns/updater/version.h"

namespace fns::updater {

struct UpdateConfig {
    std::string manifest_url;          // 外层签名 JSON 的地址
    std::string public_key_hex;        // Ed25519 公钥（64 个十六进制字符）
    Version current_version{};         // 当前已安装版本，用于拒绝降级
    std::filesystem::path state_file;  // 防重放状态文件路径
    // 订阅渠道：stable 仅接收正式版，beta 同时接收 beta 与 stable 发布。
    ReleaseChannel channel = ReleaseChannel::Stable;
};

// 检查成功后的可用更新信息。
struct UpdateInfo {
    Version version{};
    std::uint64_t release_seq = 0;
    std::string url;
    std::string sha256_hex;
    std::uint64_t size = 0;
    std::string notes;
    ReleaseChannel channel = ReleaseChannel::Stable;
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

   private:
    UpdateConfig config_;
    std::unique_ptr<HttpClient> http_;
};

}  // namespace fns::updater
