#include "win32_system.h"

#include <cstring>
#include <optional>
#include <string>
#include <string_view>

#include "fns/kernel/clipboard.h"
#include "win32_util.h"

namespace fns::kernel::win32_detail {
namespace {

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

}  // namespace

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

}  // namespace fns::kernel::win32_detail
