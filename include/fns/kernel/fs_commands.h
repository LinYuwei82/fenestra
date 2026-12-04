#pragma once

#include <cstdint>
#include <filesystem>
#include <memory>
#include <vector>

#include "fns/kernel/command.h"
#include "fns/kernel/fs_scope.h"

namespace fns::kernel {

// 内置文件系统命令集：fs.read / fs.write / fs.write_atomic / fs.stat / fs.list，
// 供应用注册进命令网关。
//
// 能力策略对接：五个命令的 capability 分别为同名 "fs.read" / "fs.write" /
// "fs.write_atomic" / "fs.stat" / "fs.list"，网关按 CapabilityPolicy 校验
// （默认拒绝）；需在 Fenestra.toml 的 [permissions] allow 显式授予，或运行时
// 调用 security().allow()。
//
// 路径边界：所有路径都解析进 FsOptions::roots 白名单——相对路径按第一个根
// 解析，绝对路径与解析后的真实位置（含符号链接展开）必须落在某个根内，
// 越界返回 Forbidden。roots 为空时命令一律拒绝（fail-closed）。
// 例外：配置了 FsOptions::temporary_scope 时，roots 未命中的路径若被用户经
// 文件对话框显式选中过（登记在表中，见 FsTemporaryScope）则放行——精确路径
// 匹配，不连带放行所在目录；仅本进程有效，重启后恢复拒绝。
//
// payload/result 均为 JSON：
//   fs.read        {"path": "..."}                 → {"path","size","mtime","content"}
//                                                     （mtime 为 Unix 毫秒，与 fs.stat 同源，
//                                                     作为写侧守卫基线）
//   fs.write       {"path", "content"[, 守卫字段]} → {"path","size"}（就地截断覆盖）
//   fs.write_atomic{"path", "content"[, 守卫字段]}  → {"path","size"}（临时文件 + rename）
//   fs.stat        {"path": "..."}                 → {"path","exists","type","size","mtime"}
//                                                     （type: file/dir/other/none；mtime 为 Unix
//                                                     毫秒）
//   fs.list        {"path": "..."}                 → {"path","entries":[{"name","type","size"}]}
// fs.stat 只做单路径查询：payload 出现 path 之外的字段即拒绝，不具备目录枚举权。
// 守卫字段（可选，见 docs/fs-write-guard.md）：if_exists "overwrite"|"fail"、
// expect_mtime / expect_size（非负 JSON 整数基线）。任一带出即激活，同带按 AND；
// 不满足回 conflict（未写入），字段值非法回 invalid_argument。不带守卫字段＝
// 无条件覆盖，行为与既有版本逐字节一致。守卫是乐观并发检查，不是锁。
struct FsOptions {
    // 允许访问的根目录白名单（注册时 canonical 化）。空列表 = 全部拒绝。
    std::vector<std::filesystem::path> roots;
    // 对话框逐文件临时放行表（可空）。Runtime 经 fs_temporary_scope() 持有
    // 进程级实例，对话框确认选中路径后登记；roots 未命中时按精确路径查表。
    std::shared_ptr<FsTemporaryScope> temporary_scope = nullptr;
    // 单次读写字节上限：读超限返回 invalid_argument，写超限拒绝写入。
    std::uintmax_t max_read_bytes = 10 * 1024 * 1024;
    std::uintmax_t max_write_bytes = 10 * 1024 * 1024;
    // fs.list 单次返回的条目数上限，超出截断（不递归）。
    std::size_t max_list_entries = 10000;
};

// 依次注册 fs.read / fs.write / fs.write_atomic / fs.stat / fs.list；
// 返回注册成功的数量（registry 中同名已存在时该条跳过，其余照常注册）。
int register_fs_commands(CommandRegistry& registry, const FsOptions& options = {});

}  // namespace fns::kernel
