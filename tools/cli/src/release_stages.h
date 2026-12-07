// 执行链阶段实现的内部接口（#10 WP-D）：release_pipeline.cpp 编排＋状态机，
// release_stages.cpp 逐阶段落地（500 行闸门下的结构拆分，非抑制式豁免），
// release_trust.cpp 专管「清单可信」那一格（sign(manifest)＋verify，含 keyless 通道）。
#pragma once

#include <filesystem>
#include <string>
#include <vector>

#include "release_config.h"
#include "release_pipeline.h"

namespace fns::cli {

// 一次执行的上下文：编排层解析配置与前置件后填充，阶段实现只读配置、写自身产物目录。
struct ReleaseCtx {
    std::filesystem::path self;       // argv[0]（build/package 自调用）
    std::filesystem::path project;    // 应用工程根
    std::filesystem::path root;       // <project>/.fns-release/<version>
    std::filesystem::path assets;     // root/assets
    std::filesystem::path manifests;  // root/manifests
    std::filesystem::path state_path;  // root/state.json
    std::filesystem::path signer;     // fns-sign（前置件自检已解析）
    std::filesystem::path scripts;    // 框架 scripts 目录
    std::filesystem::path notes_file;  // 绝对路径，可空
    ReleaseConfig cfg;
    ReleaseState st;
    std::string repo;     // owner/name
    std::string tag;      // <tag_prefix><version>
    std::string title;    // "<Name> <version> (<channel>)"
    std::string base_url;  // 清单 url 前缀
    bool prerelease = false;
};

// —— 阶段实现：true＝可落 marker。sign(binary) 恒不阻断链（§5.3/§5.4 黄列如实回显）。——
bool stage_plan(ReleaseCtx& ctx);
bool stage_build(ReleaseCtx& ctx);
bool stage_package(ReleaseCtx& ctx);
void stage_sign_binary(ReleaseCtx& ctx);
bool stage_manifest(ReleaseCtx& ctx);
bool stage_sign_manifest(ReleaseCtx& ctx);
bool stage_verify(ReleaseCtx& ctx);
bool stage_upload(ReleaseCtx& ctx, bool assume_yes);
bool stage_tag(ReleaseCtx& ctx);
bool stage_publish(ReleaseCtx& ctx);

// —— 两 TU 共用小件（同源，勿复制）——
std::string rel_quote(const std::string& text);
std::string rel_join(const std::vector<std::string>& items, const std::string& sep);
std::string rel_first_line(const std::string& text);

// —— 清单产物命名约定（真源 release_trust.cpp）：manifest-<p>.payload.json ↔ manifest-<p>.json。
//     manifest 阶段与 status 读回都走这三个函数，勿在别处复制判式。——
std::vector<std::filesystem::path> manifest_payloads_of(const std::filesystem::path& dir);
std::vector<std::filesystem::path> manifest_envelopes_of(const std::filesystem::path& dir);
std::string manifest_envelope_for(const std::filesystem::path& name);

// 目录内文件清单（排序保证跨平台确定性；.stage* 暂存目录不算资产）。
std::vector<std::filesystem::path> list_asset_files(const std::filesystem::path& dir);

// 框架 scripts 目录（gen_release_manifest.py 为锚）：FENESTRA_ROOT 优先，缺省回落项目自身＝仓根。
// 空＝未找到（编排层据此拒跑，§8 编排壳仍调用这些脚本）。
std::filesystem::path resolve_scripts_dir(const std::filesystem::path& project);

}  // namespace fns::cli
