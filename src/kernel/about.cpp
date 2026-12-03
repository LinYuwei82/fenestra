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

std::string path_text(const std::filesystem::path& path) {
    if (path.empty()) {
        return {};
    }
    const auto text = path.u8string();
    return std::string(reinterpret_cast<const char*>(text.data()), text.size());
}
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
    json += ",\"frameworkVersion\":\"" + fns::detail::escape_string(info.framework_version) + "\"";
    json += ",\"diagnosticsPath\":\"" + fns::detail::escape_string(info.diagnostics_path) + "\"";
    json += ",\"update\":{\"currentVersion\":\"" +
            fns::detail::escape_string(info.update.current_version) + "\"";
    json += ",\"hasUpdate\":";
    json += info.update.has_update ? "true" : "false";
    json += ",\"availableVersion\":\"" + fns::detail::escape_string(info.update.available_version) +
            "\"";
    json += ",\"lastResult\":\"";
    json += update_check_result_name(info.update.last_result);
    json += "\"";
    json +=
        ",\"lastCheckedAt\":\"" + fns::detail::escape_string(info.update.last_checked_at) + "\"";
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

}  // namespace fns::kernel
