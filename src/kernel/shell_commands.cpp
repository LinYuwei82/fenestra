// 受控外部进程命令集（#9）：命令面守卫、白名单/模板匹配与注册；进程启动/
// 等待/杀的实际执行在 shell_commands_exec_{win32,posix}.cpp（契约见
// shell_commands_exec.h）。能力校验在网关（ipc_bridge），这里只做白名单、
// 模板与上限；错误 detail 遵循诊断三要素。
#include "fns/kernel/shell_commands.h"

#include <cstddef>
#include <cstdint>
#include <cstdlib>
#include <initializer_list>
#include <memory>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

#include "fns/command_runtime.h"
#include "fns/kernel/log.h"
#include "json_text.h"
#include "payload_guard.h"
#include "shell_commands_exec.h"

namespace fns::kernel {
namespace {

using fns::detail::find_member;
using fns::detail::skip_ws;
using fns::kernel::detail::first_extra_field;
using fns::kernel::detail::get_optional_int;
using fns::kernel::detail::get_string;
using fns::kernel::detail::get_string_array;

CommandError invalid_payload(const std::string& why) {
    return CommandError{Status::InvalidArgument,
                        "shell 命令 payload 非法：" + why + "。修复：检查字段名与类型（JSON）。"};
}

struct ExecRequest {
    std::string program;
    std::vector<std::string> args;
    int timeout_ms = 0;
    const ShellProgram* matched = nullptr;  // 指向 options.programs 条目（同步调用内有效）。
};

std::string join_template(const ShellProgram& program) {
    std::string joined;
    for (const std::string& segment : program.arg_template) {
        if (!joined.empty()) {
            joined += ", ";
        }
        joined += '"' + segment + '"';
    }
    return joined;
}

// 共用前段守卫：payload 形状 → 白名单条目 → 参数模板。返回命中的请求。
std::expected<ExecRequest, CommandError> parse_request(
    const ShellOptions& options, std::string_view payload, bool with_timeout,
    std::initializer_list<std::string_view> allowed) {
    if (!fns::Value::parse(payload)) {
        return std::unexpected(invalid_payload("payload 不是合法 JSON"));
    }
    if (const auto extra = first_extra_field(payload, allowed)) {
        return std::unexpected(
            CommandError{Status::InvalidArgument, "shell 命令 payload 含未知字段 '" + *extra +
                                                      "'。修复：仅允许 " +
                                                      [allowed] {
                                                          std::string joined;
                                                          for (std::string_view key : allowed) {
                                                              if (!joined.empty()) {
                                                                  joined += "/";
                                                              }
                                                              joined += key;
                                                          }
                                                          return joined;
                                                      }() +
                                                      "。"});
    }
    ExecRequest req;
    if (!get_string(payload, "program", req.program)) {
        return std::unexpected(invalid_payload("缺少字符串字段 program"));
    }
    if (!get_string_array(payload, "args", req.args)) {
        return std::unexpected(invalid_payload("args 必须是 JSON 字符串数组"));
    }
    req.timeout_ms = options.default_timeout_ms;
    if (with_timeout) {
        bool not_present = false;
        if (!get_optional_int(payload, "timeout_ms", req.timeout_ms, not_present) && !not_present) {
            return std::unexpected(invalid_payload("timeout_ms 需为 1..600000 的整数"));
        }
        if (req.timeout_ms > options.max_timeout_ms) {
            req.timeout_ms = options.max_timeout_ms;
        }
    }

    const ShellProgram* hit = nullptr;
    for (const ShellProgram& program : options.programs) {
        if (program.name == req.program) {
            hit = &program;
            break;
        }
    }
    if (hit == nullptr) {
        return std::unexpected(CommandError{
            Status::Forbidden, "程序 '" + req.program +
                                   "' 不在白名单。修复：在 Fenestra.toml [[shell.allowed]] 声明 "
                                   "name = \"" +
                                   req.program + "\"（或改用已声明条目）。"});
    }
    if (!match_arg_template(hit->arg_template, req.args)) {
        return std::unexpected(CommandError{
            Status::Forbidden, "程序 '" + req.program + "' 的参数不匹配模板 args = [" +
                                   join_template(*hit) +
                                   "]。修复：字面段须逐字相等，占位段各接受一个参数。"});
    }
    req.matched = hit;
    return req;
}

}  // namespace

bool match_arg_template(const std::vector<std::string>& pattern,
                        const std::vector<std::string>& args) {
    if (pattern.size() != args.size()) {
        return false;
    }
    for (std::size_t i = 0; i < pattern.size(); ++i) {
        const std::string& segment = pattern[i];
        if (!segment.empty() && segment.front() == '{') {
            continue;  // 声明期已保证 {n} 形态：占位段接受任意单 token。
        }
        if (segment != args[i]) {
            return false;
        }
    }
    return true;
}

namespace {

CommandResult shell_execute(const ShellOptions& options, std::string_view payload) {
    auto req = parse_request(options, payload, true, {"program", "args", "timeout_ms"});
    if (!req) {
        return std::unexpected(req.error());
    }
    auto outcome = shell_detail::run_capture(*req->matched, req->args, options.max_output_bytes,
                                             req->timeout_ms);
    if (!outcome) {
        return std::unexpected(outcome.error());
    }
    return "{\"program\":\"" + json_escape(req->program) +
           "\",\"exit_code\":" + std::to_string(outcome->exit_code) + ",\"stdout\":\"" +
           json_escape(outcome->stdout_text) + "\",\"stderr\":\"" +
           json_escape(outcome->stderr_text) +
           "\",\"stdout_truncated\":" + (outcome->stdout_truncated ? "true" : "false") +
           ",\"stderr_truncated\":" + (outcome->stderr_truncated ? "true" : "false") +
           ",\"timed_out\":" + (outcome->timed_out ? "true" : "false") + "}";
}

CommandResult shell_spawn(const ShellOptions& options, std::string_view payload) {
    auto req = parse_request(options, payload, false, {"program", "args"});
    if (!req) {
        return std::unexpected(req.error());
    }
    auto pid = shell_detail::spawn_detached(*req->matched, req->args);
    if (!pid) {
        return std::unexpected(pid.error());
    }
    return "{\"program\":\"" + json_escape(req->program) + "\",\"pid\":" + std::to_string(*pid) +
           "}";
}

CommandResult shell_kill(std::string_view payload) {
    if (!fns::Value::parse(payload)) {
        return std::unexpected(invalid_payload("payload 不是合法 JSON"));
    }
    if (const auto extra = first_extra_field(payload, {"pid"})) {
        return std::unexpected(CommandError{
            Status::InvalidArgument, "shell.kill 只接受 {\"pid\":N}：未知字段 '" + *extra + "'。"});
    }
    std::string_view member;
    if (!find_member(payload, "pid", member)) {
        return std::unexpected(invalid_payload("缺少整数字段 pid"));
    }
    std::size_t pos = 0;
    skip_ws(member, pos);
    const std::size_t begin = pos;
    while (pos < member.size() && member[pos] >= '0' && member[pos] <= '9') {
        ++pos;
    }
    skip_ws(member, pos);
    if (pos != member.size() || pos == begin) {
        return std::unexpected(invalid_payload("pid 需为非负整数"));
    }
    const unsigned long long pid =
        std::strtoul(std::string(member.substr(begin, pos - begin)).c_str(), nullptr, 10);
    auto state = shell_detail::kill_managed_pid(pid);
    if (!state) {
        return std::unexpected(state.error());
    }
    if (!state->empty()) {
        return "{\"pid\":" + std::to_string(pid) + ",\"state\":\"" + *state + "\"}";
    }
    return "{\"pid\":" + std::to_string(pid) + ",\"state\":\"not-managed\"}";
}

}  // namespace

int register_shell_commands(CommandRegistry& registry, const ShellOptions& options) {
    // 处理器生命周期长于本调用：options 由 shared_ptr 持有（fs 先例）。
    const auto opts = std::make_shared<ShellOptions>(options);
    auto add_command = [&registry, opts](const char* name, int exec_timeout_ms,
                                         CommandHandler handler) {
        CommandDescriptor descriptor;
        descriptor.name = name;
        descriptor.capability = name;
        descriptor.exec_on = ExecOn::Worker;
        descriptor.timeout_ms = exec_timeout_ms;
        descriptor.serial = false;  // 子进程相互独立，允许并发。
        descriptor.handler = std::move(handler);
        return registry.add(std::move(descriptor));
    };

    int registered = 0;
    // execute＝时限自持（§2 D4：超时先杀进程再回信封，descriptor 不设执行器
    // 超时）；spawn/kill 本体秒回，执行器 5 s 兜底（设计稿 §3 表）。
    if (add_command("shell.execute", 0,
                    [opts](std::string_view payload) { return shell_execute(*opts, payload); })) {
        ++registered;
    }
    if (add_command("shell.spawn", 5000,
                    [opts](std::string_view payload) { return shell_spawn(*opts, payload); })) {
        ++registered;
    }
    if (add_command("shell.kill", 5000,
                    [](std::string_view payload) { return shell_kill(payload); })) {
        ++registered;
    }
    return registered;
}

}  // namespace fns::kernel
