// 配置解析：四块声明式配置、默认值、校验与带行号的错误。
#include <cstdio>
#include <string>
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
allowed_connect_origins = "https://api.example.com, https://cdn.example.com:8443"

[permissions]
default_allow = false
allow = "app.greet, fs.read"
deny = "fs.write"

[package]
name = "demo"
vendor = "Example"
icon = "assets/icon.png"
formats = "zip, tgz, deb"
appimage = true

[update]
enabled = true
endpoint = "https://updates.example.com/manifest.json"
channel = "beta"
public_key = "ed25519:abc"
)";

}  // namespace

int main() {
    using fns::kernel::ConfigErrorKind;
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
        CHECK(config->allowed_connect_origins.size() == 2);
        CHECK(config->permissions.allow.size() == 2);
        CHECK(config->permissions.deny.size() == 1);
        CHECK(!config->permissions.default_allow);
        CHECK(config->package.vendor == "Example");
        CHECK(config->package.appimage);
        CHECK(config->update.enabled);
        CHECK(config->update.channel == "beta");
        CHECK(config->update.endpoint == "https://updates.example.com/manifest.json");
    }

    // 空配置保留默认值。
    const auto defaults = parse_app_config("");
    CHECK(defaults.has_value());
    CHECK(defaults.has_value() && defaults->name == "Fenestra");
    CHECK(defaults.has_value() && defaults->frontend_dir == "frontend");
    CHECK(defaults.has_value() && defaults->update.channel == "stable");

    // 未知键与未知 section 必须带行号报错。
    const auto unknown_key = parse_app_config("[app]\nunknown = \"x\"\n");
    CHECK(!unknown_key.has_value());
    CHECK(!unknown_key.has_value() && unknown_key.error().kind == ConfigErrorKind::UnknownKey);
    CHECK(!unknown_key.has_value() && unknown_key.error().line == 2);
    const auto unknown_section = parse_app_config("[other]\nkey = 1\n");
    CHECK(!unknown_section.has_value());
    CHECK(!unknown_section.has_value() &&
          unknown_section.error().kind == ConfigErrorKind::UnknownSection);
    CHECK(!unknown_section.has_value() && unknown_section.error().line == 1);

    // 语法错误：方括号未闭合、缺少等号、顶层键。
    const auto bad_section = parse_app_config("[app\nname = \"x\"");
    CHECK(!bad_section.has_value());
    CHECK(!bad_section.has_value() && bad_section.error().kind == ConfigErrorKind::Syntax);
    CHECK(!parse_app_config("[app]\nname").has_value());
    CHECK(!parse_app_config("name = \"x\"").has_value());

    // 取值错误：宽度不是正整数、布尔值非法、外部源非法、打包格式未知。
    const auto bad_width = parse_app_config("[window]\nwidth = abc");
    CHECK(!bad_width.has_value());
    CHECK(!bad_width.has_value() && bad_width.error().kind == ConfigErrorKind::InvalidValue);
    CHECK(!parse_app_config("[window]\nwidth = 0").has_value());
    CHECK(!parse_app_config("[build]\ndev_reload = maybe").has_value());
    CHECK(!parse_app_config("[security]\nallowed_connect_origins = \"ftp://x\"").has_value());
    CHECK(!parse_app_config("[package]\nformats = \"rpm\"").has_value());

    // 跨字段校验：开启更新必须给出合法 endpoint 与渠道。
    const auto missing_endpoint = parse_app_config("[update]\nenabled = true");
    CHECK(!missing_endpoint.has_value());
    CHECK(!missing_endpoint.has_value() &&
          missing_endpoint.error().kind == ConfigErrorKind::MissingRequired);
    CHECK(!parse_app_config("[update]\nenabled = true\nendpoint = \"https://a.example/m.json\"\n"
                            "channel = \"nightly\"")
               .has_value());

    // to_string 带行号，便于 CLI 直接输出。
    CHECK(!unknown_key.has_value() && unknown_key.error().to_string().find("line 2:") == 0);

    std::printf("config_test: %s\n", g_failures == 0 ? "ALL PASS" : "FAIL");
    return g_failures == 0 ? 0 : 1;
}
