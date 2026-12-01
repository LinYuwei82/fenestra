#include "fns/kernel/i18n.h"

#include <cctype>
#include <fstream>
#include <string>
#include <string_view>
#include <utility>

namespace fns::kernel {
namespace {

std::string_view trim(std::string_view text) {
    std::size_t begin = 0;
    while (begin < text.size() && std::isspace(static_cast<unsigned char>(text[begin])) != 0) {
        ++begin;
    }
    std::size_t end = text.size();
    while (end > begin && std::isspace(static_cast<unsigned char>(text[end - 1])) != 0) {
        --end;
    }
    return text.substr(begin, end - begin);
}

}  // namespace

void Translator::add_messages(std::string_view locale,
                              std::map<std::string, std::string> messages) {
    auto& bucket = locales_[std::string(locale)];
    for (auto& [key, value] : messages) {
        bucket[key] = std::move(value);
    }
}

bool Translator::load_file(std::string_view locale, const std::filesystem::path& path) {
    std::ifstream in(path, std::ios::binary);
    if (!in) {
        return false;
    }
    std::map<std::string, std::string> messages;
    std::string line;
    while (std::getline(in, line)) {
        const std::string_view view = trim(line);
        if (view.empty() || view.front() == '#') {
            continue;
        }
        const std::size_t equals = view.find('=');
        if (equals == std::string_view::npos) {
            continue;
        }
        const std::string_view key = trim(view.substr(0, equals));
        if (key.empty()) {
            continue;
        }
        messages[std::string(key)] = std::string(trim(view.substr(equals + 1)));
    }
    add_messages(locale, std::move(messages));
    return true;
}

void Translator::set_locale(std::string_view locale) { locale_ = std::string(locale); }

void Translator::set_fallback(std::string_view fallback) { fallback_ = std::string(fallback); }

std::string_view Translator::locale() const noexcept { return locale_; }

std::string_view Translator::fallback() const noexcept { return fallback_; }

std::string Translator::tr(std::string_view key) const {
    const auto current = locales_.find(locale_);
    if (current != locales_.end()) {
        const auto message = current->second.find(key);
        if (message != current->second.end()) {
            return message->second;
        }
    }
    const auto fallback = locales_.find(fallback_);
    if (fallback != locales_.end()) {
        const auto message = fallback->second.find(key);
        if (message != fallback->second.end()) {
            return message->second;
        }
    }
    return std::string(key);
}

std::size_t Translator::message_count(std::string_view locale) const {
    const auto bucket = locales_.find(std::string(locale));
    return bucket == locales_.end() ? 0 : bucket->second.size();
}

}  // namespace fns::kernel
