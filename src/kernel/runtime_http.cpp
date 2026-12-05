// http 内置命令装配（#9 WP2，docs/shell-http-commands.md §2 D1）：
// Fenestra.toml [http] 声明→HttpCommandOptions 搬运。
// 「未声明＝命令面不存在」由本文件把守：allowed_hosts 为空即整体不注册，
// 网关按未注册命令回 NotFound（区别于注册后逐次白名单校验的 Forbidden）。
#include <cstddef>
#include <utility>

#include "fns/kernel/config.h"
#include "fns/kernel/http_commands.h"
#include "fns/kernel/runtime.h"

namespace fns::kernel {

void Runtime::register_http_commands() {
    const HttpConfig& http = config_.http;
    if (http.allowed_hosts.empty()) {
        return;
    }
    HttpCommandOptions options;
    options.allowed_hosts = http.allowed_hosts;
    options.max_response_bytes = http.max_response_bytes > 0
                                     ? static_cast<std::size_t>(http.max_response_bytes)
                                     : static_cast<std::size_t>(2 * 1024 * 1024);
    (void)fns::kernel::register_http_commands(commands_, options);
}

}  // namespace fns::kernel
