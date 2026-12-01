// 图标生成：从示例源图产出 ico/icns/png 集并校验文件头。
#include <cstdint>
#include <cstdio>
#include <filesystem>
#include <fstream>
#include <string>
#include <vector>

#include "icon.h"

namespace {

int g_failures = 0;

#define CHECK(cond)                                                              \
    do {                                                                         \
        if (!(cond)) {                                                           \
            std::fprintf(stderr, "FAIL %s:%d: %s\n", __FILE__, __LINE__, #cond); \
            ++g_failures;                                                        \
        }                                                                        \
    } while (false)

std::vector<unsigned char> read_bytes(const std::filesystem::path& path) {
    std::ifstream in(path, std::ios::binary);
    if (!in) {
        return {};
    }
    return std::vector<unsigned char>((std::istreambuf_iterator<char>(in)),
                                      std::istreambuf_iterator<char>());
}

std::uint16_t le16(const std::vector<unsigned char>& data, std::size_t offset) {
    return static_cast<std::uint16_t>(data[offset] | (data[offset + 1] << 8));
}

std::uint32_t be32(const std::vector<unsigned char>& data, std::size_t offset) {
    return (static_cast<std::uint32_t>(data[offset]) << 24) |
           (static_cast<std::uint32_t>(data[offset + 1]) << 16) |
           (static_cast<std::uint32_t>(data[offset + 2]) << 8) |
           static_cast<std::uint32_t>(data[offset + 3]);
}

}  // namespace

int main(int argc, char** argv) {
    namespace fs = std::filesystem;
    if (argc < 2) {
        std::fprintf(stderr, "usage: icon_test <source.png> [outdir]\n");
        return 2;
    }
    const fs::path source = argv[1];
    const fs::path outdir = argc >= 3 ? fs::path(argv[2]) : fs::temp_directory_path() / "fns-icon";
    std::error_code ec;
    fs::remove_all(outdir, ec);

    CHECK(fns::cli::generate_icons(source, outdir) == 0);

    const auto ico = read_bytes(outdir / "icon.ico");
    CHECK(ico.size() > 6);
    CHECK(ico.size() > 2 && le16(ico, 0) == 0);
    CHECK(ico.size() > 4 && le16(ico, 2) == 1);
    CHECK(ico.size() > 6 && le16(ico, 4) == 7);

    const auto icns = read_bytes(outdir / "icon.icns");
    CHECK(icns.size() > 8);
    CHECK(icns.size() > 4 && std::string(icns.begin(), icns.begin() + 4) == "icns");
    CHECK(icns.size() > 8 && be32(icns, 4) == icns.size());

    for (const char* name : {"icon-16.png", "icon-32.png", "icon-256.png", "icon-1024.png"}) {
        const auto png = read_bytes(outdir / "png" / name);
        CHECK(png.size() > 8);
        CHECK(png.size() > 4 && png[0] == 0x89 && png[1] == 'P' && png[2] == 'N' && png[3] == 'G');
    }

    CHECK(fns::cli::generate_icons(outdir / "missing.png", outdir / "bad") != 0);

    if (g_failures == 0) {
        std::printf("icon_test: ALL PASS\n");
        return 0;
    }
    std::fprintf(stderr, "icon_test: %d failure(s)\n", g_failures);
    return 1;
}
