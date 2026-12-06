// GitHub 远端读写最小封装（#10 WP-D）：Release 实况、服务端 digest 免下载判等、
// 草稿创建/资产上传/发布、git tag 探测与推送。全部显式 --repo，禁隐式仓库推断。
#pragma once

#include <filesystem>
#include <string>
#include <utility>
#include <vector>

namespace fns::cli {

struct RemoteAsset {
    std::string name;
    std::string digest;  // GitHub 服务端 "sha256:<hex>"（发布判例卡：免下载比对）
};

struct RemoteRelease {
    bool exists = false;
    bool draft = false;
    std::vector<RemoteAsset> assets;
};

// gh release view：不存在/不可达＝false（error 带输出首行，不含敏感值）。
bool gh_release_view(const std::string& repo, const std::string& tag, RemoteRelease& out,
                     std::string& error);

// 本地文件 sha256（小写 hex）：shasum/sha256sum/certutil。false＝工具缺失或读取失败。
bool local_sha256(const std::filesystem::path& file, std::string& hex, std::string& error);

// 上传单个资产（无 --clobber：同名异内容在调用方已判停）。
bool gh_upload_asset(const std::string& repo, const std::string& tag,
                     const std::filesystem::path& file, std::string& error);

// 草稿 Release（幂等：已存在＝真）。title/notes_file 可空。
bool gh_create_draft(const std::string& repo, const std::string& tag, const std::string& sha,
                     const std::string& title, const std::string& notes_file, bool prerelease,
                     std::string& error);

// draft -> published（已发布＝真，幂等）。非预发布＝同时钉 latest＝legacy CI
// `gh release create --latest` 的终态语义（#10 WP-F CI 收敛对等项）。
bool gh_publish(const std::string& repo, const std::string& tag, bool prerelease,
                std::string& error);

// 远端 git tag 探测（https 匿名读；GIT_TERMINAL_PROMPT=0）。返回三态：1 存在 / 0 不存在 / -1 不可达。
int tag_on_remote(const std::string& repo, const std::string& tag);

// 本地建 tag（已存在＝复用）并推送：优先 URL 匹配的 remote 名，缺省直推 https。
bool push_tag(const std::filesystem::path& project, const std::string& repo,
              const std::string& tag, const std::string& sha, std::string& error);

// <prefix> 系 tag 计数（release_seq 推导：tag 随每笔发布增长＝单调）。不可达＝-1。
long count_prefixed_tags(const std::string& repo, const std::string& prefix);

}  // namespace fns::cli
