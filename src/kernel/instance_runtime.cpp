// 单实例与外部事件：转发监听、统一发布管线（publish_external_event）与事件
// 意图识别（classify_instance_forward）。见 docs/external-events.md（issue #6）。
#include <cstddef>
#include <memory>
#include <optional>
#include <set>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

#include "fns/kernel/file_association.h"
#include "fns/kernel/log.h"
#include "fns/kernel/runtime.h"
#include "fns/kernel/single_instance.h"
#include "fns/kernel/system.h"
#include "json_text.h"

namespace fns::kernel {
namespace {

// 字符串列表（转发命令行 / 打开文档路径）以 JSON 数组发布，便于前端直接消费。
std::string string_list_json(const std::vector<std::string>& args) {
    std::string out = "[";
    for (std::size_t i = 0; i < args.size(); ++i) {
        if (i != 0) {
            out.push_back(',');
        }
        out.push_back('"');
        out += fns::detail::escape_string(args[i]);
        out.push_back('"');
    }
    out.push_back(']');
    return out;
}

// 去掉注册表 / desktop 文件展开命令时可能整体包裹的引号（同 deep_link_from_arguments）。
std::string_view unwrap_quotes(std::string_view text) {
    if (text.size() >= 2 && text.front() == '"' && text.back() == '"') {
        return text.substr(1, text.size() - 2);
    }
    return text;
}

// 路径末段的小写无点扩展名；无点或点在首（隐藏文件）返回空。手工按分隔符切分，
// 不经 std::filesystem 窄字符构造（其在 Windows 走 ANSI 码页，中文路径会损坏，#25）。
std::string path_extension(std::string_view path) {
    const std::size_t sep = path.find_last_of("/\\");
    const std::string_view name = sep == std::string_view::npos ? path : path.substr(sep + 1);
    const std::size_t dot = name.rfind('.');
    if (dot == std::string_view::npos || dot == 0) {
        return {};
    }
    return normalize_extension(name.substr(dot + 1));
}

// 跨平台"像绝对路径"：POSIX 斜杠开头 / Windows 盘符或 UNC。
bool looks_absolute_path(std::string_view path) {
    if (!path.empty() && (path.front() == '/' || path.front() == '\\')) {
        return true;
    }
    if (path.size() >= 3) {
        const char drive = path.front();
        const bool alpha = (drive >= 'A' && drive <= 'Z') || (drive >= 'a' && drive <= 'z');
        return alpha && path[1] == ':' && (path[2] == '\\' || path[2] == '/');
    }
    return false;
}

}  // namespace

InstanceState Runtime::claim_instance() {
    if (instance_attempted_) {
        return instance_state_;
    }
    instance_attempted_ = true;
    if (config_.single_instance_id.empty()) {
        instance_state_ = InstanceState::Disabled;
        return instance_state_;
    }

    single_instance_ = std::make_unique<SingleInstance>(config_.single_instance_id);
    instance_state_ = single_instance_->acquire();
    if (instance_state_ == InstanceState::Secondary) {
        if (single_instance_->forward(config_.startup_args)) {
            log_info(
                "instance.forwarded",
                "\"args\":" + std::to_string(static_cast<long long>(config_.startup_args.size())));
        } else {
            // 锁已被占用却无法投递：首个实例可能已退出或尚未开始监听。
            log_warn("instance.forward_failed", "\"id\":\"" + config_.single_instance_id + "\"");
            instance_state_ = InstanceState::Failed;
        }
    }
    return instance_state_;
}

InstanceState Runtime::instance_state() const noexcept { return instance_state_; }

void Runtime::release_single_instance() {
    if (!single_instance_) {
        return;
    }
    single_instance_->release();
    // 让位后角色归零，claim_instance() 可重新竞取（instance_attempted_ 同步复位）。
    single_instance_.reset();
    instance_state_ = InstanceState::Disabled;
    instance_attempted_ = false;
    log_info("instance.released", "\"for\":\"relaunch\"");
}

Status Runtime::enable_deep_link_events() {
    if (!platform_) {
        return Status::Failed;
    }
    if (config_.deep_link_scheme.empty()) {
        return Status::InvalidArgument;
    }
    return platform_->install_deep_link_handler(
        config_.deep_link_scheme, [this](std::string_view url) {
            // 统一管线（§3）：原生深链接与转发/冷启动同路——定向最近聚焦、
            // 激活受 activate_on_forward 约束（原硬编码 focus_window(0)+广播终结）。
            ExternalEvent event;
            event.kind = ExternalEventKind::DeepLink;
            event.source = ExternalEventSource::NativeHandler;
            event.payload = {std::string(url)};
            publish_external_event(event);
        });
}

Status Runtime::enable_file_open_events() {
    if (!platform_) {
        return Status::Failed;
    }
    return platform_->install_file_open_handler(
        [this](std::vector<std::string> paths) { on_files_opened(std::move(paths)); });
}

std::vector<std::string> Runtime::take_pending_documents() {
    // 兼容薄壳（§4）：等价于取走 FileOpen 类别并展平路径。
    std::vector<std::string> out;
    for (auto& event : take_pending_external_events(ExternalEventKind::FileOpen)) {
        for (std::string& path : event.payload) {
            out.push_back(std::move(path));
        }
    }
    return out;
}

std::vector<ExternalEvent> Runtime::take_pending_external_events(
    std::optional<ExternalEventKind> kind) {
    return pending_external_.take(kind);
}

void Runtime::on_files_opened(std::vector<std::string> paths) {
    if (paths.empty()) {
        return;
    }
    ExternalEvent event;
    event.kind = ExternalEventKind::FileOpen;
    event.source = ExternalEventSource::NativeHandler;
    event.payload = std::move(paths);
    publish_external_event(event);
}

void Runtime::on_forwarded_command(const InstanceCommandLine& args) {
    // 原始参数批照发（§5 既有契约），再发 classify 派生的归一化事件。
    ExternalEvent raw;
    raw.kind = ExternalEventKind::ArgvForward;
    raw.source = ExternalEventSource::InstanceChannel;
    raw.payload = args;
    publish_external_event(raw);
    for (const ExternalEvent& event :
         classify_instance_forward(args, ExternalEventSource::InstanceChannel)) {
        publish_external_event(event);
    }
    log_info("instance.command", "\"args\":" + std::to_string(static_cast<long long>(args.size())));
}

// 内核主题投递：EventBus 只 publish 一次（内核订阅者单份），页面侧按窗口
// 逐个回传事件帧——此前只 publish 不回传，前端 onEvent 收不到（狗粮 #16）。
void Runtime::deliver_topic(const std::string& topic, const std::string& payload) {
    events_.publish(topic, payload);
    for (auto& slot : windows_) {
        if (slot.ipc) {
            slot.ipc->send_event(topic, payload);
        }
    }
}

void Runtime::deliver_topic_to_window(std::size_t index, const std::string& topic,
                                      const std::string& payload) {
    events_.publish(topic, payload);
    if (index < windows_.size() && windows_[index].ipc) {
        windows_[index].ipc->send_event(topic, payload);
    }
}

std::size_t Runtime::external_open_target_window() const {
    if (windows_.empty()) {
        return 0;
    }
    if (active_window_index_ < windows_.size() && windows_[active_window_index_].window &&
        windows_[active_window_index_].window->is_open()) {
        return active_window_index_;
    }
    for (std::size_t i = windows_.size(); i > 0; --i) {
        const std::size_t index = i - 1;
        if (windows_[index].window && windows_[index].window->is_open()) {
            return index;
        }
    }
    return 0;
}

void Runtime::publish_external_event(const ExternalEvent& event) {
    if (event.payload.empty()) {
        return;
    }
    std::string topic;
    std::string payload;
    switch (event.kind) {
        case ExternalEventKind::DeepLink:
            topic = "deep_link.opened";
            payload = event.payload.front();  // 深链接 payload 为原始 URL 裸串（契约不变）。
            break;
        case ExternalEventKind::FileOpen:
            topic = "file.opened";
            payload = string_list_json(event.payload);
            break;
        case ExternalEventKind::ArgvForward:
            topic = "instance.forwarded";
            payload = string_list_json(event.payload);
            break;
    }
    // 目标选择三链路统一：定向最近聚焦（无窗时为 0，投递退化为只 publish EventBus）。
    const std::size_t target = external_open_target_window();
    if (config_.activate_on_forward && !windows_.empty()) {
        (void)focus_window(target);
    }
    // pending：页面就绪（该 kind drained）前既照常投递也入缓冲；溢出丢最旧并告警，不静默。
    const std::size_t dropped = pending_external_.offer(event);
    if (dropped != 0) {
        log_warn("external.pending_overflow",
                 std::string("\"kind\":\"") + external_event_kind_name(event.kind) +
                     "\",\"dropped\":" + std::to_string(static_cast<long long>(dropped)));
    }
    deliver_topic_to_window(target, topic, payload);
}

std::vector<ExternalEvent> Runtime::classify_instance_forward(const std::vector<std::string>& args,
                                                              ExternalEventSource source) const {
    std::vector<ExternalEvent> events;

    // 深链接：逐参数命中 scheme（沿用 deep_link_from_arguments 的去引号与解析）。
    if (!config_.deep_link_scheme.empty()) {
        for (const std::string& arg : args) {
            if (auto url = deep_link_from_arguments({arg}, config_.deep_link_scheme)) {
                ExternalEvent event;
                event.kind = ExternalEventKind::DeepLink;
                event.source = source;
                event.payload = {*url};
                events.push_back(std::move(event));
            }
        }
    }

    // 文件打开：合并双源扩展名清单（§10.2）。皆空时不识别（不猜）。
    std::set<std::string> extensions;
    for (const std::string& ext : registered_file_extensions()) {
        extensions.insert(normalize_extension(ext));
    }
    for (const std::string& ext : config_.openable_extensions) {
        extensions.insert(normalize_extension(ext));
    }
    if (!extensions.empty()) {
        std::vector<std::string> files;
        for (const std::string& arg : args) {
            const std::string_view path = unwrap_quotes(arg);
            if (!looks_absolute_path(path)) {
                continue;
            }
            const std::string ext = path_extension(path);
            if (!ext.empty() && extensions.count(ext) != 0) {
                files.emplace_back(path);
            }
        }
        if (!files.empty()) {
            ExternalEvent event;
            event.kind = ExternalEventKind::FileOpen;
            event.source = source;
            event.payload = std::move(files);
            events.push_back(std::move(event));
        }
    }
    return events;
}

void Runtime::publish_startup_external_events() {
    if (config_.startup_args.empty()) {
        return;
    }
    // 首实例冷启动：自带深链接/文档经 classify 发布，无 instance.forwarded 原始批。
    for (const ExternalEvent& event :
         classify_instance_forward(config_.startup_args, ExternalEventSource::StartupArgs)) {
#if defined(__APPLE__)
        // macOS 冷启动文档以 odoc 原生链路为准（§5/§112 现状保留）：AppKit 会把捆绑
        // 应用的 argv 逐项合成 application:openFile:，若再发布 classify 派生的 FileOpen
        // 就是双份投递。深链接无对应 argv 合成行为，仍走 classify。
        if (event.kind == ExternalEventKind::FileOpen) {
            continue;
        }
#endif
        publish_external_event(event);
    }
}

}  // namespace fns::kernel
