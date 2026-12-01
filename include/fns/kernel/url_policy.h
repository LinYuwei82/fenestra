#pragma once

#include <optional>
#include <string>
#include <string_view>
#include <vector>

namespace fns::kernel {

// 统一的 URL 策略引擎：导航拦截（外链交给系统浏览器）与 CSP 外部源白名单
// 共享同一套解析与判定，避免两处逻辑各自演进。
struct UrlParts {
    std::string scheme;  // 小写 scheme
    std::string host;    // 小写主机；IPv6 字面量保留方括号
    std::string port;    // 原样数字，可为空
};

// 解析层级式 URL（scheme://authority/path）；无 "://" 或空 scheme 返回 nullopt。
// authority 保留主机与端口，userinfo 被剥离。
std::optional<UrlParts> parse_url(std::string_view url) noexcept;

// 是否为回环主机：127.0.0.1、localhost 与 [::1]（大小写不敏感）。
bool is_loopback_host(std::string_view host) noexcept;

// 导航策略：http/https 的非回环地址与 mailto:/tel: 交给系统浏览器；
// app:、about:、blob:、data:、file: 与回环 http(s) 留在应用内。
bool should_open_in_system_browser(std::string_view url) noexcept;

// 校验并规范化 CSP 外部源：仅接受 http/https 的精确 origin（可带端口），
// 拒绝路径、查询串、凭据、通配符、IPv6 与非法端口。合法时返回去掉末尾 '/' 的值。
std::optional<std::string> normalize_connect_origin(std::string_view origin);

// 把外部源白名单追加到 CSP 的 connect-src；非法或重复项被忽略。
// policy 为空（关闭 CSP）时原样返回空串；默认不传白名单即保持严格策略。
std::string append_connect_origins(std::string_view policy,
                                   const std::vector<std::string>& origins);

}  // namespace fns::kernel
