#include "fns/kernel/config_binding.h"

#include <fstream>
#include <iterator>
#include <utility>

namespace fns::kernel {
namespace {

ConfigError make_error(ConfigErrorKind kind, std::size_t line, std::string message) {
    return ConfigError{kind, line, std::move(message)};
}

}  // namespace

std::expected<AppConfig, ConfigError> load_app_config(const std::filesystem::path& path) {
    std::ifstream in(path, std::ios::binary);
    if (!in) {
        return std::unexpected(make_error(ConfigErrorKind::Syntax, 0, "无法读取 " + path.string()));
    }
    const std::string text((std::istreambuf_iterator<char>(in)), std::istreambuf_iterator<char>());
    return parse_app_config(text);
}

void apply_runtime_options(const AppConfig& config, RuntimeConfig& runtime) {
    runtime.window = config.window;
    if (!config.content_security_policy.empty()) {
        runtime.content_security_policy = config.content_security_policy;
    }
    if (!config.allowed_connect_origins.empty()) {
        runtime.allowed_connect_origins = config.allowed_connect_origins;
    }
    runtime.dev_reload = config.dev_reload;
    runtime.strict_csp = config.runtime.strict_csp;
    runtime.dev_metrics_panel = config.runtime.dev_metrics_panel;
    runtime.webview_auto_restart = config.runtime.webview_auto_restart;
    runtime.webview_max_restarts = static_cast<unsigned>(config.runtime.webview_max_restarts);
    runtime.ipc_workers = static_cast<unsigned>(config.runtime.ipc_workers);
    runtime.forward_accessibility_preferences = config.runtime.forward_accessibility_preferences;

    runtime.single_instance_id = config.instance.single_instance_id;
    runtime.deep_link_scheme = config.instance.deep_link_scheme;
    runtime.activate_on_forward = config.instance.activate_on_forward;

    runtime.crash_handler_enabled = config.crash.enabled;
    runtime.crash_dump_dir = config.crash.dump_dir;
    runtime.crash_app_id = config.crash.app_id;
    runtime.crash_app_version =
        config.crash.app_version.empty() ? config.version : config.crash.app_version;

    // shell 白名单声明透传（#9 D1）：配置优先于应用侧 ShellOptions 由 Runtime
    // 装配点裁决（runtime_shell.cpp），此处只搬运。
    runtime.shell = config.shell;
    // http 白名单声明透传（#9 WP2）：同上，装配点在 runtime_http.cpp。
    runtime.http = config.http;

    // 应用标识优先取 [app].identifier；为空时由使用方回退 crash_app_id。
    runtime.app_id = config.identifier;
    runtime.webview_user_data_dir = config.webview.user_data_dir;

    if (!config.entry.empty()) {
        runtime.start_url = "app://localhost/" + config.entry;
    }
}

void apply_permission_options(const AppConfig& config, CapabilityPolicy& security) {
    security.set_default(config.permissions.default_allow);
    for (const std::string& capability : config.permissions.allow) {
        security.allow(capability);
    }
    for (const std::string& capability : config.permissions.deny) {
        security.deny(capability);
    }
}

}  // namespace fns::kernel
