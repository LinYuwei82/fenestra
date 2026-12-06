#include "mutation.h"

#include <chrono>

#if defined(_WIN32)
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#include <windows.h>
#else
#include <unistd.h>

#include <cstdlib>
#if defined(FNS_SOAK_DEBUG_ZOMBIE)
#include <sys/wait.h>
#endif
#endif

namespace fns::soak {
namespace {
// 每轮驻留量：RSS 锚单轮 4 MiB，短档（十几轮）也能同时跨过增量门限与单调段门限。
constexpr std::size_t kRssChunk = 4u * 1024u * 1024u;
}  // namespace

const char* mutate_name(Mutate mutate) {
    switch (mutate) {
        case Mutate::kNone:
            return "none";
        case Mutate::kRss:
            return "rss";
        case Mutate::kFd:
            return "fd";
        case Mutate::kHandle:
            return "handle";
        case Mutate::kSlot:
            return "slot";
        case Mutate::kZombie:
            return "zombie";
    }
    return "none";
}

bool parse_mutate(const std::string& text, Mutate& out) {
    if (text == "none") {
        out = Mutate::kNone;
    } else if (text == "rss") {
        out = Mutate::kRss;
    } else if (text == "fd") {
        out = Mutate::kFd;
    } else if (text == "handle") {
        out = Mutate::kHandle;
    } else if (text == "slot") {
        out = Mutate::kSlot;
    } else if (text == "zombie") {
        out = Mutate::kZombie;
    } else {
        return false;
    }
    return true;
}

bool mutate_supported(Mutate mutate, std::string& why) {
    switch (mutate) {
        case Mutate::kFd:
#if defined(_WIN32)
            why = "Win32 无 POSIX fd 表，fds 通道本平台为 NA";
            return false;
#endif
            break;
        case Mutate::kZombie:
#if !defined(FNS_SOAK_DEBUG_ZOMBIE)
            why = "未开 FNS_SOAK_DEBUG_ZOMBIE：不主动造僵尸";
            return false;
#elif defined(_WIN32)
            why = "Win32 无 zombie 进程态";
            return false;
#endif
            break;
        case Mutate::kHandle:
            // Windows 造句柄；POSIX 没有句柄表，改挂线程（同形状的可判定替代通道）。
            break;
        default:
            break;
    }
    (void)why;  // 走到这里＝本平台造得出该缺陷形态，无需给原因。
    return true;
}

long long Mutation::apply(Mutate mutate, int round, std::string& note) {
    switch (mutate) {
        case Mutate::kRss: {
            std::vector<std::uint8_t> block(kRssChunk, 0);
            // 首尾各写一次，确保页面真的驻留而非全零共享页。
            block.front() = static_cast<std::uint8_t>(round & 0xff);
            block.back() = static_cast<std::uint8_t>((round >> 8) & 0xff);
            rss_keepalive_.push_back(std::move(block));
            note = "rss_blocks=" + std::to_string(rss_keepalive_.size());
            return static_cast<long long>(rss_keepalive_.size()) *
                   static_cast<long long>(kRssChunk / 1024);
        }
        case Mutate::kFd: {
#if !defined(_WIN32)
            const int copy = ::dup(STDERR_FILENO);
            if (copy >= 0) {
                fd_keepalive_.push_back(copy);
            }
#endif
            note = "fd_kept=" + std::to_string(fd_keepalive_.size());
            return static_cast<long long>(fd_keepalive_.size());
        }
        case Mutate::kHandle: {
#if defined(_WIN32)
            HANDLE event = CreateEventW(nullptr, FALSE, FALSE, nullptr);
            if (event != nullptr) {
                handle_keepalive_.push_back(event);
            }
#else
            if (!threads_stop_) {
                threads_stop_ = std::make_shared<std::atomic<bool>>(false);
            }
            const std::shared_ptr<std::atomic<bool>> stop = threads_stop_;
            thread_keepalive_.emplace_back([stop] {
                while (!stop->load()) {
                    std::this_thread::sleep_for(std::chrono::milliseconds(50));
                }
            });
#endif
            note = "handle_kept=" + std::to_string(handle_keepalive_.size() +
                                                    thread_keepalive_.size());
            return static_cast<long long>(handle_keepalive_.size() + thread_keepalive_.size());
        }
        case Mutate::kSlot:
            slot_leak_ = true;
            note = "slot_leak=1";
            return 0;
        case Mutate::kZombie: {
#if defined(FNS_SOAK_DEBUG_ZOMBIE) && !defined(_WIN32)
            // 与产品代码相反的做法：fork 后子进程立即退出、父进程不 waitpid，
            // 观察采样器能否把残留僵尸计入僵尸通道（leak_probe 同款调试注入）。
            const pid_t pid = ::fork();
            if (pid == 0) {
                ::_exit(0);
            }
            if (pid > 0) {
                zombie_pids_.push_back(static_cast<long long>(pid));
            }
#endif
            note = "zombie_kept=" + std::to_string(zombie_pids_.size());
            return static_cast<long long>(zombie_pids_.size());
        }
        case Mutate::kNone:
            break;
    }
    return 0;
}

void Mutation::clear() {
    rss_keepalive_.clear();
    for (const int fd : fd_keepalive_) {
#if !defined(_WIN32)
        ::close(fd);
#else
        (void)fd;
#endif
    }
    fd_keepalive_.clear();
#if defined(_WIN32)
    for (void* handle : handle_keepalive_) {
        CloseHandle(static_cast<HANDLE>(handle));
    }
#endif
    handle_keepalive_.clear();
    if (threads_stop_) {
        threads_stop_->store(true);
    }
    for (std::thread& thread : thread_keepalive_) {
        if (thread.joinable()) {
            thread.join();
        }
    }
    thread_keepalive_.clear();
#if defined(FNS_SOAK_DEBUG_ZOMBIE) && !defined(_WIN32)
    for (const long long pid : zombie_pids_) {
        // 收尾回收，避免自己变成上一轮判定的残留。
        int status = 0;
        (void)::waitpid(static_cast<pid_t>(pid), &status, 0);
    }
#endif
    zombie_pids_.clear();
    slot_leak_ = false;
}

}  // namespace fns::soak
