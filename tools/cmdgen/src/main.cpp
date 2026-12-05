#include <filesystem>
#include <iostream>
#include <string_view>
#include <vector>

#include "cmdgen/generator.h"

int main(int argc, char** argv) {
    bool check_mode = false;
    std::filesystem::path ts_out;
    std::vector<std::string_view> positional;
    for (int i = 1; i < argc; ++i) {
        const std::string_view arg = argv[i];
        if (arg == "--check") {
            check_mode = true;
        } else if (arg == "--ts-out") {
            if (i + 1 >= argc) {
                std::cerr << "fns-gen: --ts-out 需要一个目录参数\n";
                return 2;
            }
            ts_out = argv[++i];
        } else {
            positional.emplace_back(arg);
        }
    }
    if (positional.empty()) {
        std::cerr << "usage: fns-gen [--check] <input.h> [outdir] [--ts-out <dir>]\n";
        return 2;
    }

    const std::filesystem::path input(positional[0]);
    std::filesystem::path outdir = "generated";
    if (positional.size() > 1) {
        outdir = std::filesystem::path(positional[1]);
    }
    return fns::cmdgen::generate(input, outdir, check_mode, ts_out);
}
