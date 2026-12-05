// seed 语料回放入口：不带 sanitizer，任意编译器可构建，注册为 ctest
// fuzz_seed_replay，把「crash corpus 固化为回归用例」做成三平台常开门禁。
// 用法：fns_frame_fuzz_replay <seeds-dir>
#include <algorithm>
#include <cstdint>
#include <cstdio>
#include <filesystem>
#include <fstream>
#include <iterator>
#include <string>
#include <vector>

#include "fuzz_harness.h"

namespace {

int fail(const char* message) {
    std::fprintf(stderr, "fuzz_replay: %s\n", message);
    return 2;
}

}  // namespace

int main(int argc, char** argv) {
    if (argc != 2) {
        return fail("usage: fns_frame_fuzz_replay <seeds-dir>");
    }
    const std::filesystem::path seeds_dir(argv[1]);
    std::error_code ec;
    if (!std::filesystem::is_directory(seeds_dir, ec)) {
        return fail("seeds directory not found");
    }

    std::vector<std::filesystem::path> seeds;
    for (const auto& entry : std::filesystem::directory_iterator(seeds_dir, ec)) {
        if (entry.is_regular_file()) {
            seeds.push_back(entry.path());
        }
    }
    std::sort(seeds.begin(), seeds.end());
    if (seeds.empty()) {
        return fail("no seed files");
    }

    int failures = 0;
    for (const auto& seed : seeds) {
        std::ifstream input(seed, std::ios::binary);
        std::vector<std::uint8_t> data((std::istreambuf_iterator<char>(input)),
                                       std::istreambuf_iterator<char>());
        if (!input && !input.eof()) {
            std::fprintf(stderr, "fuzz_replay: cannot read %s\n", seed.string().c_str());
            ++failures;
            continue;
        }
        const std::uint32_t mask = fns::fuzz::run_once(data.data(), data.size());
        if (mask != 0) {
            std::fprintf(stderr, "fuzz_replay: %s violated invariants mask=0x%x\n",
                         seed.filename().string().c_str(), mask);
            ++failures;
        }
    }

    if (failures != 0) {
        std::fprintf(stderr, "fuzz_seed_replay: %d/%zu seed(s) failed\n", failures, seeds.size());
        return 1;
    }
    std::printf("fuzz_seed_replay: %zu seed(s) OK\n", seeds.size());
    return 0;
}
