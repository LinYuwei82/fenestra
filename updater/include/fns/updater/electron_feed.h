#pragma once

#include <expected>
#include <memory>
#include <string>
#include <string_view>
#include <vector>

#include "fns/updater/error.h"
#include "fns/updater/feed.h"
#include "fns/updater/http.h"

namespace fns::updater {

// electron 发布链（latest.yml）读取面。它不新增信任根，只是在「取清单」这一步把
// electron 的 YAML 规范化成本模块已有的 v2 裸清单体，之后的一切（身份判定 → profile 解析
// → 渠道 → 游标 → 下载摘要／包体签名）与自建清单逐格同路。因此本文件的输出恒为
// schema==2 ＋ format=="fns-v2"，且只在 Simple 档的「无信封清单体」分支被消费。
//
// 支持的形态（与 scripts/gen_release_manifest.py:read_latest_yml 同源口径）：
//   • 块级 files[]：每格认 url／sha512／size，其余标量键忽略（前向兼容 electron-builder 加字段）；
//   • 旧形态（electron-builder ≤26，无 files[]）：顶层 path ＋ sha512 合成单格产物；
//   • 顶层 version／releaseNotes 取值，path／sha512／sha256／releaseDate 等已知标量跳过。
// 有意不支持（一律 InvalidManifest，而不是尽力猜）：files[] 之外的任何缩进块、
// releaseNotes／version 的块标量（`|`／`>`）、带预发布标记的版本号（不属于三段版本模型）。

// 纯函数面：把 latest.yml 文本转成 v2 清单 JSON 文本（裸体，不带信封）。
// base_url＝latest.yml 自己的地址，用于把 files[].url／path 的相对形态解成绝对地址。
// platform／arch＝盖章到每格产物：electron 的 yml 不分平台（每平台一个 yml 文件），
// 留空会让 select_artifact 退化成「取第一个通用包」，故宿主应按自身环境给值。
// product＝写进 payload 的 product 格；留空＝不写该格（通用清单）。注意宿主若同时设了
// UpdaterOptions::product，两边必须同值，否则按身份不认领报 UnsupportedSchema（这是有意行为）。
std::expected<std::string, UpdateError> electron_yml_to_v2_payload(std::string_view yml,
                                                                   std::string_view base_url,
                                                                   std::string_view platform,
                                                                   std::string_view arch,
                                                                   std::string_view product = {});

struct ElectronFeedOptions {
    std::string feed_url;  // latest.yml 地址；恒要求 HTTPS（见下）
    std::string platform;  // "windows"／"macos"／"linux"
    std::string arch;      // "x64"／"arm64"；留空＝不盖章 arch
    std::string product;   // 可空，见 electron_yml_to_v2_payload 的 product 说明
    std::vector<HttpHeaderEntry> headers;  // 私有 CDN 的静态鉴权头
    AuthChallenge auth;                    // 逐次计算凭据时可注入
};

// 把 latest.yml 源接进 v2 编排：构造 AutoUpdater 时作为 feed 注入，并把
// UpdaterOptions::feed_url 设成同一地址（Simple 的产物 HTTPS 门与游标分键都读它）。
//
// 这里无条件要求 HTTPS（不看 SecurityLevel）：electron 清单本身不签名，改包与改清单在明文
// 通道上无法区分，因此传输层是这份清单唯一的作者性证据。非 200＝HttpStatus，网络类错误原样透传。
std::shared_ptr<FeedSource> make_electron_feed_source(std::shared_ptr<HttpClient> client,
                                                     ElectronFeedOptions options);

}  // namespace fns::updater
