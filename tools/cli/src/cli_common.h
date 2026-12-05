#pragma once

#include <filesystem>
#include <string>
#include <vector>

namespace fns::cli {

// 打印错误并累计失败次数；命令随后仍返回各自的退出码。
void fail(const std::string& message);

// 从目标目录推导合法项目名（init/build/package 共用口径，非法字符→下划线）。
std::string project_name_from_dir(const std::filesystem::path& dir);

// Q1 裁决（#10）：当前平台能否产出该 target。不支持＝标灰跳过，不报错。
bool target_supported_here(const std::string& target);

// 当前平台令牌（windows|macos|linux）：产物命名与 sign(binary) 脚本分派共用口径。
std::string platform_token();

// 读环境变量（未设/空＝返回空串）。MSVC 走 _dupenv_s 避 C4996（kernel log.cpp 同判例）。
std::string get_env(const char* name);

// Windows 签名凭据是否「配了就该生效」：ATS 三件套齐（优先）或 legacy PFX 在位，
// 判据与 scripts/sign_windows.ps1 的分派同形。跳过签名时据此决定要不要出黄列。
bool windows_sign_credential_present();

// mac 公证 env 路的缺项（`/` 连接的变量名串；空串＝三件套齐）。判据与
// scripts/notarize_macos.sh 的 env 分派同形：缺任一项脚本即不走 env 路，dry-run 不得称「在位」。
std::string macos_notary_missing_env();

// —— 输出侧最小 JSON 字段提取（release 链共用；非通用解析器，只认顶层字符串字段）——
std::string json_string_field(const std::string& text, const std::string& key);

// "key": ["a","b"] 的字符串数组元素（state.json done 段）。
std::vector<std::string> json_array_strings(const std::string& text, const std::string& key);

// jq 表达式按平台加引号（cmd 不认单引号；表达式内不含双引号）。
std::string jq_arg(const std::string& expr);

// 远端 git 探测/推送禁交互（CI 无凭据时快速失败，不挂起等 prompt）。
std::string git_no_prompt_prefix();

std::string read_file_text(const std::filesystem::path& path);

std::vector<std::string> split_nonempty_lines(const std::string& text);

// .gitignore 兜底判定（§5.2 入库防泄漏，不调 git）：file 相对 project 的路径是否被
// project/.gitignore 忽略。规则子集＝注释行、'!' 取反、目录前缀 'dir/'、根锚 '/pat'、
// 段内 '*'（可跨 '/'）、无斜杠模式按 basename 匹配；最后命中者胜出。rule 回显命中行。
bool path_covered_by_ignore_file(const std::filesystem::path& project,
                                 const std::filesystem::path& file, std::string& rule);

}  // namespace fns::cli
