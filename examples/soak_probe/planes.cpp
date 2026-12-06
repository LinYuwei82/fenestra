// 长跑工作负载的五个平面：invoke／event／窗口建销／对话框守卫／受控子进程。
// 生命周期与采样调度见 round.cpp。
//
// 观测纪律：只走 include/fns/** 公开 API；每个平面都必须留下「真的跑过」的计数，
// 否则判定只能是「不可判定」而不是绿（vacuous assertion 防线）。
#include <cstdint>
#include <string>
#include <utility>
#include <vector>

#include "fns/ipc/frame.h"
#include "fns/kernel/dialog.h"
#include "fns/kernel/event.h"
#include "fns/kernel/ipc.h"
#include "fns/kernel/notification.h"
#include "fns/kernel/platform.h"
#include "fns/kernel/status.h"
#include "fns/kernel/webview.h"
#include "fns/kernel/window.h"
#include "fixtures.h"
#include "round.h"

namespace fns::soak {

void Workload::run_ipc_plane() {
    // 同步面：注册表直调（sync_ok 命令）＋内置命令 window.set_dirty。
    const auto echo = commands_->invoke("soak.echo", "ping", 0);
    if (echo && *echo == "ping") {
        invoke_ok_.fetch_add(1);
    }
    const auto dirty =
        commands_->invoke("window.set_dirty", "{\"index\":0,\"dirty\":false}", 0);
    if (dirty) {
        invoke_ok_.fetch_add(1);
    }

    // 异步面：真实帧经桥接层入执行器，响应由 post_text 回到假 WebView（计数即证据）。
    const std::uint32_t echo_id = next_frame_id_++;
    const std::uint32_t slow_id = next_frame_id_++;
    const std::uint32_t cancel_id = next_frame_id_++;
    bridge_view_.fire(encode_frame(fns::ipc::FrameType::Invoke, echo_id, "soak.echo", "frame"));
    bridge_view_.fire(encode_frame(fns::ipc::FrameType::Invoke, slow_id, "soak.slow", ""));
    bridge_view_.fire(encode_frame(fns::ipc::FrameType::Invoke, cancel_id, "soak.hang", ""));
    bridge_view_.fire(encode_frame(fns::ipc::FrameType::Cancel, cancel_id, "", ""));
    // 等一批与取消回到终态（有界等待，上限略大于 soak.hang 的 2s 自旋）：采样点
    // 必须反映稳定后的资源而非在途峰值。超时不回落则把真实 pending 写进曲线，
    // 让判定如实变红而不是被静默吞掉。
    if (executor_) {
        for (int spin = 0; spin < 110 && executor_->pending_count() != 0; ++spin) {
            sleep_ms(20);
        }
        pending_requests_.store(static_cast<std::uint64_t>(executor_->pending_count()));
    }
}

void Workload::run_event_plane() {
    // 订阅／退订成对：长跑净增必须回到基线，否则说明 EventBus 侧有残留。
    std::vector<fns::kernel::SubscriptionId> ids;
    for (int i = 0; i < 8; ++i) {
        const fns::kernel::SubscriptionId id =
            events_->subscribe("soak.tick",
                               [this](std::string_view) { events_delivered_.fetch_add(1); });
        ids.push_back(id);
    }
    events_->publish("soak.tick", "{\"round\":1}");
    for (const fns::kernel::SubscriptionId id : ids) {
        (void)events_->unsubscribe(id);
    }
    // 桥接层事件：走真实 Event 帧下行（含 UI 线程切换与存活标记路径）。
    if (bridge_) {
        bridge_->emit_event("soak.tick", "{\"via\":\"bridge\"}");
    }
    subscribers_.store(static_cast<std::int64_t>(events_->subscriber_count("soak.tick")) -
                       static_cast<std::int64_t>(subscriber_baseline_));
}

void Workload::run_window_plane() {
    const int churn = options_.churn_windows;
    // 建窗／导航／关窗都必须在 UI 线程：null 后端就地执行，宿主后端经主队列。
    const bool posted = post_and_wait([this, churn] {
        for (int i = 0; i < churn; ++i) {
            fns::kernel::WindowOptions options;
            options.title = "soak churn";
            options.width = 320;
            options.height = 240;
            fns::kernel::Window* window = runtime_->create_window(options, {});
            if (window == nullptr) {
                continue;
            }
            const std::size_t index = runtime_->window_count() - 1;
            windows_churned_.fetch_add(1);
            // 真建真开真关：只 create 不 show 的话，live_windows 通道全程为 0，
            // 「建而不关」的变异锚就抓不到（vacuous 断言防线）。
            window->show();
            if (options_.churn_load) {
                if (fns::kernel::WebView* view = runtime_->webview_at(index)) {
                    view->load_html("<!doctype html><html><body>churn</body></html>");
                }
            }
            // 变异锚 kSlot：故意不关窗，验证 live 通道会抓到净增。
            if (!mutation_.slot_leak()) {
                (void)runtime_->close_window(index);
            }
        }
        if (options_.reload_main && !mutation_.slot_leak()) {
            (void)runtime_->restart_webview(0);
        }
        if (options_.notify) {
            fns::kernel::Notification note;
            note.title = "soak probe";
            note.body = "round tick";
            note.silent = true;
            (void)runtime_->notify(note);
        }
        // 定向事件投递：公开 API 要求 UI 线程调用，顺带验证投递面不残留订阅。
        runtime_->deliver_topic_to_window(0, "soak.tick", "{\"via\":\"window\"}");
    });
    if (!posted) {
        return;
    }
    // 槽位拆除任务排在关窗之后：等主队列排空再观测，否则读数只是时序假象。
    sleep_ms(options_.settle_ms);
    observe_on_ui_thread();
}

void Workload::observe_on_ui_thread() {
    (void)post_and_wait([this] {
        std::uint64_t open = 0;
        std::uint64_t views = 0;
        const std::size_t total = runtime_->window_count();
        for (std::size_t i = 0; i < total; ++i) {
            const fns::kernel::Window* window = runtime_->window_at(i);
            if (window != nullptr && window->is_open()) {
                ++open;
            }
            if (runtime_->webview_at(i) != nullptr) {
                ++views;
            }
        }
        live_windows_.store(open);
        live_webviews_.store(views);
        slots_.store(static_cast<std::uint64_t>(total));
    });
}

void Workload::run_dialog_plane() {
    // 真源＝src/kernel/runtime_dialog.cpp 的分支顺序：线程判据最先，其后平台能力
    // （dialog_supported）、参数校验、窗口存在性，最后才进原生面板。逐分支计数把
    // 「哪条分支被走到」如实落档，而不是只断言一个布尔——null 后端在能力判据处就
    // 返回 NotSupported，宿主后端才会走到参数校验，两种落点都记录、不硬凑期望值。
    fns::kernel::FileDialogCallback callback = [](const fns::kernel::FileDialogResult&) {};

    auto tally = [this](const std::expected<void, fns::kernel::CommandError>& result,
                        bool accepted_is_red) {
        if (result) {
            if (accepted_is_red) {
                dialog_unexpected_accept_.fetch_add(1);
            } else {
                dialog_accepted_.fetch_add(1);
            }
            return;
        }
        switch (result.error().code) {
            case fns::kernel::Status::WrongThread:
                dialog_wrong_thread_.fetch_add(1);
                break;
            case fns::kernel::Status::InvalidArgument:
                dialog_invalid_rejected_.fetch_add(1);
                break;
            case fns::kernel::Status::NotFound:
                dialog_not_found_.fetch_add(1);
                break;
            case fns::kernel::Status::NotSupported:
            case fns::kernel::Status::Failed:
                // Failed＝平台收下但拒绝（后端无面板实现），与 NotSupported 同档记录。
                dialog_not_supported_.fetch_add(1);
                break;
            default:
                dialog_unexpected_accept_.fetch_add(1);
                break;
        }
    };

    // 分支 1：轮次线程调用。宿主档应挡在 UI 线程判据上；null 档 post 就地执行、
    // 轮次线程＝构造线程，于是走到能力判据——落点由 tally 记录。
    tally(runtime_->request_file_dialog(valid_open_options(), callback, 0), true);

    // 分支 2／3：UI 线程上的参数非法与窗口越界（默认不触碰原生面板）。
    // callback 按值带走：post_and_wait 有界等待后本函数即返回，按引用会悬垂。
    (void)post_and_wait([this, tally, callback] {
        tally(runtime_->request_file_dialog(invalid_save_directory_options(), callback, 0), true);
        const std::size_t missing = runtime_->window_count() + 7;
        tally(runtime_->request_file_dialog(valid_open_options(), callback, missing), true);
        if (!options_.dialog_native) {
            return;
        }
        // 显式开启才真弹面板：模态面板会阻塞 UI 线程，只在人工值守档使用。
        tally(runtime_->request_file_dialog(valid_open_options(), callback, 0), false);
    });
}

void Workload::run_subprocess_plane() {
    // 模板与 payload 同源（fixtures.cpp），段数不匹配会被判 Forbidden＝假红。
    const auto execute = commands_->invoke("shell.execute", shell_echo_payload(round_tag_), 0);
    if (execute && execute->find("soak") != std::string::npos) {
        subprocess_rounds_.fetch_add(1);
    }

    // spawn 后立刻 kill：产品侧 spawn 是双 fork（孙进程由 init 回收），本平面验证
    // 「调用完不留下归属于我们的子进程」这条不变量（僵尸通道同时兜住 wait 缺失）。
    const auto spawn = commands_->invoke("shell.spawn", shell_wait_payload(), 0);
    if (!spawn) {
        return;
    }
    const std::size_t mark = spawn->find("\"pid\":");
    if (mark == std::string::npos) {
        return;
    }
    const long long pid = std::strtoll(spawn->c_str() + mark + 6, nullptr, 10);
    if (pid <= 0) {
        return;
    }
    sleep_ms(200);
    (void)commands_->invoke("shell.kill", shell_kill_payload(pid), 0);
}

}  // namespace fns::soak
