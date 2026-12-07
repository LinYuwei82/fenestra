#include "sample.h"

#include <cstdlib>
#include <cstring>
#include <string>

#if defined(_WIN32)
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#include <windows.h>

#include <tlhelp32.h>
// 句柄计数与内存信息来自 psapi（与 leak_probe 同口径，链接面见 CMake 的 soak 段）。
#include <psapi.h>
#else
#include <sys/types.h>
#include <unistd.h>
#endif

#if defined(__APPLE__)
#include <libproc.h>
#include <mach/mach.h>
#include <sys/proc.h>
#include <sys/sysctl.h>
#endif

#if defined(__linux__)
#include <dirent.h>

#include <cstdio>
#endif

namespace fns::soak {
namespace {

Channel unknown() { return Channel{false, 0}; }
Channel known(long long value) { return Channel{true, value}; }

#if defined(_WIN32)

long long thread_count_win() {
    const HANDLE snap = CreateToolhelp32Snapshot(TH32CS_SNAPTHREAD, 0);
    if (snap == INVALID_HANDLE_VALUE) {
        return -1;
    }
    THREADENTRY32 entry{};
    entry.dwSize = sizeof(entry);
    long long count = 0;
    const DWORD self = GetCurrentProcessId();
    if (Thread32First(snap, &entry)) {
        do {
            if (entry.th32OwnerProcessID == self) {
                ++count;
            }
        } while (Thread32Next(snap, &entry));
    }
    CloseHandle(snap);
    return count;
}

// 子进程计数：与 leak_probe 的 count_children 同一快照法。Windows 没有 zombie
// 进程态（退出即由父进程 wait 回收），zombie 通道在该平台标记为不可判定。
void child_and_zombie_win(Channel& children) {
    const HANDLE snap = CreateToolhelp32Snapshot(TH32CS_SNAPPROCESS, 0);
    if (snap == INVALID_HANDLE_VALUE) {
        return;
    }
    PROCESSENTRY32W entry{};
    entry.dwSize = sizeof(entry);
    long long count = 0;
    const DWORD self = GetCurrentProcessId();
    if (Process32FirstW(snap, &entry)) {
        do {
            if (entry.th32ParentProcessID == self) {
                ++count;
            }
        } while (Process32NextW(snap, &entry));
    }
    CloseHandle(snap);
    // 0 是合法读数（无子进程正是期望态），与「快照失败」由 readable 区分。
    children = known(count);
}

#elif defined(__APPLE__)

// Mach 线程列表：每次调用都会分配端口数组，必须 vm_deallocate，否则采样本身泄漏。
long long thread_count_mac() {
    task_port_t self = mach_task_self();
    thread_act_array_t threads = nullptr;
    mach_msg_type_number_t count = 0;
    const kern_return_t kr = task_threads(self, &threads, &count);
    if (kr != KERN_SUCCESS) {
        return -1;
    }
    const long long value = static_cast<long long>(count);
    for (mach_msg_type_number_t i = 0; i < count; ++i) {
        mach_port_deallocate(self, threads[i]);
    }
    vm_deallocate(self, reinterpret_cast<vm_address_t>(threads),
                  count * sizeof(thread_act_t));
    return value;
}

// macOS 的 proc_pidinfo 不接受「空缓冲问需求量」：实测传 nullptr/0 恒返回同一个字节数
// （连 dup 六个描述符后仍报 360 字节＝45 个），按返回值换算就是一条永不增长的假曲线。
// 正解＝传真缓冲、只有返回量填满缓冲才扩容重试。判例＝fd 变异锚在 mac 恒 caught=false。
long long count_fds_mac() {
    const int self = static_cast<int>(getpid());
    int cap = 64;
    for (int attempt = 0; attempt < 8; ++attempt) {
        std::string buffer(static_cast<std::size_t>(cap) * PROC_PIDLISTFD_SIZE, '\0');
        const int bytes =
            proc_pidinfo(self, PROC_PIDLISTFDS, 0, buffer.data(), static_cast<int>(buffer.size()));
        if (bytes < 0) {
            return -1;
        }
        const int filled = bytes / static_cast<int>(PROC_PIDLISTFD_SIZE);
        if (filled < cap) {
            return filled;
        }
        cap *= 2;
    }
    return -1;
}

// sysctl 全进程表：ppid 命中自身即子进程；p_stat == SZOMB 即僵尸。
// 自检：表内必须能看到本进程自身，否则说明枚举被截断或权限受限——此时
// 「子进程 0、僵尸 0」是假绿，通道按不可用处理。
void children_and_zombies_mac(Channel& children, Channel& zombies) {
    int mib[4] = {CTL_KERN, KERN_PROC, KERN_PROC_ALL, 0};
    std::size_t bytes = 0;
    if (sysctl(mib, 4, nullptr, &bytes, nullptr, 0) != 0) {
        return;
    }
    std::string buffer(bytes + bytes / 4, '\0');
    bytes = buffer.size();
    if (sysctl(mib, 4, buffer.data(), &bytes, nullptr, 0) != 0) {
        return;
    }
    const kinfo_proc* procs = reinterpret_cast<const kinfo_proc*>(buffer.data());
    const std::size_t total = bytes / sizeof(kinfo_proc);
    const pid_t self = getpid();
    long long kid_count = 0;
    long long zombie_count = 0;
    bool saw_self = false;
    for (std::size_t i = 0; i < total; ++i) {
        const kinfo_proc& proc = procs[i];
        if (proc.kp_proc.p_pid == self) {
            saw_self = true;
        }
        if (proc.kp_eproc.e_ppid != self) {
            continue;
        }
        ++kid_count;
        if (proc.kp_proc.p_stat == SZOMB) {
            ++zombie_count;
        }
    }
    if (!saw_self) {
        return;
    }
    children = known(kid_count);
    zombies = known(zombie_count);
}

#else  // Linux / 其他 POSIX

std::string read_text_file(const char* path) {
    FILE* file = std::fopen(path, "rb");
    if (file == nullptr) {
        return {};
    }
    std::string out;
    char buf[512];
    while (std::fgets(buf, sizeof(buf), file) != nullptr) {
        out += buf;
    }
    std::fclose(file);
    return out;
}

long long count_dir(const char* path) {
    DIR* dir = opendir(path);
    if (dir == nullptr) {
        return -1;
    }
    long long count = 0;
    while (const dirent* item = readdir(dir)) {
        if (item->d_name[0] != '.') {
            ++count;
        }
    }
    closedir(dir);
    return count;
}

// /proc/<pid>/stat 的 state 与 ppid：comm 字段可含空格与括号，按最后一个 ')' 切分。
bool proc_state_and_ppid(long long pid, char& state, long long& ppid) {
    const std::string path = "/proc/" + std::to_string(pid) + "/stat";
    const std::string text = read_text_file(path.c_str());
    const std::size_t close = text.rfind(')');
    if (close == std::string::npos || close + 2 >= text.size()) {
        return false;
    }
    const std::string rest = text.substr(close + 2);
    std::size_t pos = 0;
    state = rest[0];
    const std::size_t space = rest.find(' ');
    if (space == std::string::npos) {
        return false;
    }
    pos = space + 1;
    std::size_t end = pos;
    while (end < rest.size() && rest[end] >= '0' && rest[end] <= '9') {
        ++end;
    }
    if (end == pos) {
        return false;
    }
    ppid = std::strtoll(rest.substr(pos, end - pos).c_str(), nullptr, 10);
    return true;
}

void children_and_zombies_linux(Channel& children, Channel& zombies) {
    const long long self = getpid();
    DIR* proc = opendir("/proc");
    if (proc == nullptr) {
        return;
    }
    long long kid_count = 0;
    long long zombie_count = 0;
    bool saw_self = false;
    char self_state = 0;
    while (const dirent* item = readdir(proc)) {
        if (item->d_name[0] < '0' || item->d_name[0] > '9') {
            continue;
        }
        const long long pid = std::strtoll(item->d_name, nullptr, 10);
        char state = 0;
        long long ppid = -1;
        if (!proc_state_and_ppid(pid, state, ppid)) {
            continue;
        }
        if (pid == self) {
            saw_self = true;
            self_state = state;
        }
        if (ppid != self) {
            continue;
        }
        ++kid_count;
        if (state == 'Z') {
            ++zombie_count;
        }
    }
    closedir(proc);
    // 自检：本进程必须出现在表里且处于正常态，否则枚举失真。
    if (!saw_self || self_state == 0) {
        return;
    }
    children = known(kid_count);
    zombies = known(zombie_count);
}

#endif

}  // namespace

Sample take_sample(long long t_ms, int round) {
    Sample sample;
    sample.t_ms = t_ms;
    sample.round = round;

#if defined(_WIN32)
    PROCESS_MEMORY_COUNTERS_EX pmc{};
    pmc.cb = sizeof(pmc);
    if (GetProcessMemoryInfo(GetCurrentProcess(), reinterpret_cast<PROCESS_MEMORY_COUNTERS*>(&pmc),
                             sizeof(pmc))) {
        sample.rss_kb = known(static_cast<long long>(pmc.WorkingSetSize / 1024));
    }
    // Windows 没有 POSIX fd 计数面，按 NA 记录（不当 0 参与门限）。
    sample.fds = unknown();
    const long long threads = thread_count_win();
    if (threads >= 0) {
        sample.threads = known(threads);
    }
    DWORD handle_count = 0;
    if (GetProcessHandleCount(GetCurrentProcess(), &handle_count) && handle_count > 0) {
        sample.handles = known(static_cast<long long>(handle_count));
    }
    child_and_zombie_win(sample.children);
    // Windows 无 zombie 进程态，zombie 通道在该平台不可判定（勿当 0 判绿）。
    sample.zombies = unknown();
#elif defined(__APPLE__)
    // RSS 通道口径＝phys_footprint（dirty＋compressed＋swapped），不是
    // task_basic_info.resident_size。判例（2026-12-06，ctest 复跑 #89）：rss 锚每轮真驻留
    // 4 MiB，resident_size 却在中后段被内存压缩打回去（59328→17968 KiB），锚漏抓＝门件
    // 间歇红。phys_footprint 把压缩量计入，驻留物不会凭空消失，与 Instruments/活动监视器
    // 同口径，对产品侧真实泄漏同样成立（取不到时保持 NA，绝不按 0 参与门限）。
    task_vm_info vm_info{};
    mach_msg_type_number_t count = TASK_VM_INFO_COUNT;
    const kern_return_t kr =
        task_info(mach_task_self(), TASK_VM_INFO, reinterpret_cast<task_info_t>(&vm_info), &count);
    if (kr == KERN_SUCCESS && vm_info.phys_footprint > 0) {
        sample.rss_kb = known(static_cast<long long>(vm_info.phys_footprint / 1024));
    }
    const long long fds = count_fds_mac();
    if (fds >= 0) {
        sample.fds = known(fds);
    }
    const long long threads = thread_count_mac();
    if (threads > 0) {
        sample.threads = known(threads);
    }
    // macOS 无 Win32 句柄计数面。
    sample.handles = unknown();
    children_and_zombies_mac(sample.children, sample.zombies);
#else
    const std::string status = read_text_file("/proc/self/status");
    const std::size_t vm = status.find("VmRSS:");
    if (vm != std::string::npos) {
        const std::size_t digits = status.find_first_of("0123456789", vm);
        if (digits != std::string::npos) {
            sample.rss_kb = known(std::strtoll(status.c_str() + digits, nullptr, 10));
        }
    }
    const long long fds = count_dir("/proc/self/fd");
    if (fds > 0) {
        sample.fds = known(fds);
    }
    const long long threads = count_dir("/proc/self/task");
    if (threads > 0) {
        sample.threads = known(threads);
    }
    sample.handles = unknown();
    children_and_zombies_linux(sample.children, sample.zombies);
#endif
    return sample;
}

const char* expected_unavailable(const char* channel) {
#if defined(_WIN32)
    // Win32 没有 POSIX fd 表，也没有 zombie 进程态：这两条通道只能记 NA。
    if (std::strcmp(channel, "fds") == 0) {
        return "no-posix-fd-table";
    }
    if (std::strcmp(channel, "zombies") == 0) {
        return "no-zombie-process-state";
    }
#else
    // POSIX 侧没有 Win32 句柄表。
    if (std::strcmp(channel, "handles") == 0) {
        return "no-win32-handle-table";
    }
#endif
    return nullptr;
}

Channels probe_channels() {
    // 用一次真实采样判定可用性，而不是按平台名硬编码——避免「以为有、其实读不出」。
    const Sample probe = take_sample(0, -1);
    Channels channels;
    channels.rss = probe.rss_kb.readable;
    channels.fd = probe.fds.readable;
    channels.threads = probe.threads.readable;
    channels.handles = probe.handles.readable;
    channels.children = probe.children.readable;
    channels.zombies = probe.zombies.readable;
    return channels;
}

}  // namespace fns::soak
