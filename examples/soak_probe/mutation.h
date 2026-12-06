#pragma once

#include <atomic>
#include <cstdint>
#include <memory>
#include <string>
#include <thread>
#include <vector>

namespace fns::soak {

// 变异锚注入的缺陷形态：人为制造单调增长／残留，用来证明阈值判定真的会红
// （仓库纪律：「必红」须变异实测，不是推理）。
enum class Mutate {
    kNone,
    kRss,     // 每轮驻留一块已写入的内存
    kFd,      // POSIX：每轮保留一个 dup 描述符
    kHandle,  // Windows：每轮保留一个内核事件句柄；POSIX 无该面，改挂线程
    kSlot,    // 每轮建窗不关（live_windows／live_webviews 单调增长）
    kZombie,  // POSIX：子进程退出不回收（僵尸残留）
};

const char* mutate_name(Mutate mutate);
bool parse_mutate(const std::string& text, Mutate& out);
// 本平台能否造出该缺陷形态：造不出时锚必须记「不可判定」，绝不写绿。
bool mutate_supported(Mutate mutate, std::string& why);

// 驻留物持有器：只增不释，进程退出由 OS 统一回收；clear() 供正常收尾时还原。
class Mutation {
   public:
    // 每轮注入一次，返回当前驻留总量（写进日志便于复盘）。
    long long apply(Mutate mutate, int round, std::string& note);
    void clear();
    // kSlot：为真时窗口平面不得关窗。
    bool slot_leak() const { return slot_leak_; }

   private:
    std::vector<std::vector<std::uint8_t>> rss_keepalive_;
    std::vector<int> fd_keepalive_;
    std::vector<long long> zombie_pids_;
    std::vector<void*> handle_keepalive_;
    std::vector<std::thread> thread_keepalive_;
    std::shared_ptr<std::atomic<bool>> threads_stop_;
    bool slot_leak_ = false;
};

}  // namespace fns::soak
