#include "fns/kernel/csp.h"

#include <optional>
#include <string>
#include <string_view>
#include <utility>

namespace fns::kernel {
namespace {

char lower_ascii(char c) noexcept {
    return c >= 'A' && c <= 'Z' ? static_cast<char>(c - 'A' + 'a') : c;
}

bool equals_ignore_case(std::string_view left, std::string_view right) noexcept {
    if (left.size() != right.size()) {
        return false;
    }
    for (std::size_t i = 0; i < left.size(); ++i) {
        if (lower_ascii(left[i]) != lower_ascii(right[i])) {
            return false;
        }
    }
    return true;
}

bool starts_with_ignore_case(std::string_view text, std::string_view prefix) noexcept {
    return text.size() >= prefix.size() &&
           equals_ignore_case(text.substr(0, prefix.size()), prefix);
}

std::size_t find_ignore_case(std::string_view text, std::string_view needle) noexcept {
    if (needle.empty() || text.size() < needle.size()) {
        return std::string_view::npos;
    }
    for (std::size_t i = 0; i + needle.size() <= text.size(); ++i) {
        if (equals_ignore_case(text.substr(i, needle.size()), needle)) {
            return i;
        }
    }
    return std::string_view::npos;
}

// HTML 资源才注入 CSP；其他类型（脚本、样式、图片）原样透传。
bool is_html_asset(std::string_view path) noexcept {
    const std::size_t dot = path.rfind('.');
    if (dot == std::string_view::npos) {
        return false;
    }
    const std::string_view extension = path.substr(dot + 1);
    return equals_ignore_case(extension, "html") || equals_ignore_case(extension, "htm");
}

std::string escape_attribute(std::string_view text) {
    std::string out;
    out.reserve(text.size());
    for (const char c : text) {
        if (c == '"' || c == '&') {
            out += c == '"' ? "&quot;" : "&amp;";
        } else {
            out.push_back(c);
        }
    }
    return out;
}

class CspAssetProvider final : public AssetProvider {
   public:
    CspAssetProvider(std::shared_ptr<AssetProvider> inner, std::string policy)
        : inner_(std::move(inner)), policy_(std::move(policy)) {}

    std::optional<std::string> load(std::string_view path) const override {
        auto content = inner_->load(path);
        if (!content || policy_.empty() || !is_html_asset(path)) {
            return content;
        }
        return inject_csp_meta(*content, policy_);
    }

   private:
    std::shared_ptr<AssetProvider> inner_;
    std::string policy_;
};

}  // namespace

bool is_local_app_url(std::string_view url) {
    constexpr std::string_view kScheme = "app://";
    if (!starts_with_ignore_case(url, kScheme)) {
        return false;
    }
    std::string_view rest = url.substr(kScheme.size());
    const std::size_t end = rest.find_first_of("/?#");
    const std::string_view authority = rest.substr(0, end);
    // app:///index.html 与 app://index.html 都视为无 authority。
    if (authority.empty()) {
        return true;
    }
    // 带端口或用户名的形式一律不视为本地源。
    return equals_ignore_case(authority, "localhost");
}

bool has_csp_meta(std::string_view html) {
    return find_ignore_case(html, "content-security-policy") != std::string_view::npos;
}

std::string inject_csp_meta(std::string_view html, std::string_view policy) {
    if (policy.empty() || has_csp_meta(html)) {
        return std::string(html);
    }

    const std::string tag = "<meta http-equiv=\"Content-Security-Policy\" content=\"" +
                            escape_attribute(policy) + "\">";
    const std::size_t head = find_ignore_case(html, "<head");
    if (head == std::string_view::npos) {
        return tag + std::string(html);
    }
    const std::size_t close = html.find('>', head);
    if (close == std::string_view::npos) {
        return tag + std::string(html);
    }

    std::string out(html.substr(0, close + 1));
    out += tag;
    out.append(html.substr(close + 1));
    return out;
}

std::shared_ptr<AssetProvider> make_csp_asset_provider(std::shared_ptr<AssetProvider> inner,
                                                       std::string policy) {
    if (!inner || policy.empty()) {
        return inner;
    }
    return std::make_shared<CspAssetProvider>(std::move(inner), std::move(policy));
}

namespace {

// 拆出 scheme 与 authority；成功时 authority 已去掉 userinfo 与端口。
bool split_http_url(std::string_view url, std::string_view& scheme, std::string_view& host) {
    const std::size_t scheme_end = url.find("://");
    if (scheme_end == std::string_view::npos) {
        return false;
    }
    scheme = url.substr(0, scheme_end);
    std::string_view rest = url.substr(scheme_end + 3);
    const std::size_t authority_end = rest.find_first_of("/?#");
    std::string_view authority = rest.substr(0, authority_end);
    if (authority.empty() || authority.find('@') != std::string_view::npos) {
        return false;
    }
    // IPv6 字面量不在回环白名单内。
    if (authority.front() == '[') {
        return false;
    }
    const std::size_t colon = authority.find(':');
    host = colon == std::string_view::npos ? authority : authority.substr(0, colon);
    return !host.empty();
}

}  // namespace

bool is_loopback_dev_url(std::string_view url) {
    std::string_view scheme;
    std::string_view host;
    if (!split_http_url(url, scheme, host)) {
        return false;
    }
    if (!equals_ignore_case(scheme, "http") && !equals_ignore_case(scheme, "https")) {
        return false;
    }
    return equals_ignore_case(host, "127.0.0.1") || equals_ignore_case(host, "localhost");
}

std::string select_content_security_policy(std::string_view strict_policy, bool dev_mode,
                                           std::string_view page_url) {
    if (strict_policy.empty()) {
        return {};
    }
    if (dev_mode && is_loopback_dev_url(page_url)) {
        return std::string(kDevLoopbackCsp);
    }
    return std::string(strict_policy);
}

}  // namespace fns::kernel
