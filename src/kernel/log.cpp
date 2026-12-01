#include "fns/kernel/log.h"

#include <cstdio>
#include <cstdlib>
#include <mutex>
#include <string>
#include <string_view>
#include <utility>

namespace fns::kernel {
namespace {

struct LogState {
    std::mutex mutex;
    LogSink sink;
    LogLevel level = LogLevel::Info;
    bool level_initialized = false;
};

LogState& state() {
    static LogState instance;
    return instance;
}

void write_default(const LogRecord& record) {
    static std::mutex output_mutex;
    const std::lock_guard<std::mutex> lock(output_mutex);
    const std::string line = format_log_record(record);
    std::fwrite(line.data(), 1, line.size(), stderr);
}

LogLevel initial_level_from_env() {
#if defined(_MSC_VER)
    char* value = nullptr;
    std::size_t length = 0;
    if (_dupenv_s(&value, &length, "FNS_LOG_LEVEL") != 0 || value == nullptr) {
        return LogLevel::Info;
    }
    const std::string text(value);
    std::free(value);
#else
    const char* raw = std::getenv("FNS_LOG_LEVEL");
    if (raw == nullptr) {
        return LogLevel::Info;
    }
    const std::string text(raw);
#endif
    LogLevel parsed = LogLevel::Info;
    return parse_log_level(text, parsed) ? parsed : LogLevel::Info;
}

}  // namespace

std::string_view log_level_name(LogLevel level) noexcept {
    switch (level) {
        case LogLevel::Trace:
            return "trace";
        case LogLevel::Debug:
            return "debug";
        case LogLevel::Info:
            return "info";
        case LogLevel::Warn:
            return "warn";
        case LogLevel::Error:
            return "error";
    }
    return "info";
}

bool parse_log_level(std::string_view text, LogLevel& out) noexcept {
    struct Entry {
        std::string_view name;
        LogLevel level;
    };
    constexpr Entry kEntries[] = {
        {"trace", LogLevel::Trace}, {"debug", LogLevel::Debug},  {"info", LogLevel::Info},
        {"warn", LogLevel::Warn},   {"warning", LogLevel::Warn}, {"error", LogLevel::Error},
    };
    for (const auto& entry : kEntries) {
        if (entry.name.size() != text.size()) {
            continue;
        }
        bool equal = true;
        for (std::size_t i = 0; i < text.size(); ++i) {
            const char left =
                text[i] >= 'A' && text[i] <= 'Z' ? static_cast<char>(text[i] - 'A' + 'a') : text[i];
            if (left != entry.name[i]) {
                equal = false;
                break;
            }
        }
        if (equal) {
            out = entry.level;
            return true;
        }
    }
    return false;
}

void set_log_sink(LogSink sink) {
    const std::lock_guard<std::mutex> lock(state().mutex);
    state().sink = std::move(sink);
}

void set_log_level(LogLevel level) noexcept {
    const std::lock_guard<std::mutex> lock(state().mutex);
    state().level = level;
    state().level_initialized = true;
}

LogLevel log_level() noexcept {
    const std::lock_guard<std::mutex> lock(state().mutex);
    if (!state().level_initialized) {
        state().level = initial_level_from_env();
        state().level_initialized = true;
    }
    return state().level;
}

void log_message(LogLevel level, std::string_view message, std::string_view fields) {
    LogSink sink;
    {
        const std::lock_guard<std::mutex> lock(state().mutex);
        if (!state().level_initialized) {
            state().level = initial_level_from_env();
            state().level_initialized = true;
        }
        if (level < state().level) {
            return;
        }
        sink = state().sink;
    }

    const LogRecord record{level, std::string(message), std::string(fields)};
    if (sink) {
        sink(record);
    } else {
        write_default(record);
    }
}

std::string format_log_record(const LogRecord& record) {
    std::string out = "{\"level\":\"";
    out += log_level_name(record.level);
    out += "\",\"message\":\"";
    out += json_escape(record.message);
    out += '"';
    if (!record.fields.empty()) {
        out += ",\"fields\":{";
        out += record.fields;
        out += '}';
    }
    out += "}\n";
    return out;
}

std::string json_escape(std::string_view text) {
    static constexpr char kHex[] = "0123456789abcdef";
    std::string out;
    out.reserve(text.size());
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
                    out += "\\u00";
                    out.push_back(kHex[c >> 4]);
                    out.push_back(kHex[c & 0x0F]);
                } else {
                    out.push_back(raw);
                }
                break;
        }
    }
    return out;
}

}  // namespace fns::kernel
