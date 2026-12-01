#include "fns/kernel/metrics.h"

#include <sstream>
#include <string>
#include <string_view>

#include "fns/kernel/log.h"

namespace fns::kernel {
namespace {

template <class Map>
void write_map(std::ostringstream& out, const Map& values) {
    bool first = true;
    for (const auto& [name, value] : values) {
        if (!first) {
            out << ',';
        }
        first = false;
        out << '"' << json_escape(name) << "\":" << value;
    }
}

}  // namespace

void Metrics::increment(std::string_view name, std::int64_t delta) {
    const std::lock_guard<std::mutex> lock(mutex_);
    counters_[std::string(name)] += delta;
}

void Metrics::set_gauge(std::string_view name, std::int64_t value) {
    const std::lock_guard<std::mutex> lock(mutex_);
    gauges_[std::string(name)] = value;
}

std::int64_t Metrics::counter(std::string_view name) const {
    const std::lock_guard<std::mutex> lock(mutex_);
    const auto it = counters_.find(name);
    return it == counters_.end() ? 0 : it->second;
}

std::int64_t Metrics::gauge(std::string_view name) const {
    const std::lock_guard<std::mutex> lock(mutex_);
    const auto it = gauges_.find(name);
    return it == gauges_.end() ? 0 : it->second;
}

std::string Metrics::snapshot_json() const {
    const std::lock_guard<std::mutex> lock(mutex_);
    std::ostringstream out;
    out << "{\"counters\":{";
    write_map(out, counters_);
    out << "},\"gauges\":{";
    write_map(out, gauges_);
    out << "}}";
    return out.str();
}

void Metrics::reset() {
    const std::lock_guard<std::mutex> lock(mutex_);
    counters_.clear();
    gauges_.clear();
}

Metrics& metrics() noexcept {
    static Metrics instance;
    return instance;
}

}  // namespace fns::kernel
