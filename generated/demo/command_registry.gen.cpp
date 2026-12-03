// 自动生成，请勿手改
#include <cstddef>
#include <iterator>
#include <string_view>
#include <utility>
#include "fns/command_runtime.h"
#include <charconv>
#include "fns/kernel/log.h"
#include "demo_commands.h"

namespace fns::gen {


namespace detail {

inline std::string j_text(std::string_view s) { return "\"" + ::fns::kernel::json_escape(s) + "\""; }
inline std::string j_bool(bool v) { return v ? "true" : "false"; }
inline std::string j_real(double v) {
    char buf[64];
    const auto r = std::to_chars(buf, buf + sizeof(buf), v);
    if (r.ec != std::errc{}) {
        return "null";
    }
    return std::string(buf, r.ptr);
}
// 64 位整型（含 size_t）出带引号串，与 fns::Value::from 同口径
// （docs/cmdgen-serialization.md §3）。
template <class T>
    requires(std::is_integral_v<T> && !std::is_same_v<T, bool> && sizeof(T) == 8)
inline std::string j_int(T v) {
    return "\"" + std::to_string(v) + "\"";
}
template <class T>
    requires(std::is_integral_v<T> && !std::is_same_v<T, bool> && sizeof(T) < 8)
inline std::string j_int(T v) {
    return std::to_string(v);
}
template <class C, class F>
inline std::string j_array(const C& items, F&& to_item) {
    std::string out = "[";
    bool first = true;
    for (const auto& item : items) {
        if (!first) {
            out += ',';
        }
        first = false;
        out += to_item(item);
    }
    out += ']';
    return out;
}
template <class M, class F>
inline std::string j_object(const M& entries, F&& to_entry) {
    std::string out = "{";
    bool first = true;
    for (const auto& entry : entries) {
        if (!first) {
            out += ',';
        }
        first = false;
        out += to_entry(entry.first, entry.second);
    }
    out += '}';
    return out;
}

inline fns::Value to_value(const DemoStatus& v) {
    std::string o = "{";
    o += "\"name\":" + fns::gen::detail::j_text(v.name);
    o += ",\"ready\":" + fns::gen::detail::j_bool(v.ready);
    o += ",\"uptime_ms\":" + fns::gen::detail::j_int(v.uptime_ms);
    o += ",\"ports\":" + fns::gen::detail::j_array(v.ports, [](const auto& fns_item) { return fns::gen::detail::j_int(fns_item); });
    o += ",\"last_error\":" + (v.last_error ? std::string(fns::gen::detail::j_text((*v.last_error))) : std::string("null"));
    o += "}";
    auto out_value = fns::Value::parse(o);
    if (!out_value) {
        return fns::Value::error({"聚合序列化失败: DemoStatus"});
    }
    return *out_value;
}

}  // namespace detail

static fns::Value fn_greet([[maybe_unused]] fns::Value::View args) {
    auto arg0 = args.require<std::string>("name");
    return fns::Value::from(::greet(arg0));
}

static fns::Value fn_add([[maybe_unused]] fns::Value::View args) {
    auto arg0 = args.require<int>("a");
    auto arg1 = args.require<int>("b");
    return fns::Value::from(::add(arg0, arg1));
}

static fns::Value fn_uptime([[maybe_unused]] fns::Value::View args) {
    return fns::Value::from(::uptime());
}

static fns::Value fn_status([[maybe_unused]] fns::Value::View args) {
    return fns::gen::detail::to_value(::status());
}

const fns::CommandEntry kCommands[] = {
    {"greet", fn_greet, "app.greet", fns::ExecOn::Worker, 30000, false, false, false},
    {"add", fn_add, "app.add", fns::ExecOn::Worker, 30000, false, false, false},
    {"uptime", fn_uptime, "app.uptime", fns::ExecOn::Worker, 30000, false, false, false},
    {"status", fn_status, "app.status", fns::ExecOn::Worker, 30000, false, false, false},
};

void register_commands(::fns::kernel::CommandRegistry& registry) {
    for (const auto& entry : kCommands) {
        ::fns::kernel::CommandDescriptor descriptor;
        descriptor.name = entry.name;
        descriptor.capability = entry.capability;
        descriptor.exec_on = entry.exec_on;
        descriptor.timeout_ms = entry.timeout_ms;
        descriptor.one_way = entry.one_way;
        descriptor.sync_ok = entry.sync_ok;
        descriptor.interactive = entry.interactive;
        descriptor.handler = [fn = entry.fn](std::string_view payload)
            -> ::fns::kernel::CommandResult {
            auto value = ::fns::Value::parse(payload);
            if (!value) {
                return std::unexpected(::fns::kernel::Status::InvalidArgument);
            }
            ::fns::Value result = fn(value->view());
            if (result.is_error()) {
                // expected<T, Error> 的错误消息作为 detail 进入错误信封，不再丢弃。
                return std::unexpected(::fns::kernel::CommandError{
                    ::fns::kernel::Status::Failed, result.error_message()});
            }
            return result.to_json();
        };
        registry.add(std::move(descriptor));
    }
}

}  // namespace fns::gen
