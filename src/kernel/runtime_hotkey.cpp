// 全局快捷键（#8 WP1）：Runtime 注册表、命中派发收口（裁决点 A②）与内置
// hotkey.register / hotkey.unregister / hotkey.list 命令。从 runtime.cpp 拆出
// 以控制单文件行数，模式同 runtime_window.cpp / runtime_about.cpp。
#include <algorithm>
#include <cstddef>
#include <memory>
#include <string>
#include <utility>
#include <vector>

#include "fns/kernel/hotkey.h"
#include "fns/kernel/log.h"
#include "fns/kernel/runtime.h"
#include "fns/kernel/status.h"
#include "json_text.h"

namespace fns::kernel {
namespace {

// payload 顶层字符串字段提取（{"id":".."} / {"combo":".."}），同 runtime_about。
bool parse_string_member(std::string_view payload, std::string_view key, std::string& out) {
    std::string_view field;
    if (!fns::detail::find_member(payload, key, field)) {
        return false;
    }
    std::size_t pos = 0;
    return fns::detail::parse_string(field, pos, out);
}

std::string hotkey_event_payload(const std::string& id, const std::string& combo) {
    return "{\"id\":\"" + fns::detail::escape_string(id) + "\",\"combo\":\"" +
           fns::detail::escape_string(combo) + "\"}";
}

// 日志 fields 段（log_message 自带花括号，此处给裸键值对）。
std::string hotkey_log_fields(const std::string& id, const std::string& combo) {
    return "\"id\":\"" + fns::detail::escape_string(id) + "\",\"combo\":\"" +
           fns::detail::escape_string(combo) + "\"";
}

// 后端注册失败的三要素 detail（发生了什么 + 具体值 + 改哪里）。
std::string backend_failure_detail(std::string_view backend, Status status,
                                   const std::string& combo) {
    const std::string name(backend);
    switch (status) {
        case Status::Conflict:
            return "combo '" + combo +
                   "' 已被系统或其他应用抢占（后端注册冲突）。建议：更换 combo"
                   "（如加 Shift/Super 修饰键），或到占用方释放该组合后重试。";
        case Status::Forbidden:
            return "平台拒绝注册 '" + combo +
                   "'：需要系统权限授予（macOS 全局按键监听依赖辅助功能/输入监控权限，"
                   "后端不会假成功）。修复：系统设置 → 隐私与安全性 → 辅助功能，勾选本"
                   "应用后重试。";
        case Status::NotSupported:
            return "后端 '" + name +
                   "' 不支持全局快捷键。修复：确认桌面会话类型"
                   "（Wayland 不支持，X11/Windows/macOS 支持）。";
        default:
            return "后端 '" + name + "' 注册 '" + combo + "' 失败（" +
                   std::string(status_name(status)) +
                   "）。建议：更换组合后重试（部分组合被系统保留，如 Ctrl+Alt+F1..F6 "
                   "在 Linux 上用于虚拟终端切换）。";
    }
}

}  // namespace

void Runtime::register_hotkey_commands() {
    // 注册：payload {"id":"..","combo":"Ctrl+Alt+M"}。Main 亲和：热键表与
    // 平台注册都收口在 UI 线程；capability 与命令同名，默认拒绝、应用显式 allow。
    CommandDescriptor register_command;
    register_command.name = "hotkey.register";
    register_command.capability = "hotkey.register";
    register_command.exec_on = ExecOn::Main;
    register_command.handler = [this](std::string_view payload) -> CommandResult {
        std::string id;
        std::string combo;
        if (!parse_string_member(payload, "id", id) ||
            !parse_string_member(payload, "combo", combo)) {
            return std::unexpected(CommandError(Status::InvalidArgument,
                                                "payload 需要字符串字段 \"id\" 与 \"combo\"，例如 "
                                                "{\"id\":\"show_main\",\"combo\":\"Ctrl+Alt+M\"}"));
        }
        if (auto guarded = register_hotkey_guarded(id, combo, {}); !guarded.has_value()) {
            return std::unexpected(guarded.error());
        }
        return "true";
    };
    (void)commands_.add(std::move(register_command));

    // 注销：payload {"id":".."}；未注册的 id 回 "false"（幂等，不报错）。
    CommandDescriptor unregister_command;
    unregister_command.name = "hotkey.unregister";
    unregister_command.capability = "hotkey.unregister";
    unregister_command.exec_on = ExecOn::Main;
    unregister_command.handler = [this](std::string_view payload) -> CommandResult {
        std::string id;
        if (!parse_string_member(payload, "id", id)) {
            return std::unexpected(
                CommandError(Status::InvalidArgument,
                             "payload 需要字符串字段 \"id\"，例如 {\"id\":\"show_main\"}"));
        }
        return unregister_hotkey(id) ? "true" : "false";
    };
    (void)commands_.add(std::move(unregister_command));

    // 快照：返回 [{"id":"..","combo":".."}]（combo 为规范化文本）；只读可同步直调。
    CommandDescriptor list_command;
    list_command.name = "hotkey.list";
    list_command.capability = "hotkey.list";
    list_command.exec_on = ExecOn::Main;
    list_command.sync_ok = true;
    list_command.handler = [this](std::string_view) -> CommandResult {
        std::string out = "[";
        for (const auto& entry : hotkeys_) {
            if (out.size() > 1) {
                out += ",";
            }
            out += hotkey_event_payload(entry.id, entry.combo);
        }
        out += "]";
        return out;
    };
    (void)commands_.add(std::move(list_command));
}

bool Runtime::hotkey_supported() const noexcept {
    return platform_ != nullptr && platform_->hotkey_supported();
}

Status Runtime::register_hotkey(std::string_view id, std::string_view combo,
                                std::function<void()> on_hit) {
    auto guarded = register_hotkey_guarded(id, combo, std::move(on_hit));
    return guarded.has_value() ? Status::Ok : guarded.error().code;
}

bool Runtime::unregister_hotkey(std::string_view id) {
    const auto it = std::find_if(hotkeys_.begin(), hotkeys_.end(),
                                 [&](const HotkeyEntry& entry) { return entry.id == id; });
    if (it == hotkeys_.end()) {
        return false;  // 幂等：未注册即无操作，不报错也不触平台。
    }
    hotkeys_.erase(it);
    if (platform_ != nullptr) {
        (void)platform_->unregister_hotkey(id);
    }
    log_info("hotkey.unregistered",
             "\"id\":\"" + fns::detail::escape_string(std::string(id)) + "\"");
    return true;
}

std::vector<std::pair<std::string, std::string>> Runtime::hotkeys() const {
    std::vector<std::pair<std::string, std::string>> snapshot;
    snapshot.reserve(hotkeys_.size());
    for (const auto& entry : hotkeys_) {
        snapshot.emplace_back(entry.id, entry.combo);
    }
    return snapshot;
}

std::expected<void, CommandError> Runtime::register_hotkey_guarded(std::string_view id,
                                                                   std::string_view combo,
                                                                   std::function<void()> on_hit) {
    if (platform_ == nullptr) {
        return std::unexpected(
            CommandError(Status::Failed, "Runtime 未装配平台后端，无法注册全局热键"));
    }
    // 热键表只在 UI 线程读写；内置命令已由 exec_on=Main 收口，C++ 直调方
    // 若在其它线程（如 Worker 命令）须先自行 platform().post。
    if (!platform_->running_on_ui_thread()) {
        return std::unexpected(
            CommandError(Status::WrongThread,
                         "register_hotkey 须在平台 UI 线程调用；Worker 命令请改经 "
                         "platform().post 转投，或把命令标注 exec_on=Main（thread = \"main\"）。"));
    }
    if (id.empty()) {
        return std::unexpected(
            CommandError(Status::InvalidArgument,
                         "id 不能为空：热键以稳定字符串 id 定位，供 hotkey.unregister 注销与 "
                         "hotkey.pressed 事件匹配。"));
    }
    const auto parsed = parse_hotkey_combo(combo);
    if (!parsed.has_value()) {
        return std::unexpected(
            CommandError(Status::InvalidArgument,
                         "combo '" + std::string(combo) +
                             "' 解析失败。语法：修饰键+主键（如 Ctrl+Alt+M，大小写不敏感，"
                             "允许空格）；修饰键 Ctrl/Alt/Shift/Super（Win/Cmd 为 Super 别名），"
                             "主键为单个字母/数字/F1-F24/Space/Enter/Tab/Esc/Left/Right/Up/Down，"
                             "至少一个修饰键且主键恰好一个。"));
    }
    if (!platform_->hotkey_supported()) {
        return std::unexpected(CommandError(
            Status::NotSupported,
            "当前平台后端 '" + std::string(platform_->info().name) +
                "' 不支持全局快捷键（Wayland 会话无全局抓取机制）。修复：改在 "
                "X11 / Windows / macOS（需辅助功能授权）会话运行，或仅用页面内快捷键。"));
    }
    const std::string normalized = format_hotkey_combo(*parsed);
    for (const auto& entry : hotkeys_) {
        if (entry.id != id && entry.combo == normalized) {
            return std::unexpected(
                CommandError(Status::Conflict,
                             "combo '" + normalized + "' 已被本应用热键 id '" + entry.id +
                                 "' 占用。建议：更换 combo，或先 hotkey.unregister 注销占用者。"));
        }
    }

    // 重复 id＝替换：先卸旧装新。替换注册失败时旧登记不回滚（该 id 已不可用），
    // 调用方拿到失败 Status 后可重新注册。
    const auto self = std::find_if(hotkeys_.begin(), hotkeys_.end(),
                                   [&](const HotkeyEntry& entry) { return entry.id == id; });
    std::string id_key(id);
    if (self != hotkeys_.end()) {
        hotkeys_.erase(self);
        (void)platform_->unregister_hotkey(id_key);
    }

    // 命中派发收口（裁决点 A②）：后端可在任意原生触发现场调用本闭包；闭包
    // 只做存活检查 + platform().post 投递，绝不阻塞回调现场。析构令牌仿
    // window_teardown_alive_：Runtime 析构后在途块直接丢弃。
    std::shared_ptr<std::atomic<bool>> alive = hotkey_alive_;
    Platform* platform = platform_.get();
    std::function<void()> dispatch = [this, alive, platform, id_key] {
        if (!alive->load()) {
            return;
        }
        platform->post([this, alive, id_key] {
            if (!alive->load()) {
                return;
            }
            on_hotkey_hit(id_key);
        });
    };
    const Status status = platform_->register_hotkey(id_key, normalized, std::move(dispatch));
    if (status != Status::Ok) {
        return std::unexpected(CommandError(
            status, backend_failure_detail(platform_->info().name, status, normalized)));
    }
    hotkeys_.push_back(HotkeyEntry{std::move(id_key), normalized, std::move(on_hit)});
    log_info("hotkey.registered", hotkey_log_fields(hotkeys_.back().id, normalized));
    return {};
}

// UI 线程命中收尾：应用回调先于事件（同 window.closed 顺序），两者各恰一次。
void Runtime::on_hotkey_hit(const std::string& id) {
    for (const auto& entry : hotkeys_) {
        if (entry.id != id) {
            continue;
        }
        if (entry.callback) {
            entry.callback();
        }
        const std::string payload = hotkey_event_payload(entry.id, entry.combo);
        deliver_topic("hotkey.pressed", payload);
        log_info("hotkey.pressed", hotkey_log_fields(entry.id, entry.combo));
        return;
    }
}

// 生命周期纪律：Runtime 析构前全量注销（tray_ 先例的显式版），保证后端
// 触发源先于注册表与平台销毁而静默。
void Runtime::unregister_all_hotkeys() {
    std::vector<HotkeyEntry> entries = std::move(hotkeys_);
    hotkeys_.clear();
    if (platform_ == nullptr) {
        return;
    }
    for (const auto& entry : entries) {
        (void)platform_->unregister_hotkey(entry.id);
    }
}

}  // namespace fns::kernel
