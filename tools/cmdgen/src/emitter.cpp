#include "cmdgen/emitter.h"

#include <cctype>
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

}  // namespace

EmitResult Emitter::run() {
    structs_.clear();
    functions_.clear();
    adapters_.clear();
    table_.clear();

    walk(module_, *this);

    EmitResult result;
    result.registry_cpp.reserve(adapters_.size() + table_.size() + 1024);
    result.registry_cpp +=
        "// 自动生成，请勿手改\n"
        "#include <cstddef>\n"
        "#include <iterator>\n"
        "#include <string_view>\n"
        "#include <utility>\n"
        "#include \"fns/command_runtime.h\"\n";
    if (!source_header_.empty()) {
        result.registry_cpp += "#include \"" + source_header_ + "\"\n";
    }
    result.registry_cpp +=
        "\n"
        "namespace fns::gen {\n\n";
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
    functions_ += "  return invoke<" + ts_return + ">(\"" + decl.name + "\"";
    if (!payload_pairs.empty()) {
        functions_ += ", { " + join(payload_pairs, ", ") + " }";
    } else {
        functions_ += ", undefined";
    }
    functions_ += ", { signal });\n}\n\n";

    adapters_ += "static fns::Value fn_" + decl.name + "(fns::Value::View args) {\n";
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
    if (is_expected(decl.return_type)) {
        adapters_ += "    auto result = " + call + ";\n";
        adapters_ += "    if (!result) return fns::Value::error(result.error());\n";
        adapters_ += "    return fns::Value::from(*result);\n";
    } else {
        adapters_ += "    return fns::Value::from(" + call + ");\n";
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
