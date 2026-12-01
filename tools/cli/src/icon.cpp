// fns icon：一张源图生成多尺寸 .ico、.icns 与 PNG 集。
#include "icon.h"

#include <algorithm>
#include <cstdint>
#include <cstdio>
#include <filesystem>
#include <fstream>
#include <iterator>
#include <string>
#include <vector>

#include "stb_image.h"
#include "stb_image_write.h"

namespace fns::cli {
namespace {

namespace fs = std::filesystem;

// 输出尺寸：ICO 到 256，ICNS 到 1024，PNG 集取并集。
constexpr int kIcoSizes[] = {16, 24, 32, 48, 64, 128, 256};
constexpr int kIcnsSizes[] = {16, 32, 64, 128, 256, 512, 1024};
constexpr int kPngSizes[] = {16, 32, 48, 64, 128, 256, 512, 1024};

struct Image {
    int width = 0;
    int height = 0;
    std::vector<unsigned char> rgba;
};

// 双线性缩放：源图中心对齐，缩小/放大都走同一路径。
Image resize(const Image& source, int width, int height) {
    Image out;
    out.width = width;
    out.height = height;
    out.rgba.resize(static_cast<std::size_t>(width) * height * 4);
    if (source.width == width && source.height == height) {
        out.rgba = source.rgba;
        return out;
    }

    const auto sample = [&](float x, float y, int channel) -> float {
        x = std::clamp(x, 0.0f, static_cast<float>(source.width - 1));
        y = std::clamp(y, 0.0f, static_cast<float>(source.height - 1));
        const int x0 = static_cast<int>(x);
        const int y0 = static_cast<int>(y);
        const int x1 = std::min(x0 + 1, source.width - 1);
        const int y1 = std::min(y0 + 1, source.height - 1);
        const float fx = x - static_cast<float>(x0);
        const float fy = y - static_cast<float>(y0);
        const auto at = [&](int px, int py) -> float {
            const std::size_t index =
                (static_cast<std::size_t>(py) * source.width + px) * 4 + channel;
            return static_cast<float>(source.rgba[index]);
        };
        const float top = at(x0, y0) * (1.0f - fx) + at(x1, y0) * fx;
        const float bottom = at(x0, y1) * (1.0f - fx) + at(x1, y1) * fx;
        return top * (1.0f - fy) + bottom * fy;
    };

    for (int y = 0; y < height; ++y) {
        for (int x = 0; x < width; ++x) {
            const float sx = (static_cast<float>(x) + 0.5f) * source.width / width - 0.5f;
            const float sy = (static_cast<float>(y) + 0.5f) * source.height / height - 0.5f;
            const std::size_t index = (static_cast<std::size_t>(y) * width + x) * 4;
            for (int channel = 0; channel < 4; ++channel) {
                out.rgba[index + channel] =
                    static_cast<unsigned char>(std::clamp(sample(sx, sy, channel), 0.0f, 255.0f));
            }
        }
    }
    return out;
}

void append_png(void* context, void* data, int size) {
    auto* buffer = static_cast<std::string*>(context);
    buffer->append(static_cast<const char*>(data), static_cast<std::size_t>(size));
}

std::string encode_png(const Image& image) {
    std::string buffer;
    if (stbi_write_png_to_func(append_png, &buffer, image.width, image.height, 4, image.rgba.data(),
                               image.width * 4) == 0) {
        return {};
    }
    return buffer;
}

void append_le16(std::string& out, std::uint16_t value) {
    out.push_back(static_cast<char>(value & 0xFF));
    out.push_back(static_cast<char>((value >> 8) & 0xFF));
}

void append_le32(std::string& out, std::uint32_t value) {
    for (int shift = 0; shift < 32; shift += 8) {
        out.push_back(static_cast<char>((value >> shift) & 0xFF));
    }
}

void append_be32(std::string& out, std::uint32_t value) {
    for (int shift = 24; shift >= 0; shift -= 8) {
        out.push_back(static_cast<char>((value >> shift) & 0xFF));
    }
}

template <std::size_t N>
std::string encode_ico(const Image& source, const int (&sizes)[N]) {
    struct Entry {
        int size = 0;
        std::string png;
    };
    std::vector<Entry> entries;
    entries.reserve(N);
    for (const int size : sizes) {
        entries.push_back(Entry{size, encode_png(resize(source, size, size))});
    }

    std::string out;
    append_le16(out, 0);  // reserved
    append_le16(out, 1);  // type: icon
    append_le16(out, static_cast<std::uint16_t>(entries.size()));

    std::uint32_t offset = 6 + 16 * static_cast<std::uint32_t>(entries.size());
    for (const Entry& entry : entries) {
        out.push_back(static_cast<char>(entry.size >= 256 ? 0 : entry.size));
        out.push_back(static_cast<char>(entry.size >= 256 ? 0 : entry.size));
        out.push_back(0);      // color count
        out.push_back(0);      // reserved
        append_le16(out, 1);   // planes
        append_le16(out, 32);  // bit count
        append_le32(out, static_cast<std::uint32_t>(entry.png.size()));
        append_le32(out, offset);
        offset += static_cast<std::uint32_t>(entry.png.size());
    }
    for (const Entry& entry : entries) {
        out += entry.png;
    }
    return out;
}

std::string icns_type_for(int size) {
    switch (size) {
        case 16:
            return "icp4";
        case 32:
            return "icp5";
        case 64:
            return "icp6";
        case 128:
            return "ic07";
        case 256:
            return "ic08";
        case 512:
            return "ic09";
        case 1024:
            return "ic10";
        default:
            return {};
    }
}

template <std::size_t N>
std::string encode_icns(const Image& source, const int (&sizes)[N]) {
    std::string body;
    for (const int size : sizes) {
        const std::string type = icns_type_for(size);
        const std::string png = encode_png(resize(source, size, size));
        if (type.empty() || png.empty()) {
            continue;
        }
        body += type;
        append_be32(body, static_cast<std::uint32_t>(png.size() + 8));
        body += png;
    }

    std::string out = "icns";
    append_be32(out, static_cast<std::uint32_t>(body.size() + 8));
    out += body;
    return out;
}

bool write_file(const fs::path& path, const std::string& bytes) {
    std::error_code ec;
    fs::create_directories(path.parent_path(), ec);
    std::ofstream out(path, std::ios::binary);
    if (!out) {
        return false;
    }
    out.write(bytes.data(), static_cast<std::streamsize>(bytes.size()));
    return static_cast<bool>(out);
}

}  // namespace

int generate_icons(const fs::path& source, const fs::path& output_dir) {
    int width = 0;
    int height = 0;
    unsigned char* pixels = stbi_load(source.string().c_str(), &width, &height, nullptr, 4);
    if (pixels == nullptr) {
        std::fprintf(stderr, "fns icon: 无法读取源图 %s: %s\n", source.string().c_str(),
                     stbi_failure_reason());
        return 1;
    }
    if (width <= 0 || height <= 0) {
        stbi_image_free(pixels);
        std::fprintf(stderr, "fns icon: 源图尺寸非法\n");
        return 1;
    }

    Image image;
    image.width = width;
    image.height = height;
    image.rgba.assign(pixels, pixels + static_cast<std::size_t>(width) * height * 4);
    stbi_image_free(pixels);

    const std::string ico = encode_ico(image, kIcoSizes);
    const std::string icns = encode_icns(image, kIcnsSizes);
    if (ico.empty() || icns.empty()) {
        std::fprintf(stderr, "fns icon: 编码失败\n");
        return 1;
    }
    if (!write_file(output_dir / "icon.ico", ico) || !write_file(output_dir / "icon.icns", icns)) {
        std::fprintf(stderr, "fns icon: 无法写入 %s\n", output_dir.string().c_str());
        return 1;
    }

    for (const int size : kPngSizes) {
        const std::string png = encode_png(resize(image, size, size));
        if (png.empty() ||
            !write_file(output_dir / "png" / ("icon-" + std::to_string(size) + ".png"), png)) {
            std::fprintf(stderr, "fns icon: 无法写入 %d px PNG\n", size);
            return 1;
        }
    }

    std::printf("fns icon: %s -> %s（ico/icns/png 共 %zu 个尺寸）\n", source.string().c_str(),
                output_dir.string().c_str(), std::size(kPngSizes));
    return 0;
}

}  // namespace fns::cli
