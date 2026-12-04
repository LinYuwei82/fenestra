#pragma once

#include <cstddef>
#include <functional>
#include <map>
#include <optional>
#include <shared_mutex>
#include <string>
#include <string_view>
#include <vector>

#include <expected>
#include <stop_token>
#include <utility>

#include "fns/kernel/status.h"

namespace fns::kernel {

class Platform;
class Runtime;

// 命令执行线程：主线程用于触碰 UI，工作线程用于阻塞型任务。
enum class ExecOn { Main, Worker };

// 命令层错误：状态码 + 可选 detail。裸 Status 可隐式构造，现有调用点无需改动。
struct CommandError {
    CommandError(Status code) : code(code) {}
    CommandError(Status code, std::string detail) : code(code), detail(std::move(detail)) {}
    Status code;
    // 非空时进入 {"code","detail"} 信封随 Error 帧下发，前端可读；空则只回 code。
    std::string detail;
};

// 命令路径专用结果：与内核 Result<T> 的唯一区别是错误可携带 detail。
using CommandResult = std::expected<std::string, CommandError>;

// 当前命令调用来源窗口；仅在命令处理器执行期间有效。内置窗口命令用它实现
// “省略 index 时操作调用方窗口”，对话框等命令也可据此绑定父窗口。
std::optional<std::size_t> current_command_window_index();

// 单次命令调用的完整上下文：宿主 Runtime、来源窗口与协作取消令牌。
// 派发链路（IPC 桥 Worker 任务 / CommandRegistry::invoke）在处理器执行期间
// 安装；应用经首参 CommandContext（cmdgen 自动识别）或 current_command_context()
// 读取，替代自造全局 Runtime 指针（狗粮 #9）。runtime 为空表示当前不在
// 带上下文的调用链中（独立测试或未接线的注册表）。
struct CommandContext {
    Runtime* runtime = nullptr;
    std::optional<std::size_t> window_index;
    // 协作式取消：Cancel 帧或超时后 stop_requested() 为真。处理器应周期性检查
    // 并尽早返回；执行器不强制中断，晚到的结果照旧被状态机丢弃。
    std::stop_token cancel;
};

// 读取当前命令上下文。不在上下文内时返回合成快照：runtime 为空、
// window_index 继承线程本地来源、cancel 永不被请求。
CommandContext current_command_context();

// 在命令执行线程安装上下文（同时同步线程本地窗口来源）；析构时整体还原。
// window_index 为空时继承外层上下文的窗口，语义与 CommandWindowScope 一致。
class CommandContextScope {
   public:
    explicit CommandContextScope(CommandContext context);
    ~CommandContextScope();
    CommandContextScope(const CommandContextScope&) = delete;
    CommandContextScope& operator=(const CommandContextScope&) = delete;

   private:
    std::optional<CommandContext> previous_;
    std::optional<std::size_t> previous_window_;
};

// 在命令执行线程恢复调用方窗口；index 为空时继承外层上下文，析构时还原。
class CommandWindowScope {
   public:
    explicit CommandWindowScope(std::optional<std::size_t> index);
    ~CommandWindowScope();
    CommandWindowScope(const CommandWindowScope&) = delete;
    CommandWindowScope& operator=(const CommandWindowScope&) = delete;

   private:
    std::optional<std::size_t> previous_;
};

// 命令处理器：payload 为线格式文本，返回值同样以文本回传。
using CommandHandler = std::function<CommandResult(std::string_view payload)>;

// 错误信封唯一构造点：所有 Error 帧 payload 统一为 {"code":"..."}，
// detail 非空时升级为 {"code":"...","detail":"..."}；detail 由本函数转义。
// code 为稳定线格式文本（status_name 或 cancelled / timed_out / bad_request）。
std::string make_error_envelope(std::string_view code, std::string_view detail = {});

struct CommandDescriptor {
    std::string name;
    std::string capability;
    // 默认异步：交给 CommandExecutor 的工作线程执行；需要 UI 线程亲和性的命令显式标 Main。
    ExecOn exec_on = ExecOn::Worker;
    int timeout_ms = 30000;
    bool one_way = false;
    // Worker 命令的同名串行：为真时同一命令不会并发执行，避免并发写同一资源。
    bool serial = false;
    // 交互式命令（等待用户操作属正常时长）：提交执行器时豁免超时截止，
    // timeout_ms 不再生效，前端仍可随时 Cancel（处理器经上下文 cancel 感知）。
    // 由 cmdgen 的 FNS_COMMAND_ARGS(interactive = true) 生成。
    bool interactive = false;
    // 允许在 IPC/UI 线程同步执行：仅对 Worker 命令生效，适合 get_window_size 这类内存级读取。
    // 默认 false（异步）；标记为 true 时桥接层跳过线程池直接调用处理器。
    bool sync_ok = false;
    CommandHandler handler;
};

// 命令注册表：线程安全，重名注册被拒绝。
class CommandRegistry {
   public:
    CommandRegistry() = default;
    CommandRegistry(const CommandRegistry&) = delete;
    CommandRegistry& operator=(const CommandRegistry&) = delete;

    // 成功注册返回 true；空名称、空处理器或同名已存在时返回 false 且不做改动。
    bool add(CommandDescriptor descriptor);

    // 返回内部条目的只读指针；注册表未变更期间有效，未找到返回 nullptr。
    const CommandDescriptor* find(std::string_view name) const;

    // 执行命令并回传结果；未注册返回 NotFound，处理器抛异常转为 Failed 并携带
    // 异常摘要 detail。执行期间安装 CommandContext（runtime 取注册表挂载值，
    // 窗口按 source_window 或线程本地继承，cancel 默认不可取消）。
    CommandResult invoke(std::string_view name, std::string_view payload,
                         std::optional<std::size_t> source_window = std::nullopt,
                         std::stop_token cancel = {}) const;

    // 由 Runtime 构造时挂载，使经注册表执行的命令能在上下文中拿到宿主；
    // platform 同时用于 Main 命令的 UI 线程判据（存指针不解引用 runtime，
    // 哨兵/桩 runtime 的独立测试安全）。独立使用注册表时可不调用。
    void set_runtime(Runtime* runtime, Platform* platform = nullptr);
    Runtime* runtime() const;

    // 摘除命令；不存在返回 false。用于插件卸载前清理注册项。
    bool remove(std::string_view name);

    std::size_t size() const;

    // 拷贝快照，按名称升序；供遍历时避免长时间持锁。
    std::vector<CommandDescriptor> snapshot() const;

   private:
    // 以名称为键的有序表：节点地址稳定，find 返回的指针不会因新增而失效。
    std::map<std::string, CommandDescriptor, std::less<>> descriptors_;
    // Runtime 挂载点：仅经 set_runtime 写入，随注册表生命周期不变。
    Runtime* runtime_ = nullptr;
    // 平台后端指针（Main 命令 marshaling 判据用）；未挂载时为空。
    Platform* platform_ = nullptr;
    mutable std::shared_mutex mutex_;
};

}  // namespace fns::kernel
