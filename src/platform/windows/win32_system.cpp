#include "win32_system.h"

#include <shellapi.h>

#include <cstring>
#include <cwchar>
#include <optional>
#include <string>
#include <utility>

#include "fns/kernel/notification.h"
#include "win32_util.h"

namespace fns::kernel::win32_detail {
namespace {

constexpr wchar_t kSinkClass[] = L"FenestraTraySink";
constexpr UINT kTrayCallback = WM_APP + 1;
constexpr UINT kTrayId = 1;
constexpr UINT kTrayCommandBase = 1000;
constexpr UINT kBarCommandBase = 2000;
constexpr UINT_PTR kBalloonTimerId = 1;

HMENU build_menu(const Menu& items, bool bar, UINT base, std::vector<std::string>& ids) {
    HMENU root = bar ? CreateMenu() : CreatePopupMenu();
    if (root == nullptr) {
        return nullptr;
    }
    for (const MenuItem& item : items) {
        switch (item.kind) {
            case MenuItemKind::Separator:
                AppendMenuW(root, MF_SEPARATOR, 0, nullptr);
                break;
            case MenuItemKind::Submenu: {
                HMENU child = build_menu(item.children, false, base, ids);
                if (child == nullptr) {
                    continue;
                }
                const std::wstring label = utf8_to_utf16(item.label);
                AppendMenuW(root, MF_POPUP, reinterpret_cast<UINT_PTR>(child), label.c_str());
                break;
            }
            case MenuItemKind::Command: {
                UINT flags = MF_STRING;
                flags |= item.enabled ? MF_ENABLED : MF_GRAYED;
                if (item.checked) {
                    flags |= MF_CHECKED;
                }
                std::wstring label = utf8_to_utf16(item.label);
                if (!item.accelerator.empty()) {
                    label += L"\t";
                    label += utf8_to_utf16(item.accelerator);
                }
                const UINT command = base + static_cast<UINT>(ids.size());
                ids.push_back(item.id);
                AppendMenuW(root, flags, command, label.c_str());
                break;
            }
        }
    }
    return root;
}

bool register_sink_class() {
    WNDCLASSEXW wc{};
    wc.cbSize = sizeof(wc);
    wc.lpfnWndProc = &SystemIntegration::sink_proc;
    wc.hInstance = GetModuleHandleW(nullptr);
    wc.lpszClassName = kSinkClass;
    if (RegisterClassExW(&wc) == 0) {
        return GetLastError() == ERROR_CLASS_ALREADY_EXISTS;
    }
    return true;
}

}  // namespace

SystemIntegration::SystemIntegration() {
    if (!register_sink_class()) {
        return;
    }
    sink_ = CreateWindowExW(0, kSinkClass, L"", 0, 0, 0, 0, 0, HWND_MESSAGE, nullptr,
                            GetModuleHandleW(nullptr), this);
}

SystemIntegration::~SystemIntegration() {
    tray_hide();
    if (sink_ != nullptr) {
        DestroyWindow(sink_);
        sink_ = nullptr;
    }
    if (owns_icon_ && icon_ != nullptr) {
        DestroyIcon(icon_);
        icon_ = nullptr;
    }
}

LRESULT CALLBACK SystemIntegration::sink_proc(HWND hwnd, UINT message, WPARAM wparam,
                                              LPARAM lparam) {
    auto* self = reinterpret_cast<SystemIntegration*>(GetWindowLongPtrW(hwnd, GWLP_USERDATA));
    if (message == WM_NCCREATE) {
        const auto* create = reinterpret_cast<const CREATESTRUCTW*>(lparam);
        self = static_cast<SystemIntegration*>(create->lpCreateParams);
        SetWindowLongPtrW(hwnd, GWLP_USERDATA, reinterpret_cast<LONG_PTR>(self));
    }
    if (self != nullptr) {
        return self->handle(hwnd, message, wparam, lparam);
    }
    return DefWindowProcW(hwnd, message, wparam, lparam);
}

LRESULT SystemIntegration::handle(HWND hwnd, UINT message, WPARAM wparam, LPARAM lparam) {
    switch (message) {
        case kTrayCallback:
            if (lparam == WM_LBUTTONUP || lparam == WM_LBUTTONDBLCLK) {
                if (activate_) {
                    activate_();
                }
            } else if (lparam == WM_RBUTTONUP || lparam == WM_CONTEXTMENU) {
                show_tray_menu();
            }
            return 0;
        case WM_TIMER:
            if (wparam == kBalloonTimerId && ephemeral_) {
                cancel_balloon_timer();
                tray_hide();
            }
            return 0;
        default:
            break;
    }
    return DefWindowProcW(hwnd, message, wparam, lparam);
}

void SystemIntegration::load_icon(std::string_view icon_path) {
    HICON loaded = nullptr;
    if (!icon_path.empty()) {
        const std::wstring path = utf8_to_utf16(icon_path);
        loaded = static_cast<HICON>(LoadImageW(nullptr, path.c_str(), IMAGE_ICON,
                                               GetSystemMetrics(SM_CXSMICON),
                                               GetSystemMetrics(SM_CYSMICON), LR_LOADFROMFILE));
    }
    const bool owns = loaded != nullptr;
    if (!owns) {
        loaded = LoadIconW(nullptr, IDI_APPLICATION);
    }
    if (owns_icon_ && icon_ != nullptr) {
        DestroyIcon(icon_);
    }
    icon_ = loaded;
    owns_icon_ = owns;
}

bool SystemIntegration::tray_show(const TrayOptions& options) {
    if (sink_ == nullptr) {
        return false;
    }
    tooltip_ = utf8_to_utf16(options.tooltip.empty() ? std::string("Fenestra") : options.tooltip);
    load_icon(options.icon_path);

    NOTIFYICONDATAW data{};
    data.cbSize = sizeof(data);
    data.hWnd = sink_;
    data.uID = kTrayId;
    data.uFlags = NIF_MESSAGE | NIF_ICON | NIF_TIP;
    data.uCallbackMessage = kTrayCallback;
    data.hIcon = icon_ != nullptr ? icon_ : LoadIconW(nullptr, IDI_APPLICATION);
    wcsncpy_s(data.szTip, tooltip_.c_str(), _TRUNCATE);

    if (Shell_NotifyIconW(NIM_ADD, &data) == FALSE) {
        return false;
    }
    visible_ = true;
    ephemeral_ = false;
    return true;
}

void SystemIntegration::tray_hide() {
    if (sink_ == nullptr || !visible_) {
        return;
    }
    NOTIFYICONDATAW data{};
    data.cbSize = sizeof(data);
    data.hWnd = sink_;
    data.uID = kTrayId;
    (void)Shell_NotifyIconW(NIM_DELETE, &data);
    visible_ = false;
    ephemeral_ = false;
    cancel_balloon_timer();
}

bool SystemIntegration::tray_set_tooltip(std::string_view tooltip) {
    if (sink_ == nullptr || tooltip.empty()) {
        return false;
    }
    tooltip_ = utf8_to_utf16(tooltip);
    if (!visible_) {
        return true;
    }
    NOTIFYICONDATAW data{};
    data.cbSize = sizeof(data);
    data.hWnd = sink_;
    data.uID = kTrayId;
    data.uFlags = NIF_TIP;
    wcsncpy_s(data.szTip, tooltip_.c_str(), _TRUNCATE);
    return Shell_NotifyIconW(NIM_MODIFY, &data) != FALSE;
}

bool SystemIntegration::tray_set_menu(const Menu& menu) {
    if (!validate_menu(menu).empty()) {
        return false;
    }
    tray_menu_ = menu;
    return true;
}

void SystemIntegration::tray_set_handlers(std::function<void()> activate,
                                          std::function<void(std::string_view)> command) {
    activate_ = std::move(activate);
    tray_command_ = std::move(command);
}

void SystemIntegration::show_tray_menu() {
    if (sink_ == nullptr) {
        return;
    }
    if (tray_menu_.empty()) {
        if (activate_) {
            activate_();
        }
        return;
    }

    tray_ids_.clear();
    HMENU menu = build_menu(tray_menu_, false, kTrayCommandBase, tray_ids_);
    if (menu == nullptr) {
        return;
    }

    POINT cursor{};
    GetCursorPos(&cursor);
    // 托盘菜单需要前景窗口，否则点击外部不会关闭。
    SetForegroundWindow(sink_);
    const UINT command = TrackPopupMenu(menu, TPM_RIGHTBUTTON | TPM_RETURNCMD | TPM_NONOTIFY,
                                        cursor.x, cursor.y, 0, sink_, nullptr);
    PostMessageW(sink_, WM_NULL, 0, 0);
    DestroyMenu(menu);
    if (command != 0) {
        (void)dispatch_menu_command(command);
    }
}

bool SystemIntegration::dispatch_menu_command(UINT command) {
    if (command >= kTrayCommandBase &&
        command < kTrayCommandBase + static_cast<UINT>(tray_ids_.size())) {
        if (tray_command_) {
            tray_command_(tray_ids_[command - kTrayCommandBase]);
        }
        return true;
    }
    if (command >= kBarCommandBase &&
        command < kBarCommandBase + static_cast<UINT>(bar_ids_.size())) {
        if (bar_command_) {
            bar_command_(bar_ids_[command - kBarCommandBase]);
        }
        return true;
    }
    return false;
}

bool SystemIntegration::clipboard_set_text(std::string_view text) {
    const std::wstring wide = utf8_to_utf16(text);
    if (OpenClipboard(sink_) == FALSE) {
        return false;
    }
    bool copied = false;
    if (EmptyClipboard() != FALSE) {
        const SIZE_T bytes = (wide.size() + 1) * sizeof(wchar_t);
        HGLOBAL memory = GlobalAlloc(GMEM_MOVEABLE, bytes);
        if (memory != nullptr) {
            void* destination = GlobalLock(memory);
            if (destination != nullptr) {
                std::memcpy(destination, wide.c_str(), bytes);
                GlobalUnlock(memory);
                if (SetClipboardData(CF_UNICODETEXT, memory) != nullptr) {
                    copied = true;
                    // 所有权移交剪贴板，不能再释放。
                    memory = nullptr;
                }
            }
            if (memory != nullptr) {
                GlobalFree(memory);
            }
        }
    }
    CloseClipboard();
    return copied;
}

std::optional<std::string> SystemIntegration::clipboard_get_text() const {
    if (OpenClipboard(sink_) == FALSE) {
        return std::nullopt;
    }
    std::optional<std::string> result;
    HANDLE handle = GetClipboardData(CF_UNICODETEXT);
    if (handle != nullptr) {
        const auto* text = static_cast<const wchar_t*>(GlobalLock(handle));
        if (text != nullptr) {
            result = utf16_to_utf8(text);
            GlobalUnlock(handle);
        }
    }
    CloseClipboard();
    return result;
}

bool SystemIntegration::set_menu_bar(HWND hwnd, const Menu& menu,
                                     std::function<void(std::string_view)> command) {
    if (hwnd == nullptr || !validate_menu(menu).empty()) {
        return false;
    }
    bar_ids_.clear();
    HMENU bar = menu.empty() ? nullptr : build_menu(menu, true, kBarCommandBase, bar_ids_);
    if (!menu.empty() && bar == nullptr) {
        return false;
    }
    if (bar_handle_ != nullptr) {
        DestroyMenu(bar_handle_);
    }
    bar_handle_ = bar;
    (void)SetMenu(hwnd, bar);
    bar_command_ = std::move(command);
    DrawMenuBar(hwnd);
    return true;
}

bool SystemIntegration::notify(const Notification& notification) {
    if (sink_ == nullptr || !valid_notification(notification)) {
        return false;
    }
    if (!visible_) {
        // 没有托盘图标时临时创建一个承载气泡，超时后自动移除。
        if (!tray_show(TrayOptions{})) {
            return false;
        }
        ephemeral_ = true;
    }

    NOTIFYICONDATAW data{};
    data.cbSize = sizeof(data);
    data.hWnd = sink_;
    data.uID = kTrayId;
    data.uFlags = NIF_INFO;
    data.dwInfoFlags = notification.silent ? NIIF_NOSOUND : NIIF_INFO;
    wcsncpy_s(data.szInfoTitle, utf8_to_utf16(notification.title).c_str(), _TRUNCATE);
    wcsncpy_s(data.szInfo, utf8_to_utf16(notification.body).c_str(), _TRUNCATE);

    const bool shown = Shell_NotifyIconW(NIM_MODIFY, &data) != FALSE;
    if (ephemeral_) {
        balloon_timer_ = SetTimer(sink_, kBalloonTimerId, 15000, nullptr);
    }
    return shown;
}

void SystemIntegration::cancel_balloon_timer() {
    if (balloon_timer_ != 0 && sink_ != nullptr) {
        KillTimer(sink_, kBalloonTimerId);
    }
    balloon_timer_ = 0;
}

}  // namespace fns::kernel::win32_detail
