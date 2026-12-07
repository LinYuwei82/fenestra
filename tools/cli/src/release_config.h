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
    // 发布档：空或 "high"＝既有口径（密钥与公钥必填、未签禁传硬断言）。
    // "simple"＝与客户端 SecurityLevel::Simple 对齐的零凭据通道：仅当**同时**没配 secret_key_ref
    // 时才生效（keyless），届时清单不签名、verify 改核裸清单。配了密钥的 simple 段照旧全签全验＝
    // 本键永不降级已有签名，只放宽「无密钥也能发」。
    std::string trust_tier;

    // true＝本条链走「裸清单」通道（Simple 且未配私钥引用）。判定只此一处，阶段实现只读它。
    bool keyless() const { return trust_tier == "simple" && secret_key_ref.empty(); }
};

// 扫描 Fenestra.toml 的 [release] 段（顺带捕获 [app] version 用于 tag 推导）。
// 返回 false＝缺失/语法/取值非法，error 带修复字段清单（§3：不猜默认）。
bool parse_release_config(const std::filesystem::path& toml_path, ReleaseConfig& out,
                          std::string& error);

// secret_key_ref 只读探测（§5.1/§5.2）：前缀白名单、目标存在性、入库防泄漏门禁。
// 不读私钥内容、不落任何文件（物化＝WP-D 执行链）。错误文案只提引用名，永不带值。
enum class SecretRefState {
    kFileOk,   // 解析为存在的路径（项目树内者须被 .gitignore 覆盖，§5.2 兜底）
    kBadRef,   // 前缀不在白名单（env: | file:）——含任何内联明文形态
    kMissing,  // env 未设 / 路径不存在
    kInRepo,   // 落在项目目录内且未被 .gitignore 覆盖（§5.2 门禁，锚点硬编码不调 git）
};
SecretRefState probe_secret_ref(const std::string& ref, const std::filesystem::path& project,
                                std::string& note);

// 应用元信息（打包/发布共用；fns package 不强依赖 [release] 段，故独立入口）。
struct AppMeta {
    std::string name;        // [app] name；空＝调用方按目录名推导（fns build 同口径）
    std::string version = "0.1.0";  // [app] version；缺省与 kernel AppConfig 同值
    std::string identifier;  // [app] identifier；可空（打包时合成 com.example.<name>）
};

// 最小 [app] 段扫描（仅 name/version/identifier）；词法同源纪律同上。
// 文件不存在或无 [app] 段＝全默认值返回 true（打包可跑，缺省名按目录推导）。
bool parse_app_meta(const std::filesystem::path& toml_path, AppMeta& out, std::string& error);

// github_repo 解析：配置优先，缺省 git remote 探测（§3）；owner/name 校验。
// dry-run/status/执行链共用口径（同源，勿复制）。
bool resolve_github_repo(const ReleaseConfig& cfg, const std::filesystem::path& project,
                         std::string& repo, std::string& error);

}  // namespace fns::cli
