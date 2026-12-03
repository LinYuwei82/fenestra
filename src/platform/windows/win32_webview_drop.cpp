#include "win32_webview.h"

#include <string>
#include <string_view>
#include <utility>
#include <vector>

#include "win32_util.h"

namespace fns::kernel::detail {
namespace {

using win32_detail::utf8_to_utf16;

// WebView2 渲染链上的三类窗口，按“离指针最近”到“离宿主最近”记录。
struct DropWindowSet {
    HWND render = nullptr;
    HWND widget1 = nullptr;
    HWND widget0 = nullptr;
};

BOOL CALLBACK collect_drop_window(HWND hwnd, LPARAM param) {
    auto* set = reinterpret_cast<DropWindowSet*>(param);
    if (set == nullptr || !IsWindowVisible(hwnd)) {
        return TRUE;
    }
    wchar_t name[64] = {};
    if (GetClassNameW(hwnd, name, 64) <= 0) {
        return TRUE;
    }
    if (set->render == nullptr && wcscmp(name, L"Chrome_RenderWidgetHostHWND") == 0) {
        set->render = hwnd;
    } else if (set->widget1 == nullptr && wcscmp(name, L"Chrome_WidgetWin_1") == 0) {
        set->widget1 = hwnd;
    } else if (set->widget0 == nullptr && wcscmp(name, L"Chrome_WidgetWin_0") == 0) {
        set->widget0 = hwnd;
    }
    return TRUE;
}

// Chromium 会先给渲染子窗口注册自己的 IDropTarget；AllowExternalDrop(false) 只能
// 阻止它新建目标、拦不住已注册的。遇到 ALREADYREGISTERED 时先撤销再换成本进程实现。
HRESULT register_drop_target(HWND hwnd, IDropTarget* target) {
    HRESULT result = RegisterDragDrop(hwnd, target);
    if (result == DRAGDROP_E_ALREADYREGISTERED) {
        (void)RevokeDragDrop(hwnd);
        result = RegisterDragDrop(hwnd, target);
    }
    return result;
}

}  // namespace

bool Win32WebView::set_file_drop_enabled(bool enabled) {
    if (controller_ == nullptr) {
        return false;
    }
    Microsoft::WRL::ComPtr<ICoreWebView2Controller4> controller4;
    if (FAILED(controller_.As(&controller4)) || controller4 == nullptr) {
        return false;
    }
    return SUCCEEDED(controller4->put_AllowExternalDrop(enabled ? TRUE : FALSE));
}

Status Win32WebView::set_file_drop_handler(FileDropCallback callback) {
    if (!callback) {
        disable_file_drop();
        return Status::Ok;
    }
    if (controller_ == nullptr) {
        return Status::Failed;
    }
    Microsoft::WRL::ComPtr<ICoreWebView2Controller4> controller4;
    if (FAILED(controller_.As(&controller4)) || controller4 == nullptr) {
        // 运行时过旧，无法关闭 WebView2 自带的外部拖放。
        return Status::NotSupported;
    }

    if (!drop_registered_) {
        HWND parent = nullptr;
        if (FAILED(controller_->get_ParentWindow(&parent)) || parent == nullptr) {
            return Status::Failed;
        }
        if (FAILED(controller4->put_AllowExternalDrop(FALSE))) {
            return Status::NotSupported;
        }
        external_drop_disabled_ = true;

        const HRESULT ole_result = OleInitialize(nullptr);
        if (FAILED(ole_result) && ole_result != RPC_E_CHANGED_MODE) {
            (void)controller4->put_AllowExternalDrop(TRUE);
            external_drop_disabled_ = false;
            return Status::Failed;
        }
        ole_initialized_ = SUCCEEDED(ole_result);

        drop_target_.Attach(new win32_detail::FileDropTarget(
            [this](std::vector<std::string> paths) { on_files_dropped(std::move(paths)); }));
        DropWindowSet windows;
        EnumChildWindows(parent, collect_drop_window, reinterpret_cast<LPARAM>(&windows));
        const HWND candidates[] = {windows.render, windows.widget1, windows.widget0, parent};
        bool registered = false;
        for (HWND candidate : candidates) {
            if (candidate == nullptr || drop_target_ == nullptr) {
                continue;
            }
            if (SUCCEEDED(register_drop_target(candidate, drop_target_.Get()))) {
                drop_hwnd_ = candidate;
                registered = true;
                break;
            }
        }
        if (!registered) {
            drop_target_.Reset();
            if (ole_initialized_) {
                OleUninitialize();
                ole_initialized_ = false;
            }
            (void)controller4->put_AllowExternalDrop(TRUE);
            external_drop_disabled_ = false;
            return Status::Failed;
        }
        drop_registered_ = true;
    }

    drop_cb_ = std::move(callback);
    return Status::Ok;
}

bool Win32WebView::simulate_file_drop(const std::vector<std::string>& paths) {
    if (!drop_registered_ || drop_target_ == nullptr || paths.empty()) {
        return false;
    }
    std::vector<std::wstring> wide;
    wide.reserve(paths.size());
    for (const std::string& path : paths) {
        wide.push_back(utf8_to_utf16(path));
    }
    Microsoft::WRL::ComPtr<IDataObject> data;
    data.Attach(new win32_detail::FileDropDataObject(std::move(wide)));
    DWORD effect = DROPEFFECT_NONE;
    const HRESULT result = drop_target_->Drop(data.Get(), 0, POINTL{}, &effect);
    return SUCCEEDED(result) && effect == DROPEFFECT_COPY;
}

void Win32WebView::disable_file_drop() {
    drop_cb_ = nullptr;
    if (drop_registered_) {
        if (drop_hwnd_ != nullptr) {
            (void)RevokeDragDrop(drop_hwnd_);
        }
        drop_hwnd_ = nullptr;
        drop_registered_ = false;
    }
    drop_target_.Reset();
    if (external_drop_disabled_ && controller_ != nullptr) {
        Microsoft::WRL::ComPtr<ICoreWebView2Controller4> controller4;
        if (SUCCEEDED(controller_.As(&controller4)) && controller4 != nullptr) {
            (void)controller4->put_AllowExternalDrop(TRUE);
        }
        external_drop_disabled_ = false;
    }
    if (ole_initialized_) {
        OleUninitialize();
        ole_initialized_ = false;
    }
}

void Win32WebView::on_files_dropped(std::vector<std::string> paths) {
    if (paths.empty()) {
        return;
    }
    if (webview_ != nullptr) {
        const std::wstring json = utf8_to_utf16(win32_detail::build_file_drop_message_json(paths));
        (void)webview_->PostWebMessageAsJson(json.c_str());
    }
    if (drop_cb_) {
        drop_cb_(std::move(paths));
    }
}

}  // namespace fns::kernel::detail
