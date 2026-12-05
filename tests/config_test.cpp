// 配置解析：四块声明式配置、默认值、校验与带行号的错误。
#include <cstdio>
#include <string>
#include <string_view>

#include "fns/kernel/config.h"
#include "fns/kernel/config_binding.h"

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

[plugins]
enabled = true
host = "bin/fns_plugin_host"
max_restarts = 2
startup_timeout_ms = 4000
command_timeout_ms = 20000
serial = true
signature_policy = "require"
public_key = "ed25519:00112233445566778899aabbccddeeff00112233445566778899aabbccddeeff"

[host]
log_path = "logs/plugin-host.log"
max_memory_mb = 256
max_cpu_seconds = 30
heartbeat_ms = 2000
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
        CHECK(config->plugins.enabled);
        CHECK(config->plugins.host == "bin/fns_plugin_host");
        CHECK(config->plugins.max_restarts == 2);
        CHECK(config->plugins.startup_timeout_ms == 4000);
        CHECK(config->plugins.command_timeout_ms == 20000);
        CHECK(config->plugins.serial);
        CHECK(config->plugins.signature_policy == "require");
        CHECK(config->plugins.public_key.size() == 64);
        CHECK(config->host.log_path == "logs/plugin-host.log");
        CHECK(config->host.max_memory_mb == 256);
        CHECK(config->host.max_cpu_seconds == 30);
        CHECK(config->host.heartbeat_ms == 2000);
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

    // 插件与宿主策略：未知键、非法策略、公钥格式与跨字段必填都带行号。
    const auto plugins_unknown = parse_app_config("[plugins]\nfoo = \"x\"\n");
    CHECK(!plugins_unknown.has_value());
    CHECK(!plugins_unknown.has_value() &&
          plugins_unknown.error().kind == ConfigErrorKind::UnknownKey);
    CHECK(!plugins_unknown.has_value() && plugins_unknown.error().line == 2);
    CHECK(!parse_app_config("[plugins]\nmax_restarts = -1\n").has_value());
    CHECK(!parse_app_config("[plugins]\nstartup_timeout_ms = 0\n").has_value());
    CHECK(!parse_app_config("[plugins]\nsignature_policy = \"lax\"\n").has_value());
    const auto bad_key = parse_app_config("[plugins]\npublic_key = \"abc\"\n");
    CHECK(!bad_key.has_value());
    CHECK(!bad_key.has_value() && bad_key.error().kind == ConfigErrorKind::InvalidValue);
    CHECK(!bad_key.has_value() && bad_key.error().line == 2);
    // require 策略缺少公钥，行号指向 enabled 声明。
    const auto missing_key =
        parse_app_config("[plugins]\nenabled = true\nsignature_policy = \"require\"\n");
    CHECK(!missing_key.has_value());
    CHECK(!missing_key.has_value() && missing_key.error().kind == ConfigErrorKind::MissingRequired);
    CHECK(!missing_key.has_value() && missing_key.error().line == 3);
    // 关闭插件时允许缺省公钥；未声明 [plugins] 的旧配置不受影响。
    CHECK(parse_app_config("[plugins]\nenabled = false\n").has_value());
    CHECK(parse_app_config("[app]\nname = \"Legacy\"\n").has_value());
    const auto host_unknown = parse_app_config("[host]\nnope = 1\n");
    CHECK(!host_unknown.has_value());
    CHECK(!host_unknown.has_value() && host_unknown.error().line == 2);

    // to_string 带行号，便于 CLI 直接输出。
    CHECK(!unknown_key.has_value() && unknown_key.error().to_string().find("line 2:") == 0);

    // 运行时 section：instance / crash / runtime 的解析与默认值保留。
    const auto runtime_sample = parse_app_config(R"(
[instance]
single_instance_id = "com.example.demo"
deep_link_scheme = "demo"
activate_on_forward = false

[crash]
enabled = false
dump_dir = "dumps"
app_version = "9.9.9"

[runtime]
strict_csp = true
dev_metrics_panel = true
webview_auto_restart = false
webview_max_restarts = 5
ipc_workers = 4
)");
    CHECK(runtime_sample.has_value());
    if (runtime_sample.has_value()) {
        CHECK(runtime_sample->instance.single_instance_id == "com.example.demo");
        CHECK(runtime_sample->instance.deep_link_scheme == "demo");
        CHECK(!runtime_sample->instance.activate_on_forward);
        CHECK(!runtime_sample->crash.enabled);
        CHECK(runtime_sample->crash.dump_dir == "dumps");
        CHECK(runtime_sample->crash.app_id == "fenestra");  // 默认保留
        CHECK(runtime_sample->crash.app_version == "9.9.9");
        CHECK(runtime_sample->runtime.strict_csp);
        CHECK(runtime_sample->runtime.dev_metrics_panel);
        CHECK(!runtime_sample->runtime.webview_auto_restart);
        CHECK(runtime_sample->runtime.webview_max_restarts == 5);
        CHECK(runtime_sample->runtime.ipc_workers == 4);
    }
    const auto instance_unknown = parse_app_config("[instance]\nnope = 1\n");
    CHECK(!instance_unknown.has_value() && instance_unknown.error().line == 2);
    CHECK(!parse_app_config("[crash]\nenabled = maybe\n").has_value());
    CHECK(!parse_app_config("[runtime]\nipc_workers = -2\n").has_value());

    // apply_runtime_options：声明的字段写入 RuntimeConfig，未声明的保留默认。
    if (runtime_sample.has_value()) {
        fns::kernel::RuntimeConfig runtime;
        const std::string default_csp = runtime.content_security_policy;
        apply_runtime_options(*runtime_sample, runtime);
        CHECK(runtime.single_instance_id == "com.example.demo");
        CHECK(runtime.deep_link_scheme == "demo");
        CHECK(!runtime.activate_on_forward);
        CHECK(!runtime.crash_handler_enabled);
        CHECK(runtime.crash_dump_dir == "dumps");
        CHECK(runtime.crash_app_version == "9.9.9");
        CHECK(runtime.strict_csp);
        CHECK(!runtime.webview_auto_restart);
        CHECK(runtime.webview_max_restarts == 5);
        CHECK(runtime.ipc_workers == 4);
        CHECK(runtime.start_url == "app://localhost/index.html");  // entry 默认值
        CHECK(runtime.content_security_policy == default_csp);     // 未声明则保留
    }

    // [webview]：user_data_dir 默认空，显式值写入 RuntimeConfig；app.identifier 进入 app_id。
    const auto webview_sample = parse_app_config("[webview]\nuser_data_dir = \"profiles/demo\"\n");
    CHECK(webview_sample.has_value());
    if (webview_sample.has_value()) {
        CHECK(webview_sample->webview.user_data_dir == "profiles/demo");
        fns::kernel::RuntimeConfig runtime;
        apply_runtime_options(*webview_sample, runtime);
        CHECK(runtime.webview_user_data_dir == "profiles/demo");
        CHECK(runtime.app_id.empty());  // 未声明 [app].identifier
    }
    const auto webview_defaults = parse_app_config("");
    CHECK(webview_defaults.has_value());
    CHECK(webview_defaults.has_value() && webview_defaults->webview.user_data_dir.empty());
    const auto webview_unknown = parse_app_config("[webview]\nnope = 1\n");
    CHECK(!webview_unknown.has_value() && webview_unknown.error().line == 2);
    const auto identity = parse_app_config("[app]\nname = \"X\"\nidentifier = \"com.acme.app\"\n");
    CHECK(identity.has_value());
    if (identity.has_value()) {
        fns::kernel::RuntimeConfig runtime;
        apply_runtime_options(*identity, runtime);
        CHECK(runtime.app_id == "com.acme.app");
    }

    // entry 与 CSP 覆盖：显式声明的字段生效。
    const auto entry_sample = parse_app_config(
        "[app]\nname = \"X\"\n[build]\nentry = \"main.html\"\n[security]\n"
        "content_security_policy = \"default-src 'none'\"\n");
    CHECK(entry_sample.has_value());
    if (entry_sample.has_value()) {
        fns::kernel::RuntimeConfig runtime;
        apply_runtime_options(*entry_sample, runtime);
        CHECK(runtime.start_url == "app://localhost/main.html");
        CHECK(runtime.content_security_policy == "default-src 'none'");
    }

    // [permissions] 能力名校验与接线：非法能力名带行号拒绝（拼写错误不能静默失效）。
    const auto bad_allow = parse_app_config("[permissions]\nallow = \"fs.read, fs/write!\"\n");
    CHECK(!bad_allow.has_value());
    CHECK(!bad_allow.has_value() && bad_allow.error().kind == ConfigErrorKind::InvalidValue);
    CHECK(!bad_allow.has_value() && bad_allow.error().line == 2);
    const auto bad_deny = parse_app_config("[permissions]\nallow = \"fs.read\"\ndeny = \"fs read\"\n");
    CHECK(!bad_deny.has_value() && bad_deny.error().line == 3);
    // 空格分隔（无逗号）也按条目校验。
    CHECK(parse_app_config("[permissions]\nallow = \"fs.read fs.list\"\n").has_value() ==
          false);

    // apply_permission_options：default_allow、allow 白名单、deny 覆盖同名 allow。
    const auto perm_sample =
        parse_app_config("[permissions]\nallow = \"fs.read, fs.list\"\ndeny = \"fs.write\"\n");
    CHECK(perm_sample.has_value());
    if (perm_sample.has_value()) {
        fns::kernel::CapabilityPolicy policy;
        apply_permission_options(*perm_sample, policy);
        CHECK(policy.is_allowed("fs.read"));
        CHECK(policy.is_allowed("fs.list"));
        CHECK(!policy.is_allowed("fs.write"));
        CHECK(!policy.is_allowed("fs.stat"));  // 默认拒绝
    }
    const auto perm_default_allow =
        parse_app_config("[permissions]\ndefault_allow = true\ndeny = \"fs.write\"\n");
    CHECK(perm_default_allow.has_value());
    if (perm_default_allow.has_value()) {
        fns::kernel::CapabilityPolicy policy;
        apply_permission_options(*perm_default_allow, policy);
        CHECK(policy.is_allowed("anything.not.listed"));
        CHECK(!policy.is_allowed("fs.write"));
    }

    // [shell] 白名单声明（#9 D1）：[[shell.allowed]] 表数组条目、args 模板、
    // resolve 枚举与跨条目校验（缺名/重复名/非法占位整体拒绝）。
    const auto shell_sample = parse_app_config(
        "[shell]\nmax_output_bytes = 65536\ntimeout_ms = 5000\n"
        "[[shell.allowed]]\nname = \"git\"\npath = \"git\"\nresolve = \"path\"\n"
        "args = \"fetch, {0}\"\n"
        "[[shell.allowed]]\nname = \"foo-cli\"\npath = \"$APPDIR/bin/foo-cli\"\n");
    CHECK(shell_sample.has_value());
    if (shell_sample.has_value()) {
        CHECK(shell_sample->shell.max_output_bytes == 65536);
        CHECK(shell_sample->shell.timeout_ms == 5000);
        CHECK(shell_sample->shell.allowed.size() == 2);
        if (shell_sample->shell.allowed.size() == 2) {
            CHECK(shell_sample->shell.allowed[0].name == "git");
            CHECK(shell_sample->shell.allowed[0].resolve == "path");
            CHECK(shell_sample->shell.allowed[0].args_template.size() == 2);
            CHECK(shell_sample->shell.allowed[0].args_template[0] == "fetch");
            CHECK(shell_sample->shell.allowed[0].args_template[1] == "{0}");
            CHECK(shell_sample->shell.allowed[1].resolve == "fixed");
            CHECK(shell_sample->shell.allowed[1].args_template.empty());
            CHECK(shell_sample->shell.allowed[1].path == "$APPDIR/bin/foo-cli");
        }
        fns::kernel::RuntimeConfig runtime;
        apply_runtime_options(*shell_sample, runtime);
        CHECK(runtime.shell.allowed.size() == 2);
    }

    // parse_list 根修（#9 WP4 顺带）：TOML 数组形态在全部列表键统一生效，引号内
    // 逗号归条目；每项各自带引号不再被截坏。
    const auto shell_args_array = parse_app_config(
        "[[shell.allowed]]\nname = \"git\"\npath = \"git\"\n"
        "args = [\"fetch\", \"{0}\", \"--opt=1,2\"]\n");
    CHECK(shell_args_array.has_value());
    if (shell_args_array.has_value() && shell_args_array->shell.allowed.size() == 1) {
        const auto& args = shell_args_array->shell.allowed[0].args_template;
        CHECK(args.size() == 3);
        CHECK(args.size() == 3 && args[0] == "fetch" && args[1] == "{0}" &&
              args[2] == "--opt=1,2");
    }
    const auto shell_args_unclosed =
        parse_app_config("[[shell.allowed]]\nname = \"a\"\npath = \"x\"\nargs = [\"b\"\n");
    CHECK(!shell_args_unclosed.has_value());
    // 引号值后的行内注释（#9 WP4 模板判据）：闭引号后仅空白/# 才剥，全键一致。
    const auto inline_comment = parse_app_config(
        "[shell]\ntimeout_ms = 5000  # 注\n[[shell.allowed]]\nname = \"g\"  # x\n"
        "path = \"g\"  # y\nresolve = \"path\"   # z\nargs = [\"v\"] # w\n"
        "[http]\nmax_response_bytes = 2097152 # 七位=旧上限误判\n");
    CHECK(inline_comment.has_value());
    if (inline_comment.has_value() && !inline_comment->shell.allowed.empty()) {
        CHECK(inline_comment->shell.allowed[0].resolve == "path");
        CHECK(inline_comment->shell.allowed[0].path == "g");
        CHECK(inline_comment->shell.timeout_ms == 5000);
        CHECK(inline_comment->http.max_response_bytes == 2097152);
    }
    const auto perm_array =
        parse_app_config("[permissions]\nallow = [\"fs.read\", \"fs.list\"]\ndeny = [\"fs.write\"]\n");
    CHECK(perm_array.has_value());
    if (perm_array.has_value()) {
        CHECK(perm_array->permissions.allow.size() == 2);
        CHECK(perm_array->permissions.allow.size() == 2 && perm_array->permissions.allow[0] == "fs.read");
        CHECK(perm_array->permissions.deny.size() == 1);
    }
    const auto origins_array = parse_app_config(
        "[security]\nallowed_connect_origins = [\"https://a.example\", \"https://b.example:8443\"]\n");
    CHECK(origins_array.has_value());
    if (origins_array.has_value()) {
        CHECK(origins_array->allowed_connect_origins.size() == 2);
    }
    const auto formats_array =
        parse_app_config("[package]\nformats = [\"zip\", \"deb\"]\n");
    CHECK(formats_array.has_value());
    if (formats_array.has_value()) {
        CHECK(formats_array->package.formats == "zip, deb");
    }
    const auto formats_array_bad = parse_app_config("[package]\nformats = [\"zip\", \"rpm\"]\n");
    CHECK(!formats_array_bad.has_value());

    const auto shell_missing_name = parse_app_config("[[shell.allowed]]\npath = \"x\"\n");
    CHECK(!shell_missing_name.has_value());
    CHECK(!shell_missing_name.has_value() &&
          shell_missing_name.error().kind == ConfigErrorKind::MissingRequired);
    const auto shell_duplicate = parse_app_config(
        "[[shell.allowed]]\nname = \"a\"\npath = \"x\"\n"
        "[[shell.allowed]]\nname = \"a\"\npath = \"y\"\n");
    CHECK(!shell_duplicate.has_value());
    CHECK(!shell_duplicate.has_value() && shell_duplicate.error().line == 4);
    const auto shell_bad_placeholder =
        parse_app_config("[[shell.allowed]]\nname = \"a\"\npath = \"x\"\nargs = \"run, {1x}\"\n");
    CHECK(!shell_bad_placeholder.has_value());
    CHECK(!shell_bad_placeholder.has_value() &&
          shell_bad_placeholder.error().kind == ConfigErrorKind::InvalidValue);
    const auto shell_bad_resolve =
        parse_app_config("[[shell.allowed]]\nname = \"a\"\npath = \"x\"\nresolve = \"magic\"\n");
    CHECK(!shell_bad_resolve.has_value());
    const auto shell_unknown_array = parse_app_config("[[tools.run]]\nname = \"a\"\n");
    CHECK(!shell_unknown_array.has_value());
    CHECK(!shell_unknown_array.has_value() &&
          shell_unknown_array.error().kind == ConfigErrorKind::UnknownSection);
    const auto shell_zero_output = parse_app_config("[shell]\nmax_output_bytes = 0\n");
    CHECK(!shell_zero_output.has_value());

    // [http] 白名单声明（#9 WP2）：origin 列表规范化入表、上限正整数、
    // 带路径/凭据的条目与未知键整体拒绝（零新语法：复用标量+列表）。
    const auto http_sample = parse_app_config(
        "[http]\nallowed_hosts = \"https://api.foo.com, http://127.0.0.1:8080\"\n"
        "max_response_bytes = 4096\n");
    CHECK(http_sample.has_value());
    if (http_sample.has_value()) {
        CHECK(http_sample->http.allowed_hosts.size() == 2);
        CHECK(http_sample->http.allowed_hosts[0] == "https://api.foo.com");
        CHECK(http_sample->http.allowed_hosts[1] == "http://127.0.0.1:8080");
        CHECK(http_sample->http.max_response_bytes == 4096);
        fns::kernel::RuntimeConfig runtime;
        apply_runtime_options(*http_sample, runtime);
        CHECK(runtime.http.allowed_hosts.size() == 2);
    }
    const auto http_brackets = parse_app_config(
        "[http]\nallowed_hosts = [\"https://a.example\", \"https://b.example\"]\n");
    CHECK(http_brackets.has_value());
    if (http_brackets.has_value()) {
        CHECK(http_brackets->http.allowed_hosts.size() == 2);
    }
    const auto http_empty = parse_app_config("[http]\nallowed_hosts = []\n");
    CHECK(http_empty.has_value());
    if (http_empty.has_value()) {
        CHECK(http_empty->http.allowed_hosts.empty());
    }
    const auto http_with_path = parse_app_config("[http]\nallowed_hosts = \"https://a.example/x\"\n");
    CHECK(!http_with_path.has_value());
    CHECK(!http_with_path.has_value() &&
          http_with_path.error().kind == ConfigErrorKind::InvalidValue);
    const auto http_no_scheme = parse_app_config("[http]\nallowed_hosts = \"a.example\"\n");
    CHECK(!http_no_scheme.has_value());
    const auto http_bad_scheme = parse_app_config("[http]\nallowed_hosts = \"ftp://a.example\"\n");
    CHECK(!http_bad_scheme.has_value());
    const auto http_zero_cap = parse_app_config("[http]\nmax_response_bytes = 0\n");
    CHECK(!http_zero_cap.has_value());
    const auto http_unknown_key = parse_app_config("[http]\nfollow = true\n");
    CHECK(!http_unknown_key.has_value());
    CHECK(!http_unknown_key.has_value() &&
          http_unknown_key.error().kind == ConfigErrorKind::UnknownKey);

    // [[package.resources]]（#9 WP3）：多条目装配＋路径形态守卫＋遮蔽检测。
    {
        const auto pkgres = parse_app_config(
            "[package]\nname = \"demo\"\n[[package.resources]]\nsrc = \"tools/foo-cli\"\n"
            "dest = \"bin/foo-cli\"\n[[package.resources]]\nsrc = \"assets/icon.png\"\n"
            "dest = \"share/icon.png\"\n");
        CHECK(pkgres.has_value());
        if (pkgres) {
            CHECK(pkgres->package.resources.size() == 2);
            CHECK(pkgres->package.resources.size() == 2 &&
                  pkgres->package.resources[0].src == "tools/foo-cli" &&
                  pkgres->package.resources[0].dest == "bin/foo-cli" &&
                  pkgres->package.resources[1].dest == "share/icon.png");
        }
    }
    const auto pkgres_unknown = parse_app_config("[[package.resources]]\nsrc = \"a\"\nmode = 1\n");
    CHECK(!pkgres_unknown.has_value() &&
          pkgres_unknown.error().kind == ConfigErrorKind::UnknownKey);
    const auto pkgres_abs = parse_app_config("[[package.resources]]\nsrc = \"/bin/sh\"\ndest = \"x\"\n");
    CHECK(!pkgres_abs.has_value());
    const auto pkgres_dotdot = parse_app_config("[[package.resources]]\nsrc = \"../x\"\ndest = \"y\"\n");
    CHECK(!pkgres_dotdot.has_value());
    CHECK(!pkgres_dotdot.has_value() &&
          pkgres_dotdot.error().kind == ConfigErrorKind::InvalidValue);
    const auto pkgres_missing = parse_app_config("[[package.resources]]\nsrc = \"a\"\n");
    CHECK(!pkgres_missing.has_value() &&
          pkgres_missing.error().kind == ConfigErrorKind::MissingRequired);
    const auto pkgres_dup = parse_app_config(
        "[[package.resources]]\nsrc = \"a\"\ndest = \"b\"\n[[package.resources]]\nsrc = \"c\"\ndest = \"b\"\n");
    CHECK(!pkgres_dup.has_value());
    const auto pkgres_empty_entry = parse_app_config("[package]\n[[package.resources]]\n");
    CHECK(!pkgres_empty_entry.has_value() &&
          pkgres_empty_entry.error().kind == ConfigErrorKind::MissingRequired);
    const auto unknown_array = parse_app_config("[[app.extra]]\nx = 1\n");
    CHECK(!unknown_array.has_value() &&
          unknown_array.error().kind == ConfigErrorKind::UnknownSection);

    std::printf("config_test: %s\n", g_failures == 0 ? "ALL PASS" : "FAIL");
    return g_failures == 0 ? 0 : 1;
}
