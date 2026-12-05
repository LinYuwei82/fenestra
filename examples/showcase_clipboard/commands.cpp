// showcase_clipboard 命令注册（fenestra#11 WP-B）。
// 全部 ExecOn::Main：历史状态与剪贴板读写只在 UI 线程发生（同 app.h 线程纪律）。
// e2e 命令仅 --e2e 注册，普通运行不存在该命令面（网关 NotFound，不假装可用）。

#include <string>
#include <string_view>

#include "app.h"

namespace fns::showcase_clipboard {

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

void register_showcase_commands(Runtime& runtime, AppState& state, bool e2e_mode) {
    // 查询历史：{"entries":[{"index","text","time"},…]}
    add(runtime, CommandDescriptor{
                     .name = "clipboard.list",
                     .capability = "",
                     .exec_on = ExecOn::Main,
                     .timeout_ms = 5000,
                     .handler = [&state](std::string_view) -> CommandResult {
                         return state.entries_json();
                     }});

    // 清空历史（含落盘键）。当前剪贴板内容同步设为新基线：否则清掉的那条
    // 会被下一轮轮询原样捕获回来（清空＝「不要这条」的用户语义）。
    add(runtime, CommandDescriptor{
                     .name = "clipboard.clear",
                     .capability = "",
                     .exec_on = ExecOn::Main,
                     .timeout_ms = 5000,
                     .handler = [&state, &runtime](std::string_view) -> CommandResult {
                         state.clear();
                         if (const auto cur = runtime.clipboard_text()) {
                             state.set_baseline(*cur);
                         }
                         return std::string("{\"ok\":true}");
                     }});

    // 把历史第 index 条写回剪贴板（真实历史类应用的「复用」动作）。
    add(runtime, CommandDescriptor{
                     .name = "clipboard.copy",
                     .capability = "",
                     .exec_on = ExecOn::Main,
                     .timeout_ms = 5000,
                     .handler = [&state, &runtime](std::string_view payload) -> CommandResult {
                         const int index = parse_index_field(payload);
                         if (index < 0 || static_cast<std::size_t>(index) >= state.entries().size()) {
                             return std::unexpected(CommandError{Status::InvalidArgument, "clipboard.copy: index 越界"});
                         }
                         const std::string text = state.entries()[static_cast<std::size_t>(index)].text;
                         if (!runtime.set_clipboard_text(text)) {
                             return std::unexpected(CommandError{Status::NotSupported, "clipboard.copy: 平台写入失败"});
                         }
                         return std::string("{\"ok\":true}");
                     }});

    if (!e2e_mode) {
        return;
    }

    // e2e：把 payload 原样写入剪贴板，制造一次确定的「变更」。
    add(runtime, CommandDescriptor{
                     .name = "app.e2e_seed",
                     .capability = "",
                     .exec_on = ExecOn::Main,
                     .timeout_ms = 5000,
                     .handler = [&state, &runtime](std::string_view payload) -> CommandResult {
                         const std::string value(payload);
                         if (!runtime.set_clipboard_text(value)) {
                             return std::unexpected(CommandError{Status::NotSupported, "app.e2e_seed: 平台写入失败"});
                         }
                         state.expect_seed(value);
                         return std::string("seeded");
                     }});

    // e2e：JS 侧断言结论回传；服务端记账后立即收口。
    add(runtime, CommandDescriptor{
                     .name = "app.e2e_finish",
                     .capability = "",
                     .exec_on = ExecOn::Main,
                     .timeout_ms = 5000,
                     .handler = [&state, &runtime](std::string_view payload) -> CommandResult {
                         state.note_verdict(std::string(payload));
                         runtime.quit();
                         return std::string("bye");
                     }});
}

}  // namespace fns::showcase_clipboard
