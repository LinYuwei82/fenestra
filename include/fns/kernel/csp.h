#pragma once

#include <memory>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

#include "fns/kernel/asset.h"

namespace fns::kernel {

// 默认内容安全策略：只允许同源脚本与资源，禁止内联脚本、对象嵌入与框架嵌套。
inline constexpr std::string_view kDefaultCsp =
    "default-src 'self'; script-src 'self'; style-src 'self' 'unsafe-inline'; "
    "img-src 'self' data:; connect-src 'self'; object-src 'none'; "
    "base-uri 'none'; frame-ancestors 'none'";

// 开发态策略：在生产策略基础上仅放宽到回环地址（127.0.0.1 / localhost），
// 用于 Vite HMR 的模块请求与 WebSocket。不得用于生产。
inline constexpr std::string_view kDevLoopbackCsp =
    "default-src 'self'; "
    "script-src 'self' 'unsafe-inline' http://127.0.0.1:* http://localhost:*; "
    "style-src 'self' 'unsafe-inline'; "
    "img-src 'self' data:; "
    "connect-src 'self' ws://127.0.0.1:* ws://localhost:* http://127.0.0.1:* http://localhost:*; "
    "object-src 'none'; base-uri 'none'; frame-ancestors 'none'";

// 是否为回环开发服务器 URL：仅接受 http/https 且主机为 127.0.0.1 或 localhost。
// 0.0.0.0、局域网地址、其他域名一律返回 false。
bool is_loopback_dev_url(std::string_view url);

// 选择实际生效的 CSP：
// - 空策略表示关闭 CSP，原样返回；
// - dev_mode 且页面来自回环地址 → kDevLoopbackCsp；
// - 其余情况（含生产、严格模式、非回环开发地址）→ strict_policy。
std::string select_content_security_policy(std::string_view strict_policy, bool dev_mode,
                                           std::string_view page_url);

// 校验并规范化外部源：仅接受 http/https 的精确 origin（可带端口），
// 拒绝路径、查询串、凭据、通配符、IPv6 与非法端口。合法时返回去掉末尾 '/' 的值。
std::optional<std::string> normalize_connect_origin(std::string_view origin);

// 把外部源白名单追加到 CSP 的 connect-src；非法或重复项被忽略。
// policy 为空（关闭 CSP）时原样返回空串；默认不传白名单即保持严格策略。
std::string append_connect_origins(std::string_view policy,
                                   const std::vector<std::string>& origins);

// 是否属于受信任的本地 app:// 源：仅接受空 authority 或 localhost（大小写不敏感）。
bool is_local_app_url(std::string_view url);

// 判断 HTML 中是否已包含 CSP meta 标签（大小写不敏感）。
bool has_csp_meta(std::string_view html);

// 将 CSP 以 meta 标签注入 HTML：插入到首个 <head ...> 之后；
// 没有 head 时前置；已存在 CSP meta 时原样返回。
std::string inject_csp_meta(std::string_view html, std::string_view policy);

// 以 CSP 包装资源提供者：对 HTML 资源注入 meta，其余资源原样透传。
std::shared_ptr<AssetProvider> make_csp_asset_provider(std::shared_ptr<AssetProvider> inner,
                                                       std::string policy);

}  // namespace fns::kernel
