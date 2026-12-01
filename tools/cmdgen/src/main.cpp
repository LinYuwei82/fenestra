#include <filesystem>
#include <iostream>
#include <string_view>

#include "cmdgen/generator.h"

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
    return fns::cmdgen::generate(input, outdir, check_mode);
}
