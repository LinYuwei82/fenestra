#include "fns/kernel/state.h"

#include <fstream>
#include <iterator>
#include <string>
#include <string_view>
#include <system_error>
#include <utility>

#include "json_text.h"

namespace fns::kernel {

StateStore::StateStore(std::filesystem::path file) : file_(std::move(file)) {}

bool StateStore::load() {
    std::ifstream in(file_, std::ios::binary);
    if (!in) {
        return false;
    }
    const std::string text((std::istreambuf_iterator<char>(in)), std::istreambuf_iterator<char>());

    std::size_t pos = 0;
    namespace detail = fns::detail;
    detail::skip_ws(text, pos);
    if (pos >= text.size() || text[pos] != '{') {
        return false;
    }
    ++pos;
    detail::skip_ws(text, pos);

    std::map<std::string, std::string, std::less<>> parsed;
    if (pos < text.size() && text[pos] == '}') {
        ++pos;
    } else {
        while (pos < text.size()) {
            std::string key;
            if (!detail::parse_string(text, pos, key)) {
                return false;
            }
            detail::skip_ws(text, pos);
            if (pos >= text.size() || text[pos] != ':') {
                return false;
            }
            ++pos;
            detail::skip_ws(text, pos);
            // 只接受字符串值；其他类型按非法格式处理。
            if (pos >= text.size() || text[pos] != '"') {
                return false;
            }
            std::string value;
            if (!detail::parse_string(text, pos, value)) {
                return false;
            }
            parsed[key] = std::move(value);

            detail::skip_ws(text, pos);
            if (pos >= text.size()) {
                return false;
            }
            const char separator = text[pos++];
            if (separator == '}') {
                break;
            }
            if (separator != ',') {
                return false;
            }
            detail::skip_ws(text, pos);
        }
    }

    detail::skip_ws(text, pos);
    if (pos != text.size()) {
        return false;
    }
    values_ = std::move(parsed);
    return true;
}

bool StateStore::save() const {
    std::string out = "{";
    bool first = true;
    for (const auto& [key, value] : values_) {
        if (!first) {
            out.push_back(',');
        }
        first = false;
        out.push_back('"');
        out += fns::detail::escape_string(key);
        out += "\":\"";
        out += fns::detail::escape_string(value);
        out.push_back('"');
    }
    out.push_back('}');

    std::error_code ec;
    if (!file_.parent_path().empty()) {
        std::filesystem::create_directories(file_.parent_path(), ec);
    }
    std::filesystem::path temp = file_;
    temp += ".tmp";
    {
        std::ofstream stream(temp, std::ios::binary | std::ios::trunc);
        if (!stream) {
            return false;
        }
        stream << out;
        if (!stream) {
            return false;
        }
    }
    std::filesystem::rename(temp, file_, ec);
    if (ec) {
        // 目标可能存在：先删除再重命名，仍失败则保留错误。
        std::filesystem::remove(file_, ec);
        ec.clear();
        std::filesystem::rename(temp, file_, ec);
    }
    return !ec;
}

std::optional<std::string> StateStore::get(std::string_view key) const {
    const auto it = values_.find(key);
    return it == values_.end() ? std::nullopt : std::optional<std::string>(it->second);
}

void StateStore::set(std::string_view key, std::string_view value) {
    values_[std::string(key)] = std::string(value);
}

void StateStore::erase(std::string_view key) { values_.erase(std::string(key)); }

std::size_t StateStore::size() const noexcept { return values_.size(); }

const std::filesystem::path& StateStore::path() const noexcept { return file_; }

}  // namespace fns::kernel
