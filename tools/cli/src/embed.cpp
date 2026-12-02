#include "embed.h"

#include <algorithm>
#include <filesystem>
#include <fstream>
#include <iostream>
#include <sstream>
#include <string>
#include <string_view>
#include <vector>

#if defined(FENESTRA_HAS_ZSTD)
#include <zstd.h>
#endif

#include "cli_common.h"

namespace fns::cli {
namespace {

namespace fs = std::filesystem;

// 默认压缩内嵌资源；--no-compress 可关闭（未链接 zstd 时自动退化为原样存储）。
bool g_compress_assets = true;

struct FileEntry {
    std::string logical;
    std::string bytes;
};

bool read_binary(const fs::path& path, std::string& out) {
    std::ifstream in(path, std::ios::binary);
    if (!in) {
        return false;
    }
    std::ostringstream buffer;
    buffer << in.rdbuf();
    out = buffer.str();
    return true;
}

bool write_text(const fs::path& path, std::string_view content) {
    std::error_code ec;
    fs::create_directories(path.parent_path(), ec);
    std::ofstream out(path, std::ios::binary);
    if (!out) {
        return false;
    }
    out << content;
    return static_cast<bool>(out);
}

// 递归收集前端目录下的普通文件，按逻辑路径排序，保证生成结果稳定。
std::vector<FileEntry> collect_assets(const fs::path& root) {
    std::vector<FileEntry> entries;
    std::error_code ec;
    if (!fs::is_directory(root, ec)) {
        return entries;
    }
    for (const auto& item : fs::recursive_directory_iterator(root, ec)) {
        if (!item.is_regular_file(ec)) {
            continue;
        }
        const fs::path relative = fs::relative(item.path(), root, ec);
        if (ec) {
            continue;
        }
        std::string bytes;
        if (!read_binary(item.path(), bytes)) {
            continue;
        }
        entries.push_back(FileEntry{relative.generic_string(), std::move(bytes)});
    }
    std::sort(entries.begin(), entries.end(), [](const FileEntry& left, const FileEntry& right) {
        return left.logical < right.logical;
    });
    return entries;
}

// C 字符串字面量转义：路径中的反斜杠与引号需转义。
std::string escape_cpp(std::string_view text) {
    std::string out;
    out.reserve(text.size());
    for (const char c : text) {
        if (c == '\\' || c == '"') {
            out.push_back('\\');
        }
        out.push_back(c);
    }
    return out;
}

// 单个资源的存储视图：压缩成功时保存压缩字节，否则原样保存。
struct StoredAsset {
    const FileEntry* entry = nullptr;
    std::string bytes;  // 实际写入生成代码的字节
    bool compressed = false;
};

std::string compress_zstd(std::string_view input) {
#if defined(FENESTRA_HAS_ZSTD)
    std::string out(ZSTD_compressBound(input.size()), '\0');
    ZSTD_CCtx* context = ZSTD_createCCtx();
    if (context == nullptr) {
        return {};
    }
    // 写入校验和，运行时解压可发现损坏数据而不是返回错误内容。
    ZSTD_CCtx_setParameter(context, ZSTD_c_checksumFlag, 1);
    const std::size_t written =
        ZSTD_compress2(context, out.data(), out.size(), input.data(), input.size());
    ZSTD_freeCCtx(context);
    if (ZSTD_isError(written)) {
        return {};
    }
    out.resize(written);
    return out;
#else
    (void)input;
    return {};
#endif
}

StoredAsset store_asset(const FileEntry& entry) {
    if (g_compress_assets && !entry.bytes.empty()) {
        std::string packed = compress_zstd(entry.bytes);
        // 压缩后反而更大时保留原样，避免小文件膨胀。
        if (!packed.empty() && packed.size() < entry.bytes.size()) {
            return StoredAsset{&entry, std::move(packed), true};
        }
    }
    return StoredAsset{&entry, entry.bytes, false};
}

std::string generate_embedded_source(const std::vector<FileEntry>& entries) {
    std::vector<StoredAsset> stored;
    stored.reserve(entries.size());
    std::size_t compressed_count = 0;
    for (const FileEntry& entry : entries) {
        stored.push_back(store_asset(entry));
        if (stored.back().compressed) {
            ++compressed_count;
        }
    }

    std::ostringstream out;
    out << "// 自动生成，请勿手改；清单记录每个资源的原始大小与压缩方式。\n"
           "#include <cstddef>\n"
           "#include <iterator>\n"
           "#include <memory>\n"
           "#include <vector>\n"
           "#include \"fns/kernel/asset_bundle.h\"\n\n"
           "namespace fns::gen {\n"
           "namespace {\n\n";

    static constexpr char kHex[] = "0123456789abcdef";
    for (std::size_t index = 0; index < stored.size(); ++index) {
        const StoredAsset& asset = stored[index];
        out << "const unsigned char kFile" << index << "[] = {";
        if (asset.bytes.empty()) {
            out << "0x00";
        } else {
            for (std::size_t i = 0; i < asset.bytes.size(); ++i) {
                if (i % 16 == 0) {
                    out << "\n    ";
                }
                const auto byte = static_cast<unsigned char>(asset.bytes[i]);
                out << "0x" << kHex[byte >> 4] << kHex[byte & 0x0F] << ",";
            }
            out << "\n";
        }
        out << "};\n";
        out << "constexpr std::size_t kFile" << index << "Stored = " << asset.bytes.size() << ";\n";
        out << "constexpr std::size_t kFile" << index << "Original = " << asset.entry->bytes.size()
            << ";\n\n";
    }

    out << "const ::fns::kernel::AssetEntry kManifest[] = {\n";
    for (std::size_t index = 0; index < stored.size(); ++index) {
        const StoredAsset& asset = stored[index];
        out << "    {\"" << escape_cpp(asset.entry->logical) << "\", kFile" << index << ", kFile"
            << index << "Stored, kFile" << index
            << "Original, ::fns::kernel::AssetCompression::" << (asset.compressed ? "Zstd" : "None")
            << "},\n";
    }
    out << "};\n\n";
    // 跨机器构建 fail-fast：清单含 zstd 条目而目标构建未启用 zstd 时，运行时
    // 所有资产会静默 404（mdpad H255 狗粮实测）。编译期直接报错并给出两条出路。
    if (compressed_count > 0) {
        out << "#if !defined(FENESTRA_HAS_ZSTD)\n"
               "#error \"嵌入资产含 zstd 压缩条目，但本构建未启用 zstd（运行时会全部 404）。"
               "重新生成请用 fns build --no-compress，或为目标构建环境安装 zstd。\"\n"
               "#endif\n\n";
    }
    out << "}  // namespace\n\n"
           "std::unique_ptr<::fns::kernel::AssetProvider> make_embedded_assets() {\n"
           "    return ::fns::kernel::make_asset_bundle(\n"
           "        std::vector<::fns::kernel::AssetEntry>(std::begin(kManifest), "
           "std::end(kManifest)));\n"
           "}\n\n"
           "}  // namespace fns::gen\n";
    std::cout << "fns: manifest: " << compressed_count << " zstd / "
              << (entries.size() - compressed_count) << " raw\n";
    return out.str();
}

}  // namespace

void set_compress_assets(bool enabled) { g_compress_assets = enabled; }

int command_embed(const fs::path& frontend, const fs::path& output) {
    const auto entries = collect_assets(frontend);
    if (entries.empty()) {
        fail("no assets found in " + frontend.string());
        return 1;
    }
    if (!write_text(output, generate_embedded_source(entries))) {
        fail("cannot write " + output.string());
        return 1;
    }
    std::cout << "fns: embedded " << entries.size() << " asset(s) into " << output.string() << "\n";
    return 0;
}

}  // namespace fns::cli
