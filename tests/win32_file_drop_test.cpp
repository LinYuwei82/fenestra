// Windows 文件拖放：用合成 IDataObject（CF_HDROP）驱动真实 Drop 路径。
#include "platform/windows/webview2_file_drop.h"

#include <cstdio>
#include <string>
#include <utility>
#include <vector>

namespace {

int g_failures = 0;

#define CHECK(cond)                                                              \
    do {                                                                         \
        if (!(cond)) {                                                           \
            std::fprintf(stderr, "FAIL %s:%d: %s\n", __FILE__, __LINE__, #cond); \
            ++g_failures;                                                        \
        }                                                                        \
    } while (false)

void check_json() {
    const std::string json = fns::kernel::win32_detail::build_file_drop_message_json(
        {"C:\\tmp\\a.txt", "C:\\tmp\\中 \"q\".txt"});
    const std::string expected =
        "{\"type\":\"file_drop\",\"paths\":[\"C:\\\\tmp\\\\a.txt\","
        "\"C:\\\\tmp\\\\中 \\\"q\\\".txt\"]}";
    CHECK(json == expected);
}

void check_drop_path() {
    fns::kernel::win32_detail::FileDropDataObject data({L"C:\\tmp\\a.txt", L"C:\\tmp\\中文.txt"});
    std::vector<std::string> received;
    fns::kernel::win32_detail::FileDropTarget target(
        [&received](std::vector<std::string> paths) { received = std::move(paths); });

    DWORD effect = DROPEFFECT_NONE;
    CHECK(SUCCEEDED(target.DragEnter(&data, 0, POINTL{}, &effect)));
    CHECK(effect == DROPEFFECT_COPY);

    effect = DROPEFFECT_NONE;
    CHECK(SUCCEEDED(target.Drop(&data, 0, POINTL{}, &effect)));
    CHECK(effect == DROPEFFECT_COPY);
    CHECK(received.size() == 2);
    CHECK(received.size() == 2 && received[0] == "C:\\tmp\\a.txt");
    CHECK(received.size() == 2 && received[1] == "C:\\tmp\\中文.txt");

    // 非 CF_HDROP 数据必须被拒绝，不能误触发回调。
    fns::kernel::win32_detail::FileDropDataObject empty({}, false);
    std::vector<std::string> rejected;
    fns::kernel::win32_detail::FileDropTarget rejecting(
        [&rejected](std::vector<std::string> paths) { rejected = std::move(paths); });
    effect = DROPEFFECT_COPY;
    CHECK(SUCCEEDED(rejecting.DragEnter(&empty, 0, POINTL{}, &effect)));
    CHECK(effect == DROPEFFECT_NONE);
    effect = DROPEFFECT_COPY;
    CHECK(SUCCEEDED(rejecting.Drop(&empty, 0, POINTL{}, &effect)));
    CHECK(effect == DROPEFFECT_NONE);
    CHECK(rejected.empty());
}

void check_register_drag_drop() {
    // 验证 FileDropTarget 能被 RegisterDragDrop 接受（生产代码在 WebView2 父窗口上做同样的事）。
    HWND window = CreateWindowExW(0, L"STATIC", L"", WS_POPUP, 0, 0, 1, 1, nullptr, nullptr,
                                  GetModuleHandleW(nullptr), nullptr);
    CHECK(window != nullptr);
    if (window == nullptr) {
        return;
    }
    fns::kernel::win32_detail::FileDropTarget target([](std::vector<std::string>) {});
    CHECK(SUCCEEDED(RegisterDragDrop(window, &target)));
    CHECK(SUCCEEDED(RevokeDragDrop(window)));
    DestroyWindow(window);
}

}  // namespace

int main() {
    const HRESULT initialized = OleInitialize(nullptr);
    if (FAILED(initialized)) {
        std::fprintf(stderr, "win32_file_drop_test: OleInitialize failed\n");
        return 1;
    }

    check_json();
    check_drop_path();
    check_register_drag_drop();

    OleUninitialize();
    if (g_failures != 0) {
        std::fprintf(stderr, "win32_file_drop_test: %d failure(s)\n", g_failures);
        return 1;
    }
    std::printf("win32_file_drop_test: ALL PASS\n");
    return 0;
}
