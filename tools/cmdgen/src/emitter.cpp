#include "cmdgen/emitter.h"

#include <algorithm>
#include <cctype>
#include <set>
#include <vector>

#include "cmdgen/type_map.h"

namespace fns::cmdgen {
namespace {

std::string join(const std::vector<std::string>& items, std::string_view separator) {
    std::string out;
    for (std::size_t i = 0; i < items.size(); ++i) {
        if (i != 0) {
            out += separator;
        }
        out += items[i];
    }
    return out;
}

std::string ts_of(const std::string& cpp_type) {
    auto mapped = to_ts_type(cpp_type);
    return mapped ? *mapped : std::string("unknown");
}

bool is_struct_like(const std::string& cpp_type) {
    const std::string base = strip_cv_ref(cpp_type);
    const auto mapped = to_ts_type(base);
    return mapped && *mapped == base;  // 结构体映射为自身名字
}

const StructDecl* find_struct(const Module& module, const std::string& name) {
    for (const StructDecl& s : module.structs) {
        if (s.name == name) {
            return &s;
        }
    }
    return nullptr;
}

// 解包 expected 后的返回基础类型。
std::string return_base(const CommandDecl& decl) {
    std::string base = strip_cv_ref(decl.return_type);
    if (is_expected(base)) {
        base = strip_cv_ref(expected_value_type(base));
    }
    return base;
}

bool starts_with_sv(const std::string& text, std::string_view prefix) {
    return text.rfind(prefix, 0) == 0;
}

// 标量 → JSON 文本表达式；非直接标量返回空串，由容器/结构体分支处理。
std::string scalar_json_expr(const std::string& base, const std::string& acc) {
    if (base == "bool") {
        return "fns::gen::detail::j_bool(" + acc + ")";
    }
    if (base == "std::string" || base == "std::string_view") {
        return "fns::gen::detail::j_text(" + acc + ")";
    }
    if (base == "double" || base == "float") {
        return "fns::gen::detail::j_real(" + acc + ")";
    }
    if (is_narrow_scalar_type(base) || is_64bit_scalar_type(base)) {
        return "fns::gen::detail::j_int(" + acc + ")";
    }
    return {};
}

// 字段访问表达式 → 生成物里的 JSON 文本 C++ 表达式。validator 已保证 base 在支持矩阵内。
std::string json_expr_for(const Module& module, const std::string& base_in,
                          const std::string& acc) {
    const std::string base = strip_cv_ref(base_in);
    const std::string scalar = scalar_json_expr(base, acc);
    if (!scalar.empty()) {
        return scalar;
    }
    if (starts_with_sv(base, "std::vector<")) {
        return "fns::gen::detail::j_array(" + acc +
               ", [](const auto& fns_item) { return " +
               json_expr_for(module, strip_cv_ref(template_inner(base)), "fns_item") + "; })";
    }
    if (starts_with_sv(base, "std::optional<")) {
        return "(" + acc + " ? std::string(" +
               json_expr_for(module, strip_cv_ref(template_inner(base)), "(*" + acc + ")") +
               ") : std::string(\"null\"))";
    }
    if (starts_with_sv(base, "std::map<") || starts_with_sv(base, "std::unordered_map<")) {
        const auto args = split_top_level(template_inner(base));
        return "fns::gen::detail::j_object(" + acc +
               ", [](const auto& fns_key, const auto& fns_val) { "
               "return fns::gen::detail::j_text(fns_key) + \":\" + " +
               json_expr_for(module, strip_cv_ref(args.back()), "fns_val") + "; })";
    }
    // 已声明 struct：to_value 重载按拓扑序先于此出码（validator 校验字段矩阵）。
    return "fns::gen::detail::to_value(" + acc + ").to_json()";
}

// 字段类型直接/间接引用的已声明 struct 名（依赖拓扑用）。
void collect_struct_refs(const Module& module, const std::string& base_in,
                         std::vector<std::string>& out) {
    const std::string base = strip_cv_ref(base_in);
    if (find_struct(module, base)) {
        out.push_back(base);
        return;
    }
    if (starts_with_sv(base, "std::vector<") || starts_with_sv(base, "std::optional<")) {
        collect_struct_refs(module, template_inner(base), out);
        return;
    }
    if (starts_with_sv(base, "std::map<") || starts_with_sv(base, "std::unordered_map<")) {
        const auto args = split_top_level(template_inner(base));
        if (args.size() == 2) {
            collect_struct_refs(module, args[1], out);
        }
    }
}

void topo_visit(const Module& module, const std::string& name, std::set<std::string>& seen,
                std::vector<std::string>& order) {
    if (!seen.insert(name).second) {
        return;
    }
    if (const StructDecl* decl = find_struct(module, name)) {
        for (const Field& field : decl->fields) {
            std::vector<std::string> refs;
            collect_struct_refs(module, field.type, refs);
            for (const std::string& ref : refs) {
                topo_visit(module, ref, seen, order);
            }
        }
    }
    order.push_back(name);
}

constexpr const char* kDetailHelpers = R"HELPER(
namespace detail {

inline std::string j_text(std::string_view s) { return "\"" + ::fns::kernel::json_escape(s) + "\""; }
inline std::string j_bool(bool v) { return v ? "true" : "false"; }
inline std::string j_real(double v) {
    char buf[64];
    const auto r = std::to_chars(buf, buf + sizeof(buf), v);
    if (r.ec != std::errc{}) {
        return "null";
    }
    return std::string(buf, r.ptr);
}
// 64 位整型（含 size_t）出带引号串，与 fns::Value::from 同口径
// （docs/cmdgen-serialization.md §3）。
template <class T>
    requires(std::is_integral_v<T> && !std::is_same_v<T, bool> && sizeof(T) == 8)
inline std::string j_int(T v) {
    return "\"" + std::to_string(v) + "\"";
}
template <class T>
    requires(std::is_integral_v<T> && !std::is_same_v<T, bool> && sizeof(T) < 8)
inline std::string j_int(T v) {
    return std::to_string(v);
}
template <class C, class F>
inline std::string j_array(const C& items, F&& to_item) {
    std::string out = "[";
    bool first = true;
    for (const auto& item : items) {
        if (!first) {
            out += ',';
        }
        first = false;
        out += to_item(item);
    }
    out += ']';
    return out;
}
template <class M, class F>
inline std::string j_object(const M& entries, F&& to_entry) {
    std::string out = "{";
    bool first = true;
    for (const auto& entry : entries) {
        if (!first) {
            out += ',';
        }
        first = false;
        out += to_entry(entry.first, entry.second);
    }
    out += '}';
    return out;
}

)HELPER";

constexpr const char* kDetailTail = "}  // namespace detail\n\n";

// 为"struct 返回值"闭包生成聚合序列化函数（依赖拓扑序），无 struct 返回时返回空串。
std::string build_serializers(const Module& module) {
    std::vector<std::string> order;
    std::set<std::string> seen;
    for (const CommandDecl& decl : module.commands) {
        const std::string base = return_base(decl);
        if (find_struct(module, base)) {
            topo_visit(module, base, seen, order);
        }
    }
    if (order.empty()) {
        return {};
    }
    std::string out = kDetailHelpers;
    for (const std::string& name : order) {
        const StructDecl* decl = find_struct(module, name);
        if (!decl) {
            continue;
        }
        out += "inline fns::Value to_value(const " + name + "& v) {\n";
        out += "    std::string o = \"{\";\n";
        for (std::size_t i = 0; i < decl->fields.size(); ++i) {
            const Field& field = decl->fields[i];
            const std::string expr = json_expr_for(module, field.type, "v." + field.name);
            out += std::string("    o += \"") + (i == 0 ? "" : ",") + "\\\"" + field.name +
                   "\\\":\" + " + expr + ";\n";
        }
        out += "    o += \"}\";\n";
        out += "    auto out_value = fns::Value::parse(o);\n";
        out += "    if (!out_value) {\n";
        out += "        return fns::Value::error({\"聚合序列化失败: " + name + "\"});\n";
        out += "    }\n";
        out += "    return *out_value;\n";
        out += "}\n\n";
    }
    out += kDetailTail;
    return out;
}

}  // namespace

EmitResult Emitter::run() {
    structs_.clear();
    functions_.clear();
    adapters_.clear();
    table_.clear();

    walk(module_, *this);

    EmitResult result;
    const std::string serializers = build_serializers(module_);
    result.registry_cpp.reserve(adapters_.size() + table_.size() + serializers.size() + 1024);
    result.registry_cpp +=
        "// 自动生成，请勿手改\n"
        "#include <cstddef>\n"
        "#include <iterator>\n"
        "#include <string_view>\n"
        "#include <utility>\n"
        "#include \"fns/command_runtime.h\"\n";
    if (!serializers.empty()) {
        // 聚合序列化 helper 依赖（docs/cmdgen-serialization.md §4.4）。
        result.registry_cpp += "#include <charconv>\n#include \"fns/kernel/log.h\"\n";
    }
    if (!source_header_.empty()) {
        result.registry_cpp += "#include \"" + source_header_ + "\"\n";
    }
    result.registry_cpp +=
        "\n"
        "namespace fns::gen {\n\n";
    result.registry_cpp += serializers;
    result.registry_cpp += adapters_;
    result.registry_cpp += "const fns::CommandEntry kCommands[] = {\n";
    result.registry_cpp += table_;
    result.registry_cpp +=
        "};\n"
        "\n"
        "void register_commands(::fns::kernel::CommandRegistry& registry) {\n"
        "    for (const auto& entry : kCommands) {\n"
        "        ::fns::kernel::CommandDescriptor descriptor;\n"
        "        descriptor.name = entry.name;\n"
        "        descriptor.capability = entry.capability;\n"
        "        descriptor.exec_on = entry.exec_on;\n"
        "        descriptor.timeout_ms = entry.timeout_ms;\n"
        "        descriptor.one_way = entry.one_way;\n"
        "        descriptor.sync_ok = entry.sync_ok;\n"
        "        descriptor.interactive = entry.interactive;\n"
        "        descriptor.handler = [fn = entry.fn](std::string_view payload)\n"
        "            -> ::fns::kernel::CommandResult {\n"
        "            auto value = ::fns::Value::parse(payload);\n"
        "            if (!value) {\n"
        "                return std::unexpected(::fns::kernel::Status::InvalidArgument);\n"
        "            }\n"
        "            ::fns::Value result = fn(value->view());\n"
        "            if (result.is_error()) {\n"
        "                // expected<T, Error> 的错误消息作为 detail 进入错误信封，不再丢弃。\n"
        "                return std::unexpected(::fns::kernel::CommandError{\n"
        "                    ::fns::kernel::Status::Failed, result.error_message()});\n"
        "            }\n"
        "            return result.to_json();\n"
        "        };\n"
        "        registry.add(std::move(descriptor));\n"
        "    }\n"
        "}\n"
        "\n"
        "}  // namespace fns::gen\n";

    result.bindings_ts.reserve(structs_.size() + functions_.size() + 96);
    result.bindings_ts += "// 自动生成，请勿手改\n\n";
    result.bindings_ts += "import { invoke } from \"@fenestra-js/client\";\n\n";
    result.bindings_ts += structs_;
    result.bindings_ts += functions_;
    return result;
}

void Emitter::visit_struct(const StructDecl& decl) {
    structs_ += "export interface " + decl.name + " {\n";
    for (const Field& field : decl.fields) {
        structs_ += "  " + field.name;
        if (field.has_default) {
            structs_ += "?";
        }
        structs_ += ": " + ts_of(field.type) + ";\n";
    }
    structs_ += "}\n\n";
}

void Emitter::visit_command(const CommandDecl& decl) {
    std::vector<std::string> ts_params;
    for (const Param& param : decl.params) {
        if (param.is_context) {
            continue;  // 上下文由内核注入，不出现在前端参数里
        }
        ts_params.push_back(param.name + ": " + ts_of(param.type));
    }
    ts_params.push_back("signal?: AbortSignal");

    const std::string ts_return = is_expected(decl.return_type)
                                      ? ts_of(expected_value_type(decl.return_type))
                                      : ts_of(decl.return_type);

    functions_ += "/** @capability ";
    functions_ += decl.attrs.capability.empty() ? ("app." + decl.name) : decl.attrs.capability;
    if (decl.attrs.interactive) {
        functions_ += " · interactive";
    }
    functions_ += " */\nexport function ";
    functions_ += to_camel(decl.name);
    functions_ += "(" + join(ts_params, ", ") + "): Promise<" + ts_return + "> {\n";

    // 函数体直接复用 @fenestra-js/client 的薄封装，参数按名字组成 JSON。
    // signal 透传给 invoke：中止即发 Cancel 帧，交互式命令靠它收尾。
    std::vector<std::string> payload_pairs;
    for (const Param& param : decl.params) {
        if (param.is_context) {
            continue;
        }
        payload_pairs.push_back(param.name + ": " + param.name);
    }
    // 非 C++ string/string_view 返回值：帧文本是 JSON，绑定层显式 parse 兑现
    // Promise<T>。判据不能用 TS 类型——int64 映射 TS string 但必须走 parse
    // 取回带引号串（docs/cmdgen-serialization.md §3，D2 决策：不动帧协议）。
    const std::string ret = return_base(decl);
    const bool auto_parse = ret != "std::string" && ret != "std::string_view";
    functions_ += "  return invoke<string>(\"" + decl.name + "\"";
    if (!payload_pairs.empty()) {
        functions_ += ", { " + join(payload_pairs, ", ") + " }";
    } else {
        functions_ += ", undefined";
    }
    if (auto_parse) {
        functions_ += ", { signal }).then((text) => JSON.parse(text) as " + ts_return + ");\n}\n\n";
    } else {
        functions_ += ", { signal });\n}\n\n";
    }

    // 无参命令不使用 args，maybe_unused 兼容 /W4 -Werror 双平台。
    adapters_ += "static fns::Value fn_" + decl.name +
                 "([[maybe_unused]] fns::Value::View args) {\n";
    bool has_context = false;
    for (const Param& param : decl.params) {
        if (param.is_context) {
            has_context = true;
            break;
        }
    }
    if (has_context) {
        // 具名 const 左值：按值与 const& 两种声明都能接。
        adapters_ += "    const fns::kernel::CommandContext ctx = fns::kernel::current_command_context();\n";
    }

    std::vector<std::string> call_args;
    for (std::size_t i = 0; i < decl.params.size(); ++i) {
        const Param& param = decl.params[i];
        if (param.is_context) {
            call_args.push_back("ctx");
            continue;
        }
        const std::string var = "arg" + std::to_string(i);
        const std::string base = strip_cv_ref(param.type);
        if (is_struct_like(base)) {
            adapters_ += "    auto " + var + " = fns::Codec<" + base + ">::from(args.at(\"" +
                         param.name + "\"));\n";
        } else {
            adapters_ +=
                "    auto " + var + " = args.require<" + base + ">(\"" + param.name + "\");\n";
        }
        call_args.push_back(var);
    }

    const std::string call = "::" + decl.name + "(" + join(call_args, ", ") + ")";
    // struct 返回值走生成端聚合序列化，标量维持 Value::from（64 位由运行时保引号）。
    const bool ret_struct = find_struct(module_, return_base(decl)) != nullptr;
    if (is_expected(decl.return_type)) {
        adapters_ += "    auto result = " + call + ";\n";
        adapters_ += "    if (!result) return fns::Value::error(result.error());\n";
        adapters_ += ret_struct ? "    return fns::gen::detail::to_value(*result);\n"
                                : "    return fns::Value::from(*result);\n";
    } else {
        adapters_ += ret_struct ? "    return fns::gen::detail::to_value(" + call + ");\n"
                                : "    return fns::Value::from(" + call + ");\n";
    }
    adapters_ += "}\n\n";

    const std::string capability =
        decl.attrs.capability.empty() ? ("app." + decl.name) : decl.attrs.capability;
    const std::string exec_on =
        decl.attrs.thread == "worker" ? "fns::ExecOn::Worker" : "fns::ExecOn::Main";
    table_ += "    {\"" + decl.name + "\", fn_" + decl.name + ", \"" + capability + "\", " +
              exec_on + ", " + std::to_string(decl.attrs.timeout_ms) + ", false, " +
              (decl.attrs.sync_ok ? "true" : "false") + ", " +
              (decl.attrs.interactive ? "true" : "false") + "},\n";
}

}  // namespace fns::cmdgen
