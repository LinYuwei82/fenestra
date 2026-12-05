// 窗口状态持久化（WP3）：Runtime 装配期恢复、关窗/退出快照与内置
// window.get_state / window.apply_state 命令。从 runtime.cpp 拆出以控制单
// 文件行数，模式同 runtime_hotkey.cpp / runtime_autostart.cpp。
//
// 文件形状（框架私有，应用不解析；裁决 C）：复用 StateStore 原子写＋load
// 容错，键＝"window.<index>"，值＝serialize_window_state 的 JSON 字符串：
//   {"window.0":"{\"x\":120,\"y\":80,\"width\":1280,\"height\":800,
//    \"maximized\":false,\"version\":1}"}
// 损坏容错：version 不符/解析失败/StateStore.load 失败＝整体回落默认
// （一条都不应用）＋ window.state_corrupted 日志，绝不半应用。
#include <cstddef>
#include <filesystem>
#include <string>
#include <string_view>
#include <utility>

#include "fns/kernel/command.h"
#include "fns/kernel/log.h"
#include "fns/kernel/runtime.h"
#include "fns/kernel/state.h"
#include "fns/kernel/status.h"
#include "fns/kernel/system.h"
#include "fns/kernel/window_state.h"
#include "json_text.h"

namespace fns::kernel {
namespace {

constexpr std::string_view kWindowKeyPrefix = "window.";

// payload 顶层整数成员（{"index":N}）：省略/非法由调用方决定回退。
bool parse_size_member(std::string_view payload, std::string_view key, std::size_t& out) {
    std::string_view field;
    if (!fns::detail::find_member(payload, key, field)) {
        return false;
    }
    std::size_t value = 0;
    std::size_t cursor = 0;
    if (cursor >= field.size()) {
        return false;
    }
    for (; cursor < field.size(); ++cursor) {
        const char c = field[cursor];
        if (c < '0' || c > '9') {
            return false;
        }
        value = value * 10 + static_cast<std::size_t>(c - '0');
    }
    out = value;
    return true;
}

std::string restored_event_payload(std::size_t index, bool clamped) {
    return "{\"index\":" + std::to_string(static_cast<long long>(index)) +
           ",\"clamped\":" + (clamped ? "true" : "false") + "}";
}

}  // namespace

void Runtime::register_window_state_commands() {
    // 读几何：payload {"index":N} 可省（缺省取调用窗口上下文）。Main 亲和＋
    // 只读：几何读取要求平台 UI 线程（三后端原生查询线程约束），可同步直调。
    // capability 与命令同名，默认拒绝、应用显式 allow。
    CommandDescriptor get_command;
    get_command.name = "window.get_state";
    get_command.capability = "window.get_state";
    get_command.exec_on = ExecOn::Main;
    get_command.sync_ok = true;
    get_command.handler = [this](std::string_view payload) -> CommandResult {
        std::size_t index = current_command_window_index().value_or(0);
        std::size_t explicit_index = 0;
        if (parse_size_member(payload, "index", explicit_index)) {
            index = explicit_index;
        }
        if (index >= windows_.size() || windows_[index].closed ||
            windows_[index].window == nullptr) {
            return std::unexpected(
                CommandError(Status::NotFound, "窗口不存在：index 越界、已关闭或未创建"));
        }
        return serialize_window_state(windows_[index].window->get_state());
    };
    (void)commands_.add(std::move(get_command));

    // 应用状态：payload＝WindowState JSON（x/y/width/height/maximized/version）；
    // 目标窗缺省为调用上下文，可用 "index" 显式指定。Window::apply_state 入口
    // 先 clamp（多屏 work area 可抓条判据）再 Move/Resize。回 {"applied":..,
    // "clamped":..}。非法 payload / version 不符回 InvalidArgument（不静默吞）。
    CommandDescriptor apply_command;
    apply_command.name = "window.apply_state";
    apply_command.capability = "window.apply_state";
    apply_command.exec_on = ExecOn::Main;
    apply_command.handler = [this](std::string_view payload) -> CommandResult {
        WindowState state;
        if (!parse_window_state(payload, state)) {
            return std::unexpected(
                CommandError(Status::InvalidArgument,
                             "payload 需为完整 WindowState JSON（version=" +
                                 std::to_string(kWindowStateVersion) +
                                 "），例如 "
                                 "{\"x\":120,\"y\":80,\"width\":1280,\"height\":800,"
                                 "\"maximized\":false,\"version\":1}；宽高为客户区物理像素。"));
        }
        std::size_t index = current_command_window_index().value_or(0);
        std::size_t explicit_index = 0;
        if (parse_size_member(payload, "index", explicit_index)) {
            index = explicit_index;
        }
        if (index >= windows_.size() || windows_[index].closed ||
            windows_[index].window == nullptr) {
            return std::unexpected(
                CommandError(Status::NotFound, "窗口不存在：index 越界、已关闭或未创建"));
        }
        const WindowStateApplyResult result = windows_[index].window->apply_state(state);
        return std::string("{\"applied\":") + (result.applied ? "true" : "false") +
               ",\"clamped\":" + (result.clamped ? "true" : "false") + "}";
    };
    (void)commands_.add(std::move(apply_command));
}

void Runtime::load_window_state_snapshot() {
    window_state_restore_.clear();
    if (config_.window_state_file.empty()) {
        return;  // 空路径＝关闭该特性（裁决 C：路径由应用给）。
    }
    StateStore store(config_.window_state_file);
    std::error_code ec;
    const bool file_exists = std::filesystem::exists(config_.window_state_file, ec);
    if (!file_exists) {
        return;  // 首启无文件：静默，不算损坏。
    }
    std::map<std::size_t, WindowState> parsed;
    if (!store.load()) {
        log_warn("window.state_corrupted",
                 "\"reason\":\"store_load_failed\",\"file\":\"" +
                     fns::detail::escape_string(config_.window_state_file.string()) + "\"");
        return;  // 整体回落：一条都不应用。
    }
    // StateStore 只支持按 key 取值的接口：index 从 0 起连续探测到首个缺失。
    // 快照写入方（persist_window_state_snapshot）按槽位序写连续 index，且
    // 槽位 vector 只追加不删除，探测法与写入序一致。
    for (std::size_t index = 0;; ++index) {
        const auto value = store.get(std::string(kWindowKeyPrefix) + std::to_string(index));
        if (!value.has_value()) {
            break;
        }
        WindowState state;
        if (!parse_window_state(*value, state)) {
            log_warn("window.state_corrupted",
                     "\"reason\":\"entry_invalid\",\"index\":" +
                         std::to_string(static_cast<long long>(index)) + ",\"file\":\"" +
                         fns::detail::escape_string(config_.window_state_file.string()) + "\"");
            window_state_restore_.clear();
            return;  // 任一记录损坏＝整体回落，绝不半应用。
        }
        parsed[index] = state;
    }
    window_state_restore_ = std::move(parsed);
}

// 装配期恢复（initialize 内、UI 线程）：restore_on_start 关闭或无记录即无
// 操作。apply 走 Window::apply_state（先 clamp 再后端 Move/Resize），成功时
// 发布 window.state_restored——此刻页面尚未加载（装配早于前端就绪），事件
// 只达 EventBus/既有桥，如实不回补。
void Runtime::restore_window_state(std::size_t index) {
    if (config_.window_state_file.empty() || !config_.restore_on_start) {
        return;
    }
    const auto it = window_state_restore_.find(index);
    if (it == window_state_restore_.end()) {
        return;
    }
    if (index >= windows_.size() || windows_[index].window == nullptr) {
        return;
    }
    const WindowStateApplyResult result = windows_[index].window->apply_state(it->second);
    if (!result.applied) {
        // 后端不支持几何应用（无头/占位后端）：如实跳过，不发恢复事件。
        return;
    }
    const std::string payload = restored_event_payload(index, result.clamped);
    log_info("window.state_restored", payload.substr(1, payload.size() - 2));
    deliver_topic_to_window(index, "window.state_restored", payload);
}

void Runtime::record_window_state(std::size_t index) {
    if (config_.window_state_file.empty()) {
        return;
    }
    if (index >= windows_.size() || windows_[index].window == nullptr || windows_[index].closed) {
        return;
    }
    const WindowState state = windows_[index].window->get_state();
    if (state.width <= 0 || state.height <= 0) {
        return;  // 读不到有效几何（后端异常态）：不写脏记录。
    }
    window_state_closed_[index] = state;
    persist_window_state_snapshot();
}

// 快照写盘（WP3）：全量重写（StateStore 原子替换），未关窗读当前几何、已
// 关窗用关窗瞬间记录；两者皆无的槽位跳过（不写占位值，恢复侧按 index 探测）。
void Runtime::persist_window_state_snapshot() {
    if (config_.window_state_file.empty() || platform_ == nullptr) {
        return;
    }
    // 几何读写收口 UI 线程（后端原生查询线程约束；命令/装配路径天然满足）。
    if (!platform_->running_on_ui_thread()) {
        log_warn("window.state_persist_skipped", "\"reason\":\"wrong_thread\"");
        return;
    }
    StateStore store(config_.window_state_file);
    bool any = false;
    std::size_t entries = 0;
    for (std::size_t index = 0; index < windows_.size(); ++index) {
        const auto recorded = window_state_closed_.find(index);
        if (recorded != window_state_closed_.end()) {
            store.set(std::string(kWindowKeyPrefix) + std::to_string(index),
                      serialize_window_state(recorded->second));
            any = true;
            ++entries;
            continue;
        }
        const WindowSlot& slot = windows_[index];
        if (slot.closed || slot.window == nullptr) {
            continue;
        }
        const WindowState state = slot.window->get_state();
        if (state.width <= 0 || state.height <= 0) {
            continue;
        }
        store.set(std::string(kWindowKeyPrefix) + std::to_string(index),
                  serialize_window_state(state));
        any = true;
        ++entries;
    }
    if (!any) {
        return;  // 一条都读不到：保留旧文件，不整体清空。
    }
    if (!store.save()) {
        log_warn(
            "window.state_save_failed",
            "\"file\":\"" + fns::detail::escape_string(config_.window_state_file.string()) + "\"");
        return;
    }
    log_info("window.state_saved",
             "\"windows\":" + std::to_string(static_cast<long long>(entries)));
}

}  // namespace fns::kernel
