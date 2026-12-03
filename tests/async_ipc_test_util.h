#pragma once

// 异步 IPC 测试共用工具：结果记录器、假 WebView 与按 request_id 查找回包。

#include <chrono>
#include <condition_variable>
#include <cstdint>
#include <mutex>
#include <optional>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

#include "fns/kernel/command_executor.h"
#include "fns/kernel/webview.h"
#include "frame_test_util.h"

namespace fns::test {

// 记录回调的接收器：线程安全，可在等待后一次性取走结果。
class OutcomeLog {
   public:
    bool wait_for(std::size_t count, std::chrono::milliseconds timeout) {
        std::unique_lock lock(mutex_);
        return cv_.wait_for(lock, timeout, [&] { return outcomes_.size() >= count; });
    }

    std::vector<std::pair<fns::kernel::CommandState, std::string>> take() {
        std::lock_guard lock(mutex_);
        return std::move(outcomes_);
    }

    void push(fns::kernel::CommandState state, std::string payload) {
        {
            std::lock_guard lock(mutex_);
            outcomes_.emplace_back(state, std::move(payload));
        }
        cv_.notify_all();
    }

   private:
    std::mutex mutex_;
    std::condition_variable cv_;
    std::vector<std::pair<fns::kernel::CommandState, std::string>> outcomes_;
};

// 假 WebView：记录下行帧文本；异步回包来自工作线程，需加锁。
class FakeWebView final : public fns::kernel::WebView {
   public:
    bool load_url(std::string_view) override { return true; }
    bool load_html(std::string_view) override { return true; }
    void eval(std::string_view) override {}
    void resize(int, int) override {}
    void on_navigation_completed(fns::kernel::NavigationCallback) override {}
    void on_message(fns::kernel::MessageCallback callback) override {
        message_cb_ = std::move(callback);
    }
    void set_asset_provider(const fns::kernel::AssetProvider*) override {}
    fns::kernel::Status focus_webview() override {
        ++focus_count_;
        return fns::kernel::Status::Ok;
    }
    std::size_t focus_count() const { return focus_count_; }

    void post_text(std::string_view text) override {
        {
            std::lock_guard lock(mutex_);
            frames_.emplace_back(text);
        }
        cv_.notify_all();
    }

    void fire_message(std::string_view raw) {
        if (message_cb_) {
            message_cb_(raw);
        }
    }

    bool wait_frames(std::size_t count, std::chrono::milliseconds timeout) {
        std::unique_lock lock(mutex_);
        return cv_.wait_for(lock, timeout, [&] { return frames_.size() >= count; });
    }

    std::vector<std::string> frames() {
        std::lock_guard lock(mutex_);
        return frames_;
    }

   private:
    fns::kernel::MessageCallback message_cb_;
    std::size_t focus_count_ = 0;
    std::mutex mutex_;
    std::condition_variable cv_;
    std::vector<std::string> frames_;
};

// 按 request_id 查回包：异步完成顺序不确定，不能依赖帧下标。
inline std::optional<DecodedFrame> frame_with(FakeWebView& webview, std::uint32_t id) {
    for (const std::string& text : webview.frames()) {
        auto decoded = decode_text(text);
        if (decoded && decoded->id == id) {
            return decoded;
        }
    }
    return std::nullopt;
}

}  // namespace fns::test
