// v2 渠道判定回归：解析大小写敏感＋放行矩阵全枚举。
// 「stable 订阅者收到 beta 清单」＝把预发布包推给全部用户，故这条单独钉。
#include <array>
#include <cstdio>
#include <optional>

#include "fns/updater/channel.h"

namespace {

int g_failures = 0;

#define CHECK(cond)                                                              \
    do {                                                                         \
        if (!(cond)) {                                                           \
            std::fprintf(stderr, "FAIL %s:%d: %s\n", __FILE__, __LINE__, #cond); \
            ++g_failures;                                                        \
        }                                                                        \
    } while (false)

using fns::updater::ReleaseChannel;

}  // namespace

int main() {
    // 1) 只认清单产出侧的两种小写写法。
    CHECK(fns::updater::parse_channel("stable") == ReleaseChannel::Stable);
    CHECK(fns::updater::parse_channel("beta") == ReleaseChannel::Beta);
    for (const auto* const bad : {"", "Stable", "STABLE", "Beta", "stable ", " stable",
                                  "latest", "nightly"}) {
        CHECK(!fns::updater::parse_channel(bad).has_value());
    }

    // 2) channel_name 与 parse_channel 互逆（写回游标/日志时不产生第二种拼法）。
    CHECK(fns::updater::channel_name(ReleaseChannel::Stable) == "stable");
    CHECK(fns::updater::channel_name(ReleaseChannel::Beta) == "beta");
    for (const auto channel : {ReleaseChannel::Stable, ReleaseChannel::Beta}) {
        CHECK(fns::updater::parse_channel(fns::updater::channel_name(channel)) == channel);
    }

    // 3) 放行矩阵全枚举：stable 只收 stable，beta 收两者。
    struct Case {
        ReleaseChannel subscribed;
        ReleaseChannel published;
        bool accepts;
    };
    constexpr std::array<Case, 4> cases{
        Case{ReleaseChannel::Stable, ReleaseChannel::Stable, true},
        Case{ReleaseChannel::Stable, ReleaseChannel::Beta, false},
        Case{ReleaseChannel::Beta, ReleaseChannel::Stable, true},
        Case{ReleaseChannel::Beta, ReleaseChannel::Beta, true},
    };
    for (const auto& c : cases) {
        CHECK(fns::updater::channel_accepts(c.subscribed, c.published) == c.accepts);
    }

    std::printf("channel_test: %s\n", g_failures == 0 ? "ALL PASS" : "FAIL");
    return g_failures == 0 ? 0 : 1;
}
