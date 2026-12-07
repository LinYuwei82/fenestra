#pragma once
// WP-5 服务层用例的公共桩：临时目录／事件记录器／阻塞客户端／记账策略。
// 调度面（service_test）与安装策略面（service_policy_test）钉的是同一个 UpdaterService，
// 桩只写一次，避免两边对「事件序列」的理解各写一套而假绿。
#include <array>
#include <cstddef>
#include <cstdint>
#include <condition_variable>
#include <expected>
#include <filesystem>
#include <fstream>
#include <memory>
#include <mutex>
#include <string>
#include <string_view>
#include <system_error>
#include <utility>
#include <vector>

#include "fns/updater/apply.h"
#include "fns/updater/download.h"
#include "fns/updater/error.h"
#include "fns/updater/events.h"
#include "fns/updater/service.h"
#include "fns/updater/updater.h"
#include "updater_test_support.h"

namespace fns_service_test {

namespace fs = std::filesystem;
using fns::updater::ApplyStrategy;
using fns::updater::DownloadResult;
using fns::updater::HttpClient;
using fns::updater::HttpResponse;
using fns::updater::UpdateError;
using fns::updater::UpdateEvent;
using fns::updater::UpdateEventBus;
using fns::updater::UpdateEventKind;
using fns::updater::UpdaterOptions;
using fns::updater::Version;
using fns_updater_test::base_options;
using fns_updater_test::kSecretHex;
using fns_updater_test::payload_json;
using fns_updater_test::signed_body;
using fns_updater_test::tampered;

// 目标版本由清单与用例共用，避免宏内出现花括号逗号。
inline const Version k_target{1, 4, 2};

inline void write_file(const fs::path& path, std::string_view text) {
    std::error_code ec;
    fs::create_directories(path.parent_path(), ec);
    std::ofstream out(path, std::ios::binary | std::ios::trunc);
    out.write(text.data(), static_cast<std::streamsize>(text.size()));
}

// 每个用例一套独立临时目录：游标状态跨用例串味会让「同版本幂等重取」读成假绿。
struct Scratch {
    explicit Scratch(std::string_view name) : root(fs::temp_directory_path() / name) {
        std::error_code ec;
        fs::remove_all(root, ec);
        fs::create_directories(root, ec);
    }
    ~Scratch() {
        std::error_code ec;
        fs::remove_all(root, ec);
    }
    UpdaterOptions options(std::string_view body_version = "1.4.2", std::uint64_t seq = 7) {
        UpdaterOptions opts = base_options();
        opts.download_dir = (root / "dl").string();
        opts.state_path = (root / "state.json").string();
        payload = signed_body(kSecretHex, payload_json(body_version, seq));
        return opts;
    }
    fs::path root;
    std::string payload;
};

// 记录订阅到的事件序列（kind＋错误码），序列本身就是要钉的契约。
class Recorder {
   public:
    explicit Recorder(UpdateEventBus& bus) {
        handle_ = bus.subscribe([this](const UpdateEvent& event) {
            std::string name(fns::updater::to_string(event.kind));
            if (event.error) {
                name += "/";
                name += std::string(fns::updater::to_string(*event.error));
            }
            kinds_.push_back(name);
            if (event.kind == UpdateEventKind::Checking) {
                ++checking_;
            }
        });
    }
    const std::vector<std::string>& kinds() const { return kinds_; }
    // 「序列里没有 error 格子」是取消类用例的反向锚，比逐条比对字符串更难写错。
    bool has_error() const {
        for (const auto& name : kinds_) {
            if (name.rfind("error", 0) == 0) {
                return true;
            }
        }
        return false;
    }
    int checking() const { return checking_; }
    void clear() { kinds_.clear(); }

   private:
    std::shared_ptr<UpdateEventBus::Subscription> handle_;
    std::vector<std::string> kinds_;
    int checking_ = 0;
};

// 会挡住 get() 的客户端：用来制造「一次检查在飞」的确定窗口。
class BlockingClient final : public HttpClient {
   public:
    explicit BlockingClient(std::string body) : body_(std::move(body)) {}

    std::expected<HttpResponse, UpdateError> get(std::string_view) override {
        {
            std::unique_lock<std::mutex> lock(mu_);
            ++requests_;
            cv_.notify_all();
            cv_.wait(lock, [this] { return released_; });
        }
        HttpResponse response;
        response.status = 200;
        response.body = body_;
        return response;
    }

    void wait_requests(int want) {
        std::unique_lock<std::mutex> lock(mu_);
        cv_.wait(lock, [this, want] { return requests_ >= want; });
    }
    void release() {
        {
            std::lock_guard<std::mutex> lock(mu_);
            released_ = true;
        }
        cv_.notify_all();
    }
    int requests() const {
        std::lock_guard<std::mutex> lock(mu_);
        return requests_;
    }

   private:
    std::string body_;
    mutable std::mutex mu_;
    std::condition_variable cv_;
    bool released_ = false;
    int requests_ = 0;
};

// 记账策略：apply 次数与错误码回传是三档策略分派的反向锚。
struct SpyStrategy final : ApplyStrategy {
    explicit SpyStrategy(std::expected<fs::path, UpdateError> result =
                             std::unexpected(UpdateError::ApplyUnsupported))
        : outcome(std::move(result)) {}
    std::expected<fs::path, UpdateError> apply(const fs::path& package) override {
        ++apply_calls;
        applied = package;
        return outcome;
    }
    std::expected<fs::path, UpdateError> outcome;
    fs::path applied;
    int apply_calls = 0;
};

inline DownloadResult fake_result(const fs::path& path, std::byte fill) {
    DownloadResult got;
    got.path = path;
    got.bytes = 4096;
    got.digest.fill(fill);
    return got;
}

}  // namespace fns_service_test
