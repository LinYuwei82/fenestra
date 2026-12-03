// 单实例守卫：锁语义、二次启动命令行转发（同进程与跨进程）。
#include <chrono>
#include <condition_variable>
#include <cstdio>
#include <mutex>
#include <string>
#include <string_view>
#include <vector>

#if defined(_WIN32)
#include <process.h>
#else
#include <sys/wait.h>
#include <unistd.h>
#endif

#include "fns/kernel/single_instance.h"

namespace {

int g_failures = 0;

#define CHECK(cond)                                                              \
    do {                                                                         \
        if (!(cond)) {                                                           \
            std::fprintf(stderr, "FAIL %s:%d: %s\n", __FILE__, __LINE__, #cond); \
            ++g_failures;                                                        \
        }                                                                        \
    } while (false)

using fns::kernel::InstanceCommandLine;
using fns::kernel::InstanceState;
using fns::kernel::SingleInstance;

// 每次运行使用唯一 id，避免与并行测试或其他进程冲突。
std::string unique_id(std::string_view suffix) {
    const auto stamp = std::chrono::steady_clock::now().time_since_epoch().count();
    return "fns-si-" + std::to_string(stamp) + "-" + std::string(suffix);
}

bool wait_for(std::condition_variable& cv, std::mutex& mutex, const bool& flag) {
    std::unique_lock<std::mutex> lock(mutex);
    return cv.wait_for(lock, std::chrono::seconds(10), [&] { return flag; });
}

// 启动当前可执行文件作为从实例，验证真实的跨进程转发。
int run_forward_child(const std::string& self, const std::string& app_id,
                      const InstanceCommandLine& args) {
    std::vector<std::string> storage;
    storage.push_back(self);
    storage.push_back("--forward-child");
    storage.push_back(app_id);
    for (const std::string& arg : args) {
        storage.push_back(arg);
    }

#if defined(_WIN32)
    std::vector<const char*> argv;
    for (const std::string& item : storage) {
        argv.push_back(item.c_str());
    }
    argv.push_back(nullptr);
    return static_cast<int>(_spawnv(_P_WAIT, self.c_str(), argv.data()));
#else
    std::vector<char*> argv;
    for (std::string& item : storage) {
        argv.push_back(item.data());
    }
    argv.push_back(nullptr);
    const pid_t pid = ::fork();
    if (pid == 0) {
        ::execv(self.c_str(), argv.data());
        ::_exit(127);
    }
    if (pid < 0) {
        return -1;
    }
    int status = 0;
    if (::waitpid(pid, &status, 0) < 0) {
        return -1;
    }
    return WIFEXITED(status) ? WEXITSTATUS(status) : -1;
#endif
}

}  // namespace

int main(int argc, char** argv) {
    // 子进程模式：确认已有实例后把命令行转发给主实例。
    if (argc >= 3 && std::string_view(argv[1]) == "--forward-child") {
        SingleInstance child(argv[2]);
        if (child.acquire() != InstanceState::Secondary) {
            return 2;
        }
        InstanceCommandLine args;
        for (int i = 3; i < argc; ++i) {
            args.emplace_back(argv[i]);
        }
        return child.forward(args) ? 0 : 3;
    }

    // 锁语义：首个实例为主，后续为从，释放后可重新成为主实例。
    const std::string lock_id = unique_id("lock");
    {
        SingleInstance first(lock_id);
        CHECK(first.acquire() == InstanceState::Primary);
        CHECK(first.is_primary());
        // 重复 acquire 复用首次结果。
        CHECK(first.acquire() == InstanceState::Primary);

        SingleInstance second(lock_id);
        CHECK(second.acquire() == InstanceState::Secondary);
        CHECK(!second.is_primary());
    }
    {
        SingleInstance third(lock_id);
        CHECK(third.acquire() == InstanceState::Primary);
        CHECK(third.is_primary());
    }

    // 空 id 表示未启用单实例。
    {
        SingleInstance disabled("");
        CHECK(disabled.acquire() == InstanceState::Disabled);
        CHECK(!disabled.is_primary());
    }

    // 同进程：主实例监听、从实例转发，参数原样保留（含空参数与 UTF-8）。
    {
        const std::string id = unique_id("local");
        SingleInstance primary(id);
        CHECK(primary.acquire() == InstanceState::Primary);

        std::mutex mutex;
        std::condition_variable cv;
        InstanceCommandLine received;
        bool got = false;
        CHECK(primary.listen([&](InstanceCommandLine args) {
            std::lock_guard<std::mutex> lock(mutex);
            received = std::move(args);
            got = true;
            cv.notify_all();
        }));
        // 主实例只允许启动一次监听。
        CHECK(!primary.listen([](InstanceCommandLine) {}));

        SingleInstance secondary(id);
        CHECK(secondary.acquire() == InstanceState::Secondary);
        const InstanceCommandLine payload = {"fenestra://open/file?x=1", "", "路径 with space"};
        CHECK(secondary.forward(payload));
        CHECK(wait_for(cv, mutex, got));
        CHECK(received == payload);
    }

    // 跨进程：从实例进程转发后正常退出，主实例收到完整命令行。
    {
        const std::string id = unique_id("process");
        SingleInstance primary(id);
        CHECK(primary.acquire() == InstanceState::Primary);

        std::mutex mutex;
        std::condition_variable cv;
        InstanceCommandLine received;
        bool got = false;
        CHECK(primary.listen([&](InstanceCommandLine args) {
            std::lock_guard<std::mutex> lock(mutex);
            received = std::move(args);
            got = true;
            cv.notify_all();
        }));

        const InstanceCommandLine payload = {"fenestra://open/from-child?q=1", "second"};
        CHECK(run_forward_child(argv[0], id, payload) == 0);
        CHECK(wait_for(cv, mutex, got));
        CHECK(received == payload);
    }

    // 锁被占用却没有监听端时，转发必须失败而不是假装成功。
    {
        const std::string id = unique_id("orphan");
        SingleInstance orphan(id);
        CHECK(orphan.acquire() == InstanceState::Primary);
        CHECK(!orphan.forward({"fenestra://open"}));
    }

    // 让位（§13.1，relaunch 交接）：release 停监听+放锁，幂等；新实例竞取成功，
    // 同对象 release 后可重新 acquire。
    {
        const std::string id = unique_id("release");
        SingleInstance yielding(id);
        CHECK(yielding.acquire() == InstanceState::Primary);
        CHECK(yielding.listen([](InstanceCommandLine) {}));

        yielding.release();
        yielding.release();  // 幂等，不崩不阻塞。
        CHECK(!yielding.is_primary());

        // release 复位记忆（attempted）后可重竞取：promoted 占锁时为 Secondary。
        SingleInstance promoted(id);
        CHECK(promoted.acquire() == InstanceState::Primary);
        CHECK(yielding.acquire() == InstanceState::Secondary);
        yielding.release();  // 让位对 Secondary 同样幂等。
        promoted.release();
        CHECK(yielding.acquire() == InstanceState::Primary);
        yielding.release();
    }

    std::printf("single_instance_test: %s\n", g_failures == 0 ? "ALL PASS" : "FAIL");
    return g_failures == 0 ? 0 : 1;
}
