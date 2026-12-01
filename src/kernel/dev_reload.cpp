#include "fns/kernel/dev_reload.h"

#include <algorithm>
#include <chrono>
#include <cstdint>
#include <sstream>
#include <stop_token>
#include <string>
#include <string_view>
#include <thread>
#include <utility>
#include <vector>

namespace fns::kernel {
namespace {

constexpr std::uint64_t kFnvOffset = 1469598103934665603ull;
constexpr std::uint64_t kFnvPrime = 1099511628211ull;

void fnv_mix(std::uint64_t& hash, std::string_view text) noexcept {
    for (const char c : text) {
        hash ^= static_cast<std::uint8_t>(c);
        hash *= kFnvPrime;
    }
}

}  // namespace

std::uint64_t dev_asset_fingerprint(const std::filesystem::path& root) {
    std::uint64_t hash = kFnvOffset;
    std::error_code ec;
    if (!std::filesystem::is_directory(root, ec)) {
        return hash;
    }

    std::vector<std::string> entries;
    for (const auto& item : std::filesystem::recursive_directory_iterator(
             root, std::filesystem::directory_options::skip_permission_denied, ec)) {
        if (!item.is_regular_file(ec)) {
            ec.clear();
            continue;
        }
        const auto relative = std::filesystem::relative(item.path(), root, ec);
        if (ec) {
            ec.clear();
            continue;
        }
        const auto size = std::filesystem::file_size(item.path(), ec);
        if (ec) {
            ec.clear();
            continue;
        }
        const auto mtime = std::filesystem::last_write_time(item.path(), ec);
        if (ec) {
            ec.clear();
            continue;
        }
        std::ostringstream line;
        // libc++ 的时间差为 __int128，直接流式输出会产生重载歧义，先收窄为 long long。
        line << relative.generic_string() << '|' << size << '|'
             << static_cast<long long>(mtime.time_since_epoch().count());
        entries.push_back(line.str());
    }

    // 目录遍历顺序不保证稳定，排序后再参与哈希。
    std::sort(entries.begin(), entries.end());
    for (const auto& entry : entries) {
        fnv_mix(hash, entry);
        hash ^= 0x9E3779B97F4A7C15ull;
        hash *= kFnvPrime;
    }
    return hash;
}

class DevReloader::Impl {
   public:
    Impl(std::filesystem::path root, std::function<void()> on_change, unsigned interval_ms)
        : root_(std::move(root)),
          on_change_(std::move(on_change)),
          interval_ms_(interval_ms == 0 ? 300u : interval_ms),
          thread_([this](std::stop_token token) { run(token); }) {}

    ~Impl() { stop(); }

    void stop() {
        if (thread_.joinable()) {
            thread_.request_stop();
            thread_.join();
        }
    }

   private:
    void run(std::stop_token token) {
        std::uint64_t previous = dev_asset_fingerprint(root_);
        while (!token.stop_requested()) {
            std::this_thread::sleep_for(std::chrono::milliseconds(interval_ms_));
            if (token.stop_requested()) {
                return;
            }
            const std::uint64_t current = dev_asset_fingerprint(root_);
            if (current == previous) {
                continue;
            }
            previous = current;
            if (on_change_) {
                on_change_();
            }
        }
    }

    std::filesystem::path root_;
    std::function<void()> on_change_;
    unsigned interval_ms_;
    // 声明在最后：构造时立即启动轮询线程，此时前面成员均已就绪。
    std::jthread thread_;
};

DevReloader::DevReloader(std::filesystem::path root, std::function<void()> on_change,
                         unsigned interval_ms)
    : impl_(std::make_unique<Impl>(std::move(root), std::move(on_change), interval_ms)) {}

DevReloader::~DevReloader() = default;

void DevReloader::stop() {
    if (impl_) {
        impl_->stop();
    }
}

}  // namespace fns::kernel
