#pragma once

// kernel 公共 HTTP 传输层（#9 WP2，docs/shell-http-commands.md §2 D5）：
// 由 updater 的三平台 HttpClient 抽取扩容而来——搬家＋加请求头/响应头/方法/体，
// 并把「自动跟随重定向」降级为请求级选项（max_redirects＝0 关闭，供 http.fetch
// 做逐跳白名单校验）。updater-back 侧 fns/updater_back/http.h 保留原抽象，系统实现改为
// 对本网关的适配（API 不破）。
//
// 契约（各平台实现同一口径，由 updater-back 的 http_*_back_test ＋ kernel http_commands_test
// 钉住）：
//   • send()：同步请求；非 2xx 不是错误，原样返回 status/headers/body；网络失败＝
//     Network；到 timeout_ms＝Network（与抽取前一致，不设独立超时码）。
//   • max_redirects > 0＝传输层自动跟随（上限以平台为准）；＝0＝不跟随，3xx 连同
//     Location 原样返回，由命令层驱动跳转环。
//   • stream()：分块交付。sink 只在确认 2xx（含区间续传的 206）后调用；非 2xx 零交付并回
//     status；on_head 在状态码确定后、首块之前调用（见 HttpHeadSink）；stop 只在块间检查，
//     取消后不得再调 sink；服务端截断必须报错。
//   • max_response_bytes > 0：send 累计超限即停止读取并置 truncated（已收字节保留）。

#include <cstddef>
#include <cstdint>
#include <expected>
#include <functional>
#include <memory>
#include <span>
#include <stop_token>
#include <string>
#include <string_view>
#include <vector>

namespace fns::kernel {

struct HttpHeaderEntry {
    std::string name;  // 原样大小写（响应侧按平台返回，比较需不区分大小写）。
    std::string value;
};

struct HttpRequest {
    std::string method = "GET";
    std::string url;
    std::vector<HttpHeaderEntry> headers;  // 追加式请求头（UA 单列，勿混入）。
    std::string body;                      // 仅带体方法需要；空＝不携带体。
    std::string user_agent = "fenestra-http/1.0";
    int timeout_ms = 30000;              // 总时限；连接时限沿用实现固定值（15 s）。
    int max_redirects = 0;               // 0＝不自动跟随（fetch 逐跳环）；>0＝自动。
    std::size_t max_response_bytes = 0;  // 0＝不设限（send 路径的截断闸门）。
};

// 字段顺序保持 status/body 在前＝updater-back 侧 `HttpResponse{200, body}` 聚合构造不破。
struct HttpResponse {
    int status = 0;
    std::string body;
    std::vector<HttpHeaderEntry> headers;
    bool truncated = false;
};

enum class HttpError : std::uint8_t {
    Network,              // 连接/发送/读取/超时失败。
    Cancelled,            // stream 取消（sink 返回 false 或 stop 命中）。
    UnsupportedPlatform,  // 当前平台没有可用实现（libcurl 缺失等）。
};

constexpr std::string_view to_string(HttpError code) noexcept {
    switch (code) {
        case HttpError::Network:
            return "network";
        case HttpError::Cancelled:
            return "cancelled";
        case HttpError::UnsupportedPlatform:
            return "unsupported platform";
    }
    return "unknown";
}

// 流式响应块接收器：返回 false 表示调用方要求中止，流式读取以 Cancelled 结束。
using HttpChunkSink = std::function<bool(std::span<const std::byte> chunk)>;

// 响应头到达回调：状态码确定之后、该响应的任何体块交付之前调用，参数为状态码与该跳响应头。
// 自动跟随重定向时每一跳都可能调用一次，最后一次对应实际交付体的响应；调用方须可重入。
// 断点续传靠它判断 206／200／416，而无需先把整包读进内存。
using HttpHeadSink = std::function<void(int status, const std::vector<HttpHeaderEntry>& headers)>;

// 网络传输抽象；测试注入 Fake，生产走 make_system_http_transport()。
class HttpTransport {
   public:
    virtual ~HttpTransport() = default;

    virtual std::expected<HttpResponse, HttpError> send(const HttpRequest& request) = 0;

    // 流式 GET（下载专用形态）：返回最终状态码；交付闸门见文件头契约。
    // on_head 为空＝不回调（既有调用方行为不变）。
    virtual std::expected<int, HttpError> stream(const HttpRequest& request,
                                                 const HttpChunkSink& sink,
                                                 std::stop_token stop = {},
                                                 const HttpHeadSink& on_head = {}) = 0;
};

// 系统实现选型：Windows WinHTTP／macOS NSURLSession／Linux libcurl
// （缺失时 UnsupportedPlatform 占位）。updater-back 与 http.fetch 共用同一实现。
std::unique_ptr<HttpTransport> make_system_http_transport();

}  // namespace fns::kernel
