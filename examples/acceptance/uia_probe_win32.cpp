#include "uia_probe_win32.h"

#define WIN32_LEAN_AND_MEAN
#define NOMINMAX
#include <windows.h>

// UIAutomation 的 MIDL 头依赖 COM 基础宏（interface/STDMETHOD），必须先引入 objbase.h。
#include <objbase.h>

#include <UIAutomation.h>
#include <wrl/client.h>

#include <algorithm>
#include <chrono>
#include <string>
#include <thread>
#include <utility>
#include <vector>

namespace fns::examples::acceptance {
namespace {

using Microsoft::WRL::ComPtr;

constexpr int kMaxDepth = 16;
constexpr std::size_t kMaxVisited = 4000;

std::string to_utf8(const wchar_t* text) {
    if (text == nullptr || text[0] == L'\0') {
        return {};
    }
    const int size = WideCharToMultiByte(CP_UTF8, 0, text, -1, nullptr, 0, nullptr, nullptr);
    if (size <= 1) {
        return {};
    }
    std::string out(static_cast<std::size_t>(size - 1), '\0');
    WideCharToMultiByte(CP_UTF8, 0, text, -1, out.data(), size - 1, nullptr, nullptr);
    return out;
}

// 只在当前进程内匹配；class 名与框架窗口注册名保持一致。
struct WindowSearch {
    DWORD process_id = 0;
    HWND window = nullptr;
};

BOOL CALLBACK find_window(HWND window, LPARAM param) {
    auto* search = reinterpret_cast<WindowSearch*>(param);
    DWORD process_id = 0;
    (void)GetWindowThreadProcessId(window, &process_id);
    if (process_id != search->process_id) {
        return TRUE;
    }
    wchar_t name[64]{};
    if (GetClassNameW(window, name, static_cast<int>(std::size(name))) == 0) {
        return TRUE;
    }
    if (std::wstring_view(name) != L"FenestraWindow" || IsWindowVisible(window) == FALSE) {
        return TRUE;
    }
    search->window = window;
    return FALSE;
}

std::string current_name(IUIAutomationElement* element) {
    if (element == nullptr) {
        return {};
    }
    BSTR value = nullptr;
    if (FAILED(element->get_CurrentName(&value)) || value == nullptr) {
        return {};
    }
    std::string out = to_utf8(value);
    SysFreeString(value);
    return out;
}

struct WalkOutcome {
    std::string document_name;
    bool found = false;
    std::vector<std::string> sample_names;
};

void walk(IUIAutomationTreeWalker* walker, IUIAutomationElement* root, std::string_view expected,
          WalkOutcome& outcome) {
    struct Node {
        ComPtr<IUIAutomationElement> element;
        int depth = 0;
    };
    std::vector<Node> stack;
    stack.push_back(Node{root, 0});
    std::size_t visited = 0;
    while (!stack.empty() && visited < kMaxVisited) {
        Node node = std::move(stack.back());
        stack.pop_back();
        ++visited;
        CONTROLTYPEID type = 0;
        (void)node.element->get_CurrentControlType(&type);
        const std::string name = current_name(node.element.Get());
        if (type == UIA_DocumentControlTypeId && outcome.document_name.empty()) {
            outcome.document_name = name;
        }
        if (!name.empty()) {
            if (outcome.sample_names.size() < 16 &&
                std::find(outcome.sample_names.begin(), outcome.sample_names.end(), name) ==
                    outcome.sample_names.end()) {
                outcome.sample_names.push_back(name);
            }
            if (name == expected) {
                outcome.found = true;
            }
        }
        if (node.depth >= kMaxDepth) {
            continue;
        }
        ComPtr<IUIAutomationElement> child;
        if (FAILED(walker->GetFirstChildElement(node.element.Get(), &child)) || !child) {
            continue;
        }
        while (child) {
            stack.push_back(Node{child, node.depth + 1});
            ComPtr<IUIAutomationElement> next;
            if (FAILED(walker->GetNextSiblingElement(child.Get(), &next))) {
                break;
            }
            child = std::move(next);
        }
    }
}

}  // namespace

UiaProbeResult probe_window(std::string_view expected_webview_name) {
    UiaProbeResult result;
    const HRESULT com = CoInitializeEx(nullptr, COINIT_MULTITHREADED);
    if (FAILED(com)) {
        result.error = "CoInitializeEx failed";
        return result;
    }

    ComPtr<IUIAutomation> automation;
    const HRESULT created = CoCreateInstance(CLSID_CUIAutomation, nullptr, CLSCTX_INPROC_SERVER,
                                             IID_PPV_ARGS(automation.GetAddressOf()));
    if (FAILED(created) || !automation) {
        result.error = "CoCreateInstance(CUIAutomation) failed";
        if (SUCCEEDED(com)) {
            CoUninitialize();
        }
        return result;
    }

    WindowSearch search{GetCurrentProcessId(), nullptr};
    (void)EnumWindows(&find_window, reinterpret_cast<LPARAM>(&search));
    if (search.window == nullptr) {
        result.error = "FenestraWindow not found";
        if (SUCCEEDED(com)) {
            CoUninitialize();
        }
        return result;
    }
    result.foreground = GetForegroundWindow() == search.window;

    ComPtr<IUIAutomationElement> root;
    const HRESULT from_window = automation->ElementFromHandle(search.window, &root);
    if (FAILED(from_window) || !root) {
        result.error = "ElementFromHandle failed";
        if (SUCCEEDED(com)) {
            CoUninitialize();
        }
        return result;
    }
    result.window_name = current_name(root.Get());

    ComPtr<IUIAutomationTreeWalker> walker;
    const HRESULT walker_hr = automation->get_ControlViewWalker(&walker);
    if (FAILED(walker_hr) || !walker) {
        result.error = "get_ControlViewWalker failed";
        if (SUCCEEDED(com)) {
            CoUninitialize();
        }
        return result;
    }

    // WebView2 的 UIA 提供者在首个客户端连接后才构建子树，未命中时短暂重试。
    for (int attempt = 0; attempt < 8; ++attempt) {
        WalkOutcome outcome;
        walk(walker.Get(), root.Get(), expected_webview_name, outcome);
        result.document_name = std::move(outcome.document_name);
        result.webview_name_found = outcome.found;
        result.sample_names = std::move(outcome.sample_names);
        // 只探测窗口名时无需等待 WebView2 构建子树。
        if (outcome.found || expected_webview_name.empty()) {
            break;
        }
        std::this_thread::sleep_for(std::chrono::milliseconds(250));
    }
    result.ok = true;
    if (SUCCEEDED(com)) {
        CoUninitialize();
    }
    return result;
}

MainWindowState main_window_state() {
    WindowSearch search{GetCurrentProcessId(), nullptr};
    (void)EnumWindows(&find_window, reinterpret_cast<LPARAM>(&search));
    MainWindowState state;
    if (search.window == nullptr) {
        return state;
    }
    state.found = true;
    state.visible = IsWindowVisible(search.window) != FALSE;
    state.iconic = IsIconic(search.window) != FALSE;
    state.foreground = GetForegroundWindow() == search.window;
    return state;
}

}  // namespace fns::examples::acceptance
