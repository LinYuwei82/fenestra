#pragma once

#include <string>
#include <vector>

#include "fns/kernel/status.h"

namespace fns::kernel {

// 一次性注册的文件关联描述。
struct FileAssociation {
    // 必须带前导点，如 ".fns"。
    std::string extension;
    // 反域名风格的 ProgID，如 "Fenestra.Document"。
    std::string prog_id;
    std::string description;
    // 打开命令，必须包含 %1 占位符。
    std::string command;
    // 可选图标路径；为空时回退到可执行文件图标。
    std::string icon;
};

// 计划写入的注册表值（Windows 语义；其他平台仅用于展示与测试）。
struct RegistryValue {
    // 相对 HKCU\Software\Classes 的子键路径。
    std::string subkey;
    // 值名；空字符串表示默认值。
    std::string name;
    std::string value;
};

// 注册/注销的执行结果。dry_run 时 applied 恒为 false，仅返回计划。
struct AssociationResult {
    bool applied = false;
    std::vector<RegistryValue> writes;
    std::vector<std::string> removals;
};

// 纯校验：扩展名/ProgID/描述/命令格式。合法返回 Ok。
Status validate_file_association(const FileAssociation& association) noexcept;

// 纯函数：生成将要写入的键值对，不触碰系统状态。
std::vector<RegistryValue> plan_file_association(const FileAssociation& association);

// 纯函数：生成注销时需要删除的相对子键路径。
std::vector<std::string> plan_unregister_file_association(const FileAssociation& association);

// 注册/注销文件关联。dry_run 默认为 true，只生成计划；
// 仅当 dry_run=false 且平台支持时才真正写入系统。非 Windows 平台执行返回 NotSupported。
Result<AssociationResult> register_file_association(const FileAssociation& association,
                                                    bool dry_run = true);
Result<AssociationResult> unregister_file_association(const FileAssociation& association,
                                                      bool dry_run = true);

// 本进程内已声明注册（含 dry_run 计划）的文件关联扩展名清单，带前导点（如 ".md"），
// 去重、按注册先后稳定序。供 Runtime 深链接/文件打开意图识别派生"可打开扩展名"（§10.2）：
// register_file_association 成功登记、unregister_file_association 成功移除会同步更新此清单。
// 单进程单实例作用域——与文件关联的进程生命周期一致。
std::vector<std::string> registered_file_extensions();

}  // namespace fns::kernel
