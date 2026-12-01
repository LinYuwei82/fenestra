#include "templates_common.h"

#include <fstream>
#include <system_error>

namespace fns::cli::detail {
namespace {

constexpr std::string_view kNameToken = "@NAME@";
constexpr std::string_view kSlugToken = "@SLUG@";

}  // namespace

std::string replace_all(std::string_view text, std::string_view token, std::string_view value) {
    std::string out;
    out.reserve(text.size() + value.size());
    std::size_t pos = 0;
    while (pos < text.size()) {
        const std::size_t found = text.find(token, pos);
        if (found == std::string_view::npos) {
            out.append(text.substr(pos));
            break;
        }
        out.append(text.substr(pos, found - pos));
        out.append(value);
        pos = found + token.size();
    }
    return out;
}

std::string slugify(std::string_view name) {
    std::string slug;
    slug.reserve(name.size());
    for (const char c : name) {
        if ((c >= 'a' && c <= 'z') || (c >= '0' && c <= '9') || c == '-' || c == '_') {
            slug.push_back(c);
        } else if (c >= 'A' && c <= 'Z') {
            slug.push_back(static_cast<char>(c - 'A' + 'a'));
        } else {
            slug.push_back('-');
        }
    }
    if (slug.empty()) {
        slug = "my-fenestra";
    }
    return slug;
}

bool write_text(const std::filesystem::path& path, std::string_view content) {
    std::error_code code;
    std::filesystem::create_directories(path.parent_path(), code);
    std::ofstream out(path, std::ios::binary);
    if (!out) {
        return false;
    }
    out << content;
    return static_cast<bool>(out);
}

bool write_files(const std::vector<TemplateFile>& files, const std::filesystem::path& frontend,
                 const std::string& app_name) {
    const std::string slug = slugify(app_name);
    for (const TemplateFile& file : files) {
        const std::string content =
            replace_all(replace_all(file.content, kNameToken, app_name), kSlugToken, slug);
        if (!write_text(frontend / file.path, content)) {
            return false;
        }
    }
    return true;
}

}  // namespace fns::cli::detail
