#include "support.h"

#include <cstdio>
#include <utility>

namespace fns::examples::acceptance {
namespace {

std::string json_escape(std::string_view text) {
    std::string out;
    out.reserve(text.size() + 8);
    for (const char raw : text) {
        const auto c = static_cast<unsigned char>(raw);
        switch (c) {
            case '"':
                out += "\\\"";
                break;
            case '\\':
                out += "\\\\";
                break;
            case '\n':
                out += "\\n";
                break;
            case '\r':
                out += "\\r";
                break;
            case '\t':
                out += "\\t";
                break;
            default:
                if (c < 0x20) {
                    char escape[7];
                    std::snprintf(escape, sizeof(escape), "\\u%04x", c);
                    out += escape;
                } else {
                    out.push_back(raw);
                }
                break;
        }
    }
    return out;
}

}  // namespace

Options parse_options(int argc, char** argv) {
    Options options;
    for (int i = 1; i < argc; ++i) {
        const std::string_view arg(argv[i]);
        const auto take = [&](std::string& target) {
            if (i + 1 < argc) {
                target = argv[++i];
            }
        };
        if (arg == "--mode") {
            take(options.mode);
        } else if (arg == "--instance-id") {
            take(options.instance_id);
        } else if (arg == "--crash-app-id") {
            take(options.crash_app_id);
        } else if (arg == "--crash-dir") {
            take(options.crash_dir);
        } else if (arg == "--result") {
            take(options.result);
        } else if (arg == "--a11y-name") {
            take(options.a11y_name);
        } else if (arg == "--webview-name") {
            take(options.webview_name);
        } else if (arg == "--deep-link-scheme") {
            take(options.deep_link_scheme);
        } else if (!arg.starts_with("--")) {
            options.forwarded.emplace_back(arg);
        }
    }
    return options;
}

std::map<std::string, std::string> parse_fields(std::string_view payload) {
    std::map<std::string, std::string> fields;
    std::size_t start = 0;
    while (start <= payload.size()) {
        const std::size_t end = payload.find(';', start);
        const std::string_view piece = payload.substr(
            start, end == std::string_view::npos ? std::string_view::npos : end - start);
        const std::size_t equals = piece.find('=');
        if (equals != std::string_view::npos) {
            fields[std::string(piece.substr(0, equals))] = std::string(piece.substr(equals + 1));
        }
        if (end == std::string_view::npos) {
            break;
        }
        start = end + 1;
    }
    return fields;
}

std::string field(const std::map<std::string, std::string>& fields, const char* key) {
    const auto it = fields.find(key);
    return it == fields.end() ? std::string{} : it->second;
}

Recorder::Recorder(std::string path) : path_(std::move(path)) {
    if (!path_.empty()) {
        out_.open(path_, std::ios::binary | std::ios::trunc);
    }
}

void Recorder::state(std::string_view name, std::string_view detail) {
    line("{\"kind\":\"state\",\"name\":\"" + json_escape(name) + "\",\"detail\":\"" +
         json_escape(detail) + "\"}");
}

void Recorder::event(std::string_view topic, std::string_view payload) {
    line("{\"kind\":\"event\",\"topic\":\"" + json_escape(topic) + "\",\"payload\":\"" +
         json_escape(payload) + "\"}");
}

void Recorder::artifact(std::string_view name, std::string_view value) {
    line("{\"kind\":\"artifact\",\"name\":\"" + json_escape(name) + "\",\"value\":\"" +
         json_escape(value) + "\"}");
}

void Recorder::check(std::string_view name, bool pass, std::string_view detail, bool required) {
    if (required) {
        passed_ = passed_ && pass;
    }
    line("{\"kind\":\"check\",\"name\":\"" + json_escape(name) + "\",\"pass\":" +
         (pass ? "true" : "false") + ",\"required\":" + (required ? "true" : "false") +
         ",\"detail\":\"" + json_escape(detail) + "\"}");
}

void Recorder::summary(std::string_view detail) {
    line(std::string("{\"kind\":\"summary\",\"pass\":") + (passed_ ? "true" : "false") +
         ",\"detail\":\"" + json_escape(detail) + "\"}");
}

void Recorder::line(const std::string& body) {
    const std::lock_guard<std::mutex> lock(mutex_);
    if (out_) {
        out_ << body << '\n';
        out_.flush();
    }
}

}  // namespace fns::examples::acceptance
