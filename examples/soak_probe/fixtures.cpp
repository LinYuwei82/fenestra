#include "fixtures.h"

#include <chrono>
#include <span>
#include <thread>

#include "fns/ipc/base64.h"
#include "fns/ipc/frame_codec.h"

namespace fns::soak {

long long elapsed_ms(const std::chrono::steady_clock::time_point& start) {
    using Clock = std::chrono::steady_clock;
    return static_cast<long long>(
        std::chrono::duration_cast<std::chrono::milliseconds>(Clock::now() - start).count());
}

void sleep_ms(long long ms) {
    std::this_thread::sleep_for(std::chrono::milliseconds(ms));
}

std::string encode_frame(fns::ipc::FrameType type, std::uint32_t id, std::string_view method,
                         std::string_view payload) {
    const fns::ipc::FrameView frame{
        type, 0, id, method,
        std::span<const std::byte>(reinterpret_cast<const std::byte*>(payload.data()),
                                   payload.size())};
    std::vector<std::byte> buffer(fns::ipc::encoded_size(frame));
    const auto written = fns::ipc::encode(buffer, frame);
    if (!written) {
        return {};
    }
    return fns::ipc::base64_encode(
        std::span<const std::byte>(buffer.data(), static_cast<std::size_t>(*written)));
}

const char* bool_str(bool value) { return value ? "true" : "false"; }

fns::kernel::FileDialogOptions valid_open_options() {
    fns::kernel::FileDialogOptions options;
    options.title = "soak probe open";
    return options;
}

// 非法组合：save 与 directory 互斥（真源＝src/kernel/dialog.cpp 的纯校验）。
fns::kernel::FileDialogOptions invalid_save_directory_options() {
    fns::kernel::FileDialogOptions options;
    options.title = "soak probe invalid";
    options.save = true;
    options.directory = true;
    return options;
}

fns::kernel::ShellOptions soak_shell_options() {
    fns::kernel::ShellOptions shell;
#if defined(_WIN32)
    // Windows 没有 echo.exe：走 cmd 内建。字面段必须逐字出现在 args 里
    // （match_arg_template 只把整段 "{n}" 当占位），leak_probe 同款判例。
    fns::kernel::ShellProgram echo_program;
    echo_program.name = "probe_echo";
    echo_program.path = "cmd";
    echo_program.resolve_from_path = true;
    echo_program.arg_template = {"/c", "echo", "soak", "{1}"};

    fns::kernel::ShellProgram wait_program;
    wait_program.name = "probe_wait";
    wait_program.path = "ping";
    wait_program.resolve_from_path = true;
    wait_program.arg_template = {"-n", "{1}", "127.0.0.1"};
#else
    fns::kernel::ShellProgram echo_program;
    echo_program.name = "probe_echo";
    echo_program.path = "echo";
    echo_program.resolve_from_path = true;
    echo_program.arg_template = {"soak", "{1}"};

    fns::kernel::ShellProgram wait_program;
    wait_program.name = "probe_wait";
    wait_program.path = "sleep";
    wait_program.resolve_from_path = true;
    wait_program.arg_template = {"{1}"};
#endif
    shell.programs = {echo_program, wait_program};
    shell.default_timeout_ms = 5000;
    shell.max_timeout_ms = 30000;
    return shell;
}

std::string shell_echo_payload(int round) {
    const std::string tag = "r" + std::to_string(round);
#if defined(_WIN32)
    return std::string("{\"program\":\"probe_echo\",\"args\":[\"/c\",\"echo\",\"soak\",\"") +
           tag + "\"],\"timeout_ms\":5000}";
#else
    return std::string("{\"program\":\"probe_echo\",\"args\":[\"soak\",\"") + tag +
           "\"],\"timeout_ms\":5000}";
#endif
}

// Windows 的占位段是 ping 次数、POSIX 是 sleep 秒数：段数同为 1 个占位＋字面段。
std::string shell_wait_payload() {
#if defined(_WIN32)
    return std::string("{\"program\":\"probe_wait\",\"args\":[\"-n\",\"5\",\"127.0.0.1\"]}");
#else
    return std::string("{\"program\":\"probe_wait\",\"args\":[\"5\"]}");
#endif
}

std::string shell_kill_payload(long long pid) {
    return "{\"pid\":" + std::to_string(pid) + "}";
}

}  // namespace fns::soak
