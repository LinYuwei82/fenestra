#pragma once

#include <functional>
#include <memory>
#include <string>
#include <string_view>
#include <vector>

namespace fns::kernel {

// 单实例判定结果。
enum class InstanceState {
    Disabled,   // app_id 为空，未启用单实例
    Primary,    // 本进程是首个实例
    Secondary,  // 已有实例在运行
    Failed,     // 系统调用失败
};

// 转发给主实例的命令行：UTF-8 参数原样保留（含深链接 URL）。
using InstanceCommandLine = std::vector<std::string>;

// 单实例守卫：以 app_id 命名系统级锁，进程退出或对象析构后自动释放。
// Windows 使用命名互斥体 + 命名管道，POSIX 使用临时目录文件锁 + UNIX 域套接字。
// 主实例可 listen 接收后续实例转发的命令行，从实例用 forward 投递，
// 从而实现二次启动不创建新窗口，而是激活已运行实例。
class SingleInstance {
   public:
    explicit SingleInstance(std::string_view app_id);
    ~SingleInstance();

    SingleInstance(const SingleInstance&) = delete;
    SingleInstance& operator=(const SingleInstance&) = delete;

    // 尝试取得主实例资格；重复调用复用首次结果。app_id 为空时返回 Disabled。
    InstanceState acquire();

    bool is_primary() const noexcept;

    // 主实例：启动后台监听线程接收后续实例转发的命令行。
    // handler 在监听线程执行，调用方负责切回 UI 线程。
    // 非主实例、重复调用或监听启动失败返回 false。
    bool listen(std::function<void(InstanceCommandLine)> handler);

    // 把命令行转发给已运行的主实例；成功投递返回 true。
    // 主实例监听尚未就绪时会在超时内重试。
    bool forward(const InstanceCommandLine& args) const;

    // 主动让出主实例资格并停止监听（relaunch 交接用），幂等。之后可再次
    // acquire() 重新竞取（新进程/重启场景）；让位期间到达的转发会失败降级。
    // Windows 上 updater::relaunch 前必须让位，否则新进程会误判 Secondary。
    void release();

   private:
    class Impl;
    std::unique_ptr<Impl> impl_;
};

}  // namespace fns::kernel
