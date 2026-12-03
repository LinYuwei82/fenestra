// Win32 文件对话框实现：COM IFileDialog，Show 在 UI 线程泵模态消息循环。
#include "win32_system.h"

#include <shobjidl.h>

#include <string>
#include <utility>
#include <vector>

#include <wrl/client.h>

#include "win32_util.h"

namespace fns::kernel::win32_detail {
namespace {

using Microsoft::WRL::ComPtr;

// 把 UTF-8 过滤器转成 COMDLG_FILTERSPEC；本地存储保证 Show 期间字符串存活。
struct FilterTable {
    std::vector<std::wstring> names;
    std::vector<std::wstring> specs;
    std::vector<COMDLG_FILTERSPEC> entries;

    void build(const std::vector<FileDialogFilter>& filters) {
        for (const FileDialogFilter& filter : filters) {
            names.push_back(utf8_to_utf16(filter.name));
            std::wstring joined;
            for (const std::string& pattern : filter.patterns) {
                if (!joined.empty()) {
                    joined += L";";
                }
                joined += utf8_to_utf16(pattern);
            }
            specs.push_back(std::move(joined));
        }
        for (std::size_t i = 0; i < names.size(); ++i) {
            entries.push_back({names[i].c_str(), specs[i].c_str()});
        }
    }
};

// SIGDN_FILESYSPATH 转回 UTF-8 路径；临时 PWSTR 由调用方 CoTaskMemFree。
std::string shell_item_path(IShellItem* item) {
    PWSTR raw = nullptr;
    if (item == nullptr || FAILED(item->GetDisplayName(SIGDN_FILESYSPATH, &raw))) {
        return {};
    }
    const std::string path = utf16_to_utf8(raw);
    CoTaskMemFree(raw);
    return path;
}

// 取消/失败统一 confirmed=false；只有取到至少一个路径才算确认。
void finish_with(IShellItem* item, IShellItemArray* items, FileDialogCallback& callback) {
    FileDialogResult result;
    if (items != nullptr) {
        DWORD count = 0;
        if (SUCCEEDED(items->GetCount(&count))) {
            for (DWORD i = 0; i < count; ++i) {
                ComPtr<IShellItem> entry;
                if (SUCCEEDED(items->GetItemAt(i, entry.GetAddressOf()))) {
                    std::string path = shell_item_path(entry.Get());
                    if (!path.empty()) {
                        result.paths.emplace_back(std::move(path));
                    }
                }
            }
        }
    } else {
        std::string path = shell_item_path(item);
        if (!path.empty()) {
            result.paths.emplace_back(std::move(path));
        }
    }
    result.confirmed = !result.paths.empty();
    callback(result);
}

}  // namespace

bool SystemIntegration::show_file_dialog(HWND parent, const FileDialogOptions& options,
                                         FileDialogCallback callback) {
    if (!callback) {
        return false;
    }
    ComPtr<IFileDialog> dialog;
    const HRESULT hr = options.save
                           ? CoCreateInstance(CLSID_FileSaveDialog, nullptr, CLSCTX_INPROC_SERVER,
                                              IID_PPV_ARGS(dialog.GetAddressOf()))
                           : CoCreateInstance(CLSID_FileOpenDialog, nullptr, CLSCTX_INPROC_SERVER,
                                              IID_PPV_ARGS(dialog.GetAddressOf()));
    if (FAILED(hr)) {
        callback(FileDialogResult{});
        return true;
    }

    DWORD flags = 0;
    (void)dialog->GetOptions(&flags);
    flags |= FOS_FORCEFILESYSTEM | FOS_PATHMUSTEXIST;
    if (options.save) {
        flags |= FOS_OVERWRITEPROMPT;
    } else if (options.directory) {
        flags |= FOS_PICKFOLDERS;
    } else if (options.multi_select) {
        flags |= FOS_ALLOWMULTISELECT;
    }
    (void)dialog->SetOptions(flags);
    if (!options.title.empty()) {
        (void)dialog->SetTitle(utf8_to_utf16(options.title).c_str());
    }
    if (!options.default_path.empty()) {
        if (options.save) {
            // 保存框预填文件名；目录部分交给默认文件夹。
            // 必须用 native()（Windows 上是 wstring）：path::string() 按 ACP
            // 窄化，中文名再被 utf8_to_utf16 当 UTF-8 解码会变成乱码。
            (void)dialog->SetFileName(options.default_path.filename().native().c_str());
        }
        ComPtr<IShellItem> folder;
        if (SUCCEEDED(
                SHCreateItemFromParsingName(options.default_path.parent_path().native().c_str(),
                                            nullptr, IID_PPV_ARGS(folder.GetAddressOf())))) {
            (void)dialog->SetFolder(folder.Get());
        }
    }
    if (!options.directory) {
        FilterTable table;
        table.build(options.filters);
        if (!table.entries.empty()) {
            (void)dialog->SetFileTypes(static_cast<UINT>(table.entries.size()),
                                       table.entries.data());
        }
    }
    if (!options.default_extension.empty()) {
        // 用户没输入扩展名时由对话框补上（约定不含点）。
        (void)dialog->SetDefaultExtension(utf8_to_utf16(options.default_extension).c_str());
    }

    // Show 进入模态消息循环：阻塞调用线程但持续泵消息，界面不冻结。
    const HRESULT shown = dialog->Show(parent);
    if (FAILED(shown)) {
        // 取消（ERROR_CANCELLED）与创建失败都按"未确认"回传。
        callback(FileDialogResult{});
        return true;
    }

    if (options.save) {
        ComPtr<IShellItem> item;
        if (SUCCEEDED(dialog->GetResult(item.GetAddressOf()))) {
            finish_with(item.Get(), nullptr, callback);
        } else {
            callback(FileDialogResult{});
        }
        return true;
    }

    ComPtr<IFileOpenDialog> open_dialog;
    const bool is_open_dialog = SUCCEEDED(dialog.As(&open_dialog)) && open_dialog != nullptr;
    ComPtr<IShellItemArray> items;
    if (options.multi_select && is_open_dialog &&
        SUCCEEDED(open_dialog->GetResults(items.GetAddressOf()))) {
        finish_with(nullptr, items.Get(), callback);
        return true;
    }
    ComPtr<IShellItem> item;
    if (SUCCEEDED(dialog->GetResult(item.GetAddressOf()))) {
        finish_with(item.Get(), nullptr, callback);
    } else {
        callback(FileDialogResult{});
    }
    return true;
}

}  // namespace fns::kernel::win32_detail
