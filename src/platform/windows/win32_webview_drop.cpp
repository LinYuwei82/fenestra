#include "win32_webview.h"

#include <string>
#include <string_view>
#include <utility>
#include <vector>

#include "win32_util.h"

namespace fns::kernel::detail {
namespace {

using win32_detail::utf8_to_utf16;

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
        if (drop_target_ == nullptr || FAILED(RegisterDragDrop(parent, drop_target_.Get()))) {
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
        HWND parent = nullptr;
        if (controller_ != nullptr && SUCCEEDED(controller_->get_ParentWindow(&parent)) &&
            parent != nullptr) {
            (void)RevokeDragDrop(parent);
        }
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
