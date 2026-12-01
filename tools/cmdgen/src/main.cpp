#include <filesystem>
#include <fstream>
#include <iostream>
#include <sstream>
#include <string>

#include "cmdgen/emitter.h"
#include "cmdgen/parser.h"

int main(int argc, char** argv) {
    if (argc < 2) {
        std::cerr << "usage: fns-gen <input.h> [outdir]\n";
        return 2;
    }

    const std::filesystem::path input = argv[1];
    const std::filesystem::path outdir =
        (argc >= 3) ? std::filesystem::path(argv[2]) : std::filesystem::path(".");

    std::ifstream in(input, std::ios::binary);
    if (!in) {
        std::cerr << "fns-gen: cannot open " << input << "\n";
        return 1;
    }
    std::ostringstream buffer;
    buffer << in.rdbuf();

    auto module = fns::cmdgen::parse_module(buffer.str());
    if (!module) {
        std::cerr << input.string() << ":" << module.error().offset << ": "
                  << module.error().message << "\n";
        return 1;
    }

    fns::cmdgen::Emitter emitter(*module);
    const auto result = emitter.run();

    std::error_code ec;
    std::filesystem::create_directories(outdir, ec);
    if (ec) {
        std::cerr << "fns-gen: cannot create " << outdir << ": " << ec.message() << "\n";
        return 1;
    }

    const auto registry_path = outdir / "command_registry.gen.cpp";
    const auto bindings_path = outdir / "bindings.gen.ts";

    std::ofstream registry(registry_path, std::ios::binary);
    std::ofstream bindings(bindings_path, std::ios::binary);
    if (!registry || !bindings) {
        std::cerr << "fns-gen: cannot write output files\n";
        return 1;
    }
    registry << result.registry_cpp;
    bindings << result.bindings_ts;

    std::cout << "fns-gen: parsed " << module->commands.size() << " command(s), "
              << module->structs.size() << " struct(s)\n";
    std::cout << "  wrote " << registry_path.string() << "\n";
    std::cout << "  wrote " << bindings_path.string() << "\n";
    return 0;
}
