// 单实例与深链接：转发监听、主窗口激活与事件发布（Runtime 成员实现）。
#include <cstddef>
#include <memory>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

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

Status Runtime::enable_deep_link_events() {
    if (!platform_) {
        return Status::Failed;
    }
    if (config_.deep_link_scheme.empty()) {
        return Status::InvalidArgument;
    }
    return platform_->install_deep_link_handler(
        config_.deep_link_scheme, [this](std::string_view url) {
            if (!windows_.empty()) {
                (void)focus_window(0);
            }
            deliver_topic("deep_link.opened", std::string(url));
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
    documents_drained_ = true;
    return std::exchange(pending_documents_, {});
}

void Runtime::on_files_opened(std::vector<std::string> paths) {
    if (paths.empty()) {
        return;
    }
    // 页面事件监听通常晚于进程启动：先缓冲，等前端就绪后经命令补齐；
    // 取走之后新打开的文档只走 file.opened，避免重复打开。
    if (!documents_drained_) {
        pending_documents_.insert(pending_documents_.end(), paths.begin(), paths.end());
    }
    const std::size_t target = external_open_target_window();
    if (!windows_.empty()) {
        (void)focus_window(target);
    }
    deliver_topic_to_window(target, "file.opened", string_list_json(paths));
}

void Runtime::on_forwarded_command(const InstanceCommandLine& args) {
    const std::size_t target = external_open_target_window();
    if (config_.activate_on_forward && !windows_.empty()) {
        (void)focus_window(target);
    }
    deliver_topic_to_window(target, "instance.forwarded", string_list_json(args));
    publish_deep_links(args);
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

void Runtime::publish_deep_links(const std::vector<std::string>& args) {
    if (config_.deep_link_scheme.empty()) {
        return;
    }
    for (const std::string& arg : args) {
        if (auto url = deep_link_from_arguments({arg}, config_.deep_link_scheme)) {
            deliver_topic("deep_link.opened", *url);
        }
    }
}

}  // namespace fns::kernel
