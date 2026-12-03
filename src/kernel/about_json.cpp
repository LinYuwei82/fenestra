#include <string>
#include <string_view>

#include "fns/kernel/about.h"
#include "json_text.h"

namespace fns::kernel {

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
