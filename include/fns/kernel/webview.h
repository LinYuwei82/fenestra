#pragma once

#include <functional>
#include <string>
#include <string_view>
#include <vector>

#include "fns/kernel/accessibility.h"
#include "fns/kernel/diagnostic.h"
#include "fns/kernel/menu.h"
#include "fns/kernel/status.h"

namespace fns::kernel {

class AssetProvider;

// 导航完成回调：参数为 true 表示加载成功。
using NavigationCallback = std::function<void(bool)>;

// 前端消息回调：参数为前端 postMessage 的纯文本（IPC 帧的 Base64 编码）。
using MessageCallback = std::function<void(std::string_view)>;

// 渲染进程崩溃回调：后端检测到 WebView 进程异常退出时触发。
using CrashCallback = std::function<void()>;

// 脚本求值结果：value 为 JS 结果的 JSON 文本；undefined/不可序列化时为 "null"。
struct EvalResult {
    bool ok = false;
    std::string value = "null";
    std::string error;
};

using EvalCallback = std::function<void(const EvalResult&)>;

// PDF 导出结果。
struct PdfExportResult {
    bool ok = false;
    std::string error;
};

using PdfExportCallback = std::function<void(const PdfExportResult&)>;

// 文件拖放回调：paths 为被拖文件的绝对路径。
using FileDropCallback = std::function<void(std::vector<std::string>)>;

// WebView 抽象：骨架阶段只描述导航、脚本求值与尺寸同步，不绑定具体引擎。
class WebView {
   public:
    virtual ~WebView() = default;

    // 导航到 URL / 直接载入 HTML；失败时返回 false。
    virtual bool load_url(std::string_view url) = 0;
    virtual bool load_html(std::string_view html) = 0;

    // 在页面上下文执行脚本；求值结果骨架阶段不回传。
    virtual void eval(std::string_view script) = 0;

    // 执行脚本并异步回传结果。脚本按表达式求值；后端支持时会等待返回的 Promise。
    // 后端不支持或 WebView 尚未就绪时返回 false，且不会调用回调。
    virtual bool eval_with_result(std::string_view script, EvalCallback callback) {
        (void)script;
        (void)callback;
        return false;
    }

    // 把当前页面导出为 PDF 到 path，不弹出打印对话框。
    // 返回 false 表示请求无法受理；受理后 callback 恰触发一次（可为空）。
    virtual bool export_pdf(std::string_view path, PdfExportCallback callback = {}) {
        (void)path;
        (void)callback;
        return false;
    }

    // 注册拖放文件回调：用户把文件拖入 WebView 时在 UI 线程触发。
    // 返回 NotSupported 表示后端无法拿到真实文件路径。
    virtual Status set_file_drop_handler(FileDropCallback callback) {
        (void)callback;
        return Status::NotSupported;
    }

    // 执行标准编辑命令，走原生编辑菜单 / WebView 编辑通道。
    virtual Status perform_standard_edit(StandardEditCommand command) {
        (void)command;
        return Status::NotSupported;
    }

    // 打印当前页面：默认触发 window.print()，后端可覆盖为原生打印面板。
    virtual bool print() {
        eval("window.print();");
        return true;
    }

    // 是否允许把外部文件拖入页面；后端未提供该开关时返回 false。
    virtual bool set_file_drop_enabled(bool enabled) {
        (void)enabled;
        return false;
    }

    // 与宿主窗口尺寸同步。
    virtual void resize(int width, int height) = 0;

    // 注册导航完成回调；后注册覆盖先注册的回调。
    virtual void on_navigation_completed(NavigationCallback callback) = 0;

    // 注册前端消息回调；后注册覆盖先注册的回调。
    virtual void on_message(MessageCallback callback) = 0;

    // 注册渲染进程崩溃回调；后端不支持时静默忽略。
    virtual void on_crashed(CrashCallback callback) { (void)callback; }

    // 注册诊断事件 sink：导航拦截 / CSP 违规 / 资源未命中经 Diagnostic::report
    // 转发（JSONL 始终保留）。回调可能由平台回调线程触发，实现方自行切换线程；
    // 后端不支持时静默忽略。
    virtual void on_diagnostic(DiagnosticSink callback) { (void)callback; }

    // 向页面发送纯文本；后端未就绪时静默丢弃。
    virtual void post_text(std::string_view text) = 0;

    // 绑定 app:// 资源提供者；传 nullptr 表示不启用自定义协议拦截。
    // provider 生命周期需长于 WebView，调用方保证其存活。
    virtual void set_asset_provider(const AssetProvider* provider) = 0;

    // 可访问名称：屏幕阅读器朗读的 Web 内容名称；后端无此能力时返回 NotSupported。
    virtual Status set_accessible_name(std::string_view name) {
        (void)name;
        return Status::NotSupported;
    }

    // 把键盘焦点移入 Web 内容（Tab 进入页面）；不支持时返回 NotSupported。
    virtual Status focus_webview() { return Status::NotSupported; }

    // Tab 焦点循环：cycle 为真时限制在页面内首尾循环，为假时使用原生绕出。
    // 不支持的后端返回 NotSupported。
    virtual Status set_tab_cycle(bool cycle) {
        (void)cycle;
        return Status::NotSupported;
    }
};

}  // namespace fns::kernel
