// 无边框窗口命令面（#8 WP4）：内置 window.set_drag_regions / window.start_drag /
// window.maximize / window.unmaximize。从 runtime.cpp 拆出以控制单文件行数，
// 模式同 runtime_window_state.cpp；hit-test/payload 纯逻辑在 window_frameless.cpp。
#include <cstddef>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

#include "fns/kernel/command.h"
#include "fns/kernel/runtime.h"
#include "fns/kernel/status.h"
#include "fns/kernel/window.h"
#include "fns/kernel/window_frameless.h"
#include "json_text.h"

namespace fns::kernel {
namespace {

// payload 顶层非负整数成员（{"index":N}）：省略/非法由调用方决定回退。
bool parse_index_member(std::string_view payload, std::string_view key, std::size_t& out) {
    std::string_view field;
    if (!fns::detail::find_member(payload, key, field)) {
        return false;
    }
    std::size_t value = 0;
    if (field.empty()) {
        return false;
    }
    for (const char c : field) {
        if (c < '0' || c > '9') {
            return false;
        }
        value = value * 10 + static_cast<std::size_t>(c - '0');
    }
    out = value;
    return true;
}

// 目标窗解析：显式 index 优先，缺省取调用窗口上下文（WP3 同口径）；
// Runtime::window_at 对越界/已关闭槽位回 nullptr。
Window* command_window(Runtime& app, std::string_view payload, CommandError& error) {
    std::size_t index = current_command_window_index().value_or(0);
    std::size_t explicit_index = 0;
    if (parse_index_member(payload, "index", explicit_index)) {
        index = explicit_index;
    }
    Window* window = app.window_at(index);
    if (window == nullptr) {
        error = CommandError(Status::NotFound, "窗口不存在：index 越界、已关闭或未创建");
    }
    return window;
}

// 后端失败的三要素 detail（发生了什么 + 具体值 + 改哪里）。
std::string frameless_failure_detail(std::string_view command, Status status) {
    const std::string_view reason =
        status == Status::NotSupported
            ? "当前后端不支持该窗口操作"
            : (status == Status::WrongThread ? "命令不在 UI 线程执行" : "后端调用失败");
    return std::string(reason) + "（" + std::string(command) +
           "）。修复：确认平台能力档见 "
           "capability-matrix 无边框行，或改用支持的后端。";
}

}  // namespace

void Runtime::register_frameless_commands() {
    // 拖拽区表整体覆盖（替换语义）。payload＝矩形表 JSON（数组或
    // {"regions":[...]}，见 parse_drag_regions 契约）；非法/超限整体拒绝，
    // 不半应用。Main 亲和：表写入与后端事件流读取同线程。
    CommandDescriptor regions_command;
    regions_command.name = "window.set_drag_regions";
    regions_command.capability = "window.set_drag_regions";
    regions_command.exec_on = ExecOn::Main;
    regions_command.handler = [this](std::string_view payload) -> CommandResult {
        CommandError miss(Status::Failed, "");
        Window* window = command_window(*this, payload, miss);
        if (window == nullptr) {
            return std::unexpected(miss);
        }
        std::vector<Rect> regions;
        if (!parse_drag_regions(payload, regions)) {
            return std::unexpected(CommandError(
                Status::InvalidArgument,
                "payload 需为矩形表：[{\"x\":0,\"y\":0,\"width\":400,\"height\":48},...] 或 "
                "{\"regions\":[...]}，字段均为整数、宽高非负，条数上限 " +
                    std::to_string(kMaxDragRegions) + "。"));
        }
        const Status status = window->set_drag_regions(std::move(regions));
        if (status != Status::Ok) {
            return std::unexpected(
                CommandError(status, frameless_failure_detail("window.set_drag_regions", status)));
        }
        return "true";
    };
    (void)commands_.add(std::move(regions_command));

    // 前端 mousedown 兜底拖拽（裁决 D②）：不等坐标，后端自取当前事件/系统调用。
    CommandDescriptor drag_command;
    drag_command.name = "window.start_drag";
    drag_command.capability = "window.start_drag";
    drag_command.exec_on = ExecOn::Main;
    drag_command.handler = [this](std::string_view payload) -> CommandResult {
        CommandError miss(Status::Failed, "");
        Window* window = command_window(*this, payload, miss);
        if (window == nullptr) {
            return std::unexpected(miss);
        }
        const Status status = window->start_drag();
        if (status != Status::Ok) {
            return std::unexpected(
                CommandError(status, frameless_failure_detail("window.start_drag", status)));
        }
        return "true";
    };
    (void)commands_.add(std::move(drag_command));

    // 最大化/还原（WP4 命令面）：幂等；unmaximize 对未最大化态同样成功。
    CommandDescriptor maximize_command;
    maximize_command.name = "window.maximize";
    maximize_command.capability = "window.maximize";
    maximize_command.exec_on = ExecOn::Main;
    maximize_command.handler = [this](std::string_view payload) -> CommandResult {
        CommandError miss(Status::Failed, "");
        Window* window = command_window(*this, payload, miss);
        if (window == nullptr) {
            return std::unexpected(miss);
        }
        const Status status = window->maximize();
        if (status != Status::Ok) {
            return std::unexpected(
                CommandError(status, frameless_failure_detail("window.maximize", status)));
        }
        return "true";
    };
    (void)commands_.add(std::move(maximize_command));

    CommandDescriptor unmaximize_command;
    unmaximize_command.name = "window.unmaximize";
    unmaximize_command.capability = "window.unmaximize";
    unmaximize_command.exec_on = ExecOn::Main;
    unmaximize_command.handler = [this](std::string_view payload) -> CommandResult {
        CommandError miss(Status::Failed, "");
        Window* window = command_window(*this, payload, miss);
        if (window == nullptr) {
            return std::unexpected(miss);
        }
        const Status status = window->unmaximize();
        if (status != Status::Ok) {
            return std::unexpected(
                CommandError(status, frameless_failure_detail("window.unmaximize", status)));
        }
        return "true";
    };
    (void)commands_.add(std::move(unmaximize_command));
}

}  // namespace fns::kernel
