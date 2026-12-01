// 配置解析：TOML 子集字段映射、默认值、注释与语法/取值错误。
#include <cstdio>
#include <string_view>

#include "fns/kernel/config.h"

namespace {

int g_failures = 0;

#define CHECK(cond)                                                              \
    do {                                                                         \
        if (!(cond)) {                                                           \
            std::fprintf(stderr, "FAIL %s:%d: %s\n", __FILE__, __LINE__, #cond); \
            ++g_failures;                                                        \
        }                                                                        \
    } while (false)

constexpr std::string_view kSample = R"(
# Fenestra 示例配置
[app]
name = "Demo"
version = "2.1.0"
identifier = "com.example.demo"

[window]
title = "Demo App"
width = 1024
height = 720   # 行内注释
resizable = false

[build]
frontend_dir = "web"
entry = "main.html"
dev_reload = true

[security]
csp = "default-src 'self'"
)";

}  // namespace

int main() {
    using fns::kernel::ConfigError;
    using fns::kernel::parse_app_config;

    const auto config = parse_app_config(kSample);
    CHECK(config.has_value());
    if (config) {
        CHECK(config->name == "Demo");
        CHECK(config->version == "2.1.0");
        CHECK(config->identifier == "com.example.demo");
        CHECK(config->window.title == "Demo App");
        CHECK(config->window.width == 1024);
        CHECK(config->window.height == 720);
        CHECK(!config->window.resizable);
        CHECK(config->frontend_dir == "web");
        CHECK(config->entry == "main.html");
        CHECK(config->dev_reload);
        CHECK(config->content_security_policy == "default-src 'self'");
    }

    // 空配置保留默认值；未知键与未知节忽略。
    const auto defaults = parse_app_config("");
    CHECK(defaults.has_value());
    CHECK(defaults.has_value() && defaults->name == "Fenestra");
    CHECK(defaults.has_value() && defaults->frontend_dir == "frontend");
    const auto unknown = parse_app_config("[app]\nunknown = \"x\"\n[other]\nkey = 1\n");
    CHECK(unknown.has_value());

    // 语法错误：方括号未闭合、缺少等号。
    const auto bad_section = parse_app_config("[app\nname = \"x\"");
    CHECK(!bad_section.has_value());
    CHECK(!bad_section.has_value() && bad_section.error() == ConfigError::Syntax);
    CHECK(!parse_app_config("name").has_value());

    // 取值错误：宽度不是整数、布尔值非法。
    const auto bad_width = parse_app_config("[window]\nwidth = abc");
    CHECK(!bad_width.has_value());
    CHECK(!bad_width.has_value() && bad_width.error() == ConfigError::InvalidValue);
    CHECK(!parse_app_config("[build]\ndev_reload = maybe").has_value());

    std::printf("config_test: %s\n", g_failures == 0 ? "ALL PASS" : "FAIL");
    return g_failures == 0 ? 0 : 1;
}
