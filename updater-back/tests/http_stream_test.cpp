// get_stream 三平台真实实现的流式契约回归（本地回环，无外网、无 GUI，会话 0 可跑）。
// 契约口径见 http.h：sink 只在确认 200 后调用；非 200 零交付直接 HttpStatus；
// stop 只在块间检查、取消后不得再调 sink；服务端截断必须报错，禁止"块够即成功"。
#include "local_http_server.h"

#include "fns/updater_back/error.h"
#include "fns/updater_back/http.h"

#include <atomic>
#include <chrono>
#include <cstddef>
#include <cstdint>
#include <cstdio>
#include <expected>
#include <memory>
#include <span>
#include <string>
#include <thread>
#include <vector>

namespace {

using fns::updater_back::HttpChunkSink;
using fns::updater_back::HttpClient;
using fns::updater_back::UpdateError;

int g_failures = 0;

#define CHECKF(cond, ...)                              \
    do {                                               \
        if (!(cond)) {                                 \
            ++g_failures;                              \
            std::fprintf(stderr, "FAIL " __VA_ARGS__); \
            std::fprintf(stderr, "\n");                \
        }                                              \
    } while (false)

std::string make_body(std::size_t size) {
    std::string body;
    body.reserve(size);
    for (std::size_t i = 0; i < size; ++i) {
        body.push_back(static_cast<char>((i * 31 + 7) % 251));
    }
    return body;
}

// sink 收集器：记录块数、拼接结果、空块；可选在第 N 次调用时返回 false 模拟调用方中止。
// calls 为 atomic：T4 的取消线程在流进行中轮询它。
struct Collector {
    std::string text;
    std::atomic<int> calls{0};
    bool all_nonempty = true;
    int abort_after = -1;

    bool operator()(std::span<const std::byte> chunk) {
        calls.fetch_add(1);
        if (chunk.empty()) {
            all_nonempty = false;
        }
        text.append(reinterpret_cast<const char*>(chunk.data()), chunk.size());
        if (abort_after >= 0 && calls.load() >= abort_after) {
            return false;
        }
        return true;
    }
};

bool unsupported(const std::expected<void, UpdateError>& result) {
    return !result && result.error() == UpdateError::UnsupportedPlatform;
}

std::string err_name(const std::expected<void, UpdateError>& result) {
    return std::string(fns::updater_back::to_string(result.error()));
}

// HttpChunkSink 是 std::function，会拷贝传入的可调用对象：
// 必须用引用捕获的 lambda 包装，交付结果才会落回 main 侧的 Collector。
HttpChunkSink to_sink(Collector& sink) {
    return [&sink](std::span<const std::byte> chunk) { return sink(chunk); };
}

HttpClient* client_or_log() {
    static std::unique_ptr<HttpClient> client = fns::updater_back::make_system_http_client();
    if (client == nullptr) {
        std::fprintf(stderr, "FAIL T0: make_system_http_client 返回空\n");
        ++g_failures;
    }
    return client.get();
}

// T1：分块完整交付（≥512KB 高位字节 body，逐字节相等、各块非空）。
void test_full_delivery(HttpClient& client, fns_test_support::LocalHttpServer& server) {
    const std::string body = make_body(512 * 1024);
    server.add_route("/t1", fns_test_support::RouteSpec{.body = body});
    Collector sink;
    auto result = client.get_stream(server.url("/t1"), to_sink(sink));
    if (unsupported(result)) {
        std::puts("T1: 跳过（平台无网络实现），后续用例依赖同一实现，直接返回");
        return;
    }
    CHECKF(result.has_value(), "T1: 期望成功，实际错误=%s", err_name(result).c_str());
    CHECKF(sink.text == body, "T1: 拼接不一致（%zu / %zu 字节）", sink.text.size(), body.size());
    CHECKF(sink.all_nonempty, "T1: 出现空块");
    std::printf("T1: 块数=%d（观测，不断言）\n", sink.calls.load());
}

// T2：sink 中途返回 false → Cancelled，且 false 之后调用计数不再增长。
void test_sink_abort(HttpClient& client, fns_test_support::LocalHttpServer& server) {
    const std::string body = make_body(512 * 1024);
    server.add_route("/t2", fns_test_support::RouteSpec{.body = body});
    Collector sink;
    sink.abort_after = 2;
    auto result = client.get_stream(server.url("/t2"), to_sink(sink));
    CHECKF(!result.has_value(), "T2: 期望失败，实际成功");
    if (result) {
        return;
    }
    CHECKF(result.error() == UpdateError::Cancelled, "T2: 期望 Cancelled，实际=%s",
           err_name(result).c_str());
    CHECKF(sink.calls.load() == 2, "T2: 取消后仍有迟到调用（calls=%d）", sink.calls.load());
}

// T3：预置 stop_token → Cancelled，sink 零调用。
void test_pre_stopped(HttpClient& client, fns_test_support::LocalHttpServer& server) {
    const std::string body = make_body(512 * 1024);
    server.add_route("/t3", fns_test_support::RouteSpec{.body = body});
    std::stop_source source;
    source.request_stop();
    Collector sink;
    auto result = client.get_stream(server.url("/t3"), to_sink(sink), source.get_token());
    CHECKF(!result.has_value(), "T3: 期望失败，实际成功");
    if (result) {
        return;
    }
    CHECKF(result.error() == UpdateError::Cancelled, "T3: 期望 Cancelled，实际=%s",
           err_name(result).c_str());
    CHECKF(sink.calls.load() == 0, "T3: 预取消仍调用 sink（calls=%d）", sink.calls.load());
}

// T4：并发取消压力——每轮两个线程（取流 + 第 2 块后 request_stop），
// 结果 ∈ {Cancelled, ok}，拼接内容必须是原文前缀（无撕裂/悬垂字节），10s 看门狗防死锁。
void test_cancel_race(HttpClient& client, fns_test_support::LocalHttpServer& server) {
    const std::string body = make_body(512 * 1024);
    server.add_route("/t4", fns_test_support::RouteSpec{.body = body, .chunk_delay_ms = 2});
    constexpr int kRounds = 12;
    for (int round = 0; round < kRounds; ++round) {
        std::stop_source source;
        Collector sink;
        std::expected<void, UpdateError> result = std::unexpected(UpdateError::Network);
        std::atomic<bool> finished{false};
        std::thread worker([&] {
            result = client.get_stream(server.url("/t4"), to_sink(sink), source.get_token());
            finished.store(true);
        });
        // 取消线程：第 2 块后 request_stop；worker 提前结束则自然退出。
        // calls_at_stop 记录取消请求时刻已交付的块数，用于断言"取消后停止交付"：
        // 实现若丢掉了 stop 检查/任务取消，块会全量交付（16），此断言必红。
        std::atomic<int> calls_at_stop{-1};
        std::thread canceller([&] {
            while (!finished.load() && sink.calls.load() < 2) {
                std::this_thread::sleep_for(std::chrono::milliseconds(1));
            }
            source.request_stop();
            calls_at_stop.store(sink.calls.load());
        });
        // 10s 看门狗：挂死即整测失败（abort 让 ctest 明确记红）。
        bool watchdog_fired = false;
        for (int i = 0; i < 1000 && !finished.load(); ++i) {
            std::this_thread::sleep_for(std::chrono::milliseconds(10));
        }
        if (!finished.load()) {
            watchdog_fired = true;
        }
        worker.join();
        canceller.join();
        CHECKF(!watchdog_fired, "T4: 第 %d 轮 10s 看门狗超时（疑似死锁）", round);
        if (watchdog_fired) {
            std::abort();
        }
        CHECKF(result.has_value() || result.error() == UpdateError::Cancelled,
               "T4: 第 %d 轮结果非法（%s）", round, err_name(result).c_str());
        CHECKF(sink.text == body.substr(0, sink.text.size()),
               "T4: 第 %d 轮拼接非原文前缀（撕裂/悬垂字节，calls=%d）", round, sink.calls.load());
        CHECKF(sink.calls.load() <= calls_at_stop.load() + 2,
               "T4: 第 %d 轮取消后仍在交付（stop 时 calls=%d，最终 calls=%d）", round,
               calls_at_stop.load(), sink.calls.load());
    }
    std::printf("T4: %d 轮取消压力完成\n", kRounds);
}

// T5：非 200 → HttpStatus 且 sink 零交付（新契约钉死）。
void test_non_200_zero_delivery(HttpClient& client, fns_test_support::LocalHttpServer& server) {
    server.add_route("/t5", fns_test_support::RouteSpec{.status = 503,
                                                    .status_text = "Service Unavailable",
                                                    .body = make_body(64 * 1024)});
    Collector sink;
    auto result = client.get_stream(server.url("/t5"), to_sink(sink));
    CHECKF(!result.has_value(), "T5: 期望失败，实际成功");
    if (result) {
        return;
    }
    CHECKF(result.error() == UpdateError::HttpStatus, "T5: 期望 HttpStatus，实际=%s",
           err_name(result).c_str());
    CHECKF(sink.calls.load() == 0, "T5: 错误页 body 泄漏进 sink（calls=%d, %zu 字节）",
           sink.calls.load(), sink.text.size());
    // 未知路径同样走 404：也不得交付。
    Collector sink404;
    auto result404 = client.get_stream(server.url("/no-such-route"), to_sink(sink404));
    CHECKF(!result404.has_value() && result404.error() == UpdateError::HttpStatus &&
               sink404.calls.load() == 0,
           "T5: 404 路径未零交付（error=%s, calls=%d）", err_name(result404).c_str(),
           sink404.calls.load());
}

// T6：服务端截断（完整头 + 一半 body + RST）→ 必须报错。
void test_truncated_stream(HttpClient& client, fns_test_support::LocalHttpServer& server) {
    const std::string body = make_body(512 * 1024);
    server.add_route("/t6", fns_test_support::RouteSpec{.body = body, .truncate_at = body.size() / 2});
    Collector sink;
    auto result = client.get_stream(server.url("/t6"), to_sink(sink));
    CHECKF(!result.has_value(), "T6: 截断流被当成功（已交付 %zu 字节，禁止'块够即成功'假绿）",
           sink.text.size());
    if (!result) {
        std::printf("T6: 截断错误枚举=%s（按平台实测钉 Network）\n", err_name(result).c_str());
        CHECKF(result.error() == UpdateError::Network, "T6: 期望 Network，实际=%s",
               err_name(result).c_str());
    }
}

// T7：空 body 200 → ok，sink 至多一次调用。
void test_empty_body(HttpClient& client, fns_test_support::LocalHttpServer& server) {
    server.add_route("/t7", fns_test_support::RouteSpec{.body = ""});
    Collector sink;
    auto result = client.get_stream(server.url("/t7"), to_sink(sink));
    CHECKF(result.has_value(), "T7: 期望成功，实际=%s", err_name(result).c_str());
    CHECKF(sink.calls.load() <= 1, "T7: 空 body 调用超限（calls=%d）", sink.calls.load());
    CHECKF(sink.text.empty(), "T7: 空 body 却有交付（%zu 字节）", sink.text.size());
}

// T8：服务不可达 → Network。
void test_unreachable(HttpClient& client) {
    std::uint16_t dead_port = 0;
    {
        fns_test_support::LocalHttpServer probe;
        if (!probe.ok()) {
            CHECKF(false, "T8: 无法取得回环端口");
            return;
        }
        dead_port = probe.port();
    }
    Collector sink;
    const std::string url = "http://127.0.0.1:" + std::to_string(dead_port) + "/t8";
    auto result = client.get_stream(url, to_sink(sink));
    CHECKF(!result.has_value(), "T8: 不可达却成功");
    if (result) {
        return;
    }
    std::printf("T8: 不可达错误枚举=%s\n", err_name(result).c_str());
    CHECKF(result.error() == UpdateError::Network, "T8: 期望 Network，实际=%s",
           err_name(result).c_str());
    CHECKF(sink.calls.load() == 0, "T8: 不可达仍有交付（calls=%d）", sink.calls.load());
}

// T9：chunked Transfer-Encoding（无 Content-Length）→ 同 T1 断言，防实现偷依赖长度头。
void test_chunked(HttpClient& client, fns_test_support::LocalHttpServer& server) {
    const std::string body = make_body(512 * 1024);
    server.add_route("/t9", fns_test_support::RouteSpec{.body = body, .chunked = true});
    Collector sink;
    auto result = client.get_stream(server.url("/t9"), to_sink(sink));
    CHECKF(result.has_value(), "T9: chunked 期望成功，实际=%s", err_name(result).c_str());
    CHECKF(sink.text == body, "T9: chunked 拼接不一致（%zu / %zu 字节）", sink.text.size(),
           body.size());
    CHECKF(sink.all_nonempty, "T9: 出现空块");
    std::printf("T9: chunked 块数=%d（观测）\n", sink.calls.load());
}

}  // namespace

int main() {
    fns_test_support::LocalHttpServer server(std::string{});
    if (!server.ok()) {
        std::fprintf(stderr, "FAIL T0: 本地 HTTP 服务启动失败\n");
        return 1;
    }
    HttpClient* client = client_or_log();
    if (client == nullptr) {
        return 1;
    }

    test_full_delivery(*client, server);
    test_sink_abort(*client, server);
    test_pre_stopped(*client, server);
    test_cancel_race(*client, server);
    test_non_200_zero_delivery(*client, server);
    test_truncated_stream(*client, server);
    test_empty_body(*client, server);
    test_unreachable(*client);
    test_chunked(*client, server);

    if (g_failures == 0) {
        std::printf("http_stream_test: ALL PASS\n");
        return 0;
    }
    std::fprintf(stderr, "http_stream_test: %d failure(s)\n", g_failures);
    return 1;
}
