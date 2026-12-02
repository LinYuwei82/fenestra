#include "win32_system.h"

#include <shellapi.h>
#include <wincred.h>

#include <cstring>
#include <cwchar>
#include <optional>
#include <string>
#include <utility>

#include "fns/kernel/clipboard.h"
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
constexpr wchar_t kHtmlClipboardFormat[] = L"HTML Format";
constexpr wchar_t kPngClipboardFormat[] = L"PNG";

// 把字节复制进 HGLOBAL 并交给剪贴板；调用方必须已 OpenClipboard。
bool set_clipboard_blob(UINT format, const void* bytes, SIZE_T size) {
    HGLOBAL memory = GlobalAlloc(GMEM_MOVEABLE, size);
    if (memory == nullptr) {
        return false;
    }
    void* destination = GlobalLock(memory);
    if (destination == nullptr) {
        GlobalFree(memory);
        return false;
    }
    std::memcpy(destination, bytes, size);
    GlobalUnlock(memory);
    if (SetClipboardData(format, memory) == nullptr) {
        GlobalFree(memory);
        return false;
    }
    return true;
}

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
    cancel_balloon_timer();
    // 窗口销毁不会释放其菜单栏；SystemIntegration 独占句柄，必须在此显式销毁。
    if (bar_handle_ != nullptr) {
        DestroyMenu(bar_handle_);
        bar_handle_ = nullptr;
    }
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
    // szTip 是屏幕阅读器朗读的托盘名称；显式无障碍名称优先于提示文案。
    const std::string& name =
        options.accessible_name.empty() ? options.tooltip : options.accessible_name;
    tooltip_ = utf8_to_utf16(name.empty() ? std::string("Fenestra") : name);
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

bool SystemIntegration::clipboard_set_html(std::string_view html, std::string_view plain_text) {
    if (html.empty()) {
        return false;
    }
    const UINT html_format = RegisterClipboardFormatW(kHtmlClipboardFormat);
    if (html_format == 0) {
        return false;
    }
    const std::string cf_html = make_cf_html(html);
    const std::wstring text = utf8_to_utf16(plain_text);
    if (OpenClipboard(sink_) == FALSE) {
        return false;
    }
    bool ok = false;
    if (EmptyClipboard() != FALSE) {
        bool text_ok = plain_text.empty();
        if (!plain_text.empty()) {
            text_ok = set_clipboard_blob(CF_UNICODETEXT, text.c_str(),
                                         (text.size() + 1) * sizeof(wchar_t));
        }
        const bool html_ok = set_clipboard_blob(html_format, cf_html.data(), cf_html.size());
        ok = html_ok && text_ok;
    }
    CloseClipboard();
    return ok;
}

std::optional<std::string> SystemIntegration::clipboard_get_html() const {
    const UINT html_format = RegisterClipboardFormatW(kHtmlClipboardFormat);
    if (html_format == 0 || OpenClipboard(sink_) == FALSE) {
        return std::nullopt;
    }
    std::optional<std::string> result;
    HANDLE handle = GetClipboardData(html_format);
    if (handle != nullptr) {
        const auto* bytes = static_cast<const char*>(GlobalLock(handle));
        if (bytes != nullptr) {
            result = parse_cf_html(std::string_view(bytes, GlobalSize(handle)));
            GlobalUnlock(handle);
        }
    }
    CloseClipboard();
    return result;
}

bool SystemIntegration::clipboard_set_image_png(std::string_view png_bytes) {
    if (png_bytes.empty()) {
        return false;
    }
    const UINT png_format = RegisterClipboardFormatW(kPngClipboardFormat);
    if (png_format == 0 || OpenClipboard(sink_) == FALSE) {
        return false;
    }
    bool ok = false;
    if (EmptyClipboard() != FALSE) {
        ok = set_clipboard_blob(png_format, png_bytes.data(), png_bytes.size());
    }
    CloseClipboard();
    return ok;
}

std::optional<std::string> SystemIntegration::clipboard_get_image_png() const {
    const UINT png_format = RegisterClipboardFormatW(kPngClipboardFormat);
    if (png_format == 0 || OpenClipboard(sink_) == FALSE) {
        return std::nullopt;
    }
    std::optional<std::string> result;
    HANDLE handle = GetClipboardData(png_format);
    if (handle != nullptr) {
        const auto* bytes = static_cast<const char*>(GlobalLock(handle));
        if (bytes != nullptr) {
            result = std::string(bytes, GlobalSize(handle));
            GlobalUnlock(handle);
        }
    }
    CloseClipboard();
    return result;
}

// 凭据目标名使用单元分隔符，避免与 service/account 内合法字符冲突。
std::wstring credential_target(std::string_view service, std::string_view account) {
    std::string combined(service);
    combined.push_back('\x1f');
    combined.append(account);
    return utf8_to_utf16(combined);
}

bool SystemIntegration::secret_write(const Secret& secret) {
    if (validate_secret(secret) != Status::Ok) {
        return false;
    }
    const std::wstring target = credential_target(secret.service, secret.account);
    const std::wstring user = utf8_to_utf16(secret.account);

    CREDENTIALW credential{};
    credential.Type = CRED_TYPE_GENERIC;
    credential.TargetName = const_cast<LPWSTR>(target.c_str());
    credential.UserName = const_cast<LPWSTR>(user.c_str());
    credential.CredentialBlobSize = static_cast<DWORD>(secret.secret.size());
    credential.CredentialBlob = reinterpret_cast<LPBYTE>(const_cast<char*>(secret.secret.data()));
    credential.Persist = CRED_PERSIST_LOCAL_MACHINE;
    return CredWriteW(&credential, 0) != FALSE;
}

std::optional<std::string> SystemIntegration::secret_read(std::string_view service,
                                                          std::string_view account) const {
    const std::wstring target = credential_target(service, account);
    PCREDENTIALW credential = nullptr;
    if (CredReadW(target.c_str(), CRED_TYPE_GENERIC, 0, &credential) == FALSE ||
        credential == nullptr) {
        return std::nullopt;
    }
    std::string value;
    if (credential->CredentialBlob != nullptr && credential->CredentialBlobSize > 0) {
        value.assign(reinterpret_cast<const char*>(credential->CredentialBlob),
                     credential->CredentialBlobSize);
    }
    CredFree(credential);
    return value;
}

bool SystemIntegration::secret_delete(std::string_view service, std::string_view account) {
    const std::wstring target = credential_target(service, account);
    if (CredDeleteW(target.c_str(), CRED_TYPE_GENERIC, 0) != FALSE) {
        return true;
    }
    // 条目不存在视为成功，保证删除幂等。
    return GetLastError() == ERROR_NOT_FOUND;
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
    const std::string& title =
        notification.accessible_name.empty() ? notification.title : notification.accessible_name;
    wcsncpy_s(data.szInfoTitle, utf8_to_utf16(title).c_str(), _TRUNCATE);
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
