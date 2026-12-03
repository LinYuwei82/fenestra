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
#include <utility>

#include "fns/kernel/status.h"

namespace fns::kernel {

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

    // 执行命令并回传结果；未注册返回 NotFound，处理器抛异常转为 Failed。
    CommandResult invoke(std::string_view name, std::string_view payload,
                         std::optional<std::size_t> source_window = std::nullopt) const;

    // 摘除命令；不存在返回 false。用于插件卸载前清理注册项。
    bool remove(std::string_view name);

    std::size_t size() const;

    // 拷贝快照，按名称升序；供遍历时避免长时间持锁。
    std::vector<CommandDescriptor> snapshot() const;

   private:
    // 以名称为键的有序表：节点地址稳定，find 返回的指针不会因新增而失效。
    std::map<std::string, CommandDescriptor, std::less<>> descriptors_;
    mutable std::shared_mutex mutex_;
};

}  // namespace fns::kernel
