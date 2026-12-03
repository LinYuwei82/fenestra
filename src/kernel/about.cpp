#include "fns/kernel/about.h"

#include <optional>
#include <string>
#include <string_view>
#include <utility>

#include "fns/frontend/ipc_client.h"
#include "fns/kernel/asset.h"
#include "fns/kernel/version.h"
#include "json_text.h"

namespace fns::kernel {
namespace {

constexpr std::string_view kAboutHtmlPath = "__fenestra/about.html";
constexpr std::string_view kAboutCssPath = "__fenestra/about.css";
constexpr std::string_view kAboutJsPath = "__fenestra/about.js";
constexpr std::string_view kAboutIpcPath = "__fenestra/ipc.js";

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
.section { margin-top: 18px; }
.section h2 { margin: 0 0 8px; font-size: 12px; font-weight: 600; color: var(--muted); }
.links { margin: 0; padding: 0; list-style: none; }
.links li { padding: 3px 0; }
.links a { color: var(--accent); text-decoration: none; }
.links a:hover { text-decoration: underline; }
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

  function report(text) {
    if (!status) { return; }
    status.textContent = text;
    window.setTimeout(function () { status.textContent = ''; }, 3000);
  }
  function fallback() {
    if (!area) { return false; }
    try {
      area.focus();
      area.select();
      return document.execCommand('copy');
    } catch (error) {
      return false;
    }
  }
  if (button && area) {
    button.addEventListener('click', function () {
      if (navigator.clipboard && navigator.clipboard.writeText) {
        navigator.clipboard.writeText(area.value).then(
          function () { report('已复制'); },
          function () { report(fallback() ? '已复制' : '复制失败，请手动全选复制'); });
        return;
      }
      report(fallback() ? '已复制' : '复制失败，请手动全选复制');
    });
  }

  // 动作区：框架只转发 id，语义由应用命令/回调决定。
  var actionButtons = document.querySelectorAll('[data-fns-about-action]');
  for (var i = 0; i < actionButtons.length; ++i) {
    (function (item) {
      item.addEventListener('click', function () {
        var id = item.getAttribute('data-fns-about-action');
        if (!id) { return; }
        if (!window.__fns || typeof window.__fns.invoke !== 'function') {
          report('动作不可用：IPC 未注入');
          return;
        }
        item.disabled = true;
        window.__fns.invoke('about.action', { id: id }).then(
          function () { report('已执行'); },
          function (error) {
            report('动作失败：' + ((error && (error.message || error.code)) || '未知错误'));
          }).then(function () { item.disabled = false; });
      });
    })(actionButtons[i]);
  }

  // 供应用接管刷新时使用：默认页可被外部驱动重新渲染。
  window.__fnsAbout = {
    refresh: function () { window.location.reload(); }
  };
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

// 只放行 http/https/mailto；其余（如 javascript:）按纯文本处理。
bool is_safe_link(std::string_view url) {
    const auto starts_with_ignore_case = [](std::string_view text, std::string_view prefix) {
        if (text.size() < prefix.size()) {
            return false;
        }
        for (std::size_t i = 0; i < prefix.size(); ++i) {
            const char a = text[i];
            const char b = prefix[i];
            const char lower = (a >= 'A' && a <= 'Z') ? static_cast<char>(a - 'A' + 'a') : a;
            if (lower != b) {
                return false;
            }
        }
        return true;
    };
    return starts_with_ignore_case(url, "https://") ||
           starts_with_ignore_case(url, "http://") ||
           starts_with_ignore_case(url, "mailto:");
}

void append_extra_field_row(std::string& html, const AboutExtraField& field) {
    html += "<div class=\"row\"><dt>";
    html += escape_html(field.label);
    html += "</dt><dd>";
    if (!field.link.empty() && is_safe_link(field.link)) {
        html += "<a href=\"" + escape_html(field.link) + "\" target=\"_blank\" rel=\"noreferrer\">";
        html += escape_html(field.value);
        html += "</a>";
    } else {
        html += escape_html(field.value);
    }
    html += "</dd></div>";
}

class DefaultAboutPage final : public AboutPage {
   public:
    std::string render(const AboutInfo& info, const AboutBrand& brand,
                       const AboutExtensions& extensions) const override {
        const std::string document_title =
            brand.product_name.empty() ? std::string("关于") : "关于 " + brand.product_name;
        const std::string current_version =
            display_or(info.update.current_version, info.app_version);

        std::string html = "<!doctype html><html lang=\"zh-CN\"><head><meta charset=\"utf-8\">";
        html += "<meta name=\"viewport\" content=\"width=device-width, initial-scale=1\">";
        html += "<title>" + escape_html(document_title) + "</title>";
        html += "<link rel=\"stylesheet\" href=\"/__fenestra/about.css\">";
        html += "<script src=\"/__fenestra/ipc.js\" defer></script>";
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
        // 应用扩展字段：只渲染字符串键值，顺序由应用注入顺序决定。
        for (const AboutExtraField& field : extensions.extra_fields) {
            append_extra_field_row(html, field);
        }
        html += "</dl></section>";

        if (!extensions.links.empty()) {
            html += "<section class=\"section links-area\"><h2>链接</h2><ul class=\"links\">";
            for (const AboutLink& link : extensions.links) {
                const std::string label = link.label.empty() ? link.url : link.label;
                if (is_safe_link(link.url)) {
                    html += "<li><a href=\"" + escape_html(link.url) +
                            "\" target=\"_blank\" rel=\"noreferrer\">" + escape_html(label) +
                            "</a></li>";
                } else {
                    html += "<li>" + escape_html(label) + "</li>";
                }
            }
            html += "</ul></section>";
        }

        if (!extensions.actions.empty()) {
            html += "<section class=\"section actions-area\"><h2>操作</h2><div class=\"actions\">";
            for (const AboutAction& action : extensions.actions) {
                if (action.id.empty()) {
                    continue;
                }
                const std::string label = action.label.empty() ? action.id : action.label;
                html += "<button type=\"button\" data-fns-about-action=\"" +
                        escape_html(action.id) + "\">" + escape_html(label) + "</button>";
            }
            html += "</div></section>";
        }

        html += "<section class=\"diagnostics\">";
        html += "<label for=\"fns-about-diagnostics\">诊断信息（复制后可直接粘贴到反馈）</label>";
        html += "<textarea id=\"fns-about-diagnostics\" readonly>";
        html += escape_html(about_diagnostics_text(info, brand, extensions));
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
        if (path == kAboutIpcPath) {
            return std::string(fns::frontend::kIpcClientJs);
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

void AboutService::set_extensions(AboutExtensions extensions) {
    options_.extensions = std::move(extensions);
}

void AboutService::set_update_status(std::function<AboutUpdateStatus()> provider) {
    options_.update_status = std::move(provider);
}

void AboutService::set_update_status(AboutUpdateStatus status) {
    options_.update_status = [status = std::move(status)] { return status; };
}

const AboutBrand& AboutService::brand() const noexcept { return options_.brand; }

const AboutExtensions& AboutService::extensions() const noexcept { return options_.extensions; }

const AboutAction* AboutService::find_action(std::string_view id) const {
    for (const AboutAction& action : options_.extensions.actions) {
        if (action.id == id) {
            return &action;
        }
    }
    return nullptr;
}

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

std::string AboutService::info_json() const { return about_info_json(info(), options_.extensions); }

std::string AboutService::page_html() const {
    const AboutPage& page = options_.page ? *options_.page : *default_page_;
    return page.render(info(), options_.brand, options_.extensions);
}

namespace {

void append_json_array(std::string& json, std::string_view name, bool& first) {
    if (!first) {
        json += ",";
    }
    first = false;
    json += "\"" + std::string(name) + "\":[";
}

}  // namespace

std::string about_info_json(const AboutInfo& info, const AboutExtensions& extensions) {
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
    json += ",\"lastError\":\"" + fns::detail::escape_string(info.update.last_error) + "\"}";

    bool first = false;
    append_json_array(json, "extraFields", first);
    bool first_field = true;
    for (const AboutExtraField& field : extensions.extra_fields) {
        if (!first_field) {
            json += ",";
        }
        first_field = false;
        json += "{\"label\":\"" + fns::detail::escape_string(field.label) + "\"";
        json += ",\"value\":\"" + fns::detail::escape_string(field.value) + "\"";
        json += ",\"link\":\"" + fns::detail::escape_string(field.link) + "\"}";
    }
    json += "]";

    append_json_array(json, "links", first);
    bool first_link = true;
    for (const AboutLink& link : extensions.links) {
        if (!first_link) {
            json += ",";
        }
        first_link = false;
        json += "{\"label\":\"" + fns::detail::escape_string(link.label) + "\"";
        json += ",\"url\":\"" + fns::detail::escape_string(link.url) + "\"}";
    }
    json += "]";

    // 动作只暴露标识与语义来源（command），不含回调，也不会在序列化时执行。
    append_json_array(json, "actions", first);
    bool first_action = true;
    for (const AboutAction& action : extensions.actions) {
        if (!first_action) {
            json += ",";
        }
        first_action = false;
        json += "{\"id\":\"" + fns::detail::escape_string(action.id) + "\"";
        json += ",\"label\":\"" + fns::detail::escape_string(action.label) + "\"";
        json += ",\"command\":\"" + fns::detail::escape_string(action.command) + "\"}";
    }
    json += "]}";
    return json;
}

std::string about_diagnostics_text(const AboutInfo& info, const AboutBrand& brand,
                                   const AboutExtensions& extensions) {
    const std::string name = brand.product_name.empty() ? std::string("应用") : brand.product_name;
    std::string text = name + " 诊断信息\n";
    text += "应用版本: " + display_or(info.app_version, "未提供") + "\n";
    text += "构建号: " + display_or(info.build_number, "未提供") + "\n";
    text += "框架版本: " + display_or(info.framework_version, "未知") + "\n";
    text += "当前版本: " + display_or(info.update.current_version, info.app_version) + "\n";
    text += "更新状态: " + update_state_text(info.update) + "\n";
    text += "最近检查: " + last_checked_text(info.update) + "\n";
    text += "诊断信息路径: " + display_or(info.diagnostics_path, "未配置") + "\n";

    if (!extensions.extra_fields.empty()) {
        text += "\n[扩展字段]\n";
        for (const AboutExtraField& field : extensions.extra_fields) {
            text += field.label + ": " + field.value;
            if (!field.link.empty()) {
                text += " (" + field.link + ")";
            }
            text += "\n";
        }
    }
    if (!extensions.links.empty()) {
        text += "\n[链接]\n";
        for (const AboutLink& link : extensions.links) {
            text += link.label + ": " + link.url + "\n";
        }
    }
    if (!extensions.actions.empty()) {
        text += "\n[动作]\n";
        for (const AboutAction& action : extensions.actions) {
            text += action.label.empty() ? action.id : action.label;
            text += " [" + action.id + "]";
            if (!action.command.empty()) {
                text += " -> " + action.command;
            }
            text += "\n";
        }
    }
    return text;
}

std::shared_ptr<AssetProvider> make_about_asset_provider(std::shared_ptr<AssetProvider> inner,
                                                         AboutService& service) {
    return std::make_shared<AboutAssetProvider>(std::move(inner), service);
}

}  // namespace fns::kernel
