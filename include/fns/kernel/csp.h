#pragma once

#include <memory>
#include <string>
#include <string_view>

#include "fns/kernel/asset.h"

namespace fns::kernel {

// 默认内容安全策略：只允许同源脚本与资源，禁止内联脚本、对象嵌入与框架嵌套。
inline constexpr std::string_view kDefaultCsp =
    "default-src 'self'; script-src 'self'; style-src 'self' 'unsafe-inline'; "
    "img-src 'self' data:; connect-src 'self'; object-src 'none'; "
    "base-uri 'none'; frame-ancestors 'none'";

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
