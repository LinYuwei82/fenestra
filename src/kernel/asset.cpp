#include "fns/kernel/asset.h"

#include <cstddef>
#include <cstdint>
#include <fstream>
#include <system_error>
#include <utility>

#include "fns/kernel/diagnostic.h"

namespace fns::kernel {
namespace {

// 单个资源读取上限：防止误配置把超大文件整块读进内存。
constexpr std::uintmax_t kMaxAssetBytes = 64u * 1024u * 1024u;

unsigned char ascii_lower(unsigned char c) noexcept {
    return static_cast<unsigned char>(c >= 'A' && c <= 'Z' ? c + ('a' - 'A') : c);
}

// 目录式路径：以 '/' 结尾，或最后一个路径段没有扩展名。
bool is_directory_like(std::string_view path) noexcept {
    if (path.empty()) {
        return false;
    }
    if (path.back() == '/') {
        return true;
    }
    const std::size_t slash = path.find_last_of('/');
    const std::string_view name = path.substr(slash == std::string_view::npos ? 0 : slash + 1);
    return !name.empty() && name.find('.') == std::string_view::npos;
}

bool equals_ignore_case(std::string_view left, std::string_view right) noexcept {
    if (left.size() != right.size()) {
        return false;
    }
    for (std::size_t i = 0; i < left.size(); ++i) {
        if (ascii_lower(static_cast<unsigned char>(left[i])) !=
            ascii_lower(static_cast<unsigned char>(right[i]))) {
            return false;
        }
    }
    return true;
}

int hex_digit(char c) noexcept {
    if (c >= '0' && c <= '9') {
        return c - '0';
    }
    if (c >= 'a' && c <= 'f') {
        return c - 'a' + 10;
    }
    if (c >= 'A' && c <= 'F') {
        return c - 'A' + 10;
    }
    return -1;
}

std::optional<std::string> percent_decode(std::string_view text) {
    std::string out;
    out.reserve(text.size());
    for (std::size_t i = 0; i < text.size(); ++i) {
        if (text[i] != '%') {
            out.push_back(text[i]);
            continue;
        }
        if (i + 2 >= text.size()) {
            return std::nullopt;
        }
        const int high = hex_digit(text[i + 1]);
        const int low = hex_digit(text[i + 2]);
        if (high < 0 || low < 0) {
            return std::nullopt;
        }
        const char decoded = static_cast<char>((high << 4) | low);
        if (decoded == '\0') {
            return std::nullopt;
        }
        out.push_back(decoded);
        i += 2;
    }
    return out;
}

// 逻辑路径归一化：折叠 "." 与重复斜杠，拒绝 ".."、盘符、反斜杠等越界形式。
std::optional<std::string> normalize_logical(std::string_view raw) {
    if (raw.empty() || raw.front() == '/' || raw.front() == '\\') {
        return std::nullopt;
    }
    std::string result;
    std::size_t begin = 0;
    while (begin <= raw.size()) {
        const std::size_t slash = raw.find('/', begin);
        const std::size_t end = slash == std::string_view::npos ? raw.size() : slash;
        const std::string_view segment = raw.substr(begin, end - begin);
        if (segment == ".." || segment.find('\\') != std::string_view::npos ||
            segment.find(':') != std::string_view::npos) {
            return std::nullopt;
        }
        if (!segment.empty() && segment != ".") {
            if (!result.empty()) {
                result.push_back('/');
            }
            result.append(segment);
        }
        if (slash == std::string_view::npos) {
            break;
        }
        begin = slash + 1;
    }
    if (result.empty()) {
        return std::nullopt;
    }
    return result;
}

// 逻辑路径按 UTF-8 解释，避免非 ASCII 文件名在 Windows 上按本地代码页误读。
std::filesystem::path native_path(const std::string& logical) {
    const auto* begin = reinterpret_cast<const char8_t*>(logical.data());
    return std::filesystem::path(std::u8string(begin, begin + logical.size()));
}

class DirectoryAssetProvider final : public AssetProvider {
   public:
    explicit DirectoryAssetProvider(std::filesystem::path root) : root_(std::move(root)) {}

    std::optional<std::string> load(std::string_view path) const override {
        const auto logical = normalize_logical(path);
        if (!logical) {
            return std::nullopt;
        }
        std::filesystem::path full = root_ / native_path(*logical);
        std::error_code ec;
        if (!std::filesystem::is_regular_file(full, ec)) {
            // 目录式 URL 回退到目录下的 index.html。
            full = root_ / native_path(*logical + "/index.html");
            if (!std::filesystem::is_regular_file(full, ec)) {
                return std::nullopt;
            }
        }
        const std::uintmax_t size = std::filesystem::file_size(full, ec);
        if (ec || size > kMaxAssetBytes) {
            return std::nullopt;
        }

        std::ifstream in(full, std::ios::binary);
        if (!in) {
            return std::nullopt;
        }
        std::string content(static_cast<std::size_t>(size), '\0');
        if (!content.empty()) {
            in.read(content.data(), static_cast<std::streamsize>(content.size()));
            if (!in) {
                return std::nullopt;
            }
        }
        return content;
    }

   private:
    std::filesystem::path root_;
};

class MemoryAssetProvider final : public AssetProvider {
   public:
    explicit MemoryAssetProvider(std::map<std::string, std::string> assets) {
        for (auto& [key, value] : assets) {
            const auto normalized = normalize_logical(key);
            if (normalized) {
                assets_.emplace(*normalized, std::move(value));
            }
        }
    }

    std::optional<std::string> load(std::string_view path) const override {
        const auto normalized = normalize_logical(path);
        if (!normalized) {
            return std::nullopt;
        }
        auto found = assets_.find(*normalized);
        if (found == assets_.end()) {
            found = assets_.find(*normalized + "/index.html");
        }
        if (found == assets_.end()) {
            return std::nullopt;
        }
        return found->second;
    }

   private:
    std::map<std::string, std::string> assets_;
};

}  // namespace

std::optional<std::string> asset_path_from_url(std::string_view url) {
    constexpr std::string_view kScheme = "app://";
    if (url.size() <= kScheme.size() ||
        !equals_ignore_case(url.substr(0, kScheme.size()), kScheme)) {
        return std::nullopt;
    }

    // 跳过 authority，只保留路径部分；查询串与片段不参与资源定位。
    const std::string_view rest = url.substr(kScheme.size());
    const std::size_t slash = rest.find('/');
    std::string_view raw_path =
        slash == std::string_view::npos ? std::string_view{} : rest.substr(slash + 1);
    const std::size_t cut = raw_path.find_first_of("?#");
    if (cut != std::string_view::npos) {
        raw_path = raw_path.substr(0, cut);
    }
    if (raw_path.find('\\') != std::string_view::npos) {
        return std::nullopt;
    }

    auto decoded = percent_decode(raw_path);
    if (!decoded) {
        return std::nullopt;
    }
    if (decoded->empty()) {
        return std::string("index.html");
    }
    // 目录式 URL 直接映射到目录下的 index.html，MIME 也会按 html 推断。
    if (decoded->back() == '/') {
        *decoded += "index.html";
    }
    return normalize_logical(*decoded);
}

std::string_view mime_type_for(std::string_view path) {
    // 目录式路径或目录 index 回退一律按 HTML 返回，避免导航被 octet-stream 阻断。
    if (is_directory_like(path)) {
        return "text/html";
    }
    const std::size_t dot = path.find_last_of('.');
    if (dot == std::string_view::npos) {
        return "application/octet-stream";
    }
    const std::string_view extension = path.substr(dot + 1);

    struct Entry {
        std::string_view extension;
        std::string_view mime;
    };
    static constexpr Entry kTypes[] = {
        {"html", "text/html"},      {"htm", "text/html"},        {"js", "text/javascript"},
        {"mjs", "text/javascript"}, {"css", "text/css"},         {"json", "application/json"},
        {"svg", "image/svg+xml"},   {"png", "image/png"},        {"jpg", "image/jpeg"},
        {"jpeg", "image/jpeg"},     {"gif", "image/gif"},        {"webp", "image/webp"},
        {"ico", "image/x-icon"},    {"woff", "font/woff"},       {"woff2", "font/woff2"},
        {"ttf", "font/ttf"},        {"otf", "font/otf"},         {"wasm", "application/wasm"},
        {"txt", "text/plain"},      {"map", "application/json"}, {"xml", "application/xml"},
        {"pdf", "application/pdf"}, {"mp3", "audio/mpeg"},       {"mp4", "video/mp4"},
        {"webm", "video/webm"},
    };
    for (const Entry& entry : kTypes) {
        if (equals_ignore_case(extension, entry.extension)) {
            return entry.mime;
        }
    }
    return "application/octet-stream";
}

std::unique_ptr<AssetProvider> make_directory_asset_provider(std::filesystem::path root) {
    return std::make_unique<DirectoryAssetProvider>(std::move(root));
}

std::unique_ptr<AssetProvider> make_memory_asset_provider(
    std::map<std::string, std::string> assets) {
    return std::make_unique<MemoryAssetProvider>(std::move(assets));
}

std::optional<std::string> load_asset_or_404(const AssetProvider& provider, std::string_view path,
                                             bool& used_404_page, const DiagnosticSink& sink) {
    used_404_page = false;
    if (auto content = provider.load(path)) {
        return content;
    }
    auto page = provider.load("404.html");
    if (!page) {
        Diagnostic::report(sink, "asset.miss", path, "not_found", Diagnostic::asset_miss(path));
        return std::nullopt;
    }
    Diagnostic::report(sink, "asset.miss", path, "fallback_404", Diagnostic::asset_miss(path));
    used_404_page = true;
    return page;
}

}  // namespace fns::kernel
