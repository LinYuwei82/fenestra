#include "fns/kernel/about.h"

#include <optional>
#include <string>
#include <string_view>
#include <utility>

#include "fns/kernel/asset.h"
#include "fns/kernel/version.h"
#include "json_text.h"

namespace fns::kernel {
namespace {

constexpr std::string_view kAboutHtmlPath = "__fenestra/about.html";
constexpr std::string_view kAboutCssPath = "__fenestra/about.css";
constexpr std::string_view kAboutJsPath = "__fenestra/about.js";

constexpr std::string_view kAboutCss = R"CSS(:root {
  color-scheme: light dark;
  --fg: #1f2328;
  --muted: #6a737d;
  --line: #d8dee4;
  --card: #ffffff;
  --bg: #f6f8fa;
  --accent: #0969da;
}
@media (prefers-color-scheme: dark) {
  :root {
    --fg: #e6edf3;
    --muted: #8b949e;
    --line: #30363d;
    --card: #161b22;
    --bg: #0d1117;
    --accent: #4493f8;
  }
}
* { box-sizing: border-box; }
body {
  margin: 0;
  padding: 24px;
  background: var(--bg);
  color: var(--fg);
  font: 13px/1.55 -apple-system, BlinkMacSystemFont, "Segoe UI", sans-serif;
}
main { max-width: 520px; margin: 0 auto; }
.brand { display: flex; align-items: center; gap: 14px; margin-bottom: 18px; }
.brand img { width: 56px; height: 56px; border-radius: 12px; object-fit: contain; }
.brand h1 { margin: 0; font-size: 20px; font-weight: 600; }
.brand p { margin: 2px 0 0; color: var(--muted); font-size: 12px; }
.card {
  background: var(--card);
  border: 1px solid var(--line);
  border-radius: 10px;
  padding: 4px 16px;
}
dl { margin: 0; }
.row {
  display: flex;
  gap: 16px;
  padding: 9px 0;
  border-bottom: 1px solid var(--line);
}
.row:last-child { border-bottom: 0; }
dt { flex: 0 0 96px; color: var(--muted); }
dd { margin: 0; flex: 1; word-break: break-all; }
.diagnostics { margin-top: 18px; }
.diagnostics label { display: block; color: var(--muted); margin-bottom: 6px; }
textarea {
  width: 100%;
  resize: vertical;
  min-height: 132px;
  padding: 10px;
  border: 1px solid var(--line);
  border-radius: 8px;
  background: var(--card);
  color: var(--fg);
  font: 12px/1.5 ui-monospace, SFMono-Regular, Menlo, monospace;
}
.actions { display: flex; align-items: center; gap: 10px; margin-top: 10px; }
button {
  padding: 6px 14px;
  border: 1px solid transparent;
  border-radius: 6px;
  background: var(--accent);
  color: #fff;
  font: inherit;
  cursor: pointer;
}
button:active { opacity: .85; }
#fns-about-copy-status { color: var(--muted); }
)CSS";

constexpr std::string_view kAboutJs = R"JS((function () {
  var button = document.getElementById('fns-about-copy');
  var area = document.getElementById('fns-about-diagnostics');
  var status = document.getElementById('fns-about-copy-status');
  if (!button || !area || !status) { return; }

  function report(ok) {
    status.textContent = ok ? '已复制' : '复制失败，请手动全选复制';
    window.setTimeout(function () { status.textContent = ''; }, 3000);
  }
  function fallback() {
    try {
      area.focus();
      area.select();
      report(document.execCommand('copy'));
    } catch (error) {
      report(false);
    }
  }
  button.addEventListener('click', function () {
    if (navigator.clipboard && navigator.clipboard.writeText) {
      navigator.clipboard.writeText(area.value).then(
        function () { report(true); },
        function () { fallback(); });
      return;
    }
    fallback();
  });
})();)JS";

std::string path_text(const std::filesystem::path& path) {
    if (path.empty()) {
        return {};
    }
    const auto text = path.u8string();
    return std::string(reinterpret_cast<const char*>(text.data()), text.size());
}

std::string escape_html(std::string_view text) {
    std::string out;
    out.reserve(text.size());
    for (const char c : text) {
        switch (c) {
            case '&':
                out += "&amp;";
                break;
            case '<':
                out += "&lt;";
                break;
            case '>':
                out += "&gt;";
                break;
            case '"':
                out += "&quot;";
                break;
            case '\'':
                out += "&#39;";
                break;
            default:
                out.push_back(c);
                break;
        }
    }
    return out;
}

std::string display_or(std::string_view value, std::string_view fallback) {
    return value.empty() ? std::string(fallback) : std::string(value);
}

std::string update_state_text(const AboutUpdateStatus& update) {
    switch (update.last_result) {
        case UpdateCheckResult::NotChecked:
            return "尚未检查";
        case UpdateCheckResult::UpToDate:
            return "已是最新版本";
        case UpdateCheckResult::UpdateAvailable:
            return update.available_version.empty()
                       ? std::string("有新版本")
                       : "有新版本 " + update.available_version;
        case UpdateCheckResult::Failed:
            return update.last_error.empty() ? std::string("检查失败")
                                             : "检查失败：" + update.last_error;
    }
    return "尚未检查";
}

std::string last_checked_text(const AboutUpdateStatus& update) {
    return update.last_checked_at.empty() ? std::string("尚未检查") : update.last_checked_at;
}

void append_row(std::string& html, std::string_view label, const std::string& value) {
    html += "<div class=\"row\"><dt>";
    html += escape_html(label);
    html += "</dt><dd>";
    html += escape_html(value);
    html += "</dd></div>";
}

class DefaultAboutPage final : public AboutPage {
   public:
    std::string render(const AboutInfo& info, const AboutBrand& brand) const override {
        const std::string document_title =
            brand.product_name.empty() ? std::string("关于") : "关于 " + brand.product_name;
        const std::string current_version =
            display_or(info.update.current_version, info.app_version);

        std::string html = "<!doctype html><html lang=\"zh-CN\"><head><meta charset=\"utf-8\">";
        html += "<meta name=\"viewport\" content=\"width=device-width, initial-scale=1\">";
        html += "<title>" + escape_html(document_title) + "</title>";
        html += "<link rel=\"stylesheet\" href=\"/__fenestra/about.css\">";
        html += "</head><body><main>";

        const bool has_brand =
            !brand.product_name.empty() || !brand.icon_url.empty() || !brand.copyright.empty();
        if (has_brand) {
            html += "<header class=\"brand\">";
            if (!brand.icon_url.empty()) {
                html += "<img src=\"" + escape_html(brand.icon_url) + "\" alt=\"\">";
            }
            html += "<div>";
            if (!brand.product_name.empty()) {
                html += "<h1>" + escape_html(brand.product_name) + "</h1>";
            }
            if (!brand.copyright.empty()) {
                html += "<p>" + escape_html(brand.copyright) + "</p>";
            }
            html += "</div></header>";
        }

        html += "<section class=\"card\"><dl>";
        append_row(html, "应用版本", display_or(info.app_version, "未提供"));
        append_row(html, "构建号", display_or(info.build_number, "未提供"));
        append_row(html, "框架版本", display_or(info.framework_version, "未知"));
        append_row(html, "当前版本", display_or(current_version, "未知"));
        append_row(html, "更新状态", update_state_text(info.update));
        append_row(html, "最近检查", last_checked_text(info.update));
        append_row(html, "诊断信息路径", display_or(info.diagnostics_path, "未配置"));
        html += "</dl></section>";

        html += "<section class=\"diagnostics\">";
        html += "<label for=\"fns-about-diagnostics\">诊断信息（复制后可直接粘贴到反馈）</label>";
        html += "<textarea id=\"fns-about-diagnostics\" readonly>";
        html += escape_html(about_diagnostics_text(info, brand));
        html += "</textarea>";
        html += "<div class=\"actions\"><button id=\"fns-about-copy\" type=\"button\">";
        html += "复制诊断信息</button><span id=\"fns-about-copy-status\"></span></div>";
        html += "</section>";

        html += "<script src=\"/__fenestra/about.js\" defer></script>";
        html += "</main></body></html>";
        return html;
    }
};

class AboutAssetProvider final : public AssetProvider {
   public:
    AboutAssetProvider(std::shared_ptr<AssetProvider> inner, AboutService& service)
        : inner_(std::move(inner)), service_(service) {}

    std::optional<std::string> load(std::string_view path) const override {
        if (path == kAboutHtmlPath) {
            return service_.page_html();
        }
        if (path == kAboutCssPath) {
            return std::string(kAboutCss);
        }
        if (path == kAboutJsPath) {
            return std::string(kAboutJs);
        }
        return inner_ ? inner_->load(path) : std::nullopt;
    }

   private:
    std::shared_ptr<AssetProvider> inner_;
    AboutService& service_;
};

}  // namespace

std::string_view update_check_result_name(UpdateCheckResult result) noexcept {
    switch (result) {
        case UpdateCheckResult::NotChecked:
            return "not_checked";
        case UpdateCheckResult::UpToDate:
            return "up_to_date";
        case UpdateCheckResult::UpdateAvailable:
            return "update_available";
        case UpdateCheckResult::Failed:
            return "failed";
    }
    return "not_checked";
}

std::unique_ptr<AboutPage> make_default_about_page() {
    return std::make_unique<DefaultAboutPage>();
}

AboutService::AboutService(AboutOptions options)
    : options_(std::move(options)), default_page_(make_default_about_page()) {}

void AboutService::set_brand(AboutBrand brand) { options_.brand = std::move(brand); }

void AboutService::set_page(std::shared_ptr<AboutPage> page) { options_.page = std::move(page); }

void AboutService::set_update_status(std::function<AboutUpdateStatus()> provider) {
    options_.update_status = std::move(provider);
}

const AboutBrand& AboutService::brand() const noexcept { return options_.brand; }

AboutInfo AboutService::info() const {
    AboutInfo info;
    info.app_version = options_.app_version;
    info.build_number = options_.build_number;
    info.framework_version = std::string(kVersionString);
    info.diagnostics_path = path_text(options_.diagnostics_path);
    if (options_.update_status) {
        info.update = options_.update_status();
    }
    if (info.update.current_version.empty()) {
        info.update.current_version = info.app_version;
    }
    return info;
}

std::string AboutService::info_json() const { return about_info_json(info()); }

std::string AboutService::page_html() const {
    const AboutPage& page = options_.page ? *options_.page : *default_page_;
    return page.render(info(), options_.brand);
}

std::string about_info_json(const AboutInfo& info) {
    std::string json = "{\"appVersion\":\"" + fns::detail::escape_string(info.app_version) + "\"";
    json += ",\"buildNumber\":\"" + fns::detail::escape_string(info.build_number) + "\"";
    json += ",\"frameworkVersion\":\"" +
            fns::detail::escape_string(info.framework_version) + "\"";
    json += ",\"diagnosticsPath\":\"" + fns::detail::escape_string(info.diagnostics_path) + "\"";
    json += ",\"update\":{\"currentVersion\":\"" +
            fns::detail::escape_string(info.update.current_version) + "\"";
    json += ",\"hasUpdate\":";
    json += info.update.has_update ? "true" : "false";
    json += ",\"availableVersion\":\"" +
            fns::detail::escape_string(info.update.available_version) + "\"";
    json += ",\"lastResult\":\"";
    json += update_check_result_name(info.update.last_result);
    json += "\"";
    json += ",\"lastCheckedAt\":\"" + fns::detail::escape_string(info.update.last_checked_at) +
            "\"";
    json += ",\"lastError\":\"" + fns::detail::escape_string(info.update.last_error) + "\"}}";
    return json;
}

std::string about_diagnostics_text(const AboutInfo& info, const AboutBrand& brand) {
    const std::string name = brand.product_name.empty() ? std::string("应用") : brand.product_name;
    std::string text = name + " 诊断信息\n";
    text += "应用版本: " + display_or(info.app_version, "未提供") + "\n";
    text += "构建号: " + display_or(info.build_number, "未提供") + "\n";
    text += "框架版本: " + display_or(info.framework_version, "未知") + "\n";
    text += "当前版本: " + display_or(info.update.current_version, info.app_version) + "\n";
    text += "更新状态: " + update_state_text(info.update) + "\n";
    text += "最近检查: " + last_checked_text(info.update) + "\n";
    text += "诊断信息路径: " + display_or(info.diagnostics_path, "未配置") + "\n";
    return text;
}

std::shared_ptr<AssetProvider> make_about_asset_provider(std::shared_ptr<AssetProvider> inner,
                                                         AboutService& service) {
    return std::make_shared<AboutAssetProvider>(std::move(inner), service);
}

}  // namespace fns::kernel
