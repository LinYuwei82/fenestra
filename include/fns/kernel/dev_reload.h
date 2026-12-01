#pragma once

#include <cstdint>
#include <filesystem>
#include <functional>
#include <memory>

namespace fns::kernel {

// 计算资源目录的内容指纹：相对路径、大小与最后写入时间共同参与。
// 目录不存在时返回固定初始值；同一内容多次计算结果一致。
std::uint64_t dev_asset_fingerprint(const std::filesystem::path& root);

// 轮询式开发态热更新：目录指纹变化时触发回调。
// 回调运行在轮询线程，调用方需自行切回主线程（通常经 Platform::post）。
class DevReloader {
   public:
    DevReloader(std::filesystem::path root, std::function<void()> on_change,
                unsigned interval_ms = 300);
    ~DevReloader();

    DevReloader(const DevReloader&) = delete;
    DevReloader& operator=(const DevReloader&) = delete;

    // 停止并等待轮询线程退出；可重复调用。
    void stop();

   private:
    class Impl;
    std::unique_ptr<Impl> impl_;
};

}  // namespace fns::kernel
