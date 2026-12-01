#pragma once

#include <cstdint>
#include <map>
#include <mutex>
#include <string>
#include <string_view>

namespace fns::kernel {

// 进程级指标容器：计数器只增，gauge 可任意赋值；读写均为线程安全。
class Metrics {
   public:
    void increment(std::string_view name, std::int64_t delta = 1);
    void set_gauge(std::string_view name, std::int64_t value);

    std::int64_t counter(std::string_view name) const;
    std::int64_t gauge(std::string_view name) const;

    // 输出 {"counters":{...},"gauges":{...}}；未注册的指标不出现。
    std::string snapshot_json() const;

    void reset();

   private:
    mutable std::mutex mutex_;
    std::map<std::string, std::int64_t, std::less<>> counters_;
    std::map<std::string, std::int64_t, std::less<>> gauges_;
};

// 进程级默认实例，供内核各子系统共用。
Metrics& metrics() noexcept;

}  // namespace fns::kernel
