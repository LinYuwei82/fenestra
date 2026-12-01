#pragma once

#include <memory>
#include <string_view>

#include "fns/kernel/platform.h"

namespace fns::kernel::detail {

// 三平台共用的占位平台：接口齐全，但窗口与 WebView 均返回 NotSupported。
// 真实后端接入后，各平台文件应替换为各自的窗口/WebView 实现。
class StubPlatform final : public Platform {
   public:
    StubPlatform(std::string_view name, std::string_view webview)
        : name_(name), webview_(webview) {}

    PlatformInfo info() const override { return {name_, webview_, false}; }

    Result<std::unique_ptr<Window>> create_window(const WindowOptions&) override {
        return std::unexpected(Status::NotSupported);
    }

    Result<std::unique_ptr<WebView>> create_webview(Window&) override {
        return std::unexpected(Status::NotSupported);
    }

    int run() override { return 0; }
    void quit() override {}

    // 占位后端没有主循环，投递的任务无处执行。
    void post(std::function<void()>) override {}

   private:
    std::string_view name_;
    std::string_view webview_;
};

}  // namespace fns::kernel::detail
