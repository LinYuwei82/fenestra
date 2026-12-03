// macOS 窗口所有权回归：NSWindow 默认 releasedWhenClosed=YES 会在 close 后
// 由 AppKit 额外释放，而 CocoaWindow 仍由 ARC/C++ 持有并可能在 exit 的
// Runtime 析构中再次 close。关于页窗口没有应用外壳补设 NO，曾稳定触发
// objc_msgSend(close) -> CocoaWindow::~CocoaWindow 的 SIGSEGV。
//
// 子进程运行真实 Runtime；父进程等待退出，避免预期崩溃直接杀死测试进程。
#import <Cocoa/Cocoa.h>

#include <cstdio>
#include <cstring>
#include <memory>
#include <string>
#include <string_view>

#include "fns/kernel/runtime.h"

namespace {

std::unique_ptr<fns::kernel::Runtime> g_runtime;
bool g_ownership_failed = false;
bool g_slot_failed = false;

void later(double seconds, dispatch_block_t block) {
    dispatch_after(dispatch_time(DISPATCH_TIME_NOW, static_cast<int64_t>(seconds * NSEC_PER_SEC)),
                   dispatch_get_main_queue(), block);
}

int run_child(const char* scenario) {
    fns::kernel::RuntimeConfig config;
    config.app_id = "fenestra.cocoa_window_lifetime_test";
    config.window.title = "Window Lifetime Test";
    config.window.width = 640;
    config.window.height = 480;
    config.start_html = "<!doctype html><html><body>window lifetime</body></html>";
    config.crash_handler_enabled = false;
    config.quit_guard.enabled = false;
    // 主窗口用例需要在关闭后继续存活到统一的 terminate/reset 检查点。
    config.exit_on_last_window_closed = false;

    g_runtime = std::make_unique<fns::kernel::Runtime>(config, fns::kernel::make_cocoa_platform());
    if (!g_runtime->initialize()) {
        std::fprintf(stderr, "INIT_FAILED\n");
        return 2;
    }
    // 不抢前台焦点；窗口、WebView、runloop 和 terminate 路径保持真实。
    [NSApp setActivationPolicy:NSApplicationActivationPolicyAccessory];

    const std::string mode = scenario;
    const bool about = mode.rfind("close-about", 0) == 0;
    const bool reuse = mode == "about-reuse";
    later(0.5, ^{
      if (reuse) {
          // 两次打开关于窗应复用同一槽位，而不是堆积窗口与 WKWebView。
          std::fprintf(stderr, "SHOW_ABOUT\n");
          if (!g_runtime->show_about_window() || !g_runtime->show_about_window()) {
              std::fprintf(stderr, "SHOW_ABOUT_FAILED\n");
              std::exit(3);
          }
          std::fprintf(stderr, "ABOUT_REUSE_COUNT=%zu\n", g_runtime->window_count());
          return;
      }
      if (!about) {
          return;
      }
      std::fprintf(stderr, "SHOW_ABOUT\n");
      if (!g_runtime->show_about_window()) {
          std::fprintf(stderr, "SHOW_ABOUT_FAILED\n");
          std::exit(3);
      }
    });

    later(1.2, ^{
      NSWindow* window = about ? [NSApp keyWindow] : [NSApp mainWindow];
      if (window == nil) {
          // 不抢焦点的辅助进程里 mainWindow 可能尚未成为 key；回退到首个
          // 含 WebView 的真实宿主窗口。
          for (NSWindow* candidate in NSApp.windows) {
              if (candidate.contentView != nil && candidate.isVisible) {
                  window = candidate;
                  break;
              }
          }
      }
      if (window == nil) {
          std::fprintf(stderr, "TARGET_WINDOW_MISSING about=%d\n", about ? 1 : 0);
          std::exit(6);
      }
      std::fprintf(stderr, "CLOSE_WINDOW title=%s releasedWhenClosed=%d\n",
                   window.title.UTF8String ?: "", window.releasedWhenClosed ? 1 : 0);
      if (window.releasedWhenClosed) {
          g_ownership_failed = true;
          std::fprintf(stderr, "OWNERSHIP_CHECK_FAILED releasedWhenClosed=YES\n");
      }

      if (mode == "close-about-native-terminate" || mode == "close-main-native-terminate" ||
          mode == "close-about-native-slot-detach" || mode == "close-main-native-suspend") {
          [window performClose:nil];
      } else {
          if (!g_runtime->close_window(about ? 1 : 0)) {
              std::fprintf(stderr, "CLOSE_WINDOW_FAILED\n");
              std::exit(4);
          }
      }
    });

    later(2.4, ^{
      // 槽位失效断言：关窗后主线程已排空，detach 应已把窗口/WebView/IPC 拆掉。
      const bool slot_check = mode == "close-main-slot-detach" || mode == "close-about-slot-detach" ||
                              mode == "close-about-native-slot-detach";
      if (slot_check) {
          const bool about_slot = mode.rfind("close-about", 0) == 0;
          const std::size_t idx = about_slot ? 1 : 0;
          if (g_runtime->window_at(idx) != nullptr || g_runtime->webview_at(idx) != nullptr) {
              g_slot_failed = true;
              std::fprintf(stderr, "SLOT_NOT_DETACHED index=%zu\n", idx);
          } else {
              std::fprintf(stderr, "SLOT_DETACHED index=%zu\n", idx);
          }
      }
      // 主窗有 close_requested 拦截：原生 performClose 应被悬置，窗口与槽位
      // 保持存活（等待前端经 window.close 放行）。
      if (mode == "close-main-native-suspend") {
          fns::kernel::Window* main = g_runtime->window_at(0);
          if (main == nullptr || !main->is_open() || g_runtime->webview_at(0) == nullptr) {
              g_slot_failed = true;
              std::fprintf(stderr, "SLOT_NOT_SUSPENDED\n");
          } else {
              std::fprintf(stderr, "SLOT_SUSPENDED\n");
          }
      }
      std::fprintf(stderr, "TERMINATE_BEGIN ownership_failed=%d slot_failed=%d mode=%s\n",
                   g_ownership_failed ? 1 : 0, g_slot_failed ? 1 : 0, mode.c_str());
      if (g_ownership_failed) {
          std::fprintf(stderr, "SCENARIO_FAILED_OWNERSHIP\n");
      } else if (g_slot_failed) {
          std::fprintf(stderr, "SCENARIO_FAILED_SLOT\n");
      } else {
          std::fprintf(stderr, "SCENARIO_COMPLETE\n");
      }
      std::fflush(stderr);
      if (mode == "run-return-reset") {
          g_runtime->quit();
          return;
      }
      [NSApp terminate:nil];
      // terminate: 正常情况下不返回；返回则说明测试没有覆盖目标退出路径。
      std::fprintf(stderr, "TERMINATE_RETURNED\n");
      std::exit(5);
    });

    const int code = g_runtime->run();
    std::fprintf(stderr, "RUN_RETURNED code=%d\n", code);
    g_runtime.reset();
    return code;
}

int run_parent() {
    const char* scenarios[] = {"close-about-terminate", "close-about-native-terminate",
                               "close-main-terminate", "close-main-native-terminate",
                               "run-return-reset",
                               "close-main-slot-detach", "close-about-slot-detach",
                               "close-about-native-slot-detach", "close-main-native-suspend",
                               "about-reuse"};
    int failures = 0;

    for (const char* scenario : scenarios) {
        @autoreleasepool {
            NSTask* task = [NSTask new];
            task.executableURL = [NSURL fileURLWithPath:NSProcessInfo.processInfo.arguments[0]];
            task.arguments = @[@"--child", [NSString stringWithUTF8String:scenario]];
            NSMutableDictionary* environment =
                [NSProcessInfo.processInfo.environment mutableCopy] ?: [NSMutableDictionary dictionary];
            // Zombie 仅用于专门的诊断构建；这里验证正常运行时不应发生过度释放。
            environment[@"NSZombieEnabled"] = @"NO";
            task.environment = environment;

            NSPipe* pipe = [NSPipe pipe];
            task.standardOutput = pipe;
            task.standardError = pipe;

            NSError* error = nil;
            if (![task launchAndReturnError:&error]) {
                std::fprintf(stderr, "FAIL %s: launch: %s\n", scenario,
                             error.localizedDescription.UTF8String ?: "unknown");
                ++failures;
                continue;
            }

            const NSDate* deadline = [NSDate dateWithTimeIntervalSinceNow:20.0];
            while (task.running && deadline.timeIntervalSinceNow > 0) {
                [NSThread sleepForTimeInterval:0.05];
            }
            if (task.running) {
                [task terminate];
                [task waitUntilExit];
                std::fprintf(stderr, "FAIL %s: timeout\n", scenario);
                ++failures;
                continue;
            }

            NSData* output = [pipe.fileHandleForReading readDataToEndOfFile];
            NSString* text = [[NSString alloc] initWithData:output encoding:NSUTF8StringEncoding];
            const bool completed = [text containsString:@"SCENARIO_COMPLETE"];
            // 复用断言：两次 show_about_window 只应产生 main+about 两个槽位。
            const bool reuse_ok = std::strcmp(scenario, "about-reuse") != 0 ||
                                  [text containsString:@"ABOUT_REUSE_COUNT=2"];
            const bool signalled = task.terminationReason == NSTaskTerminationReasonUncaughtSignal;
            if (task.terminationStatus != 0 || signalled || !completed || !reuse_ok) {
                std::fprintf(stderr, "FAIL %s: status=%d signal=%d completed=%d reuse_ok=%d\n%s\n",
                             scenario,
                             task.terminationStatus, signalled ? 1 : 0, completed ? 1 : 0,
                             reuse_ok ? 1 : 0,
                             text.UTF8String ?: "");
                ++failures;
            } else {
                std::printf("PASS %s: normal cleanup after window close\n", scenario);
            }
        }
    }

    if (failures != 0) {
        std::fprintf(stderr, "cocoa_window_lifetime_test: %d failure(s)\n", failures);
        return 1;
    }
    std::printf("cocoa_window_lifetime_test: ALL PASS\n");
    return 0;
}

}  // namespace

int main(int argc, const char* argv[]) {
    if (argc == 3 && std::strcmp(argv[1], "--child") == 0) {
        return run_child(argv[2]);
    }
    return run_parent();
}
