// logind SessionRemoved 回归：真实签名是 (s session_id, o object_path)，
// 且只允许匹配本进程 GetSessionByPID 得到的 object path。
#include <gio/gio.h>

#include <cstdio>
#include <string>

#include "src/platform/linux/x11_session.h"

namespace {

int failures = 0;

void expect(bool condition, const char* message) {
    if (!condition) {
        ++failures;
        std::fprintf(stderr, "FAIL: %s\n", message);
    }
}

GVariant* removed(const char* id, const char* path) { return g_variant_new("(so)", id, path); }

}  // namespace

int main() {
    using fns::kernel::gtk_detail::parse_session_removed;
    const std::string own = "/org/freedesktop/login1/session/_344";

    GVariant* matching = removed("44", own.c_str());
    std::string parsed;
    expect(parse_session_removed(matching, own, &parsed), "matching (s,o) signal is accepted");
    expect(parsed == own, "object path is returned in second position");
    g_variant_unref(matching);

    GVariant* other = removed("45", "/org/freedesktop/login1/session/_345");
    expect(!parse_session_removed(other, own, nullptr), "other session is filtered out");
    g_variant_unref(other);

    GVariant* empty_own = removed("44", own.c_str());
    expect(!parse_session_removed(empty_own, "", nullptr), "unknown own path never matches");
    g_variant_unref(empty_own);

    GVariant* wrong_order = g_variant_new("(os)", own.c_str(), "44");
    expect(!parse_session_removed(wrong_order, own, nullptr), "old (o,s) order is rejected");
    g_variant_unref(wrong_order);

    if (failures == 0) {
        std::printf("linux_session_removed_test: ALL PASS\n");
        return 0;
    }
    return 1;
}
