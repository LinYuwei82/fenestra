#pragma once

// 异步 IPC 测试共用工具：结果记录器、假 WebView、按 request_id 等待回包与失败帧序列打印。

#include <algorithm>
#include <chrono>
#include <condition_variable>
#include <cstddef>
#include <cstdint>
#include <cstdio>
#include <mutex>
#include <optional>
#include <string>
#include <string_view>
#include <thread>
#include <utility>
#include <vector>

#include "fns/ipc/frame.h"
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

// 等待某个 request_id 的回包出现：帧数达标不代表目标帧已到，等待也按 id 判定。
inline std::optional<DecodedFrame> wait_frame_with(FakeWebView& webview, std::uint32_t id,
                                                  std::chrono::milliseconds timeout) {
    const auto until = std::chrono::steady_clock::now() + timeout;
    while (true) {
        if (const auto frame = frame_with(webview, id)) {
            return frame;
        }
        if (std::chrono::steady_clock::now() >= until) {
            return std::nullopt;
        }
        std::this_thread::sleep_for(std::chrono::milliseconds(5));
    }
}

// 同一 request_id 已产生的回包帧数：终结帧之外多出一帧即「迟到结果未被丢弃」。
inline std::size_t count_frames_with(FakeWebView& webview, std::uint32_t id) {
    std::size_t matched = 0;
    for (const std::string& text : webview.frames()) {
        const auto decoded = decode_text(text);
        if (decoded && decoded->id == id) {
            ++matched;
        }
    }
    return matched;
}

inline const char* frame_type_name(fns::ipc::FrameType type) {
    using fns::ipc::FrameType;
    switch (type) {
        case FrameType::Invoke:
            return "Invoke";
        case FrameType::Response:
            return "Response";
        case FrameType::Event:
            return "Event";
        case FrameType::Error:
            return "Error";
        case FrameType::Cancel:
            return "Cancel";
        case FrameType::Hello:
            return "Hello";
    }
    return "Unknown";
}

// 断言失败路径打印全部下行帧：间歇红的判据是实际帧序列，不只是失败的断言式。
inline void dump_frames(FakeWebView& webview, const char* site) {
    const std::vector<std::string> frames = webview.frames();
    std::fprintf(stderr, "frames@%s: %zu frame(s)\n", site, frames.size());
    for (std::size_t index = 0; index < frames.size(); ++index) {
        const auto decoded = decode_text(frames[index]);
        if (!decoded) {
            std::fprintf(stderr, "  [%zu] <undecodable>\n", index);
            continue;
        }
        const std::size_t shown = std::min<std::size_t>(decoded->payload.size(), 80);
        std::fprintf(stderr, "  [%zu] type=%s id=%u payload=%.*s%s\n", index,
                     frame_type_name(decoded->type), decoded->id, static_cast<int>(shown),
                     decoded->payload.data(), decoded->payload.size() > shown ? "..." : "");
    }
}

// 放行门：处理器阻塞至此，让「迟到的成功结果」一定晚于超时/取消断言，不靠毫秒级调度运气。
// 使用方须在 executor.stop()（会 join 工作线程）之前 open()；漏掉 open() 时带上限的等待
// 只留一条日志并放行处理器，退化成可诊断的用例红而不是把 CI 挂到 job 超时。
class ReleaseGate {
   public:
    void wait() {
        std::unique_lock lock(mutex_);
        if (!cv_.wait_for(lock, std::chrono::seconds(5), [this] { return opened_; })) {
            std::fprintf(stderr, "ReleaseGate: wait() exceeded 5s, gate never opened\n");
        }
    }

    void open() {
        {
            std::lock_guard lock(mutex_);
            opened_ = true;
        }
        cv_.notify_all();
    }

   private:
    std::mutex mutex_;
    std::condition_variable cv_;
    bool opened_ = false;
};

}  // namespace fns::test
