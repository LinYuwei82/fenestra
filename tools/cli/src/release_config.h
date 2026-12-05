// Fenestra.toml [release] 段解析（#10 WP-B，docs/catchup-release-chain.md §3/§5）。
// CLI 独立于 fns_kernel，词法子集与 package_resources 同源复制——三处（kernel
// config_lexical / CLI package_resources / CLI release_config）改词法须同步＋互引测试。
#pragma once

#include <filesystem>
#include <string>
#include <vector>

namespace fns::cli {

struct ReleaseConfig {
    std::vector<std::string> targets;  // dmg|zip|nsis|msi|deb|appimage
    std::string channel;               // 必填，进清单与 tag 命名
    std::string secret_key_ref;        // 必填，env:VAR | file:PATH（§5.1，禁内联）
    std::string public_key;            // 必填，64-hex（status 回读重验签用）
    std::string github_repo;           // owner/name；空＝git remote 探测
    std::string tag_prefix = "v";
    std::string notarize_profile;      // 可选（§5.3）
    std::string notes_file;            // 可选
    std::string version;               // [app] version；空＝按框架默认 0.1.0
};

// 扫描 Fenestra.toml 的 [release] 段（顺带捕获 [app] version 用于 tag 推导）。
// 返回 false＝缺失/语法/取值非法，error 带修复字段清单（§3：不猜默认）。
bool parse_release_config(const std::filesystem::path& toml_path, ReleaseConfig& out,
                          std::string& error);

// secret_key_ref 只读探测（§5.1/§5.2）：文法、目标存在性、入库防泄漏门禁。
// 不读私钥内容、不落任何文件（物化＝WP-D 执行链）。错误文案只提引用名，永不带值。
enum class SecretRefState {
    kFileOk,   // 解析为仓外存在的路径
    kValueOk,  // env 承载 128-hex 直接值（gen_release_manifest 兼容形态，§5.1 约定路径优先）
    kBadRef,   // 文法非法或疑似明文私钥
    kMissing,  // env 未设 / 文件不存在
    kInRepo,   // 路径落在 git 工作树内（§5.2 门禁）
};
SecretRefState probe_secret_ref(const std::string& ref, const std::filesystem::path& project,
                                std::string& note);

}  // namespace fns::cli
