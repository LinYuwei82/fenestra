// #8 真机验收驱动：转发域模式（focus / instance / instance-page）。
// instance-page＝「转发只达目标窗」页面级双窗订阅档（本轮补齐的缺口）：
// 双窗各载内联采集页，驱动经 Runtime::active_window_index() 只读观测点正向
// 断言内核目标记录，再 eval_script 独立回读两页 __fns.onEvent 实收帧集。
#include "../platform_factory.h"
#include "common.h"

namespace fns::showcase {

using fns::kernel::Runtime;
using fns::kernel::RuntimeConfig;

// ---------------- focus（#26 残差：多窗焦点回调） ----------------

int mode_focus(const Argv& v) {
    const int rounds = opt_int(v, "--rounds", 3);

    RuntimeConfig config;
    config.window.title = "FNS Focus Showcase W0";
    config.window.width = 640;
    config.window.height = 400;
    config.app_id = "fns-system-showcase";
    config.start_url.clear();

    Runtime runtime(config, fns::examples::make_host_platform());
    if (!runtime.initialize()) {
        emit("FAIL", "reason=\"initialize\"");
        return 2;
    }
    fns::kernel::WindowOptions second;
    second.title = "FNS Focus Showcase W1";
    second.width = 560;
    second.height = 360;
    if (runtime.create_window(second) == nullptr) {
        emit("FAIL", "reason=\"create_window\"");
        return 3;
    }
    for (std::size_t index = 0; index < runtime.window_count(); ++index) {
        fns::kernel::Window* window = runtime.window_at(index);
        if (window == nullptr) {
            continue;
        }
        window->set_focus_handler([index] { emit("FOCUS", "index=" + std::to_string(index)); });
    }

    // focus_window 须 UI 线程（runtime.h:118）＝切换一律经 platform().post 排程；
    // 节拍放驱动线程，不占 UI 线程。
    std::thread driver([&runtime, rounds] {
        for (int round = 0; round < rounds; ++round) {
            std::this_thread::sleep_for(std::chrono::milliseconds(500));
            runtime.platform().post([&runtime] { (void)runtime.focus_window(1); });
            std::this_thread::sleep_for(std::chrono::milliseconds(500));
            runtime.platform().post([&runtime] { (void)runtime.focus_window(0); });
        }
        std::this_thread::sleep_for(std::chrono::milliseconds(500));
        runtime.quit();
    });
    runtime.run();
    driver.join();
    emit("SUMMARY", "rounds=" + std::to_string(rounds));
    return 0;
}

// ---------------- instance（#26 残差：二实例定向） ----------------

int mode_instance(const Argv& v) {
    const std::string id = opt_value(v, "--id", "fns-system-showcase-instance");
    const int hold_ms = opt_int(v, "--hold", 15000);
    std::vector<std::string> forwarded_args;
    for (std::size_t k = 1; k + 1 < v.size(); ++k) {
        if (v[k] == "--arg") {
            forwarded_args.push_back(v[++k]);
        }
    }

    RuntimeConfig config;
    config.window.title = "FNS Instance Showcase";
    config.window.width = 560;
    config.window.height = 360;
    config.app_id = "fns-system-showcase";
    config.single_instance_id = id;
    config.startup_args = forwarded_args;
    config.start_url.clear();

    Runtime runtime(config, fns::examples::make_host_platform());
    const auto state = runtime.claim_instance();
    emit("CLAIM", "state=" + std::to_string(static_cast<int>(state)) + " id=\"" + id + "\"");
    if (state != fns::kernel::InstanceState::Primary) {
        // Secondary＝转发已发生（instance_runtime.cpp claim/forward 路径），直接收工。
        return state == fns::kernel::InstanceState::Secondary ? 0 : 4;
    }

    if (!runtime.initialize()) {
        emit("FAIL", "reason=\"initialize\"");
        return 2;
    }
    runtime.events().subscribe("instance.forwarded", [&runtime](std::string_view payload) {
        emit("FORWARDED", "payload=" + std::string(payload));
        runtime.quit();
    });
    {
        const HoldQuit watchdog(runtime, hold_ms);
        runtime.run();
    }
    return 0;
}

// ---------------- instance-page（#26 缺口：页面级双窗订阅档） ----------------
//
// 判据行（供剧本 grep，全部 SHOWCASE 前缀）：
//   FOCUS request=.. ok=1 active=..      内核观测点回读＝投递前置条件
//   FORWARDED payload=[..]               EventBus 恰一次（转发链路已通）
//   PAGE index=0 ok=1 events="[..]"      页 0 __fns.onEvent 实收帧集
//   PAGE index=1 ok=1 events="[..]"      页 1 同上
//   VERDICT only_target=1 counts=..      汇总：帧只达目标窗且各主题恰一次
// 剧本＝先起本模式（Primary），再 `system_showcase instance --id 同 --arg ...`
// 触发 Secondary 转发；--focus 选目标窗（默认 1）。
int mode_instance_page(const Argv& v) {
    const std::string id = opt_value(v, "--id", "fns-system-showcase-instance");
    const int hold_ms = opt_int(v, "--hold", 15000);
    const int focus_index = opt_int(v, "--focus", 1);
    std::vector<std::string> forwarded_args;
    for (std::size_t k = 1; k + 1 < v.size(); ++k) {
        if (v[k] == "--arg") {
            forwarded_args.push_back(v[++k]);
        }
    }
    // 页就绪门后自触发 Secondary 的本 exe 路径；缺省＝保持外触发旧行为。
    const std::string selfexec = opt_value(v, "--selfexec", "");
    const std::string forward_payload =
        forwarded_args.empty() ? "fenestra://page/only" : forwarded_args.front();

    RuntimeConfig config;
    config.window.title = "FNS Instance Page W0";
    config.window.width = 560;
    config.window.height = 360;
    config.app_id = "fns-system-showcase";
    config.single_instance_id = id;
    config.deep_link_scheme = "fenestra";
    config.startup_args = forwarded_args;
    config.start_url.clear();
    config.start_html = capture_page_html("W0");

    Runtime runtime(config, fns::examples::make_host_platform());
    const auto state = runtime.claim_instance();
    emit("CLAIM", "state=" + std::to_string(static_cast<int>(state)) + " id=\"" + id + "\"");
    if (state != fns::kernel::InstanceState::Primary) {
        return state == fns::kernel::InstanceState::Secondary ? 0 : 4;
    }
    if (!runtime.initialize()) {
        emit("FAIL", "reason=\"initialize\"");
        return 2;
    }

    fns::kernel::WindowOptions second;
    second.title = "FNS Instance Page W1";
    second.width = 560;
    second.height = 360;
    if (runtime.create_window(second) == nullptr) {
        emit("FAIL", "reason=\"create_window\"");
        return 3;
    }
    // create_window 不带 html（attach 不导航）：W1 显式载同一采集页模板。
    fns::kernel::WebView* wv1 = runtime.webview_at(1);
    if (wv1 == nullptr || !wv1->load_html(capture_page_html("W1"))) {
        emit("FAIL", "reason=\"load_html_w1\"");
        return 3;
    }

    std::atomic<bool> forwarded{false};
    runtime.events().subscribe("instance.forwarded", [&forwarded](std::string_view payload) {
        emit("FORWARDED", "payload=" + std::string(payload));
        forwarded = true;
    });

    // 焦点切换与观测点回读同在 UI 线程（线程契约 runtime.h 焦点组注释）。
    runtime.platform().post([&runtime, focus_index] {
        const bool ok = runtime.focus_window(static_cast<std::size_t>(focus_index));
        emit("FOCUS", "request=" + std::to_string(focus_index) + " ok=" + (ok ? "1" : "0") +
                          " active=" + std::to_string(runtime.active_window_index()));
    });

    // 驱动线程：先过页就绪门（Win200 分诊结论：转发帧早于页面监听器装载即丢，
    // pending 缓冲是应用自取的兼容壳、不自动重放，属时序竞速而非产品缺陷），
    // 双页 __boot 齐后才触发 Secondary，再逐窗回读采集数组。
    std::thread driver([&runtime, &forwarded, &id, selfexec, forward_payload, hold_ms,
                        focus_index] {
        std::atomic<int> ready_mask{0};
        const auto ready_deadline =
            std::chrono::steady_clock::now() + std::chrono::milliseconds(20000);
        while (ready_mask.load() != 3 && std::chrono::steady_clock::now() < ready_deadline) {
            for (std::size_t index = 0; index < 2; ++index) {
                if ((ready_mask.load() & (1 << index)) != 0) {
                    continue;
                }
                runtime.platform().post([&runtime, index, &ready_mask] {
                    runtime.eval_script("(window.__boot||0)",
                                        [index, &ready_mask](const fns::kernel::EvalResult& r) {
                                            if (r.ok && r.value.find('1') != std::string::npos) {
                                                ready_mask.fetch_or(static_cast<int>(1 << index));
                                            }
                                        },
                                        index);
                });
            }
            std::this_thread::sleep_for(std::chrono::milliseconds(400));
        }
        emit("PAGESREADY", std::string("w0=") + ((ready_mask.load() & 1) != 0 ? "1" : "0") +
                               " w1=" + ((ready_mask.load() & 2) != 0 ? "1" : "0"));
        if (ready_mask.load() != 3) {
            emit("FAIL", "reason=\"pages_ready\"");
            runtime.quit();
            return;
        }
        if (!selfexec.empty()) {
            // 监听器装载余量后自触发；子进程经单实例通道回传命令行即退。
            // cmd 剥引号怪癖：串首双引号会触发首尾剥引号，无空格路径不加引号。
            std::this_thread::sleep_for(std::chrono::milliseconds(400));
            const bool need_quote = selfexec.find(' ') != std::string::npos;
            const std::string exe = need_quote ? "\"" + selfexec + "\"" : selfexec;
            const std::string cmd = exe + " instance --id \"" + id + "\" --arg \"" +
                                    forward_payload + "\"";
            emit("TRIGGER", "rc=" + std::to_string(std::system(cmd.c_str())));
        }
        // 自触发分支封顶 12s：子进程秒级回传，长尾属异常，勿悬等过看门狗。
        const int wait_ms = selfexec.empty() ? (hold_ms > 4000 ? hold_ms - 3000 : hold_ms) : 12000;
        const auto deadline = std::chrono::steady_clock::now() + std::chrono::milliseconds(wait_ms);
        while (!forwarded && std::chrono::steady_clock::now() < deadline) {
            std::this_thread::sleep_for(std::chrono::milliseconds(50));
        }
        if (!forwarded) {
            emit("FAIL", "reason=\"forward_timeout\"");
            runtime.quit();
            return;
        }
        std::this_thread::sleep_for(std::chrono::milliseconds(700));  // 桥下行＋JS 入列
        std::mutex page_mutex;
        int pages_read = 0;
        std::string page_text[2];
        for (std::size_t index = 0; index < 2; ++index) {
            runtime.platform().post([&runtime, index, &page_mutex, &pages_read, &page_text] {
                // 分档诊断包：boot=页内脚本是否执行（CSP/解析）、cw/wk=原生消息通道对象
                // 在位性、sc=onEvent 实收帧集（null＝脚本没跑，与 [] 语义不同）。
                runtime.eval_script(
                    "JSON.stringify({sc:window.__sc||null,boot:window.__boot||0,"
                    "cw:(window.chrome&&window.chrome.webview)?1:0,"
                    "wk:(window.webkit&&window.webkit.messageHandlers&&"
                    "window.webkit.messageHandlers.fns)?1:0})",
                    [index, &page_mutex, &pages_read, &page_text](
                        const fns::kernel::EvalResult& r) {
                        emit("PAGE", "index=" + std::to_string(index) +
                                         " ok=" + (r.ok ? "1" : "0") + " events=" + r.value);
                        const std::lock_guard<std::mutex> lock(page_mutex);
                        page_text[index] = r.value;
                        ++pages_read;
                    },
                    index);
            });
        }
        // eval 回调经 UI 线程返回；轮询等两页读数齐（上限 2s，缺页由 VERDICT 如实报 0）。
        const auto read_deadline =
            std::chrono::steady_clock::now() + std::chrono::milliseconds(2000);
        while (std::chrono::steady_clock::now() < read_deadline) {
            {
                const std::lock_guard<std::mutex> lock(page_mutex);
                if (pages_read >= 2) {
                    break;
                }
            }
            std::this_thread::sleep_for(std::chrono::milliseconds(50));
        }
        // 下行回环探针（Win200 分诊）：W1 页自 invoke 一个不存在的命令，Error 帧
        // （type 4）与 Event 帧（type 3）共用同一 send_frame→post_text 下行。探针
        // 落位 ⇒ 通道链路活、sc=[] 只断在事件腿；不落 ⇒ 下行本体断。
        // 脚本必须是单表达式：平台 eval 包装按 `var v=(SCRIPT)` 求值（win32_webview_eval.cpp）。
        runtime.platform().post([&runtime] {
            runtime.eval_script(
                "(window.__fns.invoke('probe.noop','{}').then("
                "function(v){window.__sc.push('probe=ok');},"
                "function(e){window.__sc.push('probe='+(e&&e.code?e.code:'err'));}),'inv')",
                [](const fns::kernel::EvalResult& r) {
                    emit("PROBE", "invoke ok=" + std::string(r.ok ? "1" : "0"));
                },
                1u);
        });
        // 定向直投对照（Win200 分诊二）：真实转发帧之外，UI 线程再直投一个合成
        // 主题到目标窗。真实帧丢而直投到＝转发时刻桥/webview 时序断；两者皆丢＝
        // send_event 腿上游断。
        runtime.platform().post([&runtime, focus_index] {
            runtime.deliver_topic_to_window(static_cast<std::size_t>(focus_index), "probe.direct",
                                            "\"d\"");
            emit("DIRECT", "posted=1 index=" + std::to_string(focus_index));
        });
        std::this_thread::sleep_for(std::chrono::milliseconds(1500));
        std::atomic<bool> rechecked{false};
        runtime.platform().post([&runtime, &rechecked] {
            runtime.eval_script("JSON.stringify(window.__sc||null)",
                                [&rechecked](const fns::kernel::EvalResult& r) {
                                    emit("RECHECK", "ok=" + std::string(r.ok ? "1" : "0") +
                                                       " sc=" + r.value);
                                    rechecked = true;
                                },
                                1u);
        });
        const auto recheck_deadline =
            std::chrono::steady_clock::now() + std::chrono::milliseconds(2000);
        while (!rechecked && std::chrono::steady_clock::now() < recheck_deadline) {
            std::this_thread::sleep_for(std::chrono::milliseconds(50));
        }
        std::size_t target_hits = 0;
        std::size_t other_hits = 0;
        {
            const std::lock_guard<std::mutex> lock(page_mutex);
            for (std::size_t index = 0; index < 2; ++index) {
                const std::size_t hits = count_occurrences(page_text[index], "instance.forwarded=");
                if (static_cast<int>(index) == focus_index) {
                    target_hits = hits;
                } else {
                    other_hits = hits;
                }
            }
        }
        emit("VERDICT", "only_target=" + std::string(target_hits == 1 && other_hits == 0 ? "1" : "0") +
                            " target_hits=" + std::to_string(target_hits) +
                            " other_hits=" + std::to_string(other_hits) +
                            " pages_read=" + std::to_string(pages_read));
        runtime.quit();
    });

    {
        const HoldQuit watchdog(runtime, hold_ms);
        runtime.run();
    }
    driver.join();
    emit("EXITED", "mode=\"instance-page\"");
    return 0;
}

}  // namespace fns::showcase
