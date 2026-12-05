// shell 内置命令装配（#9 WP1，docs/shell-http-commands.md §2 D1）：
// Fenestra.toml [shell] 声明→ShellOptions 搬运＋$APPDIR 前缀展开。
// 「未声明＝命令面不存在」由本文件把守：allowed 为空即整体不注册，
// 网关按未注册命令回 NotFound（区别于注册后逐次白名单校验的 Forbidden）。
#include <string>
#include <string_view>
#include <utility>

#include "fns/kernel/runtime.h"
#include "fns/kernel/shell_commands.h"
#include "shell_commands_exec.h"

namespace fns::kernel {
namespace {

// $APPDIR 前缀展开（§2 D6）：仅整段 token＋路径分隔符边界命中才替换，
// 应用目录取不到时原样保留（交给 locate 的 NotFound 三要素报路径问题）。
std::string expand_appdir(const std::string& raw, const std::string& app_dir) {
    constexpr std::string_view token = "$APPDIR";
    if (app_dir.empty() || raw.rfind(token, 0) != 0) {
        return raw;
    }
    const std::string_view rest = std::string_view(raw).substr(token.size());
    if (!rest.empty() && rest.front() != '/' && rest.front() != '\\') {
        return raw;
    }
    return app_dir + std::string(rest);
}

}  // namespace

void Runtime::register_shell_commands() {
    const ShellConfig& shell = config_.shell;
    if (shell.allowed.empty()) {
        return;
    }
    ShellOptions options;
    options.max_output_bytes = shell.max_output_bytes > 0
                                   ? static_cast<std::size_t>(shell.max_output_bytes)
                                   : static_cast<std::size_t>(262144);
    options.default_timeout_ms = shell.timeout_ms > 0 ? shell.timeout_ms : 30000;
    const std::string app_dir = shell_detail::app_dir_utf8();
    for (const ShellProgramConfig& entry : shell.allowed) {
        ShellProgram program;
        program.name = entry.name;
        program.path = expand_appdir(entry.path, app_dir);
        program.resolve_from_path = entry.resolve == "path";
        program.arg_template = entry.args_template;
        options.programs.push_back(std::move(program));
    }
    (void)fns::kernel::register_shell_commands(commands_, options);
}

}  // namespace fns::kernel
