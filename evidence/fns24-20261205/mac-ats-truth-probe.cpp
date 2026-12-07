#include <cstdlib>
#include <iostream>

#include "cli_common.h"

namespace {

struct Case {
    const char* pfx;
    const char* ep;
    const char* acct;
    const char* prof;
    bool want;
    const char* label;
};

const Case cases[] = {
    {nullptr, nullptr, nullptr, nullptr, false, "无凭据"},
    {"Y", nullptr, nullptr, nullptr, true, "只有 PFX"},
    {nullptr, "E", "A", "P", true, "只有 ATS 三件套（#24 漂移案）"},
    {nullptr, "E", "A", nullptr, false, "ATS 缺 profile"},
    {nullptr, "E", nullptr, nullptr, false, "ATS 缺 account+profile"},
    {"", "E", "A", "P", true, "PFX 空串＋ATS 齐"},
    {nullptr, "", "", "", false, "ATS 三件套全空串"},
};

void set(const char* key, const char* value) {
    if (value != nullptr) {
        setenv(key, value, 1);
    } else {
        unsetenv(key);
    }
}

}  // namespace

int main() {
    int bad = 0;
    for (const Case& c : cases) {
        set("FNS_SIGN_PFX_BASE64", c.pfx);
        set("FNS_ATS_ENDPOINT", c.ep);
        set("FNS_ATS_ACCOUNT", c.acct);
        set("FNS_ATS_PROFILE", c.prof);
        const bool got = fns::cli::windows_sign_credential_present();
        if (got != c.want) {
            ++bad;
        }
        std::cout << (got == c.want ? "ok   " : "MISMATCH ") << c.label << " -> "
                  << (got ? "credential-present" : "no-credential") << " (want "
                  << (c.want ? "present" : "absent") << ")\n";
    }
    std::cout << (bad == 0 ? "ALL-MATCH\n" : "PROBE-RED\n");
    return bad == 0 ? 0 : 1;
}
