#pragma once
// #8 真机验收驱动程序公共件：判据输出、参数解析、驻留看门狗、页面采集模板。
// main.cpp 只做分发；模式分组在 modes_system.cpp / modes_window.cpp /
// modes_forward.cpp（结构性分文件保持 500 行闸门内，同 #14 判例）。

#include <atomic>
#include <chrono>
#include <condition_variable>
#include <cstdio>
#include <cstdlib>
#include <functional>
#include <mutex>
#include <string>
#include <string_view>
#include <thread>
#include <utility>
#include <vector>

#include "fns/frontend/ipc_client.h"
#include "fns/kernel/log.h"
#include "fns/kernel/runtime.h"
#include "fns/kernel/status.h"
#include "fns/kernel/window.h"

namespace fns::showcase {

using Argv = std::vector<std::string>;

inline std::mutex g_out_mutex;

inline void emit(std::string_view tag, const std::string& fields) {
    const std::lock_guard<std::mutex> lock(g_out_mutex);
    std::printf("SHOWCASE %s %s\n", std::string(tag).c_str(), fields.c_str());
    std::fflush(stdout);
}

inline std::string_view status_text(fns::kernel::Status status) {
    return fns::kernel::status_name(status);
}

// 收口：先置 quit 旗再 run（「run 未起＝置旗，入口直返 0」契约，platform.h:83-85），
// 让不驻留模式也走正常的 run 收口与析构路径。
inline void finish(fns::kernel::Runtime& runtime) {
    runtime.quit();
    runtime.run();
}

inline bool has_flag(const Argv& v, std::string_view name) {
    for (std::size_t k = 1; k < v.size(); ++k) {
        if (v[k] == name) {
            return true;
        }
    }
    return false;
}

inline std::string opt_value(const Argv& v, std::string_view name, const std::string& fallback) {
    for (std::size_t k = 1; k + 1 < v.size(); ++k) {
        if (v[k] == name) {
            return v[k + 1];
        }
    }
    return fallback;
}

inline int opt_int(const Argv& v, std::string_view name, int fallback) {
    const std::string raw = opt_value(v, name, "");
    return raw.empty() ? fallback : std::atoi(raw.c_str());
}

// 取消式看门狗：hold_ms 后经 Platform::quit 收口（跨线程契约＝fire-and-forget，
// platform.h:140-142 与 :83-85）；主流程结束时 notify 提前唤醒并 join。
class HoldQuit {
   public:
    HoldQuit(fns::kernel::Runtime& runtime, int hold_ms) {
        thread_ = std::thread([this, &runtime, hold_ms] {
            std::unique_lock<std::mutex> lock(mutex_);
            if (cv_.wait_for(lock, std::chrono::milliseconds(hold_ms), [this] { return cancelled_; })) {
                return;
            }
            lock.unlock();
            runtime.quit();
        });
    }
    ~HoldQuit() {
        {
            const std::lock_guard<std::mutex> lock(mutex_);
            cancelled_ = true;
        }
        cv_.notify_all();
        if (thread_.joinable()) {
            thread_.join();
        }
    }

   private:
    std::mutex mutex_;
    std::condition_variable cv_;
    bool cancelled_ = false;
    std::thread thread_;
};

// showcase 可见内容：圆角半透明面板＋顶部标题条，用于同时呈现「无边框（无 OS
// 标题栏）＋透明（圆角外透出桌面）」。frameless 证据截图依赖此内容。
inline std::string showcase_html(std::string_view label) {
    return std::string("<!doctype html><html><head><meta charset=\"utf-8\"><style>"
                       "html,body{margin:0;background:transparent;height:100%;}"
                       ".panel{margin:14px;height:calc(100% - 28px);border-radius:18px;"
                       "background:rgba(30,140,90,0.75);color:#fff;font:16px/1.4 system-ui;"
                       "box-shadow:0 8px 24px rgba(0,0,0,0.35);overflow:hidden;}"
                       ".bar{height:40px;background:rgba(0,0,0,0.28);}"
                       ".body{padding:16px;}</style></head><body><div class=\"panel\">"
                       "<div class=\"bar\"></div><div class=\"body\"><b>") +
           std::string(label) + "</b></div></div></body></html>";
}

// 页面级订阅采集页（instance-page 档）：内联 IPC 客户端（examples/ipc_smoke 同
// 惯例），onEvent 把每帧按 "topic=payload" 压入 window.__sc，驱动经
// eval_script("JSON.stringify(window.__sc||[])") 独立回读每窗实际收到的帧集。
inline std::string capture_page_html(std::string_view label) {
    return std::string("<!doctype html><html><head><meta charset=\"utf-8\"><title>") +
           std::string(label) + "</title></head><body><b>" + std::string(label) +
           "</b><script>" + std::string(fns::frontend::kIpcClientJs) +
           "window.__boot=1;"
           "window.__sc=[];"
           "window.__fns.onEvent(function(t,p){window.__sc.push(t+\"=\"+p);});"
           "</script></body></html>";
}

// 提取 __sc 数组里的子串出现次数（无 JSON 解析依赖，驱动判据用）。
inline std::size_t count_occurrences(const std::string& text, std::string_view needle) {
    std::size_t count = 0;
    std::size_t pos = 0;
    while ((pos = text.find(needle, pos)) != std::string::npos) {
        ++count;
        pos += needle.size();
    }
    return count;
}

int mode_hotkey(const Argv& v);
int mode_autostart(const Argv& v);
int mode_state(const Argv& v);
int mode_frameless(const Argv& v);
int mode_focus(const Argv& v);
int mode_instance(const Argv& v);
int mode_instance_page(const Argv& v);

}  // namespace fns::showcase
