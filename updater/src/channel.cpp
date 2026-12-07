#include "fns/updater/channel.h"

namespace fns::updater {

std::optional<ReleaseChannel> parse_channel(std::string_view text) noexcept {
    if (text == "stable") {
        return ReleaseChannel::Stable;
    }
    if (text == "beta") {
        return ReleaseChannel::Beta;
    }
    return std::nullopt;
}

}  // namespace fns::updater
