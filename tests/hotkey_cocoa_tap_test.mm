// macOS 真触试用例（#8 WP1）：CGEventTap 会话监听 + HID 级自注入按键，验证
// 命中恰一次、自动重复被过滤、回调落主线程、注销后静默。
// 无辅助功能权限时返回 77 跳过（ctest SKIP_RETURN_CODE 77）——权限在
// 「系统设置 → 隐私与安全性 → 辅助功能」按宿主进程授予，真机验收档见
// docs/capability-matrix.md §3.12。
#include <ApplicationServices/ApplicationServices.h>
#include <dispatch/dispatch.h>

#include <atomic>
#include <chrono>
#include <cstdio>
#include <memory>
#include <thread>

#include "fns/kernel/platform.h"

namespace {

int g_failures = 0;

#define CHECK(cond)                                                              \
    do {                                                                         \
        if (!(cond)) {                                                           \
            std::fprintf(stderr, "FAIL %s:%d: %s\n", __FILE__, __LINE__, #cond); \
            ++g_failures;                                                        \
        }                                                                        \
    } while (false)

// Ctrl+Alt+Shift+F16：避开常见系统/应用保留组合。kVK_F16 = 0x6A。
constexpr CGKeyCode kSmokeKeycode = 0x6A;
constexpr CGEventFlags kSmokeFlags =
    kCGEventFlagMaskControl | kCGEventFlagMaskAlternate | kCGEventFlagMaskShift;

void post_keydown(bool autorepeat) {
    CGEventRef event = CGEventCreateKeyboardEvent(nullptr, kSmokeKeycode, true);
    if (event == nullptr) {
        return;
    }
    CGEventSetFlags(event, kSmokeFlags);
    if (autorepeat) {
        CGEventSetIntegerValueField(event, kCGKeyboardEventAutorepeat, 1);
    }
    // HID 级注入：会话 tap 能看到本进程合成事件（与真实按键同路）。
    CGEventPost(kCGHIDEventTap, event);
    CFRelease(event);
}

}  // namespace

int main() {
    using fns::kernel::Platform;
    using fns::kernel::Status;

    if (!AXIsProcessTrusted()) {
        std::fprintf(stderr, "no Accessibility permission for hotkey tap; skipping\n");
        return 77;
    }
    auto platform = fns::kernel::make_cocoa_platform();
    if (!platform->hotkey_supported()) {
        std::fprintf(stderr, "cocoa hotkey backend reports unsupported; skipping\n");
        return 77;
    }

    const std::thread::id main_thread = std::this_thread::get_id();
    std::atomic<int> hits{0};
    std::thread::id hit_thread;
    const Status registered = platform->register_hotkey("smoke", "Ctrl+Alt+Shift+F16", [&] {
        hit_thread = std::this_thread::get_id();
        hits.fetch_add(1);
    });
    if (registered == Status::Forbidden) {
        std::fprintf(stderr, "tap rejected: accessibility not granted; skipping\n");
        return 77;
    }
    CHECK(registered == Status::Ok);
    if (registered != Status::Ok) {
        return 1;
    }

    // 注入线程独立于主线程：延迟注入普通 + 自动重复事件各一发，随后回主线程
    // 校验并退出。任何路径都保证 quit（校验失败同样收尾）。
    auto* hits_ref = &hits;
    Platform* platform_ref = platform.get();
    std::thread injector([&, hits_ref, platform_ref] {
        std::this_thread::sleep_for(std::chrono::milliseconds(400));
        post_keydown(false);
        post_keydown(true);  // 应被 autorepeat 过滤，不计数
        std::this_thread::sleep_for(std::chrono::milliseconds(600));
        dispatch_async(dispatch_get_main_queue(), ^{
          CHECK(hits_ref->load() == 1);
          CHECK(hit_thread == main_thread);
          CHECK(platform_ref->unregister_hotkey("smoke"));
          // 注销后再注入：不得再触发。
          post_keydown(false);
          dispatch_async(dispatch_get_main_queue(), ^{
            CHECK(hits_ref->load() == 1);
            platform_ref->quit();
          });
        });
    });

    const int exit_code = platform->run();
    injector.join();
    CHECK(exit_code == 0);

    std::printf("hotkey_cocoa_tap_test: %s\n", g_failures == 0 ? "ALL PASS" : "FAIL");
    return g_failures == 0 ? 0 : 1;
}
