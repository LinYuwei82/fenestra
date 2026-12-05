// fns release 执行链（#10 WP-D）：§4 状态机 plan→…→status，.fns-release/<version>/state.json
// marker 幂等续传；§5.2 私钥物化生命周期；未签清单不上传＝硬断言；upload 前交互门/--yes。
#pragma once

#include <filesystem>
#include <string>
#include <vector>

namespace fns::cli {

// state.json（WP-D 测试缝；dry-run 续传回显共用）。
struct ReleaseState {
    std::string version;
    std::string tag;
    std::string seq;
    std::string sha;
    std::vector<std::string> done;

    bool has(const std::string& stage) const;
};

bool load_release_state(const std::filesystem::path& state_path, ReleaseState& out);

// done += stage 并落盘（seq/sha/version/tag 随状态整体重写）。
bool save_release_state(const std::filesystem::path& state_path, ReleaseState& st,
                        const std::string& stage);

// 门判定（可测缝）：--yes 直通；交互终端提示确认；非交互无 --yes＝停（默认安全侧）。
bool gate_allows(const std::vector<std::string>& planned_writes, bool assume_yes);

// fns release 执行链入口。self＝argv[0]（build/package 自调用）。
int release_execute(const std::filesystem::path& self, const std::filesystem::path& project,
                    bool assume_yes);

}  // namespace fns::cli
