#pragma once
// showcase_clipboard 公共件（fenestra#11 WP-B）：历史状态、JSON 小工具与
// 剪贴板观察线程。线程纪律＝观察线程只负责「醒」，读剪贴板与改状态一律经
// Platform::post 回到 UI 线程执行（三平台剪贴板后端不承诺跨线程读）。
// 队列任务生命周期＝post 的 lambda 只捕获 shared_ptr 存活旗，watcher 析构后
// 排队中的任务安全短路（判例＝弃等引用安全，lin-notes 规则）。

#include <algorithm>
#include <atomic>
#include <chrono>
#include <condition_variable>
#include <cstdio>
#include <ctime>
#include <filesystem>
#include <memory>
#include <mutex>
#include <string>
#include <string_view>
#include <thread>
#include <utility>
#include <vector>

#include "fns/kernel/platform.h"
#include "fns/kernel/runtime.h"
#include "fns/kernel/state.h"

namespace fns::showcase_clipboard {

inline constexpr std::size_t kMaxEntries = 50;
inline constexpr std::string_view kCapturedTopic = "clipboard.captured";

// JSON 字符串转义（showcase 自足，不依赖内核内部 json_text.h）。
inline std::string json_escape(std::string_view text) {
    std::string out;
    out.reserve(text.size() + 8);
    for (const char ch : text) {
        switch (ch) {
            case '"': out += "\\\""; break;
            case '\\': out += "\\\\"; break;
            case '\n': out += "\\n"; break;
            case '\r': out += "\\r"; break;
            case '\t': out += "\\t"; break;
            default:
                if (static_cast<unsigned char>(ch) < 0x20) {
                    char buf[7];
                    std::snprintf(buf, sizeof(buf), "\\u%04x", static_cast<unsigned>(ch));
                    out += buf;
                } else {
                    out += ch;
                }
        }
    }
    return out;
}

// 取 {"index":N ...} 里的整数；取不到返回 -1。showcase 只需要这一个字段。
inline int parse_index_field(std::string_view payload) {
    const std::size_t pos = payload.find("\"index\"");
    if (pos == std::string_view::npos) {
        return -1;
    }
    const std::size_t colon = payload.find(':', pos + 7);
    if (colon == std::string_view::npos) {
        return -1;
    }
    std::size_t i = colon + 1;
    while (i < payload.size() && (payload[i] == ' ' || payload[i] == '\t')) {
        ++i;
    }
    int value = -1;
    bool any = false;
    while (i < payload.size() && payload[i] >= '0' && payload[i] <= '9') {
        value = (value < 0 ? 0 : value) * 10 + (payload[i] - '0');
        any = true;
        ++i;
    }
    return any ? value : -1;
}

struct Entry {
    std::string text;
    std::string time;  // 本地时间 "MM-DD HH:MM:SS"；跨重启恢复条目标 "restored"
};

inline std::string now_stamp() {
    const std::time_t t = std::time(nullptr);
    std::tm local{};
#if defined(_WIN32)
    localtime_s(&local, &t);
#else
    localtime_r(&t, &local);
#endif
    char buf[32];
    std::strftime(buf, sizeof(buf), "%m-%d %H:%M:%S", &local);
    return buf;
}

// 应用状态：剪贴板历史＋落盘。仅 UI 线程读写（观察线程经 post 回主线程）。
// v1 落盘口径＝只保最近一条（state.json 单键），教学点在「读写与原子替换」
// 而非完整历史序列化；README 如实标注。
class AppState {
   public:
    AppState(std::filesystem::path state_file, int max_entries)
        : store_(std::move(state_file)), max_entries_(static_cast<std::size_t>(max_entries)) {}

    void load() {
        entries_.clear();
        if (store_.load()) {
            if (const auto raw = store_.get("history_last")) {
                entries_.push_back(Entry{*raw, "restored"});
            }
        }
    }

    // 记录一次捕获；空文本、与基线相同或已在队首视为无变化。
    // 已存在的旧条目被移到队首（真实历史类应用的 move-to-top 语义）。
    bool capture(const std::string& text) {
        if (text.empty() || text == baseline_) {
            return false;
        }
        if (!entries_.empty() && entries_.front().text == text) {
            return false;
        }
        std::erase_if(entries_, [&](const Entry& e) { return e.text == text; });
        entries_.insert(entries_.begin(), Entry{text, now_stamp()});
        entries_.resize(std::min(entries_.size(), max_entries_));
        ++capture_count_;
        store_.set("history_last", text);
        store_.save();
        return true;
    }

    // 清空历史并同步落盘键（原子替换由 StateStore 保证）。
    void clear() {
        entries_.clear();
        store_.erase("history_last");
        store_.save();
    }

    const std::vector<Entry>& entries() const noexcept { return entries_; }
    int capture_count() const noexcept { return capture_count_; }
    void set_baseline(std::string value) { baseline_ = std::move(value); }
    const std::string& baseline() const noexcept { return baseline_; }

    std::string entries_json() const {
        std::string out = "{\"entries\":[";
        for (std::size_t i = 0; i < entries_.size(); ++i) {
            if (i != 0) {
                out += ",";
            }
            out += "{\"index\":" + std::to_string(i) + ",\"text\":\"" + json_escape(entries_[i].text) +
                   "\",\"time\":\"" + json_escape(entries_[i].time) + "\"}";
        }
        out += "]}";
        return out;
    }

    // ---- e2e 记账（仅 --e2e 使用）----
    void expect_seed(std::string value) { expected_seed_ = std::move(value); }
    const std::string& expected_seed() const noexcept { return expected_seed_; }
    void note_verdict(std::string verdict) { js_verdict_ = std::move(verdict); }
    const std::string& js_verdict() const noexcept { return js_verdict_; }

   private:
    fns::kernel::StateStore store_;
    std::size_t max_entries_ = kMaxEntries;
    std::vector<Entry> entries_;
    std::string baseline_;
    std::string expected_seed_;
    std::string js_verdict_;
    int capture_count_ = 0;
};

// 剪贴板观察线程：周期性 post「读剪贴板＋捕获」任务回 UI 线程；
// e2e 模式下同一定时任务兼任看门狗（无独立判定则到点 quit）。
// 停止协议＝置旗（watcher 存活旗＋任务存活旗）→ notify → join；析构即停。
class ClipboardWatcher {
   public:
    ClipboardWatcher(fns::kernel::Runtime& runtime, AppState& state, int poll_ms)
        : runtime_(runtime), state_(state), poll_ms_(std::max(50, poll_ms)) {}

    ~ClipboardWatcher() { stop(); }

    ClipboardWatcher(const ClipboardWatcher&) = delete;
    ClipboardWatcher& operator=(const ClipboardWatcher&) = delete;

    void start() {
        started_ = std::chrono::steady_clock::now();
        thread_ = std::thread([this] {
            std::unique_lock<std::mutex> lock(mutex_);
            while (!stop_) {
                cv_.wait_for(lock, std::chrono::milliseconds(poll_ms_), [this] { return stop_; });
                if (stop_) {
                    break;
                }
                lock.unlock();
                post_tick();
                lock.lock();
            }
        });
    }

    void stop() {
        {
            const std::lock_guard<std::mutex> lock(mutex_);
            stop_ = true;
        }
        alive_->store(false);  // 队列中未执行的 tick 任务安全短路
        cv_.notify_all();
        if (thread_.joinable()) {
            thread_.join();
        }
    }

    // e2e 看门狗：>0 时启用；JS 收尾经 mark_finished 关闭判定。
    void set_deadline(int ms) { deadline_ms_ = ms; }
    void mark_finished() { finished_.store(true); }
    bool finished() const noexcept { return finished_.load(); }

   private:
    void post_tick() {
        auto alive = alive_;  // shared_ptr 值捕获：watcher 析构后旗仍可读
        runtime_.platform().post([this, alive] {
            if (!alive->load()) {
                return;
            }
            const auto text = runtime_.clipboard_text();
            if (text && state_.capture(*text)) {
                runtime_.deliver_topic_to_window(0, std::string(kCapturedTopic),
                                                 state_.entries().front().text);
            }
            if (deadline_ms_ >= 0 && !finished_.load() && state_.js_verdict().empty()) {
                const auto elapsed =
                    std::chrono::duration_cast<std::chrono::milliseconds>(
                        std::chrono::steady_clock::now() - started_)
                        .count();
                if (elapsed > deadline_ms_) {
                    runtime_.quit();
                }
            }
        });
    }

    fns::kernel::Runtime& runtime_;
    AppState& state_;
    int poll_ms_;
    std::mutex mutex_;
    std::condition_variable cv_;
    bool stop_ = false;
    std::thread thread_;
    std::shared_ptr<std::atomic<bool>> alive_ = std::make_shared<std::atomic<bool>>(true);
    std::chrono::steady_clock::time_point started_;
    int deadline_ms_ = -1;
    std::atomic<bool> finished_{false};
};

// 命令注册（commands.cpp）：全部 ExecOn::Main，触碰共享状态不出 UI 线程。
// e2e 命令（app.e2e_seed / app.e2e_finish）仅 --e2e 注册。
void register_showcase_commands(fns::kernel::Runtime& runtime, AppState& state, bool e2e_mode);

}  // namespace fns::showcase_clipboard
