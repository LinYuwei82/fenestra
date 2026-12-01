#if !defined(_WIN32)

#include "plugin_host_transport.h"

#include <algorithm>
#include <cerrno>
#include <chrono>
#include <cstddef>
#include <cstdint>
#include <cstring>
#include <filesystem>
#include <memory>
#include <span>
#include <string>
#include <thread>
#include <vector>

#include <fcntl.h>
#include <signal.h>
#include <spawn.h>
#include <sys/socket.h>
#include <sys/types.h>
#include <sys/wait.h>
#include <unistd.h>

extern char** environ;

namespace fns::kernel::detail {
namespace {

// 父进程侧：socketpair 的一端 + 子进程 pid。
class PosixTransport final : public HostTransport {
   public:
    PosixTransport(int fd, pid_t pid) : fd_(fd), pid_(pid) {}

    ~PosixTransport() override {
        close_write();
        if (!wait(1000)) {
            terminate();
            (void)wait(2000);
        }
        close();
    }

    std::ptrdiff_t read(std::span<std::byte> out) override {
        if (fd_ < 0 || out.empty()) {
            return -1;
        }
        for (;;) {
            const ssize_t received = ::read(fd_, out.data(), out.size());
            if (received < 0) {
                if (errno == EINTR) {
                    continue;
                }
                return -1;
            }
            return static_cast<std::ptrdiff_t>(received);
        }
    }

    bool write_all(std::span<const std::byte> bytes) override {
        if (fd_ < 0) {
            return false;
        }
        std::size_t offset = 0;
        while (offset < bytes.size()) {
            const ssize_t written = ::write(fd_, bytes.data() + offset, bytes.size() - offset);
            if (written < 0) {
                if (errno == EINTR) {
                    continue;
                }
                return false;
            }
            offset += static_cast<std::size_t>(written);
        }
        return true;
    }

    void close_write() override {
        if (fd_ >= 0) {
            // 只关写方向，让子进程读到 EOF；读方向保留到 close()。
            (void)::shutdown(fd_, SHUT_WR);
        }
    }

    void close() override {
        if (fd_ >= 0) {
            (void)::close(fd_);
            fd_ = -1;
        }
    }

    void terminate() override {
        if (pid_ > 0) {
            (void)::kill(pid_, SIGKILL);
        }
    }

    bool wait(int timeout_ms) override {
        if (pid_ <= 0) {
            return true;
        }
        const auto deadline =
            std::chrono::steady_clock::now() + std::chrono::milliseconds(timeout_ms);
        for (;;) {
            int status = 0;
            const pid_t result = ::waitpid(pid_, &status, WNOHANG);
            if (result == pid_) {
                pid_ = -1;
                return true;
            }
            if (result < 0 && errno != EINTR) {
                pid_ = -1;
                return true;
            }
            if (std::chrono::steady_clock::now() >= deadline) {
                return false;
            }
            std::this_thread::sleep_for(std::chrono::milliseconds(2));
        }
    }

   private:
    int fd_ = -1;
    pid_t pid_ = -1;
};

// 宿主侧：fd 0/1 就是 socketpair 的子端。
class PosixStdioTransport final : public HostTransport {
   public:
    std::ptrdiff_t read(std::span<std::byte> out) override {
        if (out.empty()) {
            return -1;
        }
        for (;;) {
            const ssize_t received = ::read(STDIN_FILENO, out.data(), out.size());
            if (received < 0) {
                if (errno == EINTR) {
                    continue;
                }
                return -1;
            }
            return static_cast<std::ptrdiff_t>(received);
        }
    }

    bool write_all(std::span<const std::byte> bytes) override {
        std::size_t offset = 0;
        while (offset < bytes.size()) {
            const ssize_t written =
                ::write(STDOUT_FILENO, bytes.data() + offset, bytes.size() - offset);
            if (written < 0) {
                if (errno == EINTR) {
                    continue;
                }
                return false;
            }
            offset += static_cast<std::size_t>(written);
        }
        return true;
    }

    void close_write() override {}
    void close() override {}
    void terminate() override { ::_exit(1); }
    bool wait(int) override { return true; }
};

}  // namespace

std::unique_ptr<HostTransport> spawn_host_process(const HostProcessArgs& args, std::string& error) {
    const std::filesystem::path& executable = args.executable;
    int fds[2] = {-1, -1};
    if (::socketpair(AF_UNIX, SOCK_STREAM, 0, fds) != 0) {
        error = std::string("socketpair failed: ") + std::strerror(errno);
        return nullptr;
    }
    (void)::fcntl(fds[0], F_SETFD, FD_CLOEXEC);

    posix_spawn_file_actions_t actions;
    posix_spawn_file_actions_init(&actions);
    // 子端复制到标准输入输出后关闭原 fd；父端在子进程里必须不可见。
    posix_spawn_file_actions_adddup2(&actions, fds[1], STDIN_FILENO);
    posix_spawn_file_actions_adddup2(&actions, fds[1], STDOUT_FILENO);
    if (fds[0] > STDERR_FILENO) {
        posix_spawn_file_actions_addclose(&actions, fds[0]);
    }
    if (fds[1] > STDERR_FILENO) {
        posix_spawn_file_actions_addclose(&actions, fds[1]);
    }

    std::string path = executable.string();
    std::vector<std::string> argument_storage;
    argument_storage.push_back(path);
    argument_storage.emplace_back("--fns-plugin-host");
    if (args.heartbeat_ms > 0) {
        argument_storage.push_back("--heartbeat-ms=" + std::to_string(args.heartbeat_ms));
    }
    if (args.max_memory_mb > 0) {
        argument_storage.push_back("--memory-mb=" + std::to_string(args.max_memory_mb));
    }
    if (args.max_cpu_seconds > 0) {
        argument_storage.push_back("--cpu-seconds=" + std::to_string(args.max_cpu_seconds));
    }
    if (!args.log_path.empty()) {
        argument_storage.push_back("--log=" + args.log_path.string());
    }
    std::vector<char*> argv;
    argv.reserve(argument_storage.size() + 1);
    for (std::string& argument : argument_storage) {
        argv.push_back(argument.data());
    }
    argv.push_back(nullptr);

    pid_t pid = -1;
    const int spawned = ::posix_spawn(&pid, path.c_str(), &actions, nullptr, argv.data(), environ);
    posix_spawn_file_actions_destroy(&actions);

    if (spawned != 0) {
        error = std::string("posix_spawn failed: ") + std::strerror(spawned);
        (void)::close(fds[0]);
        (void)::close(fds[1]);
        return nullptr;
    }
    (void)::close(fds[1]);
    return std::make_unique<PosixTransport>(fds[0], pid);
}

std::unique_ptr<HostTransport> make_stdio_transport() {
    return std::make_unique<PosixStdioTransport>();
}

}  // namespace fns::kernel::detail

#endif  // !_WIN32
