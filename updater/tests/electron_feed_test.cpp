// WP-10 读取面：electron latest.yml 的轻量 YAML 子集。
// 要钉住的是「结构不认就报错」——静默漏读一格 files[] 等于把不完整的产物清单当成可用；
// 已知标量（blockMapSize／releaseDate／sha256…）宽容跳过，未知结构与缺字段一律 InvalidManifest。
#include <cstdio>
#include <cstdint>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

#include "electron_feed_test_support.h"

int g_failures = 0;

namespace {

using namespace fns_electron_test;
using fns::updater::electron_yml_to_v2_payload;
using fns::updater::select_artifact;

// 1) 真实 yml 形态读全：两格产物、绝对地址、平台盖章、notes 与派生序号。
void test_reads_electron_shape() {
    const auto info = parse_as_v2(electron_yml(), "https://dl.example.test/app/stable/latest.yml",
                                  "windows", "x64");
    CHECK(info.has_value());
    if (!info) {
        return;
    }
    CHECK(info->version == (Version{1, 2, 3}));
    CHECK(info->release_seq == seq_of(1, 2, 3));
    CHECK(info->notes == "fixed the thing");
    CHECK(info->channel == fns::updater::ReleaseChannel::Stable);
    CHECK(info->artifacts.size() == 2);
    if (info->artifacts.size() == 2) {
        CHECK(info->artifacts[0].url == "https://dl.example.test/app/stable/app-1.2.3-x64.exe");
        CHECK(info->artifacts[1].url ==
              "https://dl.example.test/app/stable/app-1.2.3-x64-install.exe");
        CHECK(info->artifacts[0].size == 47185912);
        CHECK(info->artifacts[0].sha512_b64 == fake_sha512());
        CHECK(info->artifacts[0].platform == "windows");
        CHECK(info->artifacts[0].arch == "x64");
    }
    // 盖章的用处：别平台的取包请求必须落空，而不是退化成「拿第一个通用包」。
    CHECK(select_artifact(*info, "macos", "arm64") == std::nullopt);
    CHECK(select_artifact(*info, "windows", "x64")->url ==
          "https://dl.example.test/app/stable/app-1.2.3-x64.exe");
}

// 2) 产物地址解析：目录基准／带查询串的 base／站点根绝对／已带 scheme 原样／反斜杠形态。
void test_url_resolution() {
    struct Case {
        std::string base;
        std::string ref;
        std::string want;
    };
    const std::vector<Case> cases = {
        {"https://dl.example.test/app/stable/latest.yml", "app.exe",
         "https://dl.example.test/app/stable/app.exe"},
        {"https://dl.example.test/app/stable/latest.yml?t=1", "app.exe",
         "https://dl.example.test/app/stable/app.exe"},
        {"https://dl.example.test/app/stable/latest.yml", "/pkg/app.exe",
         "https://dl.example.test/pkg/app.exe"},
        {"https://dl.example.test/app/stable/latest.yml", "https://cdn.test/app.exe",
         "https://cdn.test/app.exe"},
        {"https://dl.example.test/app/stable/latest.yml", "sub\\app.exe",
         "https://dl.example.test/app/stable/sub/app.exe"},
        {"https://dl.example.test/latest.yml", "app.exe", "https://dl.example.test/app.exe"},
    };
    const std::string yml_head = "version: 1.0.0\nfiles:\n  - url: ";
    const std::string yml_tail = "\n    sha512: " + fake_sha512() + "\n    size: 1\n";
    for (const auto& item : cases) {
        auto payload =
            electron_yml_to_v2_payload(yml_head + item.ref + yml_tail, item.base, "linux", {});
        CHECK(payload.has_value());
        CHECK(payload.has_value() && payload->find(item.want) != std::string::npos);
    }
}

// 3) 旧形态（无 files[]，只有顶层 path＋sha512）合成单格；size 缺失＝0＝跳过体积校验。
void test_legacy_single_artifact() {
    const std::string yml = "version: 0.9.8\npath: old-setup.exe\nsha512: " + fake_sha512() +
                            "\nreleaseDate: '2020-01-01T00:00:00.000Z'\n";
    auto info = parse_as_v2(yml, "https://dl.example.test/old/latest.yml", "windows", "x64");
    CHECK(info.has_value());
    CHECK(info.has_value() && info->artifacts.size() == 1);
    CHECK(info.has_value() &&
          info->artifacts[0].url == "https://dl.example.test/old/old-setup.exe");
    CHECK(info.has_value() && info->artifacts[0].size == 0);
    CHECK(info.has_value() && info->release_seq == seq_of(0, 9, 8));
}

// 4) 失败即报错的形态集合：静默漏读比报错危险，逐格钉住。
void test_fail_closed_shapes() {
    const std::string base = "https://dl.example.test/app/latest.yml";
    const std::vector<std::pair<std::string_view, std::string>> cases = {
        {"files 之外的缩进块",
         "version: 1.0.0\nnotes:\n  - a\nfiles:\n  - url: a.exe\n    sha512: " + fake_sha512() +
             "\n"},
        // 只有「缩进内容不在 files 之下」这道守卫挡得住：顶层键自身形态合法。
        {"顶层标量下的缩进行",
         "version: 1.0.0\nreleaseDate: 'x'\n  inner: 1\nfiles:\n  - url: a.exe\n    sha512: " +
             fake_sha512() + "\n"},
        {"行内流式 files", "version: 1.0.0\nfiles: [{url: a.exe}]\n"},
        {"notes 块标量",
         "version: 1.0.0\nreleaseNotes: |\n  line\nfiles:\n  - url: a.exe\n    sha512: " +
             fake_sha512() + "\n"},
        {"条目内嵌套",
         "version: 1.0.0\nfiles:\n  - url: a.exe\n    sha512: " + fake_sha512() +
             "\n    extra:\n      x: 1\n"},
        {"裸 '-' 起条目",
         "version: 1.0.0\nfiles:\n  -\n    url: a.exe\n    sha512: " + fake_sha512() + "\n"},
        {"files[] 里没有 url",
         "version: 1.0.0\nfiles:\n  - sha512: " + fake_sha512() + "\n    size: 1\n"},
        {"files[] 里没有 sha512", "version: 1.0.0\nfiles:\n  - url: a.exe\n    size: 1\n"},
        {"空 files[]", "version: 1.0.0\nfiles: []\n"},
        {"缺 version", "files:\n  - url: a.exe\n    sha512: " + fake_sha512() + "\n"},
        {"预发布版本",
         "version: 1.2.3-beta.1\nfiles:\n  - url: a.exe\n    sha512: " + fake_sha512() + "\n"},
        {"摘要长度不对",
         "version: 1.0.0\nfiles:\n  - url: a.exe\n    sha512: " + fake_sha512().substr(0, 44) +
             "\n"},
        {"摘要非 base64", "version: 1.0.0\nfiles:\n  - url: a.exe\n    sha512: !!!!\n"},
        {"体积非十进制",
         "version: 1.0.0\nfiles:\n  - url: a.exe\n    sha512: " + fake_sha512() +
             "\n    size: 12KB\n"},
        {"体积溢出",
         "version: 1.0.0\nfiles:\n  - url: a.exe\n    sha512: " + fake_sha512() +
             "\n    size: 99999999999999999999999\n"},
        {"0.0.0 占用游标哨兵", "version: 0.0.0\nfiles:\n  - url: a.exe\n    sha512: " + fake_sha512() + "\n"},
        {"次段超打包上限",
         "version: 1.70000.1\nfiles:\n  - url: a.exe\n    sha512: " + fake_sha512() + "\n"},
        {"旧形态缺 sha512", "version: 1.0.0\npath: old-setup.exe\n"},
        {"清单地址不是 URL",
         "version: 1.0.0\nfiles:\n  - url: a.exe\n    sha512: " + fake_sha512() + "\n"},
    };
    for (const auto& [label, yml] : cases) {
        const std::string scenario_base =
            label == std::string_view("清单地址不是 URL") ? "not-a-url" : base;
        auto out = electron_yml_to_v2_payload(yml, scenario_base, "windows", "x64");
        if (out.has_value()) {
            std::fprintf(stderr, "FAIL: %s 竟被接受\n", std::string(label).c_str());
            ++g_failures;
            continue;
        }
        if (out.error() != UpdateError::InvalidManifest) {
            std::fprintf(stderr, "FAIL: %s 错误码 %s\n", std::string(label).c_str(),
                         std::string(fns::updater::to_string(out.error())).c_str());
            ++g_failures;
        }
    }
}

// 5) 序号随版本单调：防重放游标在 electron 谱系上仍然有意义。
void test_seq_monotonic() {
    const std::vector<std::string> versions = {"1.0.0", "1.0.1", "1.1.99", "1.2.0", "9.99.99",
                                               "10.0.0"};
    std::uint64_t previous = 0;
    for (const auto& version : versions) {
        const std::string yml = "version: " + version +
                                "\nfiles:\n  - url: a.exe\n    sha512: " + fake_sha512() + "\n";
        auto info = parse_as_v2(yml, "https://dl.example.test/latest.yml", "windows", {});
        CHECK(info.has_value());
        if (!info) {
            return;
        }
        if (previous != 0 && info->release_seq <= previous) {
            std::fprintf(stderr, "FAIL: %s 序号未前进\n", version.c_str());
            ++g_failures;
        }
        previous = info->release_seq;
    }
}

// 6) product 盖章不绕过身份判定：宿主另设 product 时仍按不认领处置。
void test_product_identity_still_checked() {
    const auto payload = electron_yml_to_v2_payload(electron_yml(),
                                                    "https://dl.example.test/latest.yml", "windows",
                                                    "x64", "app-x");
    CHECK(payload.has_value());
    if (!payload) {
        return;
    }
    const auto identity = fns::updater::parse_manifest_identity(*payload);
    CHECK(identity.has_value());
    CHECK(identity.has_value() && identity->schema == 2);
    CHECK(identity.has_value() && identity->format == fns::updater::kManifestFormat);
    CHECK(identity.has_value() && identity->product == "app-x");
    CHECK(fns::updater::make_v2_profile("app-x")->supports(*identity));
    CHECK(!fns::updater::make_v2_profile("other")->supports(*identity));
}

// 7) 注释、空行、CRLF、尾随空白不影响读取（真实 yml 常见噪声）。
void test_tolerates_whitespace() {
    const std::string yml =
        "# electron-builder 输出\r\n\r\nversion: 2.0.1\r\nfiles:\r\n\r\n"
        "  - url: app-2.0.1.exe   \r\n    sha512: " +
        fake_sha512() +
        "\r\n    size: 10\r\n\r\npath: app-2.0.1.exe\r\nsha512: " + fake_sha512() + "\r\n";
    auto info = parse_as_v2(yml, "https://dl.example.test/v2/latest.yml", "windows", "x64");
    CHECK(info.has_value());
    CHECK(info.has_value() && info->artifacts.size() == 1);
    CHECK(info.has_value() && info->release_seq == seq_of(2, 0, 1));
    CHECK(info.has_value() && info->artifacts[0].size == 10);
}

}  // namespace

int main() {
    test_reads_electron_shape();
    test_url_resolution();
    test_legacy_single_artifact();
    test_fail_closed_shapes();
    test_seq_monotonic();
    test_product_identity_still_checked();
    test_tolerates_whitespace();

    if (g_failures != 0) {
        std::fprintf(stderr, "electron_feed 读取面失败 %d 项\n", g_failures);
        return 1;
    }
    std::fprintf(stderr, "electron_feed 读取面全部通过\n");
    return 0;
}
