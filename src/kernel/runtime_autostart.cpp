// 开机自启（#8 WP2）：Runtime 线程守卫、应用标识解析与内置
// app.autostart_set / app.autostart_get 命令。从 runtime.cpp 拆出以控制单文件
// 行数，模式同 runtime_hotkey.cpp；无跨平台纯逻辑，不单独立公共头。
#include <cstddef>
#include <optional>
#include <string>
#include <string_view>
#include <utility>

#include "fns/kernel/log.h"
#include "fns/kernel/runtime.h"
#include "fns/kernel/status.h"
#include "json_text.h"

namespace fns::kernel {
namespace {

// payload 顶层布尔字段提取：只接受 JSON 字面量 true/false（"1"/"yes" 一律
// 判非法，避免前端类型松动被静默吞掉）。
bool parse_bool_member(std::string_view payload, std::string_view key, bool& out) {
    std::string_view field;
    if (!fns::detail::find_member(payload, key, field)) {
        return false;
    }
    if (field == "true") {
        out = true;
        return true;
    }
    if (field == "false") {
        out = false;
        return true;
    }
    return false;
}

// payload 顶层字符串字段提取：字段不存在与「存在但不是字符串」分开作答
// （返回 has_field=false / parse_ok=false），同 runtime_hotkey 的极小 JSON 扫描。
bool parse_string_member(std::string_view payload, std::string_view key, std::string& out,
                         bool& has_field) {
    std::string_view field;
    has_field = fns::detail::find_member(payload, key, field);
    if (!has_field) {
        return true;
    }
    std::size_t pos = 0;
    return fns::detail::parse_string(field, pos, out);
}

// 后端写入失败的三要素 detail（发生了什么 + 具体值 + 改哪里）。
std::string autostart_failure_detail(std::string_view backend, Status status, bool enable) {
    const std::string action = enable ? "开启" : "关闭";
    switch (status) {
        case Status::InvalidArgument:
            return action +
                   "自启失败：后端未收到应用标识（app_id 为空）。修复：应用配置 "
                   "[app].identifier（或 RuntimeConfig.app_id / crash_app_id）后重试。";
        case Status::Forbidden:
            return action + "自启失败：系统策略拒绝了登录项写入（后端 " + std::string(backend) +
                   " 返回 forbidden）。修复：确认 GPO/MDM 是否禁用自启，或改由安装器写入。";
        case Status::NotSupported:
            return action + "自启失败：后端 '" + std::string(backend) +
                   "' 不支持开机自启。修复：在 Windows / macOS 13+ / X11 桌面会话运行。";
        default:
            return action + "自启失败：后端 '" + std::string(backend) + "' 返回 " +
                   std::string(status_name(status)) +
                   "。修复：检查磁盘/注册表写入权限与系统策略，稍后重试；set 成功不代表"
                   "系统一定拉起（企业策略可能拦截）。";
    }
}

}  // namespace

void Runtime::register_autostart_commands() {
    // 开关自启：payload {"enable":true,"args":"--minimized"}，args 可选。
    // Main 亲和：mac 后端 SMAppService 要求主线程；capability 与命令同名，
    // 默认拒绝、应用显式 allow。成功回 "true"，失败回带三要素 detail 的错误。
    CommandDescriptor set_command;
    set_command.name = "app.autostart_set";
    set_command.capability = "app.autostart_set";
    set_command.exec_on = ExecOn::Main;
    set_command.handler = [this](std::string_view payload) -> CommandResult {
        bool enable = false;
        if (!parse_bool_member(payload, "enable", enable)) {
            return std::unexpected(CommandError(
                Status::InvalidArgument,
                "payload 需要布尔字段 \"enable\"，例如 "
                "{\"enable\":true,\"args\":\"--minimized\"}；args 为可选字符串，会随拉起"
                "命令行一并写入（macOS 拉起不带参数，args 在 mac 上被忽略）。"));
        }
        std::string args;
        bool has_args = false;
        if (!parse_string_member(payload, "args", args, has_args)) {
            return std::unexpected(CommandError(Status::InvalidArgument,
                                                "\"args\" 须为字符串，例如 \"--minimized\"。"));
        }
        if (auto guarded = set_autostart_guarded(enable, args); !guarded.has_value()) {
            return std::unexpected(guarded.error());
        }
        return "true";
    };
    (void)commands_.add(std::move(set_command));

    // 查询真状态：{"enabled":true|false}。后端答不上来（能力缺失/读取异常）
    // 返回 NotSupported 错误，绝不用 false 伪装「已关闭」。
    CommandDescriptor get_command;
    get_command.name = "app.autostart_get";
    get_command.capability = "app.autostart_get";
    get_command.exec_on = ExecOn::Main;
    get_command.handler = [this](std::string_view) -> CommandResult {
        if (platform_ == nullptr) {
            return std::unexpected(
                CommandError(Status::Failed, "Runtime 未装配平台后端，无法查询自启真状态"));
        }
        const std::optional<bool> enabled = autostart_enabled();
        if (!enabled.has_value()) {
            return std::unexpected(CommandError(
                Status::NotSupported,
                "后端 '" + std::string(platform_->info().name) +
                    "' 无法回答开机自启的真实状态（能力未实现、应用标识未注入或读取失败），"
                    "不以 false 伪装结果。修复：确认运行在受支持的桌面会话（Windows / "
                    "macOS 13+ / X11），并已配置应用配置 [app].identifier。"));
        }
        return std::string("{\"enabled\":") + (*enabled ? "true" : "false") + "}";
    };
    (void)commands_.add(std::move(get_command));
}

bool Runtime::autostart_supported() const noexcept {
    return platform_ != nullptr && platform_->autostart_supported();
}

Status Runtime::set_autostart(bool enable, std::string_view extra_args) {
    const auto guarded = set_autostart_guarded(enable, extra_args);
    return guarded.has_value() ? Status::Ok : guarded.error().code;
}

std::optional<bool> Runtime::autostart_enabled() const {
    if (platform_ == nullptr) {
        return std::nullopt;
    }
    // 与 set 同线程契约（mac 后端 SMAppService status 要求主线程）。误线程
    // 作答「无法知晓」nullopt 并留日志，绝不伪造状态。
    if (!platform_->running_on_ui_thread()) {
        log_warn("autostart.wrong_thread", "\"op\":\"get\"");
        return std::nullopt;
    }
    return platform_->autostart_enabled();
}

std::string Runtime::resolved_autostart_app_id() const {
    return config_.app_id.empty() ? config_.crash_app_id : config_.app_id;
}

std::expected<void, CommandError> Runtime::set_autostart_guarded(bool enable,
                                                                 std::string_view extra_args) {
    if (platform_ == nullptr) {
        return std::unexpected(
            CommandError(Status::Failed, "Runtime 未装配平台后端，无法设置开机自启"));
    }
    // 自启写入收口在 UI 线程（mac SMAppService 契约）；内置命令已由
    // exec_on=Main 保证，C++ 直调方若在其它线程须先自行 platform().post。
    if (!platform_->running_on_ui_thread()) {
        return std::unexpected(
            CommandError(Status::WrongThread,
                         "set_autostart 须在平台 UI 线程调用；Worker 命令请改经 "
                         "platform().post 转投，或把命令标注 exec_on=Main（thread = \"main\"）。"));
    }
    if (resolved_autostart_app_id().empty()) {
        return std::unexpected(CommandError(
            Status::InvalidArgument,
            "应用标识为空：开机自启以 app_id 作为系统登录项的稳定名称（Win 注册表值名 / "
            "Linux autostart 桌面项文件名）。修复：应用配置 [app].identifier，或配置 "
            "RuntimeConfig.app_id / crash_app_id。"));
    }
    if (!platform_->autostart_supported()) {
        return std::unexpected(
            CommandError(Status::NotSupported,
                         "当前平台后端 '" + std::string(platform_->info().name) +
                             "' 不支持开机自启。修复：在 Windows / macOS 13+ / X11 桌面会话运行"
                             "（macOS 12 及以下无 legacy 回落，如实 NotSupported）。"));
    }
    const Status status = platform_->set_autostart(enable, extra_args);
    if (status != Status::Ok) {
        return std::unexpected(
            CommandError(status, autostart_failure_detail(platform_->info().name, status, enable)));
    }
    log_info("app.autostart_set",
             std::string("\"enable\":") + (enable ? "true" : "false") + ",\"app_id\":\"" +
                 fns::detail::escape_string(resolved_autostart_app_id()) + "\"");
    return {};
}

}  // namespace fns::kernel
