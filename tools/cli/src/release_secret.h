// §5.2 私钥物化生命周期（#10 WP-D）：引用→内容→0600 临时 hex→fns-sign --key，
// 任何退出路径（含异常抛出前的正常返回/失败早退）由析构删除。错误文案永不带值。
#pragma once

#include <filesystem>
#include <string>

#include "release_config.h"

namespace fns::cli {

// 物化后的临时私钥文件（move 禁用以保证唯一删除者）。
class SecretKeyFile {
public:
    SecretKeyFile() = default;
    ~SecretKeyFile();
    SecretKeyFile(const SecretKeyFile&) = delete;
    SecretKeyFile& operator=(const SecretKeyFile&) = delete;

    // cfg.secret_key_ref 已 probe 过（kFileOk）；本函数按引用取路径、读文件、校验
    // 128-hex（§5.1 seed||public 口径）并落临时文件。false＝停（manifest 签名不可降级）。
    bool prepare(const ReleaseConfig& cfg, const std::filesystem::path& project,
                 std::string& error);
    void drop();  // 显式删除（幂等）

    const std::filesystem::path& path() const { return path_; }

private:
    std::filesystem::path path_;
};

// fns-sign 解析：FNS_SIGN_PATH 覆盖 → 与 fns 同目录 → PATH。返回空＝未找到。
std::filesystem::path resolve_signer(const std::filesystem::path& self);

}  // namespace fns::cli
