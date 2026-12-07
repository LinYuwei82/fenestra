#pragma once

// 资源采样通道（soak harness，#12 长跑半边）：读数按「通道是否可判定」上报。
//
// 纪律（仓库既有判例：断言前先证取值通道非空）：读不出来的通道必须显式标记
// unreadable，绝不能拿 0 充数——0 会让「无增长」判定变成假绿。
//
// 口径与 examples/leak_probe/main.cpp 的 take_sample 对齐：
// - Windows：GetProcessHandleCount / GetProcessMemoryInfo / CreateToolhelp32Snapshot；
// - macOS：task_info(TASK_VM_INFO).phys_footprint / proc_pidinfo(PROC_PIDLISTFDS，传真缓冲
//   并按返回量扩容；空缓冲探测只给容量分档值，见 sample.cpp 的 count_fds_mac)；
// - Linux：/proc/self/status VmRSS / /proc/self/fd / /proc/self/task。
// child / zombie 为本进程子进程计数（shell.spawn 双 fork 后应由 init 回收，
// 残留即回归信号；判例见 src/kernel/shell_commands_exec_posix.cpp 的 spawn_detached）。

namespace fns::soak {

// 单个采样通道的读数：value 仅在 readable 为真时有意义。
struct Channel {
    bool readable = false;
    long long value = 0;
};

struct Sample {
    long long t_ms = 0;   // 相对计时起点的毫秒
    int round = 0;        // 轮次序号
    Channel rss_kb;       // 驻留内存（KiB）
    Channel fds;          // 文件描述柄数
    Channel threads;      // 线程数
    Channel handles;      // 内核句柄（Windows 专属；他平台 unreadable）
    Channel children;     // 存活子进程数
    Channel zombies;      // 处于 zombie 态的子进程数（#12 验收项）
};

// 曲线中除资源读数外还需要的工作负载证据（判定「这轮真的干活了吗」）。
struct RoundState {
    int live_windows = 0;      // 仍打开的窗口数（关闭拦截不计）
    int live_webviews = 0;     // webview_at(i) 非空的槽位数（对象图是否回落）
    int slots = 0;             // Runtime 槽位数（设计上只增不减，仅记录不判定）
    long long pending = 0;     // 执行器未回收请求数
    long long subscribers = 0;   // 长跑结束时仍在册的订阅数（相对基线的净增）
    long long invoke_ok = 0;   // 累计成功调用数
    long long events = 0;      // 累计事件投递数
    long long churned = 0;     // 累计建窗数
    long long subproc = 0;       // 累计受控子进程调用数
    long long dialog_bad_accept = 0;  // 守卫本该挡下的对话框调用被放行（真红）
    bool ui_pumped = false;      // 平台 UI 线程是否真的跑过投递任务
};

struct Channels {
    bool rss = false;
    bool fd = false;
    bool threads = false;
    bool handles = false;
    bool children = false;
    bool zombies = false;

    // 至少有一个可用曲线通道才谈得上「增长判定」；全不可用只能记为不可判定。
    bool any_curve() const { return rss || fd || threads || handles; }
};

// 探测一次本进程的资源读数。调用方按 Sample 中各 Channel.readable 决定取舍。
Sample take_sample(long long t_ms, int round);

// 判定曲线通道在本平台是否可用（写进证据头部，避免把 NA 当 0 参与门限）。
Channels probe_channels();

// 通道在本平台是否「本就没有取值面」。返回 nullptr 表示该平台应能读出——
// 真读不出来属于异常，判定必须转为「不可判定」而非按 0 放行；返回非空串
// 是预期 NA 的原因，如实写进证据（NA ≠ 0 ≠ 通过）。
const char* expected_unavailable(const char* channel);

}  // namespace fns::soak
