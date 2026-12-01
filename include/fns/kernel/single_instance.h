#pragma once

#include <memory>
#include <string_view>

namespace fns::kernel {

// 单实例判定结果。
enum class InstanceState {
    Primary,    // 本进程是首个实例
    Secondary,  // 已有实例在运行
    Failed,     // 系统调用失败
};

// 单实例守卫：以 app_id 命名系统级锁，进程退出或对象析构后自动释放。
// Windows 使用命名互斥体，POSIX 使用临时目录文件锁。
class SingleInstance {
   public:
    explicit SingleInstance(std::string_view app_id);
    ~SingleInstance();

    SingleInstance(const SingleInstance&) = delete;
    SingleInstance& operator=(const SingleInstance&) = delete;

    // 尝试取得主实例资格；重复调用复用首次结果。
    InstanceState acquire();

    bool is_primary() const noexcept;

   private:
    class Impl;
    std::unique_ptr<Impl> impl_;
};

}  // namespace fns::kernel
