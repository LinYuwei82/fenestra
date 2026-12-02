// Windows GUI e2e 守卫：在非交互会话（SSH、服务、无桌面计划任务）里，
// WebView2 无法创建控制器（0x8007139F），这批测试必然失败。
// 本进程检测当前会话是否有交互桌面：
//   - 有：原样执行子进程并透传退出码；
//   - 无：输出 skip 原因并返回 77，CTest 通过 SKIP_RETURN_CODE 记为 Skipped。
// 逃生开关：FNS_E2E_ALLOW_HEADLESS=1/true/yes 时跳过检测强制执行。
#define WIN32_LEAN_AND_MEAN
#define NOMINMAX
#ifndef UNICODE
#define UNICODE
#endif
#ifndef _UNICODE
#define _UNICODE
#endif
#include <windows.h>
#include <wtsapi32.h>

#include <cerrno>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <iterator>
#include <process.h>
#include <string>

namespace {

// CTest 约定：该退出码表示测试被跳过而不是失败。
constexpr int kSkipExitCode = 77;

bool env_flag(const wchar_t* name) {
    wchar_t value[16] = {};
    const DWORD length =
        GetEnvironmentVariableW(name, value, static_cast<DWORD>(std::size(value)));
    if (length == 0 || length >= static_cast<DWORD>(std::size(value))) {
        return false;
    }
    return _wcsicmp(value, L"1") == 0 || _wcsicmp(value, L"true") == 0 ||
           _wcsicmp(value, L"yes") == 0;
}

std::wstring window_station_name() {
    HWINSTA station = GetProcessWindowStation();
    if (station == nullptr) {
        return L"<none>";
    }
    wchar_t name[256] = {};
    DWORD needed = 0;
    if (GetUserObjectInformationW(station, UOI_NAME, name, sizeof(name), &needed) == FALSE) {
        return L"<unknown>";
    }
    return name;
}

std::wstring wts_state_name(WTS_CONNECTSTATE_CLASS state) {
    switch (state) {
        case WTSActive:
            return L"Active";
        case WTSConnected:
            return L"Connected";
        case WTSConnectQuery:
            return L"ConnectQuery";
        case WTSShadow:
            return L"Shadow";
        case WTSDisconnected:
            return L"Disconnected";
        case WTSIdle:
            return L"Idle";
        case WTSListen:
            return L"Listen";
        case WTSReset:
            return L"Reset";
        case WTSDown:
            return L"Down";
        case WTSInit:
            return L"Init";
        default:
            return L"Unknown";
    }
}

// 交互桌面的判定：当前会话的 WTS 状态为 Active，且进程挂在 WinSta0 窗口站。
// SSH/服务进程位于 services 会话（0），窗口站也不是 WinSta0，因此会被识别出来。
bool has_interactive_desktop(std::wstring& reason) {
    DWORD session_id = 0;
    (void)ProcessIdToSessionId(GetCurrentProcessId(), &session_id);

    const std::wstring station = window_station_name();

    WTS_CONNECTSTATE_CLASS state = WTSDisconnected;
    LPWSTR raw = nullptr;
    DWORD bytes = 0;
    if (WTSQuerySessionInformationW(WTS_CURRENT_SERVER_HANDLE, WTS_CURRENT_SESSION,
                                    WTSConnectState, &raw, &bytes) &&
        raw != nullptr) {
        state = *reinterpret_cast<WTS_CONNECTSTATE_CLASS*>(raw);
        WTSFreeMemory(raw);
    }

    if (state == WTSActive && _wcsicmp(station.c_str(), L"WinSta0") == 0) {
        return true;
    }

    reason = L"session=" + std::to_wstring(session_id) + L", wts_state=" +
             wts_state_name(state) + L", window_station=" + station;
    return false;
}

}  // namespace

int wmain(int argc, wchar_t** argv) {
    if (argc < 2) {
        std::fwprintf(stderr, L"e2e_guard: usage: e2e_guard <exe> [args...]\n");
        return 2;
    }

    if (!env_flag(L"FNS_E2E_ALLOW_HEADLESS")) {
        std::wstring reason;
        if (!has_interactive_desktop(reason)) {
            std::fwprintf(stderr,
                          L"e2e_guard: SKIP GUI e2e: no interactive desktop (%ls). "
                          L"Run from a logged-in desktop session (e.g. schtasks /IT), or set "
                          L"FNS_E2E_ALLOW_HEADLESS=1 to force.\n",
                          reason.c_str());
            return kSkipExitCode;
        }
    }

    // 用带 PATH 搜索的版本：计划任务环境里 powershell 未必给出绝对路径。
    const intptr_t result = _wspawnvp(_P_WAIT, argv[1], argv + 1);
    if (result == -1) {
        std::fwprintf(stderr, L"e2e_guard: failed to spawn %ls (errno=%d)\n", argv[1], errno);
        return 1;
    }
    return static_cast<int>(result);
}
