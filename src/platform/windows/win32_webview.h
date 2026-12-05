#pragma once

#define WIN32_LEAN_AND_MEAN
#define NOMINMAX
// 统一走宽字符 Win32 API，避免 IDC_ARROW 等资源宏落到窄字符版本。
#ifndef UNICODE
#define UNICODE
#endif
#ifndef _UNICODE
#define _UNICODE
#endif
#include <windows.h>
// objbase.h 定义 WebView2.h 依赖的 interface 宏；LEAN_AND_MEAN 的 windows.h
// 不带 ole2/objbase，缺它则 WebView2.h 全量 C2146（H255 狗粮实测）。
#include <objbase.h>

// clang-format off：WebView2.h 依赖 objbase.h 先行，不能按字母序提前。
#include <WebView2.h>
// clang-format on
#include <wrl/client.h>

#include <atomic>
#include <cstdint>
#include <memory>
#include <string>
#include <string_view>
#include <unordered_map>
#include <vector>

#include "../webview_accessibility.h"
#include "fns/kernel/asset.h"
#include "fns/kernel/platform.h"
#include "webview2_file_drop.h"

namespace fns::kernel::detail {

// 真实 WebView2 后端：环境为进程级共享，控制器异步创建，就绪前的导航先缓存。
// 拖放、PDF、求值回传与标准编辑按能力分布在不同翻译单元中实现。
class Win32WebView final : public WebViewAccessibilityBase {
   public:
    // transparent＝宿主已开分层通道（WP4）：控制器背景改透明，页面未绘区
    // 透出桌面；false 保持默认不透明画刷，行为与今日逐字节一致。
    explicit Win32WebView(HWND hwnd, bool transparent = false);
    ~Win32WebView() override;

    bool load_url(std::string_view url) override;
    bool load_html(std::string_view html) override;

    void eval(std::string_view script) override;

    bool eval_with_result(std::string_view script, EvalCallback callback) override;

    bool export_pdf(std::string_view path, PdfExportCallback callback) override;

    // 原生打印面板：WebView2 的 ShowPrintUI；旧运行时回退到基类 window.print()。
    bool print() override;

    Status perform_standard_edit(StandardEditCommand command) override;

    void resize(int width, int height) override;

    void on_navigation_completed(NavigationCallback callback) override;

    void on_message(MessageCallback callback) override;

    void on_crashed(CrashCallback callback) override;

    void on_diagnostic(DiagnosticSink callback) override;

    // 供平台层模拟渲染进程崩溃（诊断/测试），回调在 WebView 之外调用。
    CrashCallback crash_callback() const { return crash_cb_; }

    void post_text(std::string_view text) override;

    void set_asset_provider(const AssetProvider* provider) override;

    bool set_file_drop_enabled(bool enabled) override;

    Status set_file_drop_handler(FileDropCallback callback) override;

    // 测试钩子：用合成 CF_HDROP 驱动已注册的 IDropTarget，走生产 Drop 路径。
    bool simulate_file_drop(const std::vector<std::string>& paths);

   protected:
    Status focus_webview_impl() override;

   private:
    // 退出“接管拖放”模式：撤销 OLE target 并恢复 WebView2 原生拖放。
    void disable_file_drop();

    // 先发给页面（JSON 消息），再交给 C++ 回调；两者使用同一份真实路径。
    void on_files_dropped(std::vector<std::string> paths);

    // 生成带唯一 id 的求值脚本：同步值直接回传，Promise 兑现后回传。
    static std::string build_eval_script(std::string_view script, std::uint64_t id);

    // fnsEval:<id>:ok:<json> / fnsEval:<id>:err:<message>
    bool handle_eval_message(std::string_view text);

    // 销毁顺序必须是先摘事件、再关控制器、最后释放接口：
    // 事件处理器与 WebResource 过滤器若不摘除，会延长 WebView2 对象存活并泄漏句柄。
    void teardown();

    // 控制器就绪：绑定 CoreWebView2、同步尺寸与可见性、挂接导航完成事件。
    void attach(ICoreWebView2Controller* controller);

    // 就绪后补齐就绪前的导航请求。
    void apply_pending();

    bool navigate_html(std::string_view html);

    bool navigate_url(std::string_view url);

    void notify_navigation(bool success);

    void notify_crash();

    HWND hwnd_ = nullptr;
    bool transparent_ = false;
    bool ready_ = false;
    // 异步创建回调的存活标记：析构后回调只做清理，不再触碰对象成员。
    struct Lifetime {
        std::atomic<bool> alive{true};
    };
    std::shared_ptr<Lifetime> life_ = std::make_shared<Lifetime>();
    std::string pending_html_;
    std::string pending_url_;
    NavigationCallback nav_cb_;
    MessageCallback message_cb_;
    // attach 时绑定到消息通道的稳定入口：先分流 eval 回传，再交给 IPC。
    MessageCallback inbound_cb_;
    CrashCallback crash_cb_;
    DiagnosticSink diagnostic_cb_;
    FileDropCallback drop_cb_;
    Microsoft::WRL::ComPtr<win32_detail::FileDropTarget> drop_target_;
    // 实际注册 IDropTarget 的窗口：优先 WebView2 子窗口，失败才退回父窗口。
    HWND drop_hwnd_ = nullptr;
    bool drop_registered_ = false;
    bool ole_initialized_ = false;
    bool external_drop_disabled_ = false;
    std::unordered_map<std::uint64_t, EvalCallback> eval_waiters_;
    std::uint64_t next_eval_id_ = 1;
    const AssetProvider* assets_ = nullptr;
    // 主文档回退到 404 页时记录 URI，供 NavigationCompleted 修正成功状态。
    std::string document_404_uri_;
    EventRegistrationToken navigation_token_{};
    EventRegistrationToken navigation_starting_token_{};
    EventRegistrationToken new_window_token_{};
    EventRegistrationToken message_token_{};
    EventRegistrationToken process_failed_token_{};
    EventRegistrationToken asset_token_{};
    // 环境由 EnvironmentHost 共享持有，此处只保留一份引用用于构造响应与拦截器。
    Microsoft::WRL::ComPtr<ICoreWebView2Environment> environment_;
    Microsoft::WRL::ComPtr<ICoreWebView2Controller> controller_;
    Microsoft::WRL::ComPtr<ICoreWebView2> webview_;
};

}  // namespace fns::kernel::detail
