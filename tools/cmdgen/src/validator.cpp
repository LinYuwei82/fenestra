#include "cmdgen/validator.h"

#include <algorithm>
#include <set>
#include <string>
#include <vector>

#include "cmdgen/type_map.h"

namespace fns::cmdgen {
namespace {

bool is_declared_struct(const Module& module, const std::string& base) {
    return std::any_of(module.structs.begin(), module.structs.end(),
                       [&](const StructDecl& s) { return s.name == base; });
}

bool starts_with_std(const std::string& base, std::string_view prefix) {
    return base.rfind(prefix, 0) == 0;
}

// Value::View::require 的 static_assert 白名单，逐字对齐 command_runtime.h。
bool is_supported_param_scalar(const std::string& base) {
    return base == "std::string" || base == "int" || base == "bool" || base == "double";
}

// 32 位内标量、64 位组、平台相关 long：口径收敛在 type_map，与 to_ts_type 同步维护。

const char* kLongFix =
    "宽度随平台变化（Windows 32 位 / Unix 64 位），序列化口径无法统一。修法：改用 "
    "int32_t / int64_t 显式宽度类型。";

bool is_fns_error(const std::string& type) {
    return type == "fns::Error" || type == "::fns::Error";
}

void check_struct_closure(const Module& module, const std::string& name,
                          std::set<std::string>& visiting, std::vector<TypeIssue>& issues);

// 返回值聚合序列化支持矩阵（docs/cmdgen-serialization.md §4.4）。
// 去重原则：不可映射 / long / 未声明引用已由结构体通用循环报告，
// 这里只补通用循环覆盖不到的矩阵违例（TS 可映射但无出码路径、map 键类型）。
void check_field_type(const Module& module, const std::string& base, const std::string& where,
                      std::set<std::string>& visiting, std::vector<TypeIssue>& issues) {
    auto reject = [&](std::string message) {
        issues.push_back(TypeIssue{where, base, std::move(message)});
    };
    if (is_narrow_scalar_type(base) || is_64bit_scalar_type(base)) {
        return;
    }
    if (starts_with_std(base, "std::vector<") || starts_with_std(base, "std::optional<")) {
        check_field_type(module, strip_cv_ref(template_inner(base)), where, visiting, issues);
        return;
    }
    if (starts_with_std(base, "std::map<") || starts_with_std(base, "std::unordered_map<")) {
        const auto args = split_top_level(template_inner(base));
        if (args.size() != 2 || strip_cv_ref(args[0]) != "std::string") {
            reject("map 键仅支持 std::string（JSON object 键口径）。修法：改用 "
                   "std::map<std::string, T>。");
            return;
        }
        check_field_type(module, strip_cv_ref(args[1]), where, visiting, issues);
        return;
    }
    if (is_declared_struct(module, base)) {
        check_struct_closure(module, base, visiting, issues);
        return;
    }
    const auto mapped = to_ts_type(base);
    if (mapped && *mapped != base) {
        // 已映射为 TS 类型但生成端无出码路径（如 span<byte> → Uint8Array）。
        reject("该字段类型无法聚合序列化（TS 映射为 " + *mapped +
               "，生成端无出码路径）。修法：改用 string 自行承载编码，或移出该 struct。");
    }
    // 其余（不可映射 / 未声明标识符）由通用循环负责，避免同一违例双报。
}

void check_struct_closure(const Module& module, const std::string& name,
                          std::set<std::string>& visiting, std::vector<TypeIssue>& issues) {
    if (!visiting.insert(name).second) {
        return;  // 引用环在 C++ 层本就编不过，这里只防诊断递归
    }
    const StructDecl* decl = nullptr;
    for (const StructDecl& s : module.structs) {
        if (s.name == name) {
            decl = &s;
            break;
        }
    }
    if (!decl) {
        return;  // 未声明引用由结构体通用循环报告
    }
    for (const Field& field : decl->fields) {
        check_field_type(module, strip_cv_ref(field.type),
                         "结构体 '" + name + "' 字段 '" + field.name + "'", visiting, issues);
    }
}

// Value::from 重载能接住、且序列化结果与 TS 映射一致（见 command_runtime.cpp）。
bool is_supported_return_scalar(const std::string& base, TypeIssue& out) {
    if (is_narrow_scalar_type(base)) {
        return true;
    }
    if (is_64bit_scalar_type(base)) {
        return true;  // phase 2：带引号 JSON 串 ↔ TS string（docs/cmdgen-serialization.md）
    }
    if (is_platform_long_type(base)) {
        out.message = std::string("long / unsigned long ") + kLongFix;
        return false;
    }
    out.message.clear();
    return false;
}

}  // namespace

std::vector<TypeIssue> validate_module(const Module& module) {
    std::vector<TypeIssue> issues;

    for (const StructDecl& decl : module.structs) {
        for (const Field& field : decl.fields) {
            const std::string base = strip_cv_ref(field.type);
            const auto mapped = to_ts_type(base);
            TypeIssue issue{"结构体 '" + decl.name + "' 字段 '" + field.name + "'", base, {}};
            if (is_platform_long_type(base)) {
                issue.message = std::string("long / unsigned long ") + kLongFix;
                issues.push_back(std::move(issue));
            } else if (!mapped) {
                issue.message = "无法映射为 TypeScript 类型，会生成 unknown。修法：改用 string/number/boolean、数组、Record 或本文件内声明的结构体。";
                issues.push_back(std::move(issue));
            } else if (*mapped == base && !is_declared_struct(module, base)) {
                issue.message = "引用的结构体未在本文件声明，绑定将引用不存在的类型。修法：在本头文件补上 struct 定义。";
                issues.push_back(std::move(issue));
            }
        }
    }

    for (const CommandDecl& decl : module.commands) {
        for (const Param& param : decl.params) {
            const std::string base = strip_cv_ref(param.type);
            if (param.is_context) {
                continue;  // 上下文参数由内核注入，不走 payload 编解码
            }
            if (is_supported_param_scalar(base)) {
                continue;
            }
            if (is_declared_struct(module, base)) {
                continue;  // 走 Codec 路径，要求用户提供 fns::Codec<Struct> 特化
            }
            TypeIssue issue{
                "命令 '" + decl.name + "' 参数 '" + param.name + "'", base,
                "参数只支持 std::string/int/bool/double（Value::View::require 的白名单）和已在本"
                "文件声明的结构体（Codec::from 解码）。修法：改用上述类型；string_view 转 "
                "std::string；64 位返回值方向已支持（phase 2），参数侧 64 位待 require 扩展另行排期。"};
            issues.push_back(std::move(issue));
        }

        std::string return_base = strip_cv_ref(decl.return_type);
        TypeIssue issue{"命令 '" + decl.name + "' 返回值", return_base, {}};
        if (is_expected(return_base)) {
            issue.type = expected_value_type(return_base);
            return_base = strip_cv_ref(issue.type);
            const std::string err = strip_cv_ref(expected_error_type(decl.return_type));
            if (!is_fns_error(err)) {
                issue.message = "std::expected 的错误类型必须是 fns::Error（生成物调用 fns::Value::error）。修法：把错误类型改为 fns::Error。";
                issues.push_back(std::move(issue));
                continue;
            }
        }
        if (return_base == "void") {
            issue.type = "void";
            issue.message = "void 无法经 fns::Value::from 序列化。修法：改为返回 bool 表示成功与否。";
            issues.push_back(std::move(issue));
            continue;
        }
        if (is_supported_return_scalar(return_base, issue)) {
            continue;
        }
        if (is_declared_struct(module, return_base)) {
            // phase 2：生成端聚合序列化，字段支持矩阵递归校验（含 expected<Struct>）。
            std::set<std::string> visiting;
            check_struct_closure(module, return_base, visiting, issues);
            continue;
        }
        if (starts_with_std(return_base, "std::vector<") ||
            starts_with_std(return_base, "std::optional<") ||
            starts_with_std(return_base, "std::map<") ||
            starts_with_std(return_base, "std::unordered_map<")) {
            issue.message = "顶层容器返回值不在 phase 2 范围。修法：包进本文件已声明的 struct 后返回。";
            issues.push_back(std::move(issue));
            continue;
        }
        if (issue.message.empty()) {
            issue.message = "该类型无法安全生成绑定。修法：改为 std::string/bool/整型/double，或返回本文件已声明的 struct（聚合序列化，见 docs/cmdgen-serialization.md）。";
        }
        issues.push_back(std::move(issue));
    }

    return issues;
}

}  // namespace fns::cmdgen
