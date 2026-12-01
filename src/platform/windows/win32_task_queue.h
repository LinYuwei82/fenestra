#pragma once

#define WIN32_LEAN_AND_MEAN
#define NOMINMAX
#include <windows.h>

#include <deque>
#include <functional>
#include <mutex>
#include <utility>

namespace fns::kernel::win32_detail {

// 跨线程投递到主线程的自定义消息；主循环识别后执行队列。
inline constexpr UINT kTaskMessage = WM_APP + 0x51;

// 主线程任务队列：post 可从任意线程调用，drain 只在主线程调用。
class TaskQueue {
   public:
    // 在主线程构造后调用：强制创建线程消息队列，否则 PostThreadMessage 会失败。
    void bind_thread() {
        MSG probe{};
        PeekMessageW(&probe, nullptr, 0, 0, PM_NOREMOVE);
        thread_id_ = GetCurrentThreadId();
    }

    void post(std::function<void()> task) {
        if (!task) {
            return;
        }
        {
            const std::lock_guard<std::mutex> lock(mutex_);
            tasks_.push_back(std::move(task));
        }
        (void)PostThreadMessageW(thread_id_, kTaskMessage, 0, 0);
    }

    void drain() {
        std::deque<std::function<void()>> pending;
        {
            const std::lock_guard<std::mutex> lock(mutex_);
            pending.swap(tasks_);
        }
        for (auto& task : pending) {
            task();
        }
    }

   private:
    DWORD thread_id_ = 0;
    std::mutex mutex_;
    std::deque<std::function<void()>> tasks_;
};

}  // namespace fns::kernel::win32_detail
