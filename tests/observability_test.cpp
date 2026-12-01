// 可观测性：结构化日志级别过滤、JSON 转义与进程级指标快照。
#include <cstdio>
#include <string>
#include <string_view>
#include <vector>

#include "fns/kernel/log.h"
#include "fns/kernel/metrics.h"

namespace {

int g_failures = 0;

#define CHECK(cond)                                                              \
    do {                                                                         \
        if (!(cond)) {                                                           \
            std::fprintf(stderr, "FAIL %s:%d: %s\n", __FILE__, __LINE__, #cond); \
            ++g_failures;                                                        \
        }                                                                        \
    } while (false)

}  // namespace

int main() {
    using fns::kernel::json_escape;
    using fns::kernel::log_error;
    using fns::kernel::log_info;
    using fns::kernel::log_level_name;
    using fns::kernel::LogLevel;
    using fns::kernel::LogRecord;
    using fns::kernel::metrics;
    using fns::kernel::parse_log_level;
    using fns::kernel::set_log_level;
    using fns::kernel::set_log_sink;

    LogLevel parsed = LogLevel::Info;
    CHECK(parse_log_level("WARN", parsed) && parsed == LogLevel::Warn);
    CHECK(parse_log_level("warning", parsed) && parsed == LogLevel::Warn);
    CHECK(parse_log_level("Error", parsed) && parsed == LogLevel::Error);
    CHECK(!parse_log_level("nope", parsed));
    CHECK(log_level_name(LogLevel::Error) == "error");
    CHECK(log_level_name(LogLevel::Trace) == "trace");

    CHECK(json_escape("a\"b\\c\nd\t") == "a\\\"b\\\\c\\nd\\t");
    CHECK(json_escape(std::string_view("\x01", 1)) == "\\u0001");

    std::vector<LogRecord> records;
    set_log_sink([&records](const LogRecord& record) { records.push_back(record); });
    set_log_level(LogLevel::Warn);

    log_info("hidden");
    log_error("boom", "\"code\":1");
    CHECK(records.size() == 1);
    CHECK(records.size() == 1 && records[0].level == LogLevel::Error);
    CHECK(records.size() == 1 && records[0].message == "boom");
    CHECK(records.size() == 1 && records[0].fields == "\"code\":1");

    set_log_sink({});
    set_log_level(LogLevel::Info);

    auto& stats = metrics();
    stats.reset();
    stats.increment("ipc.invoke");
    stats.increment("ipc.invoke", 2);
    stats.increment("ipc.error");
    stats.set_gauge("windows", 3);
    CHECK(stats.counter("ipc.invoke") == 3);
    CHECK(stats.counter("ipc.error") == 1);
    CHECK(stats.counter("missing") == 0);
    CHECK(stats.gauge("windows") == 3);

    const std::string snapshot = stats.snapshot_json();
    CHECK(snapshot.find("\"ipc.invoke\":3") != std::string::npos);
    CHECK(snapshot.find("\"windows\":3") != std::string::npos);
    CHECK(snapshot.rfind("{\"counters\":{", 0) == 0);

    stats.reset();
    CHECK(stats.counter("ipc.invoke") == 0);

    std::printf("observability_test: %s\n", g_failures == 0 ? "ALL PASS" : "FAIL");
    return g_failures == 0 ? 0 : 1;
}
