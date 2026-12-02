// HTML / 图片剪贴板：CF_HTML 编解码、null 平台回退与 Runtime 转发。
#include <cstdio>
#include <memory>
#include <string>
#include <string_view>

#include "capability_test_util.h"
#include "fns/kernel/clipboard.h"
#include "fns/kernel/platform.h"
#include "fns/kernel/runtime.h"

namespace {

int g_failures = 0;

#define CHECK(cond)                                                              \
    do {                                                                         \
        if (!(cond)) {                                                           \
            std::fprintf(stderr, "FAIL %s:%d: %s\n", __FILE__, __LINE__, #cond); \
            ++g_failures;                                                        \
        }                                                                        \
    } while (false)

void check_cf_html() {
    const std::string html = "<b>你好</b>";
    const std::string payload = fns::kernel::make_cf_html(html, "https://example.com/a?b=1");
    CHECK(payload.starts_with("Version:0.9\r\n"));
    CHECK(payload.find("SourceURL:https://example.com/a?b=1\r\n") != std::string::npos);
    const auto parsed = fns::kernel::parse_cf_html(payload);
    CHECK(parsed.has_value());
    CHECK(parsed.has_value() && *parsed == html);

    // 偏移量必须是 UTF-8 字节位置，多字节内容也要能原样取回。
    const std::string outside = fns::kernel::make_cf_html("<p>abc</p>");
    const auto outside_parsed = fns::kernel::parse_cf_html(outside);
    CHECK(outside_parsed.has_value() && *outside_parsed == "<p>abc</p>");

    CHECK(!fns::kernel::parse_cf_html("not a cf_html payload").has_value());
}

void check_null_platform() {
    const auto platform = fns::kernel::make_null_platform();
    CHECK(!platform->clipboard_set_html("<p>x</p>", "x"));
    CHECK(!platform->clipboard_get_html().has_value());
    CHECK(!platform->clipboard_set_image_png(std::string("\x89PNG", 4)));
    CHECK(!platform->clipboard_get_image_png().has_value());
}

void check_runtime_forwarding() {
    auto platform = std::make_unique<fns_test::RecordingPlatform>();
    auto* raw = platform.get();
    fns::kernel::RuntimeConfig config;
    config.start_url = "about:blank";
    config.crash_handler_enabled = false;
    fns::kernel::Runtime runtime(std::move(config), std::move(platform));
    CHECK(runtime.initialize());

    CHECK(runtime.set_clipboard_html("<p>hello</p>", "hello"));
    CHECK(raw->last_html == "<p>hello</p>");
    CHECK(raw->last_html_text == "hello");
    CHECK(runtime.clipboard_html().has_value());
    CHECK(runtime.clipboard_html().value() == "<p>hello</p>");

    const std::string png("\x89PNG\r\n", 6);
    CHECK(runtime.set_clipboard_image_png(png));
    CHECK(raw->last_png == png);
    CHECK(runtime.clipboard_image_png().has_value());
    CHECK(runtime.clipboard_image_png().value() == png);

    // 空图片没有意义，Runtime 直接拒绝且不转发。
    CHECK(!runtime.set_clipboard_image_png(""));
}

}  // namespace

int main() {
    check_cf_html();
    check_null_platform();
    check_runtime_forwarding();

    if (g_failures != 0) {
        std::fprintf(stderr, "clipboard_rich_test: %d failure(s)\n", g_failures);
        return 1;
    }
    std::printf("clipboard_rich_test: ALL PASS\n");
    return 0;
}
