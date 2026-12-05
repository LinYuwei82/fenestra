#pragma once

#include <cstddef>
#include <functional>
#include <memory>
#include <optional>
#include <string>
#include <vector>

#include "fns/kernel/command.h"
#include "fns/kernel/http_transport.h"

namespace fns::kernel {

// 受控 http 代理命令集（#9 WP2，docs/shell-http-commands.md §2 D1/D5）：
// http.fetch，capability 与命令同名，默认拒绝（网关按 CapabilityPolicy 校验）。
// 白名单为空时调用方（Runtime 按 [http] 声明）不注册＝命令不存在＝网关 NotFound
// ＝默认拒绝且零破坏；注册后逐次校验，白名单外＝Forbidden 三要素。
//
// 重定向纪律（§2 D5）：传输层关闭自动跟随（HttpRequest::max_redirects＝0），
// 命令层驱动跳转环——每跳 Location 解析为绝对 URL 后重新做 origin 白名单校验，
// ≤5 跳，超限或未声明 host＝Forbidden。301/302/303 后续按 GET 语义（不带体），
// 307/308 保留原方法与体。
//
// payload/result 均为 JSON：
//   http.fetch {"url"[, "method", "headers":{k:v}, "body", "timeout_ms"]}
//              → {"status":N,"headers":{k:v|[v,...],"body":"...","truncated":bool}
//   • headers 同名多值（如 set-cookie）合并为数组，其余为字符串（透传不裁剪）；
//   • body 非法 UTF-8＝Failed（"response body is not valid UTF-8"，MVP 边界）；
//   • 上限 max_response_bytes 截断置 truncated；payload.timeout_ms 钳位后自持
//     deadline（§2 D4），到点回 Failed 超时 detail（descriptor 不设执行器超时）。
struct HttpCommandOptions {
    // scheme://host[:port] 精确 origin 白名单（注册期已按 normalize_connect_origin
    // 规范化；比较按大小写不敏感的 origin 全等）。
    std::vector<std::string> allowed_hosts;
    // 最终响应体上限；超限停止读取并置 truncated。
    std::size_t max_response_bytes = 2 * 1024 * 1024;
    int default_timeout_ms = 30000;
    // payload.timeout_ms 的钳位上限（§2 D1 的 10 min）。
    int max_timeout_ms = 600000;
    // 重定向跳数上限（§2 D5 的 ≤5）。
    int max_redirect_hops = 5;
    // 传输层工厂；为空＝make_system_http_transport()（测试注入 Fake）。
    std::function<std::unique_ptr<HttpTransport>()> transport_factory;
};

// 注册 http.fetch；返回注册成功的数量（同名已存在时跳过，照 fs 先例）。
// allowed_hosts 为空也照常注册——空表＝一切 url 均 Forbidden（fail-closed，
// 与 shell 空 programs 同纪律）；「不注册」由调用方（Runtime 按配置声明）决定。
int register_http_commands(CommandRegistry& registry, const HttpCommandOptions& options);

// Location 解析纯函数（表驱动单测）：把重定向 Location 按 base URL 解为绝对
// URL；非法/相对不可解＝nullopt。
std::optional<std::string> resolve_redirect_location(std::string_view base_url,
                                                     std::string_view location);

// URL origin 提取纯函数：scheme://host[:port]（小写 scheme/host）；非 http(s)
// 或缺 authority＝nullopt。
std::optional<std::string> url_origin(std::string_view url);

}  // namespace fns::kernel
