#include "cmdgen/generator.h"

#include <filesystem>
#include <fstream>
#include <iostream>
#include <sstream>
#include <string>
#include <system_error>

#include "cmdgen/emitter.h"
#include "cmdgen/parser.h"
#include "cmdgen/validator.h"

namespace fns::cmdgen {
namespace {

bool read_file(const std::filesystem::path& path, std::string& out) {
    std::ifstream in(path, std::ios::binary);
    if (!in) {
        return false;
    }
    std::ostringstream buffer;
    buffer << in.rdbuf();
    out = buffer.str();
    return true;
}

bool write_file(const std::filesystem::path& path, const std::string& content) {
    std::ofstream out(path, std::ios::binary);
    if (!out) {
        return false;
    }
    out << content;
    return static_cast<bool>(out);
}

int check_outputs(const std::filesystem::path& outdir, const std::filesystem::path& bindings_outdir,
                  const EmitResult& result) {
    const auto registry = outdir / "command_registry.gen.cpp";
    const auto bindings = bindings_outdir / "bindings.gen.ts";

    bool up_to_date = true;
    std::string existing;
    if (!read_file(registry, existing) || existing != result.registry_cpp) {
        std::cerr << "fns-gen: drift detected in " << registry.string() << "\n";
        up_to_date = false;
    }
    if (!read_file(bindings, existing) || existing != result.bindings_ts) {
        std::cerr << "fns-gen: drift detected in " << bindings.string() << "\n";
        up_to_date = false;
    }
    if (!up_to_date) {
        std::cerr << "fns-gen: run 'fns gen bindings <input.h> <outdir>' to refresh\n";
        return 1;
    }
    std::cout << "fns-gen: generated files are up to date\n";
    return 0;
}

}  // namespace

int generate(const std::filesystem::path& input, const std::filesystem::path& outdir, bool check,
             const std::filesystem::path& bindings_outdir) {
    const std::filesystem::path bindings_dir = bindings_outdir.empty() ? outdir : bindings_outdir;
    std::string source;
    if (!read_file(input, source)) {
        std::cerr << "fns-gen: cannot open " << input.string() << "\n";
        return 1;
    }

    auto module = parse_module(source);
    if (!module) {
        std::cerr << input.string() << ":" << module.error().offset << ": "
                  << module.error().message << "\n";
        return 1;
    }

    // 生成期先按运行时支持面校验，拒绝的签名不落盘任何产物。
    const auto issues = validate_module(*module);
    if (!issues.empty()) {
        std::cerr << "fns-gen: " << input.string() << ": " << issues.size()
                  << " unsupported type(s), no files generated\n";
        for (const auto& issue : issues) {
            std::cerr << "  " << input.string() << ": " << issue.location << " `"
                      << issue.type << "`: " << issue.message << "\n";
        }
        return 1;
    }

    Emitter emitter(*module, input.filename().generic_string());
    const auto result = emitter.run();

    if (check) {
        return check_outputs(outdir, bindings_dir, result);
    }

    std::error_code ec;
    std::filesystem::create_directories(outdir, ec);
    if (ec) {
        std::cerr << "fns-gen: cannot create " << outdir.string() << ": " << ec.message() << "\n";
        return 1;
    }
    if (bindings_dir != outdir) {
        std::filesystem::create_directories(bindings_dir, ec);
        if (ec) {
            std::cerr << "fns-gen: cannot create " << bindings_dir.string() << ": " << ec.message()
                      << "\n";
            return 1;
        }
    }

    const auto registry_path = outdir / "command_registry.gen.cpp";
    const auto bindings_path = bindings_dir / "bindings.gen.ts";
    if (!write_file(registry_path, result.registry_cpp) ||
        !write_file(bindings_path, result.bindings_ts)) {
        std::cerr << "fns-gen: cannot write output files\n";
        return 1;
    }

    std::cout << "fns-gen: parsed " << module->commands.size() << " command(s), "
              << module->structs.size() << " struct(s)\n";
    std::cout << "  wrote " << registry_path.string() << "\n";
    std::cout << "  wrote " << bindings_path.string() << "\n";
    return 0;
}

}  // namespace fns::cmdgen
