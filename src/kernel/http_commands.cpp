// 受控 http 代理命令集（#9 WP2）：http.fetch 的 payload 守卫、origin 白名单、
// 逐跳重定向环（传输层 max_redirects＝0）、上限截断与 UTF-8 边界。传输走
// kernel 公共 HttpTransport（§2 D5），测试经 options.transport_factory 注入 Fake。
// URL/编码纯函数在 http_commands_url.{h,cpp}（500 行门槛拆分）。
#include "fns/kernel/http_commands.h"

#include <algorithm>
#include <cctype>
#include <chrono>
#include <cstddef>
#include <initializer_list>
#include <memory>
#include <optional>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

#include "fns/command_runtime.h"
#include "fns/kernel/log.h"
#include "json_text.h"
#include "payload_guard.h"
#include "http_commands_url.h"

namespace fns::kernel {
namespace {

using fns::detail::find_member;
using fns::detail::parse_string;
using fns::detail::skip_ws;
using fns::kernel::detail::first_extra_field;
using fns::kernel::detail::get_optional_int;
using fns::kernel::detail::get_string;

CommandError invalid_payload(const std::string& why) {
    return CommandError{Status::InvalidArgument,
                        "http.fetch payload 非法：" + why + "。修复：检查字段名与类型（JSON）。"};
}

// 字符串成员（值必须是 JSON 字符串字面量）：not_present 区分缺失与类型错误。
bool get_optional_string(std::string_view payload, std::string_view key, std::string& out,
                         bool& not_present) {
    not_present = false;
    std::string_view member;
    if (!find_member(payload, key, member)) {
        not_present = true;
        return false;
    }
    std::size_t pos = 0;
    skip_ws(member, pos);
    if (pos >= member.size() || member[pos] != '"' || !parse_string(member, pos, out)) {
        return false;
    }
    skip_ws(member, pos);
    return pos == member.size();
}

// headers 对象成员（严格：值必须全为 JSON 字符串）。
bool get_headers_object(std::string_view payload, std::vector<HttpHeaderEntry>& out) {
    std::string_view member;
    if (!find_member(payload, "headers", member)) {
        return false;
    }
    std::size_t pos = 0;
    skip_ws(member, pos);
    if (pos >= member.size() || member[pos] != '{') {
        return false;
    }
    ++pos;
    std::vector<HttpHeaderEntry> items;
    skip_ws(member, pos);
    if (pos < member.size() && member[pos] == '}') {
        out.clear();
        return true;
    }
    while (pos < member.size()) {
        std::string name;
        std::string value;
        if (!parse_string(member, pos, name)) {
            return false;
        }
        skip_ws(member, pos);
        if (pos >= member.size() || member[pos] != ':') {
            return false;
        }
        ++pos;
        skip_ws(member, pos);
        if (pos >= member.size() || member[pos] != '"' || !parse_string(member, pos, value)) {
            return false;
        }
        if (name.empty()) {
            return false;
        }
        items.push_back({name, value});
        skip_ws(member, pos);
        if (pos < member.size() && member[pos] == ',') {
            ++pos;
            skip_ws(member, pos);
            continue;
        }
        if (pos < member.size() && member[pos] == '}') {
            out = std::move(items);
            return true;
        }
        return false;
    }
    return false;
}

struct FetchRequest {
    std::string url;
    std::string method = "GET";
    std::vector<HttpHeaderEntry> headers;
    std::string body;
    int timeout_ms = 0;
};

std::expected<FetchRequest, CommandError> parse_fetch_request(const HttpCommandOptions& options,
                                                              std::string_view payload) {
    if (!fns::Value::parse(payload)) {
        return std::unexpected(invalid_payload("payload 不是合法 JSON"));
    }
    if (const auto extra =
            first_extra_field(payload, {"url", "method", "headers", "body", "timeout_ms"})) {
        return std::unexpected(
            CommandError{Status::InvalidArgument,
                         "http.fetch payload 含未知字段 '" + *extra +
                             "'。修复：仅允许 url/method/headers/body/timeout_ms。"});
    }
    FetchRequest req;
    if (!get_string(payload, "url", req.url)) {
        return std::unexpected(invalid_payload("缺少字符串字段 url"));
    }
    bool not_present = false;
    std::string method;
    if (!get_optional_string(payload, "method", method, not_present)) {
        if (!not_present) {
            return std::unexpected(invalid_payload("method 需为字符串"));
        }
    } else {
        if (method.empty() ||
            !std::all_of(method.begin(), method.end(), [](unsigned char c) {
                return (c >= 'A' && c <= 'Z') || (c >= 'a' && c <= 'z') || c == '-';
            })) {
            return std::unexpected(invalid_payload("method 只允许字母与 '-'"));
        }
        std::transform(method.begin(), method.end(), method.begin(),
                       [](unsigned char c) { return static_cast<char>(std::toupper(c)); });
        static constexpr std::string_view kAllowed[] = {"GET", "HEAD", "POST", "DELETE", "PATCH"};
        if (std::find(std::begin(kAllowed), std::end(kAllowed), method) == std::end(kAllowed)) {
            return std::unexpected(
                invalid_payload("method 不在允许集合 GET/HEAD/POST/DELETE/PATCH"));
        }
        req.method = std::move(method);
    }
    std::string_view raw;
    const bool has_headers = find_member(payload, "headers", raw);
    if (has_headers && !get_headers_object(payload, req.headers)) {
        return std::unexpected(invalid_payload("headers 需为字符串值的 JSON 对象"));
    }
    if (!get_optional_string(payload, "body", req.body, not_present) && !not_present) {
        return std::unexpected(invalid_payload("body 需为字符串"));
    }
    req.timeout_ms = options.default_timeout_ms;
    if (!get_optional_int(payload, "timeout_ms", req.timeout_ms, not_present) && !not_present) {
        return std::unexpected(invalid_payload("timeout_ms 需为 1..600000 的整数"));
    }
    if (req.timeout_ms > options.max_timeout_ms) {
        req.timeout_ms = options.max_timeout_ms;
    }
    return req;
}

CommandError forbidden_origin(const std::string& url, const std::string& origin, int hop) {
    std::string detail = "URL '" + url + "' 的目标 origin '" + origin +
                         (hop == 0 ? "' 不在白名单。"
                                   : "'（重定向第 " + std::to_string(hop) + " 跳）不在白名单。");
    return CommandError{
        Status::Forbidden,
        detail + "修复：在 Fenestra.toml [http] allowed_hosts 追加 \"" + origin +
            "\"（scheme://host[:port] 精确 origin），或改用已声明源。"};
}

CommandResult http_fetch(const HttpCommandOptions& options,
                         std::shared_ptr<HttpTransport> transport, std::string_view payload) {
    auto req = parse_fetch_request(options, payload);
    if (!req) {
        return std::unexpected(req.error());
    }
    if (!http_detail::origin_of(req->url)) {
        return std::unexpected(
            invalid_payload("url 需为 http/https 绝对地址（收到 '" + req->url + "'）"));
    }
    // 白名单逐条按同一 origin 形规范化后比较（注册期脏条目天然失配＝fail-closed）。
    std::vector<std::string> allowed;
    allowed.reserve(options.allowed_hosts.size());
    for (const std::string& entry : options.allowed_hosts) {
        const auto origin = http_detail::origin_of(entry);
        if (origin) {
            allowed.push_back(*origin);
        }
    }

    const auto deadline =
        std::chrono::steady_clock::now() + std::chrono::milliseconds(req->timeout_ms);
    std::string url = std::move(req->url);
    std::string method = std::move(req->method);
    std::string body = std::move(req->body);
    HttpResponse final_response;
    bool timed_out = false;

    for (int hop = 0;; ++hop) {
        const auto origin = http_detail::origin_of(url);
        if (!origin) {
            return std::unexpected(CommandError{
                Status::Failed, "重定向目标不是合法的 http(s) 地址：'" + url +
                                    "'。修复：核对服务端 Location 或收窄白名单。"});
        }
        if (std::find(allowed.begin(), allowed.end(), *origin) == allowed.end()) {
            return std::unexpected(forbidden_origin(url, *origin, hop));
        }
        const auto remain = std::chrono::duration_cast<std::chrono::milliseconds>(
                                deadline - std::chrono::steady_clock::now())
                                .count();
        if (remain <= 0) {
            timed_out = true;
            break;
        }
        HttpRequest http_request;
        http_request.method = method;
        http_request.url = url;
        http_request.body = (method == "GET" || method == "HEAD") ? std::string() : body;
        http_request.timeout_ms = static_cast<int>(remain);
        http_request.max_redirects = 0;
        http_request.max_response_bytes = options.max_response_bytes;
        for (const HttpHeaderEntry& header : req->headers) {
            if (http_detail::iequals(header.name, "user-agent")) {
                http_request.user_agent = header.value;  // §2 D5：UA 经 payload 覆盖。
            } else {
                http_request.headers.push_back(header);
            }
        }
        auto sent = transport->send(http_request);
        if (!sent) {
            if (sent.error() == HttpError::UnsupportedPlatform) {
                return std::unexpected(CommandError{
                    Status::NotSupported, "当前平台没有可用的 http 传输实现（libcurl 缺失等）。"});
            }
            if (std::chrono::steady_clock::now() >= deadline) {
                timed_out = true;
                break;
            }
            return std::unexpected(CommandError{
                Status::Failed, "网络请求失败（" + std::string(to_string(sent.error())) + "）：'" +
                                    url + "'。修复：检查网络与目标服务可达性。"});
        }
        final_response = std::move(*sent);
        if (!http_detail::is_redirect_status(final_response.status)) {
            break;
        }
        const std::string location = http_detail::find_header(final_response.headers, "location");
        if (location.empty()) {
            break;  // 无 Location 的 3xx＝最终响应原样返回。
        }
        if (hop >= options.max_redirect_hops) {
            return std::unexpected(
                CommandError{Status::Forbidden, "重定向超过 " +
                                                    std::to_string(options.max_redirect_hops) +
                                                    " 跳上限：'" + url +
                                                    "'。修复：直接用最终地址，避免跳转链。"});
        }
        auto next = http_detail::resolve_location(url, location);
        if (!next) {
            return std::unexpected(CommandError{
                Status::Failed, "无法解析重定向目标：Location '" + location + "'（base '" + url +
                                    "'）。修复：核对服务端 Location 头形态。"});
        }
        if (final_response.status != 307 && final_response.status != 308) {
            method = "GET";  // 301/302/303＝curl 同款改判 GET 并弃体。
            body.clear();
        }
        url = std::move(*next);
    }

    if (timed_out) {
        return std::unexpected(CommandError{
            Status::Failed, "http.fetch 超时（timeout_ms=" + std::to_string(req->timeout_ms) +
                                "）。修复：调大 payload.timeout_ms（上限 600000）。"});
    }
    if (!http_detail::is_valid_utf8(final_response.body)) {
        return std::unexpected(CommandError{
            Status::Failed, "response body is not valid UTF-8 (binary not supported yet)"});
    }
    return "{\"status\":" + std::to_string(final_response.status) + ",\"headers\":" +
           http_detail::headers_to_json(final_response.headers) + ",\"body\":\"" +
           json_escape(final_response.body) +
           "\",\"truncated\":" + (final_response.truncated ? "true" : "false") + "}";
}

}  // namespace

std::optional<std::string> url_origin(std::string_view url) {
    return http_detail::origin_of(url);
}

std::optional<std::string> resolve_redirect_location(std::string_view base_url,
                                                     std::string_view location) {
    return http_detail::resolve_location(base_url, location);
}

int register_http_commands(CommandRegistry& registry, const HttpCommandOptions& options) {
    // 处理器生命周期长于本调用：options 由 shared_ptr 持有（fs 先例）。
    const auto opts = std::make_shared<HttpCommandOptions>(options);
    CommandDescriptor descriptor;
    descriptor.name = "http.fetch";
    descriptor.capability = "http.fetch";
    descriptor.exec_on = ExecOn::Worker;
    descriptor.serial = false;  // http 并发是常态（§2 D5）。
    // 时限自持（§2 D4：到点断连再回信封，descriptor 不设执行器超时）。
    descriptor.timeout_ms = 0;
    descriptor.handler = [opts](std::string_view payload) {
        auto transport =
            opts->transport_factory ? opts->transport_factory() : make_system_http_transport();
        return http_fetch(*opts, std::move(transport), payload);
    };
    return registry.add(std::move(descriptor)) ? 1 : 0;
}

}  // namespace fns::kernel
