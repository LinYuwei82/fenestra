#include <filesystem>
#include <fstream>
#include <iostream>
#include <sstream>
#include <string>
#include <string_view>

#include "cmdgen/emitter.h"
#include "cmdgen/parser.h"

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

int check_outputs(const std::filesystem::path& outdir,
                  const fns::cmdgen::EmitResult& result) {
    const auto registry = outdir / "command_registry.gen.cpp";
    const auto bindings = outdir / "bindings.gen.ts";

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
        std::cerr << "fns-gen: run 'fns-gen " << "examples/commands.h generated' to refresh\n";
        return 1;
    }
    std::cout << "fns-gen: generated files are up to date\n";
    return 0;
}

}  // namespace

int main(int argc, char** argv) {
    bool check_mode = false;
    int arg_index = 1;
    if (argc > 1 && std::string_view(argv[1]) == "--check") {
        check_mode = true;
        arg_index = 2;
    }
    if (argc <= arg_index) {
        std::cerr << "usage: fns-gen [--check] <input.h> [outdir]\n";
        return 2;
    }

    const std::filesystem::path input = argv[arg_index];
    const std::filesystem::path outdir = (argc > arg_index + 1)
                                             ? std::filesystem::path(argv[arg_index + 1])
                                             : std::filesystem::path("generated");

    std::string source;
    if (!read_file(input, source)) {
        std::cerr << "fns-gen: cannot open " << input.string() << "\n";
        return 1;
    }

    auto module = fns::cmdgen::parse_module(source);
    if (!module) {
        std::cerr << input.string() << ":" << module.error().offset << ": "
                  << module.error().message << "\n";
        return 1;
    }

    fns::cmdgen::Emitter emitter(*module);
    const auto result = emitter.run();

    if (check_mode) {
        return check_outputs(outdir, result);
    }

    std::error_code ec;
    std::filesystem::create_directories(outdir, ec);
    if (ec) {
        std::cerr << "fns-gen: cannot create " << outdir.string() << ": " << ec.message()
                  << "\n";
        return 1;
    }

    const auto registry_path = outdir / "command_registry.gen.cpp";
    const auto bindings_path = outdir / "bindings.gen.ts";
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
