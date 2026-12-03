#include "fns/kernel/command_executor.h"

#include <algorithm>
#include <chrono>
#include <condition_variable>
#include <deque>
#include <map>
#include <memory>
#include <mutex>
#include <set>
#include <string>
#include <thread>
#include <utility>
#include <vector>

namespace fns::kernel {

std::string_view command_state_name(CommandState state) noexcept {
    switch (state) {
        case CommandState::Pending:
            return "pending";
        case CommandState::Running:
            return "running";
        case CommandState::Responded:
            return "responded";
        case CommandState::Failed:
            return "failed";
        case CommandState::Cancelled:
            return "cancelled";
        case CommandState::TimedOut:
            return "timed_out";
    }
    return "unknown";
}

bool command_state_is_terminal(CommandState state) noexcept {
    return state == CommandState::Responded || state == CommandState::Failed ||
           state == CommandState::Cancelled || state == CommandState::TimedOut;
}

namespace {

using Clock = std::chrono::steady_clock;

struct Completion {
    bool notify = false;
    std::uint32_t request_id = 0;
    CommandState state = CommandState::Pending;
    std::string payload;
    CommandOutcomeSink sink;
};

std::size_t default_workers() noexcept {
    const unsigned hinted = std::thread::hardware_concurrency();
    const std::size_t value = hinted == 0 ? 4 : static_cast<std::size_t>(hinted);
    return std::clamp<std::size_t>(value, 2, 8);
}

}  // namespace

struct CommandExecutor::Impl {
    struct Task {
        std::uint32_t request_id = 0;
        std::string name;
        CommandJob job;
        CommandOutcomeSink sink;
        bool serial = false;
        bool holds_serial_slot = false;
        Clock::time_point deadline = Clock::time_point::max();
        CommandState state = CommandState::Pending;
        std::string payload;
        // 协作式取消：cancel / 超时点到达后 request_stop，处理器经 job 参数感知。
        std::stop_source stop;
    };
    using TaskPtr = std::shared_ptr<Task>;

    explicit Impl(std::size_t count) {
        workers_.reserve(count);
        for (std::size_t i = 0; i < count; ++i) {
            workers_.emplace_back([this] { worker_loop(); });
        }
        timer_ = std::thread([this] { timer_loop(); });
    }

    ~Impl() { stop(); }

    void stop() {
        std::vector<TaskPtr> running_tasks;
        {
            std::lock_guard lock(mutex_);
            if (stopping_) {
                return;
            }
            // 丢弃未开始的任务；运行中的任务等待其自然结束。
            stopping_ = true;
            queue_.clear();
            serial_lanes_.clear();
            serial_busy_.clear();
            running_tasks.reserve(active_.size());
            for (const auto& [id, task] : active_) {
                (void)id;
                running_tasks.push_back(task);
            }
            active_.clear();
        }
        // 关停前对表中残留任务请求协作取消（含已终结的，置位无害），
        // 给等待用户一类的处理器退出机会。
        for (const TaskPtr& task : running_tasks) {
            task->stop.request_stop();
        }
        idle_cv_.notify_all();
        work_cv_.notify_all();
        timer_cv_.notify_all();
        for (std::thread& worker : workers_) {
            if (worker.joinable()) {
                worker.join();
            }
        }
        if (timer_.joinable()) {
            timer_.join();
        }
        workers_.clear();
    }

    void submit(std::uint32_t request_id, std::string name, CommandJob job, int timeout_ms,
                bool serial, CommandOutcomeSink sink) {
        if (!job) {
            return;
        }
        auto task = std::make_shared<Task>();
        task->request_id = request_id;
        task->name = std::move(name);
        task->job = std::move(job);
        task->sink = std::move(sink);
        task->serial = serial;
        if (timeout_ms > 0) {
            task->deadline = Clock::now() + std::chrono::milliseconds(timeout_ms);
        }

        bool lane_only = false;
        {
            std::lock_guard lock(mutex_);
            if (stopping_) {
                return;
            }
            active_[request_id] = task;
            // 新 deadline 可能早于当前等待点，唤醒超时线程重算。
            timer_dirty_ = true;
            if (serial) {
                if (serial_busy_.contains(task->name)) {
                    // 同名任务排队，前序完成后再进入工作队列。
                    serial_lanes_[task->name].push_back(task);
                    lane_only = true;
                } else {
                    serial_busy_.insert(task->name);
                    task->holds_serial_slot = true;
                }
            }
            if (!lane_only) {
                queue_.push_back(task);
            }
        }
        if (!lane_only) {
            work_cv_.notify_one();
        }
        // 排队中的串行任务同样受超时约束：必须无条件唤醒超时线程，
        // 否则队首长期占用许可时后续任务的超时永远不会触发。
        timer_cv_.notify_all();
    }

    bool cancel(std::uint32_t request_id) {
        Completion completion;
        TaskPtr cancelled_task;
        {
            std::lock_guard lock(mutex_);
            const auto it = active_.find(request_id);
            if (it == active_.end()) {
                return false;
            }
            // 必须持有 shared_ptr 副本：erase 会销毁 map 节点，引用随即失效。
            // 排队中的串行任务在摘出 lane 后可能只剩这一个引用。
            const TaskPtr task = it->second;
            cancelled_task = task;
            if (command_state_is_terminal(task->state)) {
                return false;
            }
            task->state = CommandState::Cancelled;
            task->payload = "cancelled";
            active_.erase(it);
            // 尚未获得串行许可的记录仍挂在同名队列里，必须同步摘除，否则会一直驻留。
            remove_from_lane_locked(task);
            release_serial_locked(task);
            completion.notify = true;
            completion.request_id = request_id;
            completion.state = CommandState::Cancelled;
            completion.payload = "cancelled";
            completion.sink = task->sink;
        }
        // 锁外通知协作取消：stop_callback 可能在其他线程同步触发，不能持锁调用。
        cancelled_task->stop.request_stop();
        idle_cv_.notify_all();
        deliver(completion);
        return true;
    }

    std::optional<CommandState> state_of(std::uint32_t request_id) const {
        std::lock_guard lock(mutex_);
        const auto it = active_.find(request_id);
        if (it == active_.end()) {
            return std::nullopt;
        }
        return it->second->state;
    }

    std::size_t pending_count() const {
        std::lock_guard lock(mutex_);
        return active_.size();
    }

    bool wait_idle(std::chrono::milliseconds timeout) {
        std::unique_lock lock(mutex_);
        return idle_cv_.wait_for(lock, timeout,
                                 [this] { return active_.empty() && running_ == 0; }) &&
               active_.empty() && running_ == 0;
    }

    void worker_loop() {
        for (;;) {
            TaskPtr task;
            {
                std::unique_lock lock(mutex_);
                work_cv_.wait(lock, [this] { return stopping_ || !queue_.empty(); });
                if (stopping_ && queue_.empty()) {
                    return;
                }
                task = queue_.front();
                queue_.pop_front();
                if (task->state == CommandState::Pending) {
                    task->state = CommandState::Running;
                    ++running_;
                }
            }

            if (task->state != CommandState::Running) {
                // 排队期间已被取消或超时：跳过并释放串行许可。
                deliver(finish(task, task->state, {}));
                continue;
            }

            CommandResult result = std::unexpected(Status::Failed);
            try {
                result = task->job(task->stop.get_token());
            } catch (const std::exception& e) {
                result = std::unexpected(CommandError{
                    Status::Failed,
                    "command \"" + task->name + "\" job threw: " + e.what()});
            } catch (...) {
                result = std::unexpected(
                    CommandError{Status::Failed, "command \"" + task->name +
                                     "\" job threw a non-standard exception"});
            }
            {
                // 超时/取消后任务已从 active_ 摘除，但处理器可能仍在运行；
                // running_ 单独计数，保证热重载不会卸载仍在执行的插件代码。
                std::lock_guard lock(mutex_);
                --running_;
            }
            idle_cv_.notify_all();
            if (result) {
                deliver(finish(task, CommandState::Responded, std::move(*result)));
            } else {
                // 错误信封在此统一构造：code 必有，处理器给出的 detail 若有则随帧下发。
                deliver(finish(
                    task, CommandState::Failed,
                    make_error_envelope(status_name(result.error().code), result.error().detail)));
            }
        }
    }

    void timer_loop() {
        std::unique_lock lock(mutex_);
        while (!stopping_) {
            Clock::time_point next = Clock::time_point::max();
            for (const auto& [id, task] : active_) {
                (void)id;
                if (!command_state_is_terminal(task->state)) {
                    next = std::min(next, task->deadline);
                }
            }
            if (next == Clock::time_point::max()) {
                // 谓词必须包含新任务标记：submit 的 notify 只有在谓词为真时才会退出等待。
                timer_cv_.wait(lock, [this] { return stopping_ || timer_dirty_; });
                timer_dirty_ = false;
                continue;
            }
            if (timer_cv_.wait_until(lock, next) != std::cv_status::timeout) {
                continue;
            }

            const Clock::time_point now = Clock::now();
            std::vector<TaskPtr> expired;
            for (auto it = active_.begin(); it != active_.end();) {
                const TaskPtr& task = it->second;
                if (!command_state_is_terminal(task->state) && task->deadline <= now) {
                    task->state = CommandState::TimedOut;
                    task->payload = "timed_out";
                    expired.push_back(task);
                    it = active_.erase(it);
                } else {
                    ++it;
                }
            }
            for (const TaskPtr& task : expired) {
                remove_from_lane_locked(task);
                release_serial_locked(task);
            }
            lock.unlock();
            for (const TaskPtr& task : expired) {
                Completion completion;
                completion.notify = true;
                completion.request_id = task->request_id;
                completion.state = CommandState::TimedOut;
                completion.payload = "timed_out";
                completion.sink = task->sink;
                // 超同样触发协作取消，处理器可提前退出长等待。
                task->stop.request_stop();
                deliver(completion);
            }
            idle_cv_.notify_all();
            lock.lock();
        }
    }

    // 完成任务并释放串行许可；已被取消/超时的任务只做清理，不重复回报。
    Completion finish(const TaskPtr& task, CommandState state, std::string payload) {
        Completion completion;
        {
            std::lock_guard lock(mutex_);
            if (!command_state_is_terminal(task->state)) {
                task->state = state;
                task->payload = std::move(payload);
                completion.notify = true;
                completion.request_id = task->request_id;
                completion.state = task->state;
                completion.payload = task->payload;
                completion.sink = task->sink;
            }
            active_.erase(task->request_id);
            release_serial_locked(task);
        }
        idle_cv_.notify_all();
        return completion;
    }

    // 把尚未获得串行许可的任务从同名等待队列中摘除（取消/超时时调用）。
    void remove_from_lane_locked(const TaskPtr& task) {
        if (!task->serial || task->holds_serial_slot) {
            return;
        }
        const auto lane = serial_lanes_.find(task->name);
        if (lane == serial_lanes_.end()) {
            return;
        }
        auto& waiting = lane->second;
        waiting.erase(std::remove(waiting.begin(), waiting.end(), task), waiting.end());
        if (waiting.empty()) {
            serial_lanes_.erase(lane);
        }
    }

    // 仅持有串行许可的任务能释放并推进同名队列。
    void release_serial_locked(const TaskPtr& task) {
        if (!task->serial || !task->holds_serial_slot) {
            return;
        }
        task->holds_serial_slot = false;
        serial_busy_.erase(task->name);
        const auto lane = serial_lanes_.find(task->name);
        if (lane == serial_lanes_.end() || lane->second.empty()) {
            return;
        }
        TaskPtr next = lane->second.front();
        lane->second.pop_front();
        if (lane->second.empty()) {
            serial_lanes_.erase(lane);
        }
        next->holds_serial_slot = true;
        serial_busy_.insert(next->name);
        queue_.push_back(next);
        work_cv_.notify_one();
    }

    static void deliver(const Completion& completion) {
        if (completion.notify && completion.sink) {
            completion.sink(completion.request_id, completion.state, completion.payload);
        }
    }

    mutable std::mutex mutex_;
    std::condition_variable work_cv_;
    std::condition_variable timer_cv_;
    std::deque<TaskPtr> queue_;
    std::map<std::string, std::deque<TaskPtr>> serial_lanes_;
    std::set<std::string> serial_busy_;
    std::map<std::uint32_t, TaskPtr> active_;
    std::vector<std::thread> workers_;
    std::thread timer_;
    std::size_t running_ = 0;
    std::condition_variable idle_cv_;
    bool stopping_ = false;
    bool timer_dirty_ = false;
};

CommandExecutor::CommandExecutor(std::size_t workers)
    : impl_(std::make_unique<Impl>(workers == 0 ? default_workers() : workers)) {}

CommandExecutor::~CommandExecutor() = default;

void CommandExecutor::submit(std::uint32_t request_id, std::string name, CommandJob job,
                             int timeout_ms, bool serial, CommandOutcomeSink sink) {
    impl_->submit(request_id, std::move(name), std::move(job), timeout_ms, serial, std::move(sink));
}

bool CommandExecutor::cancel(std::uint32_t request_id) { return impl_->cancel(request_id); }

std::optional<CommandState> CommandExecutor::state(std::uint32_t request_id) const {
    return impl_->state_of(request_id);
}

std::size_t CommandExecutor::pending_count() const { return impl_->pending_count(); }

bool CommandExecutor::wait_idle(std::chrono::milliseconds timeout) {
    return impl_->wait_idle(timeout);
}

void CommandExecutor::stop() { impl_->stop(); }

std::size_t CommandExecutor::worker_count() const noexcept { return impl_->workers_.size(); }

}  // namespace fns::kernel
