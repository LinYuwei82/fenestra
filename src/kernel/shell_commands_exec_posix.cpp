// shell 命令 POSIX 执行半段（#9）：fork/exec 数组参数（绝不拼 shell 字符串，
// §2 D2）；run_capture 超时主动杀＋回收（§2 D4 无孤儿）；spawn 双 fork 脱管
// （子交 init 回收，无僵尸堆积）。升级杀序照 dev_server 判例（SIGTERM→有界
// 等待→SIGKILL）。
#include "shell_commands_exec.h"

#include <fcntl.h>
#include <poll.h>
#include <signal.h>
#include <sys/wait.h>
#include <unistd.h>

#include <atomic>
#include <cerrno>
#include <chrono>
#include <cstdlib>
#include <cstring>
#include <mutex>
#include <string>
#include <thread>
#include <unordered_set>
#include <vector>

#if defined(__APPLE__)
#include <mach-o/dyld.h>
#endif

namespace fns::kernel::shell_detail {
namespace {

std::mutex g_managed_mutex;
std::unordered_set<unsigned long long> g_managed_pids;

std::string env_or(const char* name, const std::string& fallback) {
    const char* value = std::getenv(name);
    return (value != nullptr && *value != '\0') ? std::string(value) : fallback;
}

// 程序定位：fixed＝path 原样；path＝PATH 逐目录探可执行文件。
// 返回绝对路径；失败给 NotFound 三要素。
std::expected<std::string, CommandError> locate(const ShellProgram& program) {
    if (!program.resolve_from_path) {
        if (program.path.empty() || ::access(program.path.c_str(), X_OK) != 0) {
            return std::unexpected(
                CommandError{Status::NotFound,
                             "程序 '" + program.path +
                                 "' 不存在或不可执行。修复：核对 Fenestra.toml [[shell.allowed]] "
                                 "该条目的 path。"});
        }
        return program.path;
    }
    std::string path_env = env_or("PATH", "/usr/local/bin:/usr/bin:/bin");
    std::size_t start = 0;
    while (start <= path_env.size()) {
        const std::size_t sep = path_env.find(':', start);
        const std::string dir =
            path_env.substr(start, sep == std::string::npos ? std::string::npos : sep - start);
        if (!dir.empty()) {
            std::string candidate = dir + "/" + program.path;
            if (::access(candidate.c_str(), X_OK) == 0) {
                return candidate;
            }
        }
        if (sep == std::string::npos) {
            break;
        }
        start = sep + 1;
    }
    return std::unexpected(
        CommandError{Status::NotFound, "命令 '" + program.path +
                                           "' 在 PATH 中不可得。修复：确认程序已安装，"
                                           "或把条目改为绝对路径（resolve = \"fixed\"）。"});
}

std::vector<char*> build_argv(const std::string& program, const std::vector<std::string>& args,
                              std::vector<std::string>& storage) {
    storage.reserve(args.size() + 2);
    storage.push_back(program);
    for (const std::string& arg : args) {
        storage.push_back(arg);
    }
    std::vector<char*> argv;
    argv.reserve(storage.size() + 1);
    for (std::string& item : storage) {
        argv.push_back(item.data());
    }
    argv.push_back(nullptr);
    return argv;
}

void close_inherited(int keep1, int keep2) {
    // 关掉除 stdin/stdout/stderr 与两个保留 fd 之外的全部描述符（子进程侧）。
    long max = ::sysconf(_SC_OPEN_MAX);
    if (max <= 0 || max > 65536) {
        max = 1024;  // 无限 rlimit 下 sysconf 可能返回巨大值，钳位防长循环。
    }
    for (int fd = 3; fd < static_cast<int>(max); ++fd) {
        if (fd != keep1 && fd != keep2) {
            ::close(fd);
        }
    }
}

// 读尽 fd：cap 之前入 out，超出部分继续读但丢弃（防管道满把子进程卡死）。
// 子进程回收后（child_done）若仍无数据可读即返回——后裔进程可能长期持有
// 写端，不能无限等 EOF（Worker 线程卡死防护）。
void drain_pipe(int fd, std::size_t cap, std::string& out, bool& truncated,
                const std::atomic<bool>& child_done) {
    truncated = false;
    char buffer[4096];
    while (true) {
        struct pollfd pfd;
        pfd.fd = fd;
        pfd.events = POLLIN;
        const int ready = ::poll(&pfd, 1, 100);
        if (ready < 0) {
            if (errno == EINTR) {
                continue;
            }
            return;
        }
        if (ready == 0) {
            if (child_done.load()) {
                return;
            }
            continue;
        }
        const ssize_t got = ::read(fd, buffer, sizeof(buffer));
        if (got > 0) {
            const std::size_t remain = cap > out.size() ? cap - out.size() : 0;
            out.append(buffer, remain >= static_cast<std::size_t>(got)
                                   ? static_cast<std::size_t>(got)
                                   : remain);
            if (remain < static_cast<std::size_t>(got)) {
                truncated = true;
            }
            continue;
        }
        if (got < 0 && errno == EINTR) {
            continue;
        }
        return;  // EOF 或错误
    }
}

int wait_with_deadline(pid_t pid, int timeout_ms, bool* timed_out) {
    // 轮询 WNOHANG（plugin host posix 判例）：返回 waitpid 结果；超时先
    // SIGTERM，有界等待后 SIGKILL，保证返回时进程已回收（§2 D4）。
    const auto deadline = std::chrono::steady_clock::now() + std::chrono::milliseconds(timeout_ms);
    while (true) {
        int status = 0;
        const pid_t done = ::waitpid(pid, &status, WNOHANG);
        if (done == pid) {
            *timed_out = false;
            return status;
        }
        if (done < 0) {
            *timed_out = false;
            return -1;
        }
        if (std::chrono::steady_clock::now() >= deadline) {
            break;
        }
        std::this_thread::sleep_for(std::chrono::milliseconds(10));
    }
    ::kill(pid, SIGTERM);
    for (int waited = 0; waited < 1000; waited += 50) {
        int status = 0;
        if (::waitpid(pid, &status, WNOHANG) == pid) {
            *timed_out = true;
            return status;
        }
        std::this_thread::sleep_for(std::chrono::milliseconds(50));
    }
    ::kill(pid, SIGKILL);
    int status = 0;
    ::waitpid(pid, &status, 0);
    *timed_out = true;
    return status;
}

int exit_code_of(int wait_status) {
    if (wait_status < 0) {
        return -1;
    }
    if (WIFEXITED(wait_status)) {
        return WEXITSTATUS(wait_status);
    }
    if (WIFSIGNALED(wait_status)) {
        return -WTERMSIG(wait_status);
    }
    return -1;
}

}  // namespace

std::expected<ShellRunOutcome, CommandError> run_capture(const ShellProgram& program,
                                                         const std::vector<std::string>& args,
                                                         std::size_t max_output_bytes,
                                                         int timeout_ms) {
    auto located = locate(program);
    if (!located) {
        return std::unexpected(located.error());
    }
    int out_pipe[2] = {-1, -1};
    int err_pipe[2] = {-1, -1};
    if (::pipe(out_pipe) != 0 || ::pipe(err_pipe) != 0) {
        const int code = errno;
        return std::unexpected(
            CommandError{Status::Failed, "创建管道失败：" + std::string(std::strerror(code))});
    }
    const pid_t child = ::fork();
    if (child < 0) {
        const int code = errno;
        return std::unexpected(
            CommandError{Status::Failed, "fork 失败：" + std::string(std::strerror(code))});
    }
    if (child == 0) {
        ::setsid();
        ::dup2(out_pipe[1], STDOUT_FILENO);
        ::dup2(err_pipe[1], STDERR_FILENO);
        ::close(out_pipe[0]);
        ::close(out_pipe[1]);
        ::close(err_pipe[0]);
        ::close(err_pipe[1]);
        close_inherited(-1, -1);
        std::vector<std::string> storage;
        std::vector<char*> argv = build_argv(*located, args, storage);
        ::execv(located->c_str(), argv.data());
        ::_exit(127);
    }
    ::close(out_pipe[1]);
    ::close(err_pipe[1]);

    ShellRunOutcome outcome;
    std::atomic<bool> child_done{false};
    std::thread out_reader([&, fd = out_pipe[0]] {
        drain_pipe(fd, max_output_bytes, outcome.stdout_text, outcome.stdout_truncated, child_done);
    });
    std::thread err_reader([&, fd = err_pipe[0]] {
        drain_pipe(fd, max_output_bytes, outcome.stderr_text, outcome.stderr_truncated, child_done);
    });
    const int status = wait_with_deadline(child, timeout_ms, &outcome.timed_out);
    child_done.store(true);
    out_reader.join();
    err_reader.join();
    ::close(out_pipe[0]);
    ::close(err_pipe[0]);
    outcome.exit_code = exit_code_of(status);
    return outcome;
}

std::expected<unsigned long long, CommandError> spawn_detached(
    const ShellProgram& program, const std::vector<std::string>& args) {
    auto located = locate(program);
    if (!located) {
        return std::unexpected(located.error());
    }
    int pid_pipe[2] = {-1, -1};
    if (::pipe(pid_pipe) != 0) {
        const int code = errno;
        return std::unexpected(
            CommandError{Status::Failed, "创建管道失败：" + std::string(std::strerror(code))});
    }
    const pid_t child = ::fork();
    if (child < 0) {
        const int code = errno;
        ::close(pid_pipe[0]);
        ::close(pid_pipe[1]);
        return std::unexpected(
            CommandError{Status::Failed, "fork 失败：" + std::string(std::strerror(code))});
    }
    if (child == 0) {
        // 双 fork：中间进程立即退出，真正进程由 init 回收（无僵尸）。孙进程
        // 把自身 pid 经管道交回后 exec，stdio 挂 /dev/null（§2 D3）。
        ::setsid();
        const pid_t grand = ::fork();
        if (grand < 0) {
            ::close(pid_pipe[0]);
            ::close(pid_pipe[1]);
            ::_exit(127);
        }
        if (grand > 0) {
            ::close(pid_pipe[0]);
            ::close(pid_pipe[1]);
            ::_exit(0);
        }
        ::close(pid_pipe[0]);
        const std::string payload = std::to_string(static_cast<unsigned long long>(::getpid()));
        const ssize_t written = ::write(pid_pipe[1], payload.data(), payload.size());
        ::close(pid_pipe[1]);
        const int devnull = ::open("/dev/null", O_RDWR);
        if (devnull >= 0) {
            ::dup2(devnull, STDIN_FILENO);
            ::dup2(devnull, STDOUT_FILENO);
            ::dup2(devnull, STDERR_FILENO);
            if (devnull > STDERR_FILENO) {
                ::close(devnull);
            }
        }
        close_inherited(-1, -1);
        std::vector<std::string> storage;
        std::vector<char*> argv = build_argv(*located, args, storage);
        ::execv(located->c_str(), argv.data());
        (void)written;
        ::_exit(127);
    }
    ::close(pid_pipe[1]);
    int status = 0;
    ::waitpid(child, &status, 0);
    char buffer[32] = {0};
    std::size_t filled = 0;
    while (filled < sizeof(buffer) - 1) {
        const ssize_t got = ::read(pid_pipe[0], buffer + filled, sizeof(buffer) - 1 - filled);
        if (got <= 0) {
            break;
        }
        filled += static_cast<std::size_t>(got);
    }
    ::close(pid_pipe[0]);
    if (filled == 0) {
        return std::unexpected(
            CommandError{Status::Failed, "sidecar 进程启动握手失败（孙进程未回传 pid 即终止）。"});
    }
    const unsigned long long grand_pid =
        std::strtoul(std::string(buffer, filled).c_str(), nullptr, 10);
    {
        std::lock_guard<std::mutex> lock(g_managed_mutex);
        g_managed_pids.insert(grand_pid);
    }
    return grand_pid;
}

std::expected<std::string, CommandError> kill_managed_pid(unsigned long long pid) {
    bool managed = false;
    {
        std::lock_guard<std::mutex> lock(g_managed_mutex);
        managed = g_managed_pids.erase(pid) > 0;
    }
    if (!managed) {
        return std::string();  // 表外＝not-managed（无副作用）。
    }
    if (::kill(static_cast<pid_t>(pid), 0) != 0 && errno == ESRCH) {
        return std::string("already-exited");
    }
    ::kill(static_cast<pid_t>(pid), SIGTERM);
    for (int waited = 0; waited < 1000; waited += 50) {
        if (::kill(static_cast<pid_t>(pid), 0) != 0 && errno == ESRCH) {
            return std::string("killed");
        }
        std::this_thread::sleep_for(std::chrono::milliseconds(50));
    }
    ::kill(static_cast<pid_t>(pid), SIGKILL);
    return std::string("killed");
}

std::string app_dir_utf8() {
    char buffer[4096];
#if defined(__APPLE__)
    uint32_t size = sizeof(buffer);
    if (::_NSGetExecutablePath(buffer, &size) != 0) {
        return std::string();
    }
    std::string path(buffer);
    // .app 打包形态取 Contents（bundle Resources 上层，§2 D6）；散排形态取 exe 目录。
    const std::size_t macos_dir = path.rfind("/Contents/MacOS/");
    if (macos_dir != std::string::npos) {
        return path.substr(0, macos_dir + std::string_view("/Contents").size());
    }
    const std::size_t slash = path.rfind('/');
    return slash == std::string::npos ? std::string() : path.substr(0, slash);
#else
    const ssize_t got = ::readlink("/proc/self/exe", buffer, sizeof(buffer) - 1);
    if (got <= 0) {
        return std::string();
    }
    buffer[got] = '\0';
    std::string path(buffer);
    const std::size_t slash = path.rfind('/');
    return slash == std::string::npos ? std::string() : path.substr(0, slash);
#endif
}

}  // namespace fns::kernel::shell_detail
