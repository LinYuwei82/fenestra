#pragma once

#include <cstddef>
#include <functional>
#include <map>
#include <shared_mutex>
#include <string>
#include <string_view>
#include <vector>

namespace fns::kernel {

// 命令执行线程：主线程用于触碰 UI，工作线程用于阻塞型任务。
enum class ExecOn { Main, Worker };

struct CommandDescriptor {
    std::string name;
    std::string capability;
    ExecOn exec_on = ExecOn::Main;
    int timeout_ms = 30000;
    bool one_way = false;
};

// 命令注册表：线程安全，重名注册被拒绝。
class CommandRegistry {
   public:
    CommandRegistry() = default;
    CommandRegistry(const CommandRegistry&) = delete;
    CommandRegistry& operator=(const CommandRegistry&) = delete;

    // 成功注册返回 true；同名已存在时返回 false 且不做改动。
    bool add(CommandDescriptor descriptor);

    // 返回内部条目的只读指针；注册表未变更期间有效，未找到返回 nullptr。
    const CommandDescriptor* find(std::string_view name) const;

    std::size_t size() const;

    // 拷贝快照，按名称升序；供遍历时避免长时间持锁。
    std::vector<CommandDescriptor> snapshot() const;

   private:
    // 以名称为键的有序表：节点地址稳定，find 返回的指针不会因新增而失效。
    std::map<std::string, CommandDescriptor, std::less<>> descriptors_;
    mutable std::shared_mutex mutex_;
};

}  // namespace fns::kernel
