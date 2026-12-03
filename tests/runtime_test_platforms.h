#pragma once

#include <functional>
#include <memory>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

#include "fns/kernel/runtime.h"

namespace runtime_test {

// 承载平台原生文件打开回调的假平台：其余能力委托给 null 平台。
class FileOpenPlatform final : public fns::kernel::Platform {
   public:
    explicit FileOpenPlatform(std::unique_ptr<fns::kernel::Platform> inner)
        : inner_(std::move(inner)) {}

    fns::kernel::PlatformInfo info() const override { return inner_->info(); }
    fns::kernel::Result<std::unique_ptr<fns::kernel::Window>> create_window(
        const fns::kernel::WindowOptions& options) override {
        return inner_->create_window(options);
    }
    fns::kernel::Result<std::unique_ptr<fns::kernel::WebView>> create_webview(
        fns::kernel::Window& window) override {
        return inner_->create_webview(window);
    }
    int run() override { return inner_->run(); }
    void quit() override { inner_->quit(); }
    void post(std::function<void()> task) override { inner_->post(std::move(task)); }
    bool simulate_webview_crash(fns::kernel::WebView& view) override {
        return inner_->simulate_webview_crash(view);
    }
    fns::kernel::Status install_file_open_handler(
        std::function<void(std::vector<std::string>)> handler) override {
        handler_ = std::move(handler);
        return fns::kernel::Status::Ok;
    }

    void open(std::vector<std::string> paths) {
        if (handler_) {
            handler_(std::move(paths));
        }
    }
    bool has_handler() const { return static_cast<bool>(handler_); }

   private:
    std::unique_ptr<fns::kernel::Platform> inner_;
    std::function<void(std::vector<std::string>)> handler_;
};

// 关闭拦截验证窗口：记录 Runtime 挂上的拦截回调，供测试模拟用户原生关闭。
class CloseGuardWindow final : public fns::kernel::Window {
   public:
    CloseGuardWindow() { open_ = true; }

    void show() override { open_ = true; }
    void hide() override {}
    void close() override { open_ = false; }
    bool is_open() const override { return open_; }
    void set_title(std::string_view title) override { title_ = std::string(title); }
    void set_close_request_handler(std::function<void()> handler) override {
        handler_ = std::move(handler);
    }

    void user_close() {
        if (handler_) {
            handler_();
        }
    }
    bool has_handler() const { return static_cast<bool>(handler_); }
    const std::string& title() const { return title_; }

   private:
    std::function<void()> handler_;
    std::string title_;
    bool open_ = false;
};

// 承载关闭拦截窗口的假平台：窗口自建，其余能力委托给 null 平台。
class CloseGuardPlatform final : public fns::kernel::Platform {
   public:
    explicit CloseGuardPlatform(std::unique_ptr<fns::kernel::Platform> inner)
        : inner_(std::move(inner)) {}

    fns::kernel::PlatformInfo info() const override { return inner_->info(); }
    fns::kernel::Result<std::unique_ptr<fns::kernel::Window>> create_window(
        const fns::kernel::WindowOptions& options) override {
        auto window = std::make_unique<CloseGuardWindow>();
        window->set_title(options.title);
        return std::unique_ptr<fns::kernel::Window>(std::move(window));
    }
    fns::kernel::Result<std::unique_ptr<fns::kernel::WebView>> create_webview(
        fns::kernel::Window& window) override {
        return inner_->create_webview(window);
    }
    int run() override { return inner_->run(); }
    void quit() override { ++quit_calls_; }
    void post(std::function<void()> task) override { inner_->post(std::move(task)); }
    void set_quit_request_handler(std::function<bool()> handler) override {
        quit_handler_ = std::move(handler);
    }

    // 模拟用户 Cmd+Q / 菜单退出：平台把悬置意图交给 Runtime。
    bool user_quit() { return quit_handler_ ? quit_handler_() : false; }
    bool has_quit_handler() const { return static_cast<bool>(quit_handler_); }
    int quit_calls() const { return quit_calls_; }

   private:
    std::unique_ptr<fns::kernel::Platform> inner_;
    std::function<bool()> quit_handler_;
    int quit_calls_ = 0;
};

}  // namespace runtime_test
