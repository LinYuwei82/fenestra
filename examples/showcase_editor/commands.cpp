// showcase_editor 命令注册（fenestra#11 WP-C）。
// 全部 ExecOn::Main：文档镜像、脏标记、临时放行登记都只在 UI 线程发生
// （同 quit_guard 同步保存回调的线程契约；deliver_topic_to_window 也要求
// UI 线程）。内置 fs.* 命令面由 main.cpp 经 register_fs_commands 注册
// （roots＋对话框临时放行表），这里只补应用自己的文档语义命令。
// e2e 命令仅 --e2e 注册，普通运行不存在该命令面（网关 NotFound，不假装可用）。

#include <string>
#include <string_view>
#include <vector>

#include "app.h"

namespace fns::showcase_editor {

namespace {

using fns::kernel::CommandDescriptor;
using fns::kernel::CommandResult;
using fns::kernel::CommandError;
using fns::kernel::ExecOn;
using fns::kernel::Runtime;
using fns::kernel::Status;

bool add(Runtime& runtime, CommandDescriptor descriptor) {
    return runtime.commands().add(std::move(descriptor));
}

}  // namespace

void register_showcase_commands(Runtime& runtime, EditorState& state, bool e2e_mode) {
    // 页面就绪握手：回 scratch 目录与启动期文档，并补齐「页面监听器尚未注册
    // 时错过的 file.opened」——take_pending_documents 就是冷启动待处理队列的
    // 消费面（Linux/Windows 经 startup_args 命中扩展名清单入队＝CI e2e 档；
    // macOS 的冷启动文档走 odoc 原生链路＝真机档，见 examples/system_showcase）。
    // 演示文档的注入走 document.open：deliver_topic_to_window 的载荷形状与内核
    // file.opened 逐字一致（字符串数组 JSON，instance_runtime.cpp
    // string_list_json 同源语义）。
    add(runtime, CommandDescriptor{
                     .name = "document.boot",
                     .capability = "",
                     .exec_on = ExecOn::Main,
                     .timeout_ms = 5000,
                     .handler = [&state, &runtime](std::string_view) -> CommandResult {
                         std::vector<std::string> startup = runtime.take_pending_documents();
                         for (const std::string& path : startup) {
                             state.note_opened(path);  // 应用侧镜像（页面渲染走 fs.read）
                         }
                         if (!startup.empty()) {
                             runtime.deliver_topic_to_window(0, "file.opened", path_json_array(startup));
                         }
                         return std::string("{\"dir\":\"") + json_escape(state.scratch_dir()) +
                                "\",\"startup\":" + path_json_array(startup) + "}";
                     }});

    // 页面全文镜像：编辑即推（mini 编辑器不设防抖，README 标注）。
    add(runtime, CommandDescriptor{
                     .name = "document.change",
                     .capability = "",
                     .exec_on = ExecOn::Main,
                     .timeout_ms = 5000,
                     .handler = [&state, &runtime](std::string_view payload) -> CommandResult {
                         state.note_change(std::string(payload));
                         runtime.set_window_dirty(0, true);
                         return std::string("{\"ok\":true}");
                     }});

    // 显式保存：与 quit_guard.save 回调同一函数体——headless e2e 验证的就是
    // 原生确认框「保存」按钮最终执行的那段逻辑。
    add(runtime, CommandDescriptor{
                     .name = "document.save",
                     .capability = "",
                     .exec_on = ExecOn::Main,
                     .timeout_ms = 5000,
                     .handler = [&state, &runtime](std::string_view) -> CommandResult {
                         if (!state.save_now()) {
                             return std::unexpected(
                                 CommandError{Status::Failed, "document.save: 写入失败（未打开或 IO 错误）"});
                         }
                         runtime.set_window_dirty(0, false);
                         return state.save_result_json();
                     }});

    // 打开文档（页面显式发起）：payload {"path":"..."}。应用先读入镜像
    // （保存链路需要），再发布 file.opened 让页面走内置 fs.read 渲染正文。
    add(runtime, CommandDescriptor{
                     .name = "document.open",
                     .capability = "",
                     .exec_on = ExecOn::Main,
                     .timeout_ms = 5000,
                     .handler = [&state, &runtime](std::string_view payload) -> CommandResult {
                         const std::string path = parse_string_field(payload, "path");
                         if (path.empty() || !state.note_opened(path)) {
                             return std::unexpected(
                                 CommandError{Status::InvalidArgument, "document.open: 路径为空或不可读"});
                         }
                         runtime.deliver_topic_to_window(0, "file.opened", path_json_array({path}));
                         return std::string("{\"ok\":true,\"path\":\"") + json_escape(path) + "\"}";
                     }});

    // 另存为：目标在 roots 之外——先把它精确登记进进程级临时放行表（等价于
    // 原生对话框确认选中后内核的自动登记，runtime_dialog.cpp:57-62），再把
    // 当前镜像落盘到新路径并切换文档。同一次请求里「放行→写入」的顺序与
    // 对话框链路一致（内核注释保证回调时 scope 已生效）。
    add(runtime, CommandDescriptor{
                     .name = "document.save_as",
                     .capability = "",
                     .exec_on = ExecOn::Main,
                     .timeout_ms = 5000,
                     .handler = [&state, &runtime](std::string_view payload) -> CommandResult {
                         const std::string path = parse_string_field(payload, "path");
                         if (path.empty()) {
                             return std::unexpected(
                                 CommandError{Status::InvalidArgument, "document.save_as: path 为空"});
                         }
                         runtime.fs_temporary_scope()->add(std::filesystem::path(path));
                         if (!state.save_to_new_path(path)) {
                             return std::unexpected(
                                 CommandError{Status::Failed, "document.save_as: 新路径写入失败"});
                         }
                         runtime.set_window_dirty(0, false);
                         return std::string("{\"ok\":true,\"path\":\"") + json_escape(path) + "\"}";
                     }});

    if (!e2e_mode) {
        return;
    }

    // e2e：JS 侧断言结论回传（payload {"verdict":"…","temp":"…"}，temp＝另存为
    // 文件期望内容，供服务端独立回读落盘）；服务端记账后立即收口。
    add(runtime, CommandDescriptor{
                     .name = "app.e2e_finish",
                     .capability = "",
                     .exec_on = ExecOn::Main,
                     .timeout_ms = 5000,
                     .handler = [&state, &runtime](std::string_view payload) -> CommandResult {
                         state.note_verdict(parse_string_field(payload, "verdict"));
                         if (const std::string temp = parse_string_field(payload, "temp"); !temp.empty()) {
                             state.expect_temp(state.current_path(), temp);
                         }
                         state.wake();
                         runtime.quit();
                         return std::string("bye");
                     }});
}

}  // namespace fns::showcase_editor
