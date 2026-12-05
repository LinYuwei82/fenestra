#pragma once

#include <chrono>
#include <cstddef>
#include <cstdint>
#include <functional>
#include <memory>
#include <optional>
#include <stop_token>
#include <string>
#include <string_view>

#include "fns/kernel/command.h"

namespace fns::kernel {

// 命令执行状态机：Pending -> Running -> Responded / Failed / Cancelled / TimedOut。
// Cancelled 与 TimedOut 可以在 Pending 或 Running 阶段发生，之后到达的结果一律丢弃。
enum class CommandState : std::uint8_t {
    Pending = 0,
    Running,
    Responded,
    Failed,
    Cancelled,
    TimedOut,
};

std::string_view command_state_name(CommandState state) noexcept;
bool command_state_is_terminal(CommandState state) noexcept;

// 任务体：cancel 令牌在 Cancel 帧或超时到达后被请求，供处理器协作式退出；
// 未接入取消的处理器照旧运行，晚到的结果由状态机丢弃。
using CommandJob = std::function<CommandResult(std::stop_token)>;

// 终态回调：payload 在 Responded 时为结果文本，Failed/Cancelled/TimedOut 时为
// {"code":...} 错误信封；可能在超时线程或工作线程调用，调用方负责切回 UI 线程。
using CommandOutcomeSink =
    std::function<void(std::uint32_t request_id, CommandState state, std::string_view payload)>;

// 固定大小工作线程池：
// - 任务按提交顺序执行，串行选项保证同名任务不会并发；
// - 内置单条超时线程，到点后把任务标记为 TimedOut 并回报，之后到达的结果丢弃；
//   回报不会早于 timeout_ms，但也不保证不晚：该线程被饿过处理器完成点时，
//   成功结果先终结任务（状态机先到先得），timeout_ms 因而不是「必定 timed_out」的保证。
//   需要确定性先后的用例应把处理器挡在超时点之后（睡眠数倍于时限或阻塞至断言完成）。
// - cancel 把排队中或运行中的任务标记为 Cancelled，同样丢弃晚到的结果。
class CommandExecutor {
   public:
    // workers 为 0 时按硬件并发度取 2..8 之间的固定值。
    explicit CommandExecutor(std::size_t workers = 0);
    ~CommandExecutor();

    CommandExecutor(const CommandExecutor&) = delete;
    CommandExecutor& operator=(const CommandExecutor&) = delete;

    // timeout_ms <= 0 表示不设超时。serial 为真时同名任务串行执行。
    void submit(std::uint32_t request_id, std::string name, CommandJob job, int timeout_ms,
                bool serial, CommandOutcomeSink sink);

    // 取消尚未完成的任务并回报 Cancelled；任务已完成或不存在返回 false。
    bool cancel(std::uint32_t request_id);

    // 查询当前状态；已完成（无记录）返回 nullopt。
    std::optional<CommandState> state(std::uint32_t request_id) const;

    // 诊断/回归：请求表中尚未回收的任务数（排队、运行中与已取消待清理的记录）。
    // 稳定的执行器在全部任务终态后应回到 0，否则说明请求表存在泄漏。
    std::size_t pending_count() const;

    // 停止接收新任务并等待工作线程退出；未完成的排队任务被丢弃。
    void stop();

    // 等待全部已提交任务进入终态且处理器返回；超时返回 false。
    // 用于热重载前确认没有任务仍在执行旧插件代码。
    bool wait_idle(std::chrono::milliseconds timeout);

    std::size_t worker_count() const noexcept;

   private:
    struct Impl;
    std::unique_ptr<Impl> impl_;
};

}  // namespace fns::kernel
