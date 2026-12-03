#include "cmdgen/validator.h"

#include <algorithm>

#include "cmdgen/type_map.h"

namespace fns::cmdgen {
namespace {

bool is_declared_struct(const Module& module, const std::string& base) {
    return std::any_of(module.structs.begin(), module.structs.end(),
                       [&](const StructDecl& s) { return s.name == base; });
}

// Value::View::require 的 static_assert 白名单，逐字对齐 command_runtime.h。
bool is_supported_param_scalar(const std::string& base) {
    return base == "std::string" || base == "int" || base == "bool" || base == "double";
}

// Value::from 重载能接住、且序列化结果与 TS 映射一致（见 command_runtime.cpp）。
bool is_supported_return_scalar(const std::string& base, TypeIssue& out) {
    if (base == "std::string" || base == "std::string_view" || base == "bool" ||
        base == "double" || base == "float") {
        return true;
    }
    if (base == "int" || base == "long" || base == "short" || base == "std::size_t" || base == "int32_t" || base == "std::int32_t" ||
        base == "uint32_t" || base == "std::uint32_t" || base == "std::uint8_t" ||
        base == "uint8_t" || base == "int16_t" || base == "std::int16_t" ||
        base == "uint16_t" || base == "std::uint16_t") {
        return true;  // from 走整型模板，to_json 输出 JSON number，与 TS number 一致
    }
    if (base == "int64_t" || base == "std::int64_t" || base == "uint64_t" ||
        base == "std::uint64_t" || base == "long long" || base == "unsigned long long") {
        out.message =
            "运行时按 JSON number 序列化，绑定却声明 string，返回值会类型撒谎。修法：改为返回 "
            "std::string 由命令自行格式化（64 位序列化策略待 phase 2 定论）。";
        return false;
    }
    out.message = "fns::Value::from 只支持 string/bool/整型/double。修法：改为返回 std::string（如 JSON 文本），前端同步解析。";
    return false;
}

bool is_fns_error(const std::string& type) {
    return type == "fns::Error" || type == "::fns::Error";
}

}  // namespace

std::vector<TypeIssue> validate_module(const Module& module) {
    std::vector<TypeIssue> issues;

    for (const StructDecl& decl : module.structs) {
        for (const Field& field : decl.fields) {
            const std::string base = strip_cv_ref(field.type);
            const auto mapped = to_ts_type(base);
            TypeIssue issue{"结构体 '" + decl.name + "' 字段 '" + field.name + "'", base, {}};
            if (!mapped) {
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
                "参数只支持 std::string/int/bool/double（Value::View::require 的白名单）和已在本文件声明的结构体。修法：改用上述类型；64 位整数或 string_view 请转成 std::string。"};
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
        if (to_ts_type(return_base) && *to_ts_type(return_base) == return_base) {
            issue.message =
                "结构体返回值暂不支持（生成物无法为返回值调用 Codec）。修法：改为返回 std::string（JSON 文本），前端 JSON.parse；结构体返回值支持属 phase 2（见 issue #4）。";
        }
        if (issue.message.empty()) {
            issue.message = "该类型无法安全生成绑定。修法：改为 std::string/bool/整型/double。";
        }
        issues.push_back(std::move(issue));
    }

    return issues;
}

}  // namespace fns::cmdgen
