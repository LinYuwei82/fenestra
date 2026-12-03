// 框架级退出拦截默认流程：找脏窗口 / 激活 / 确认 / force 重入。
// 另含两个真机坑的框架侧回归：
//   1. 空菜单时 macOS 也要装主菜单（否则 Cmd+Q 没有 key equivalent）；
//   2. 拦截状态由 Runtime 持有，不依赖某个具体 delegate。
#include <cstdio>
#include <memory>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

#include "capability_test_util.h"
#include "fns/kernel/runtime.h"

namespace {

int g_failures = 0;

#define CHECK(cond)                                                              \
    do {                                                                         \
        if (!(cond)) {                                                           \
            std::fprintf(stderr, "FAIL %s:%d: %s\n", __FILE__, __LINE__, #cond); \
            ++g_failures;                                                        \
        }                                                                        \
    } while (false)

struct Fixture {
    fns_test::RecordingPlatform* platform = nullptr;
    std::unique_ptr<fns::kernel::Runtime> runtime;

    explicit Fixture(fns::kernel::RuntimeConfig config = {}) {
        config.start_url = "about:blank";
        config.crash_handler_enabled = false;
        auto owned = std::make_unique<fns_test::RecordingPlatform>();
        platform = owned.get();
        runtime = std::make_unique<fns::kernel::Runtime>(std::move(config), std::move(owned));
    }
};

// 坑 1：菜单为空时，cocoa 后端仍必须收到 set_menu_bar（主菜单 + Cmd+Q）。
void check_empty_menu_installs_on_cocoa() {
    fns::kernel::RuntimeConfig config;
    config.quit_guard.enabled = true;
    Fixture fixture(config);
    fixture.platform->platform_name = "cocoa";
    CHECK(fixture.runtime->initialize());
    CHECK(fixture.platform->menu_installs >= 1);
    CHECK(fixture.platform->menu_bar.empty());
}

// 无脏窗口：直接放行（allow-next + 重入终止），不弹框。
void check_clean_terminates_without_dialog() {
    fns::kernel::RuntimeConfig config;
    config.quit_guard.enabled = true;
    Fixture fixture(config);
    CHECK(fixture.runtime->initialize());
    CHECK(fixture.platform->quit_handler != nullptr);

    CHECK(fixture.platform->quit_handler());
    CHECK(fixture.platform->confirm_calls == 0);
    CHECK(fixture.platform->terminate_requests == 0);
}

// 脏窗口：激活第一个脏窗口；取消则中止退出。
void check_dirty_cancel_aborts() {
    fns::kernel::RuntimeConfig config;
    config.quit_guard.enabled = true;
    config.quit_guard.include_window_name = false;
    Fixture fixture(config);
    CHECK(fixture.runtime->initialize());
    CHECK(fixture.runtime->create_window({}));
    fixture.runtime->set_window_dirty(0, false);
    fixture.runtime->set_window_dirty(1, true);

    fixture.platform->confirm_result = false;
    CHECK(!fixture.platform->quit_handler());
    CHECK(fixture.platform->confirm_calls == 1);
    CHECK(fixture.platform->terminate_requests == 0);
    CHECK(fixture.platform->windows.size() == 2);
    // 第一个（也是唯一）脏窗口被激活；干净窗口不应抢焦点。
    CHECK(!fixture.platform->windows.empty() && fixture.platform->windows[1]->focus_count == 1);
    CHECK(fixture.platform->windows[0]->focus_count == 0);
    CHECK(fixture.platform->last_confirm.confirm_label == "退出");
    CHECK(fixture.platform->last_confirm.cancel_label == "取消");
}

// 确认：置 force 后重入；第二次不再弹框，直接放行。
void check_dirty_confirm_forces_reentry() {
    fns::kernel::RuntimeConfig config;
    config.quit_guard.enabled = true;
    Fixture fixture(config);
    CHECK(fixture.runtime->initialize());
    fixture.runtime->set_window_dirty(0, true);

    fixture.platform->confirm_result = true;
    CHECK(!fixture.platform->quit_handler());
    CHECK(fixture.platform->confirm_calls == 1);
    CHECK(fixture.platform->terminate_requests == 1);

    // 模拟重入：force 分支不再询问，本次直接放行。
    CHECK(fixture.platform->quit_handler());
    CHECK(fixture.platform->confirm_calls == 1);
    CHECK(fixture.platform->terminate_requests == 1);
}

// 应用回调式 dirty 判定优先于推入标记。
void check_is_dirty_callback_wins() {
    fns::kernel::RuntimeConfig config;
    config.quit_guard.enabled = true;
    config.quit_guard.is_dirty = [](std::size_t index) { return index == 0; };
    Fixture fixture(config);
    CHECK(fixture.runtime->initialize());

    fixture.platform->confirm_result = false;
    fixture.platform->quit_handler();
    CHECK(fixture.platform->confirm_calls == 1);

    fixture.runtime->set_window_dirty(0, false);  // 推入标记不参与判定
    fixture.platform->quit_handler();
    CHECK(fixture.platform->confirm_calls == 2);
}

// 应用文案全覆盖，且是否拼接窗口名可配置。
void check_text_overrides_and_window_name() {
    fns::kernel::RuntimeConfig config;
    config.quit_guard.enabled = true;
    config.quit_guard.title = "自定义标题";
    config.quit_guard.message = "自定义正文";
    config.quit_guard.confirm_label = "继续";
    config.quit_guard.cancel_label = "留下";
    config.quit_guard.include_window_name = false;
    Fixture fixture(config);
    CHECK(fixture.runtime->initialize());
    fixture.runtime->set_window_dirty(0, true);

    fixture.platform->confirm_result = false;
    fixture.platform->quit_handler();
    CHECK(fixture.platform->last_confirm.title == "自定义标题");
    CHECK(fixture.platform->last_confirm.message == "自定义正文");
    CHECK(fixture.platform->last_confirm.confirm_label == "继续");
    CHECK(fixture.platform->last_confirm.cancel_label == "留下");

    // include_window_name 打开后，窗口标题进入正文。
    fns::kernel::RuntimeConfig with_name;
    with_name.quit_guard.enabled = true;
    with_name.quit_guard.include_window_name = true;
    with_name.window.title = "Mote";
    Fixture named(with_name);
    CHECK(named.runtime->initialize());
    named.runtime->set_window_dirty(0, true);
    named.platform->confirm_result = false;
    named.platform->quit_handler();
    CHECK(named.platform->last_confirm.message.find("Mote") != std::string::npos);

    // 前端动态标题必须同时更新平台窗口和 Runtime 缓存，退出框才能显示
    // 当前文档名，而不是一直使用启动时的 config.window.title。
    CHECK(named.runtime->set_window_title(0, "a.md * — mdpad"));
    CHECK(named.platform->windows[0]->title == "a.md * — mdpad");
    named.platform->confirm_result = false;
    named.platform->quit_handler();
    CHECK(named.platform->confirm_calls == 2);
    CHECK(named.platform->last_confirm.message.find("a.md * — mdpad") != std::string::npos);
    CHECK(named.runtime->set_window_title(99, "invalid") == false);

    // 多窗口标题分别写入各自平台窗口，不互相覆盖。
    CHECK(named.runtime->create_window({}) != nullptr);
    CHECK(named.runtime->set_window_title(1, "b.md — mdpad"));
    CHECK(named.platform->windows[1]->title == "b.md — mdpad");
    CHECK(named.platform->windows[0]->title == "a.md * — mdpad");
}

// window.set_dirty 内置命令：前端推送 dirty 的通道。
void check_set_dirty_command() {
    Fixture fixture;
    CHECK(fixture.runtime->initialize());

    auto result =
        fixture.runtime->commands().invoke("window.set_dirty", R"({"index":0,"dirty":true})");
    CHECK(result.has_value());
    CHECK(fixture.runtime->window_dirty(0));

    result = fixture.runtime->commands().invoke("window.set_dirty", R"({"index":0,"dirty":false})");
    CHECK(result.has_value());
    CHECK(!fixture.runtime->window_dirty(0));

    // 越界索引静默忽略，不崩溃。
    fixture.runtime->set_window_dirty(99, true);
    CHECK(!fixture.runtime->window_dirty(99));
}

using fns::kernel::ConfirmDialogChoice;
using fns::kernel::QuitGuardOptions;
using fns::kernel::RuntimeConfig;
using fns::kernel::SessionEndInfo;
using fns::kernel::SessionEndPhase;
using fns::kernel::SessionEndReason;

SessionEndInfo query_info(bool critical = false) {
    SessionEndInfo info;
    info.phase = SessionEndPhase::Query;
    info.reason = SessionEndReason::Shutdown;
    info.source = "wm_queryendsession";
    info.cancelable = !critical;
    info.critical = critical;
    return info;
}

SessionEndInfo end_info(SessionEndReason reason = SessionEndReason::Shutdown) {
    SessionEndInfo info;
    info.phase = SessionEndPhase::End;
    info.reason = reason;
    info.source = "wm_endsession";
    info.proceeding = true;
    return info;
}

void check_session_query_clean_and_dirty() {
    QuitGuardOptions options;
    options.enabled = true;
    RuntimeConfig config;
    config.quit_guard = options;
    Fixture fixture(config);
    CHECK(fixture.runtime->initialize());
    CHECK(fixture.platform->session_end_handler != nullptr);

    CHECK(fixture.platform->session_end_handler(query_info()));
    CHECK(fixture.platform->confirm_calls == 0);

    fixture.runtime->set_window_dirty(0, true);
    fixture.platform->confirm_result = false;
    CHECK(!fixture.platform->session_end_handler(query_info()));
    CHECK(fixture.platform->confirm_calls == 1);
    CHECK(fixture.platform->terminate_requests == 0);

    // Query 确认后由系统继续 End，不在 Runtime 内自行重入普通退出。
    fixture.platform->confirm_result = true;
    CHECK(fixture.platform->session_end_handler(query_info()));
    CHECK(fixture.platform->confirm_calls == 2);
    CHECK(fixture.platform->terminate_requests == 0);
}

void check_session_end_is_not_vetoable() {
    QuitGuardOptions options;
    options.enabled = true;
    RuntimeConfig config;
    config.quit_guard = options;
    Fixture fixture(config);
    CHECK(fixture.runtime->initialize());
    fixture.runtime->set_window_dirty(0, true);
    fixture.platform->confirm_result = false;

    SessionEndInfo ended = end_info(SessionEndReason::Sigterm);
    ended.source = "sigterm";
    ended.cancelable = false;
    CHECK(fixture.platform->session_end_handler(ended));
    CHECK(fixture.platform->confirm_calls == 0);

    // 强制 CRITICAL 查询也不能否决。
    CHECK(fixture.platform->session_end_handler(query_info(true)));
    CHECK(fixture.platform->confirm_calls == 0);
}

void check_guard_session_end_opt_out() {
    QuitGuardOptions options;
    options.enabled = true;
    RuntimeConfig config;
    config.quit_guard = options;
    config.guard_session_end = false;
    Fixture fixture(config);
    CHECK(fixture.runtime->initialize());
    fixture.runtime->set_window_dirty(0, true);

    SessionEndInfo info = query_info();
    CHECK(fixture.platform->session_end_handler(info));
    CHECK(fixture.platform->confirm_calls == 0);
}

// 未注册保存回调：明确降级为二选一，不提供假装成功的「保存」项。
void check_no_save_hook_degrades_to_two_choice() {
    RuntimeConfig config;
    config.quit_guard.enabled = true;
    Fixture fixture(config);
    CHECK(fixture.runtime->initialize());
    fixture.runtime->set_window_dirty(0, true);

    fixture.platform->confirm_result = false;
    CHECK(!fixture.platform->quit_handler());
    CHECK(fixture.platform->save_confirm_calls == 0);
    CHECK(fixture.platform->confirm_calls == 1);
    CHECK(fixture.platform->last_confirm.confirm_label == "退出");
}

// 保存并退出：保存全部脏窗口后重入终止；干净窗口不参与。
void check_save_choice_saves_all_dirty() {
    RuntimeConfig config;
    config.quit_guard.enabled = true;
    std::vector<std::size_t> saved;
    config.quit_guard.save = [&saved](std::size_t index) {
        saved.push_back(index);
        return true;
    };
    Fixture fixture(config);
    CHECK(fixture.runtime->initialize());
    CHECK(fixture.runtime->create_window({}) != nullptr);
    CHECK(fixture.runtime->create_window({}) != nullptr);
    fixture.runtime->set_window_dirty(0, true);
    fixture.runtime->set_window_dirty(1, false);
    fixture.runtime->set_window_dirty(2, true);

    fixture.platform->save_confirm_result = ConfirmDialogChoice::Save;
    CHECK(!fixture.platform->quit_handler());
    CHECK(fixture.platform->save_confirm_calls == 1);
    CHECK(fixture.platform->confirm_calls == 0);
    CHECK(saved.size() == 2);
    CHECK(saved.size() == 2 && saved[0] == 0 && saved[1] == 2);
    CHECK(fixture.platform->terminate_requests == 1);
    // 第一个脏窗口被激活；三选一文案默认「保存 / 不保存 / 取消」。
    CHECK(fixture.platform->windows[0]->focus_count == 1);
    CHECK(fixture.platform->last_save_confirm.save_label == "保存");
    CHECK(fixture.platform->last_save_confirm.confirm_label == "不保存");
    CHECK(fixture.platform->last_save_confirm.cancel_label == "取消");

    // 保存后重入：force 分支直接放行，不再询问或重复保存。
    CHECK(fixture.platform->quit_handler());
    CHECK(fixture.platform->save_confirm_calls == 1);
    CHECK(saved.size() == 2);
}

// 不保存退出：不调用保存钩子，直接重入终止。
void check_discard_choice_skips_save() {
    RuntimeConfig config;
    config.quit_guard.enabled = true;
    int saves = 0;
    config.quit_guard.save = [&saves](std::size_t) {
        ++saves;
        return true;
    };
    Fixture fixture(config);
    CHECK(fixture.runtime->initialize());
    fixture.runtime->set_window_dirty(0, true);

    fixture.platform->save_confirm_result = ConfirmDialogChoice::Discard;
    CHECK(!fixture.platform->quit_handler());
    CHECK(saves == 0);
    CHECK(fixture.platform->terminate_requests == 1);
}

// 取消：不保存、不重入，进程继续运行。
void check_cancel_choice_keeps_running() {
    RuntimeConfig config;
    config.quit_guard.enabled = true;
    int saves = 0;
    config.quit_guard.save = [&saves](std::size_t) {
        ++saves;
        return true;
    };
    Fixture fixture(config);
    CHECK(fixture.runtime->initialize());
    fixture.runtime->set_window_dirty(0, true);

    fixture.platform->save_confirm_result = ConfirmDialogChoice::Cancel;
    CHECK(!fixture.platform->quit_handler());
    CHECK(saves == 0);
    CHECK(fixture.platform->terminate_requests == 0);

    // 再次请求仍要询问：没有留下「已确认」的 force 状态。
    CHECK(!fixture.platform->quit_handler());
    CHECK(fixture.platform->save_confirm_calls == 2);
}

// 保存失败：不退出（保留内容），也不假装成功；下次仍会重新确认。
void check_save_failure_aborts_quit() {
    RuntimeConfig config;
    config.quit_guard.enabled = true;
    bool save_ok = false;
    int saves = 0;
    config.quit_guard.save = [&](std::size_t) {
        ++saves;
        return save_ok;
    };
    Fixture fixture(config);
    CHECK(fixture.runtime->initialize());
    fixture.runtime->set_window_dirty(0, true);

    fixture.platform->save_confirm_result = ConfirmDialogChoice::Save;
    CHECK(!fixture.platform->quit_handler());
    CHECK(saves == 1);
    CHECK(fixture.platform->terminate_requests == 0);

    save_ok = true;
    CHECK(!fixture.platform->quit_handler());
    CHECK(saves == 2);
    CHECK(fixture.platform->terminate_requests == 1);
}

// 会话结束 Query：三选一与普通退出共用，但确认后不自行重入终止。
void check_session_query_save_choice() {
    RuntimeConfig config;
    config.quit_guard.enabled = true;
    bool save_ok = true;
    int saves = 0;
    config.quit_guard.save = [&](std::size_t) {
        ++saves;
        return save_ok;
    };
    Fixture fixture(config);
    CHECK(fixture.runtime->initialize());
    fixture.runtime->set_window_dirty(0, true);

    fixture.platform->save_confirm_result = ConfirmDialogChoice::Save;
    CHECK(fixture.platform->session_end_handler(query_info()));
    CHECK(saves == 1);
    CHECK(fixture.platform->save_confirm_calls == 1);
    CHECK(fixture.platform->terminate_requests == 0);

    fixture.platform->save_confirm_result = ConfirmDialogChoice::Discard;
    CHECK(fixture.platform->session_end_handler(query_info()));
    CHECK(saves == 1);

    fixture.platform->save_confirm_result = ConfirmDialogChoice::Cancel;
    CHECK(!fixture.platform->session_end_handler(query_info()));

    save_ok = false;
    fixture.platform->save_confirm_result = ConfirmDialogChoice::Save;
    CHECK(!fixture.platform->session_end_handler(query_info()));
    CHECK(saves == 2);
}

// 会话结束 End（SIGTERM / logind / WM_ENDSESSION）：不能弹框否决，只同步落盘。
void check_session_end_persists_without_dialog() {
    RuntimeConfig config;
    config.quit_guard.enabled = true;
    bool save_ok = true;
    int saves = 0;
    config.quit_guard.save = [&](std::size_t) {
        ++saves;
        return save_ok;
    };
    Fixture fixture(config);
    CHECK(fixture.runtime->initialize());
    fixture.runtime->set_window_dirty(0, true);

    CHECK(fixture.platform->session_end_handler(end_info(SessionEndReason::Sigterm)));
    CHECK(saves == 1);
    CHECK(fixture.platform->confirm_calls == 0);
    CHECK(fixture.platform->save_confirm_calls == 0);
    CHECK(fixture.platform->terminate_requests == 0);

    // 本轮结束已被取消（proceeding=false）：不需要收尾，不保存。
    SessionEndInfo cancelled = end_info(SessionEndReason::Shutdown);
    cancelled.proceeding = false;
    CHECK(fixture.platform->session_end_handler(cancelled));
    CHECK(saves == 1);

    // 保存失败也不能否决最终结束：仍然放行。
    save_ok = false;
    CHECK(fixture.platform->session_end_handler(end_info(SessionEndReason::Sigterm)));
    CHECK(saves == 2);
}

}  // namespace

int main() {
    check_empty_menu_installs_on_cocoa();
    check_clean_terminates_without_dialog();
    check_dirty_cancel_aborts();
    check_dirty_confirm_forces_reentry();
    check_is_dirty_callback_wins();
    check_text_overrides_and_window_name();
    check_set_dirty_command();
    check_session_query_clean_and_dirty();
    check_session_end_is_not_vetoable();
    check_guard_session_end_opt_out();
    check_no_save_hook_degrades_to_two_choice();
    check_save_choice_saves_all_dirty();
    check_discard_choice_skips_save();
    check_cancel_choice_keeps_running();
    check_save_failure_aborts_quit();
    check_session_query_save_choice();
    check_session_end_persists_without_dialog();

    if (g_failures != 0) {
        std::fprintf(stderr, "quit_guard_test: %d failure(s)\n", g_failures);
        return 1;
    }
    std::printf("quit_guard_test: ALL PASS\n");
    return 0;
}
