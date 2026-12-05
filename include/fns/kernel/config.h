#pragma once

#include <cstddef>
#include <expected>
#include <filesystem>
#include <string>
#include <string_view>
#include <vector>

#include "fns/kernel/window.h"

namespace fns::kernel {

enum class ConfigErrorKind {
    Syntax,          // 行语法不合法（缺少 '='、方括号未闭合等）
    InvalidValue,    // 值无法按字段类型解析或超出允许范围
    UnknownSection,  // 未知的 [section]
    UnknownKey,      // 已知 section 中的未知键
    MissingRequired  // 必填字段缺失或组合不合法
};

// 带行号（1 起）的配置错误；to_string 返回 "line N: message"。
struct ConfigError {
    ConfigErrorKind kind = ConfigErrorKind::Syntax;
    std::size_t line = 0;
    std::string message;

    std::string to_string() const;
};

// 权限声明：默认拒绝；allow/deny 为能力名列表。
struct PermissionConfig {
    bool default_allow = false;
    std::vector<std::string> allow;
    std::vector<std::string> deny;
};

// 打包声明：产物名、厂商、图标源图与目标格式。
// [package] resources 条目（#9 WP3）：fns build 期把 src（项目根相对）拷到
// 产物目录的 dest（可执行旁落盘，供 shell 白名单 $APPDIR 引用）。运行期仅解析校验。
struct PackageResourceConfig {
    std::string src;
    std::string dest;
};

struct PackageConfig {
    std::string name;
    std::string vendor;
    std::string icon;
    std::string formats;  // 逗号分隔：zip, tgz, deb, dmg, msi, appimage
    bool appimage = false;
    std::vector<PackageResourceConfig> resources;
};

// 更新声明：清单地址、发布渠道与签名公钥。
struct UpdateConfig {
    bool enabled = false;
    std::string endpoint;
    std::string channel = "stable";
    std::string public_key;
};

// shell 白名单条目（#9，docs/shell-http-commands.md §2 D1/D2）：
// name＝IPC 调用键（payload.program）；path＝绝对路径、$APPDIR 前缀（应用目录
// 锚定，sidecar）或裸命令名（须 resolve = "path" 显式开通 PATH 解析）；
// args_template＝参数模板：字面段逐字相等，"{n}" 段接受任意单 token。
struct ShellProgramConfig {
    std::string name;
    std::string path;
    // "fixed"（默认）＝path 原样解析；"path"＝允许 PATH 查找。
    std::string resolve = "fixed";
    std::vector<std::string> args_template;
};

// [shell] 节：白名单为空＝shell 命令不注册（默认拒绝且零破坏）。
struct ShellConfig {
    std::vector<ShellProgramConfig> allowed;
    // stdout/stderr 各自捕获上限（字节）。
    int max_output_bytes = 262144;
    // 缺省执行超时；payload 的 timeout_ms 可覆盖，框架上限 600000。
    int timeout_ms = 30000;
};

// [http] 节：allowed_hosts 为 scheme://host[:port] 精确 origin（解析期经
// normalize_connect_origin 规范化）；为空＝http.fetch 不注册（默认拒绝且零破坏）。
struct HttpConfig {
    std::vector<std::string> allowed_hosts;
    // 响应体上限（字节），超限截断并置 truncated。
    int max_response_bytes = 2097152;
};

// 插件声明：是否启用独立宿主、宿主路径、重建与超时策略、签名校验策略。
// host 为空表示在应用可执行文件同目录查找 fns_plugin_host。
struct PluginConfig {
    bool enabled = true;
    std::string host;
    int max_restarts = 1;
    int startup_timeout_ms = 5000;
    int command_timeout_ms = 30000;
    bool serial = false;
    // require：必须验签且通过；allow-unsigned：无签名时放行，有签名仍校验。
    std::string signature_policy = "require";
    // Ed25519 公钥十六进制（可带 ed25519: 前缀），require 策略下必填。
    std::string public_key;
};

// 宿主声明：资源上限、健康检查间隔与日志落盘路径（空为仅 stderr）。
// max_memory_mb / max_cpu_seconds / heartbeat_ms 为 0 表示不限制或关闭探活。
struct HostConfig {
    std::string log_path;
    int max_memory_mb = 0;
    int max_cpu_seconds = 0;
    int heartbeat_ms = 5000;
};

// 单实例与深链接声明；single_instance_id 为空表示禁用单实例。
struct InstanceConfig {
    std::string single_instance_id;
    std::string deep_link_scheme;
    bool activate_on_forward = true;
};

// 崩溃报告声明；app_id 为空禁用报告写入。
struct CrashConfig {
    bool enabled = true;
    std::string dump_dir;
    std::string app_id = "fenestra";
    std::string app_version;
};

// WebView 声明：user_data_dir 为空时按应用隔离到
// %LOCALAPPDATA%\<app-id>\WebView2（应用标识优先 [app].identifier，其次 [crash].app_id）；
// 非空时覆盖默认值，相对路径相对应用数据目录（%LOCALAPPDATA%）解析。
struct WebViewConfig {
    std::string user_data_dir;
};

// 运行时调优：CSP 强制度、开发面板、IPC 线程池与 WebView 重建。
// ipc_workers 为 0 表示按硬件并发度取 2..8；webview_max_restarts 重建上限。
struct RuntimeTuning {
    bool strict_csp = false;
    bool dev_metrics_panel = false;
    bool webview_auto_restart = true;
    int webview_max_restarts = 3;
    int ipc_workers = 0;
    bool forward_accessibility_preferences = true;
};

// Fenestra.toml 的应用配置视图；未出现的字段保留默认值。
struct AppConfig {
    std::string name = "Fenestra";
    std::string version = "0.1.0";
    std::string identifier;
    std::string frontend_dir = "frontend";
    std::string entry = "index.html";
    WindowOptions window;
    std::string content_security_policy;
    std::vector<std::string> allowed_connect_origins;
    bool dev_reload = false;
    PermissionConfig permissions;
    PackageConfig package;
    UpdateConfig update;
    ShellConfig shell;
    HttpConfig http;
    PluginConfig plugins;
    HostConfig host;
    InstanceConfig instance;
    CrashConfig crash;
    WebViewConfig webview;
    RuntimeTuning runtime;
};

// 解析 TOML 子集：支持 [section]、key = "string" | int | true/false、逗号分隔列表与 # 注释。
// 未知 section/键、取值非法与必填缺失都会返回带行号的 ConfigError。
std::expected<AppConfig, ConfigError> parse_app_config(std::string_view text);

}  // namespace fns::kernel
