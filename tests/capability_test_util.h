#pragma once

#include <functional>
#include <memory>
#include <optional>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

#include "fns/kernel/platform.h"
#include "fns/kernel/runtime.h"

namespace fns_test {

using fns::kernel::Menu;
using fns::kernel::MessageCallback;
using fns::kernel::NavigationCallback;
using fns::kernel::PlatformInfo;
using fns::kernel::Result;
using fns::kernel::WebView;
using fns::kernel::Window;
using fns::kernel::WindowOptions;

class RecordingWindow final : public fns::kernel::Window {
   public:
    void show() override { open_ = true; }
    void hide() override { open_ = false; }
    void close() override { open_ = false; }
    bool is_open() const override { return open_; }
    void set_title(std::string_view value) override { title = std::string(value); }
    void focus() override { ++focus_count; }

    int focus_count = 0;
    std::string title;

   private:
    bool open_ = false;
};

// 记录调用的假 WebView：测试 Runtime → WebView 的转发与新能力回调。
class RecordingWebView final : public fns::kernel::WebView {
   public:
    bool load_url(std::string_view) override { return true; }
    bool load_html(std::string_view) override { return true; }
    void eval(std::string_view script) override { last_eval = std::string(script); }
    void resize(int, int) override {}
    void on_navigation_completed(NavigationCallback callback) override {
        nav_cb_ = std::move(callback);
    }
    void on_message(MessageCallback callback) override { message_cb_ = std::move(callback); }
    void post_text(std::string_view) override {}
    void set_asset_provider(const fns::kernel::AssetProvider*) override {}

    bool eval_with_result(std::string_view script, fns::kernel::EvalCallback callback) override {
        eval_script = std::string(script);
        eval_callback = std::move(callback);
        return eval_supported;
    }

    bool export_pdf(std::string_view path, fns::kernel::PdfExportCallback callback) override {
        pdf_path = std::string(path);
        pdf_callback = std::move(callback);
        return pdf_supported;
    }

    fns::kernel::Status set_file_drop_handler(fns::kernel::FileDropCallback callback) override {
        drop_callback = std::move(callback);
        return drop_supported ? fns::kernel::Status::Ok : fns::kernel::Status::NotSupported;
    }

    fns::kernel::Status perform_standard_edit(fns::kernel::StandardEditCommand command) override {
        standard_edits.push_back(command);
        return standard_supported ? fns::kernel::Status::Ok : fns::kernel::Status::NotSupported;
    }

    bool eval_supported = true;
    bool pdf_supported = true;
    bool drop_supported = true;
    bool standard_supported = true;

    std::string last_eval;
    std::string eval_script;
    fns::kernel::EvalCallback eval_callback;
    std::string pdf_path;
    fns::kernel::PdfExportCallback pdf_callback;
    fns::kernel::FileDropCallback drop_callback;
    std::vector<fns::kernel::StandardEditCommand> standard_edits;

   private:
    NavigationCallback nav_cb_;
    MessageCallback message_cb_;
};

class RecordingPlatform final : public fns::kernel::Platform {
   public:
    PlatformInfo info() const override { return {platform_name, "none", true}; }

    Result<std::unique_ptr<Window>> create_window(const WindowOptions&) override {
        ++window_creations;
        auto window = std::make_unique<RecordingWindow>();
        last_window = window.get();
        windows.push_back(window.get());
        return window;
    }

    Result<std::unique_ptr<WebView>> create_webview(Window&) override {
        auto view = std::make_unique<RecordingWebView>();
        webview = view.get();
        return view;
    }

    int run() override { return 0; }
    void quit() override { ++quit_calls; }
    void post(std::function<void()> task) override {
        if (task) {
            task();
        }
    }

    // 退出拦截：记录 handler 与框架级默认流程的调用。
    void set_quit_request_handler(std::function<bool()> handler) override {
        quit_handler = std::move(handler);
    }
    bool quit_guard_supported() const override { return quit_guard_supported_flag; }
    void set_session_end_handler(fns::kernel::SessionEndHandler handler) override {
        session_end_handler = std::move(handler);
    }
    bool session_end_query_supported() const override { return true; }
    void request_app_terminate() override { ++terminate_requests; }
    bool confirm_dialog(Window&, const fns::kernel::ConfirmDialogOptions& options) override {
        ++confirm_calls;
        last_confirm = options;
        return confirm_result;
    }
    fns::kernel::ConfirmDialogChoice confirm_save_dialog(
        Window&, const fns::kernel::ConfirmDialogOptions& options) override {
        ++save_confirm_calls;
        last_save_confirm = options;
        return save_confirm_result;
    }

    bool clipboard_set_text(std::string_view text) override {
        last_text = std::string(text);
        return clipboard_supported;
    }
    std::optional<std::string> clipboard_get_text() const override {
        if (!clipboard_supported) {
            return std::nullopt;
        }
        return last_text;
    }
    bool clipboard_set_html(std::string_view html, std::string_view plain_text) override {
        last_html = std::string(html);
        last_html_text = std::string(plain_text);
        return clipboard_supported;
    }
    std::optional<std::string> clipboard_get_html() const override {
        return clipboard_supported ? std::optional<std::string>(last_html) : std::nullopt;
    }
    bool clipboard_set_image_png(std::string_view png_bytes) override {
        last_png = std::string(png_bytes);
        return clipboard_supported;
    }
    std::optional<std::string> clipboard_get_image_png() const override {
        return clipboard_supported ? std::optional<std::string>(last_png) : std::nullopt;
    }

    bool set_menu_bar(Window&, const Menu& menu,
                      std::function<void(std::string_view)> command) override {
        menu_bar = menu;
        menu_callback = std::move(command);
        ++menu_installs;
        return true;
    }

    std::string platform_name = "recording";
    RecordingWebView* webview = nullptr;
    RecordingWindow* last_window = nullptr;
    std::vector<RecordingWindow*> windows;
    bool clipboard_supported = true;
    int window_creations = 0;
    int menu_installs = 0;
    std::function<bool()> quit_handler;
    fns::kernel::SessionEndHandler session_end_handler;
    bool quit_guard_supported_flag = true;
    bool confirm_result = true;
    int confirm_calls = 0;
    fns::kernel::ConfirmDialogOptions last_confirm;
    fns::kernel::ConfirmDialogChoice save_confirm_result =
        fns::kernel::ConfirmDialogChoice::Discard;
    int save_confirm_calls = 0;
    fns::kernel::ConfirmDialogOptions last_save_confirm;
    int terminate_requests = 0;
    int quit_calls = 0;
    std::string last_text;
    std::string last_html;
    std::string last_html_text;
    std::string last_png;
    fns::kernel::Menu menu_bar;
    std::function<void(std::string_view)> menu_callback;
};

}  // namespace fns_test
