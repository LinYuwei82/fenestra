#pragma once

#include <chrono>
#include <cstdint>
#include <string>
#include <string_view>
#include <vector>

#include "fns/ipc/frame.h"
#include "fns/kernel/dialog.h"
#include "fns/kernel/shell_commands.h"

namespace fns::soak {

// 探针内部共用的夹具与小工具（拆文件以守 500 行门槛，仓库惯例「超限时优先拆模块」）。
//
// 白名单模板与调用 payload 必须同源：受控命令集要求参数段数逐字对齐模板
// （match_arg_template），分两处写就会漂移成 Forbidden 假红。

long long elapsed_ms(const std::chrono::steady_clock::time_point& start);
void sleep_ms(long long ms);

// 真实线格式帧（base64 文本）：与 examples/leak_probe 同一构造法，不经内部钩子。
// 编码失败返回空串，调用方据此跳过本轮注入而不是发半帧。
std::string encode_frame(fns::ipc::FrameType type, std::uint32_t id, std::string_view method,
                         std::string_view payload);

const char* bool_str(bool value);

// 对话框守卫用的参数对：合法（打开态）与非法（save 与 directory 互斥，
// 真源＝src/kernel/dialog.cpp 纯校验）。
fns::kernel::FileDialogOptions valid_open_options();
fns::kernel::FileDialogOptions invalid_save_directory_options();

// 受控子进程白名单：两条最小命令，PATH 查找解析（posix 的 echo/sleep、
// Windows 的 cmd/ping 同法）。
fns::kernel::ShellOptions soak_shell_options();
// 与上面模板逐段对齐的 payload。
std::string shell_echo_payload(int round);
std::string shell_wait_payload();
std::string shell_kill_payload(long long pid);

}  // namespace fns::soak
