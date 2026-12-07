#include "fns/updater_back/channel.h"

#include <cctype>
#include <cstddef>

namespace fns::updater_back {
namespace {

char lower(char c) noexcept {
    return static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
}

bool equals_ignore_case(std::string_view text, std::string_view expected) noexcept {
    if (text.size() != expected.size()) {
        return false;
    }
    for (std::size_t i = 0; i < text.size(); ++i) {
        if (lower(text[i]) != expected[i]) {
            return false;
        }
    }
    return true;
}

}  // namespace

bool parse_channel(std::string_view text, ReleaseChannel& out) noexcept {
    if (equals_ignore_case(text, "stable")) {
        out = ReleaseChannel::Stable;
        return true;
    }
    if (equals_ignore_case(text, "beta")) {
        out = ReleaseChannel::Beta;
        return true;
    }
    return false;
}

}  // namespace fns::updater_back
