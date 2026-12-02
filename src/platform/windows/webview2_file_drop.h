#pragma once

#include <windows.h>

#include <ole2.h>
#include <shellapi.h>
#include <shlobj.h>

#include <atomic>
#include <cstring>
#include <functional>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

#include "win32_util.h"

namespace fns::kernel::win32_detail {

// 转义为 JSON 字符串内容（不含两侧引号）。路径中的反斜杠必须转义。
inline std::string escape_json_string(std::string_view text) {
    static constexpr char kHex[] = "0123456789abcdef";
    std::string out;
    out.reserve(text.size() + 8);
    for (const char raw : text) {
        const auto c = static_cast<unsigned char>(raw);
        switch (c) {
            case '"':
                out += "\\\"";
                break;
            case '\\':
                out += "\\\\";
                break;
            case '\b':
                out += "\\b";
                break;
            case '\f':
                out += "\\f";
                break;
            case '\n':
                out += "\\n";
                break;
            case '\r':
                out += "\\r";
                break;
            case '\t':
                out += "\\t";
                break;
            default:
                if (c < 0x20) {
                    out += "\\u00";
                    out.push_back(kHex[c >> 4]);
                    out.push_back(kHex[c & 0x0F]);
                } else {
                    out.push_back(raw);
                }
                break;
        }
    }
    return out;
}

// 页面收到的消息：{"type":"file_drop","paths":["C:\\a.txt", ...]}
inline std::string build_file_drop_message_json(const std::vector<std::string>& paths) {
    std::string out = "{\"type\":\"file_drop\",\"paths\":[";
    for (std::size_t index = 0; index < paths.size(); ++index) {
        if (index != 0) {
            out.push_back(',');
        }
        out.push_back('"');
        out += escape_json_string(paths[index]);
        out.push_back('"');
    }
    out += "]}";
    return out;
}

// 合成 CF_HDROP 的 IDataObject：供测试用 IDataObject 驱动真实 Drop 路径。
class FileDropDataObject final : public IDataObject {
   public:
    explicit FileDropDataObject(std::vector<std::wstring> paths, bool hdrop = true)
        : paths_(std::move(paths)), hdrop_(hdrop) {}

    HRESULT STDMETHODCALLTYPE QueryInterface(REFIID riid, void** object) override {
        if (object == nullptr) {
            return E_POINTER;
        }
        if (riid == IID_IUnknown || riid == IID_IDataObject) {
            *object = static_cast<IDataObject*>(this);
            AddRef();
            return S_OK;
        }
        *object = nullptr;
        return E_NOINTERFACE;
    }

    ULONG STDMETHODCALLTYPE AddRef() override {
        return refs_.fetch_add(1, std::memory_order_relaxed) + 1;
    }

    ULONG STDMETHODCALLTYPE Release() override {
        const ULONG remaining = refs_.fetch_sub(1, std::memory_order_acq_rel) - 1;
        if (remaining == 0) {
            delete this;
        }
        return remaining;
    }

    HRESULT STDMETHODCALLTYPE GetData(FORMATETC* format, STGMEDIUM* medium) override {
        if (format == nullptr || medium == nullptr || !hdrop_ || format->cfFormat != CF_HDROP ||
            (format->tymed & TYMED_HGLOBAL) == 0) {
            return DV_E_FORMATETC;
        }
        HGLOBAL source = make_hdrop();
        if (source == nullptr) {
            return E_OUTOFMEMORY;
        }
        const SIZE_T size = GlobalSize(source);
        HGLOBAL copy = GlobalAlloc(GMEM_MOVEABLE, size);
        if (copy == nullptr) {
            GlobalFree(source);
            return E_OUTOFMEMORY;
        }
        void* target = GlobalLock(copy);
        const void* data = GlobalLock(source);
        if (target == nullptr || data == nullptr) {
            if (target != nullptr) {
                GlobalUnlock(copy);
            }
            if (data != nullptr) {
                GlobalUnlock(source);
            }
            GlobalFree(copy);
            GlobalFree(source);
            return E_OUTOFMEMORY;
        }
        std::memcpy(target, data, size);
        GlobalUnlock(source);
        GlobalUnlock(copy);
        GlobalFree(source);

        medium->tymed = TYMED_HGLOBAL;
        medium->hGlobal = copy;
        medium->pUnkForRelease = nullptr;
        return S_OK;
    }

    HRESULT STDMETHODCALLTYPE GetDataHere(FORMATETC*, STGMEDIUM*) override { return E_NOTIMPL; }

    HRESULT STDMETHODCALLTYPE QueryGetData(FORMATETC* format) override {
        if (hdrop_ && format != nullptr && format->cfFormat == CF_HDROP &&
            (format->tymed & TYMED_HGLOBAL) != 0) {
            return S_OK;
        }
        return DV_E_FORMATETC;
    }

    HRESULT STDMETHODCALLTYPE GetCanonicalFormatEtc(FORMATETC*, FORMATETC*) override {
        return E_NOTIMPL;
    }
    HRESULT STDMETHODCALLTYPE SetData(FORMATETC*, STGMEDIUM*, BOOL) override { return E_NOTIMPL; }
    HRESULT STDMETHODCALLTYPE EnumFormatEtc(DWORD, IEnumFORMATETC**) override { return E_NOTIMPL; }
    HRESULT STDMETHODCALLTYPE DAdvise(FORMATETC*, DWORD, IAdviseSink*, DWORD*) override {
        return OLE_E_ADVISENOTSUPPORTED;
    }
    HRESULT STDMETHODCALLTYPE DUnadvise(DWORD) override { return OLE_E_ADVISENOTSUPPORTED; }
    HRESULT STDMETHODCALLTYPE EnumDAdvise(IEnumSTATDATA**) override {
        return OLE_E_ADVISENOTSUPPORTED;
    }

   private:
    HGLOBAL make_hdrop() const {
        SIZE_T chars = 1;  // 末尾双空字符
        for (const auto& path : paths_) {
            chars += path.size() + 1;
        }
        const SIZE_T bytes = sizeof(DROPFILES) + chars * sizeof(wchar_t);
        HGLOBAL memory = GlobalAlloc(GMEM_MOVEABLE | GMEM_ZEROINIT, bytes);
        if (memory == nullptr) {
            return nullptr;
        }
        auto* drop = static_cast<DROPFILES*>(GlobalLock(memory));
        if (drop == nullptr) {
            GlobalFree(memory);
            return nullptr;
        }
        drop->pFiles = sizeof(DROPFILES);
        drop->fWide = TRUE;
        auto* cursor =
            reinterpret_cast<wchar_t*>(reinterpret_cast<BYTE*>(drop) + sizeof(DROPFILES));
        for (const auto& path : paths_) {
            std::memcpy(cursor, path.c_str(), (path.size() + 1) * sizeof(wchar_t));
            cursor += path.size() + 1;
        }
        *cursor = L'\0';
        GlobalUnlock(memory);
        return memory;
    }

    std::vector<std::wstring> paths_;
    bool hdrop_ = true;
    std::atomic<ULONG> refs_{1};
};

// 只接受 CF_HDROP 的 OLE 拖放目标。Drop 在 UI 线程把真实路径交给回调。
class FileDropTarget final : public IDropTarget {
   public:
    using Callback = std::function<void(std::vector<std::string>)>;

    explicit FileDropTarget(Callback callback) : callback_(std::move(callback)) {}

    HRESULT STDMETHODCALLTYPE QueryInterface(REFIID riid, void** object) override {
        if (object == nullptr) {
            return E_POINTER;
        }
        if (riid == IID_IUnknown || riid == IID_IDropTarget) {
            *object = static_cast<IDropTarget*>(this);
            AddRef();
            return S_OK;
        }
        *object = nullptr;
        return E_NOINTERFACE;
    }

    ULONG STDMETHODCALLTYPE AddRef() override {
        return refs_.fetch_add(1, std::memory_order_relaxed) + 1;
    }

    ULONG STDMETHODCALLTYPE Release() override {
        const ULONG remaining = refs_.fetch_sub(1, std::memory_order_acq_rel) - 1;
        if (remaining == 0) {
            delete this;
        }
        return remaining;
    }

    HRESULT STDMETHODCALLTYPE DragEnter(IDataObject* data, DWORD, POINTL, DWORD* effect) override {
        acceptable_ = accepts(data);
        if (effect != nullptr) {
            *effect = acceptable_ ? DROPEFFECT_COPY : DROPEFFECT_NONE;
        }
        return S_OK;
    }

    HRESULT STDMETHODCALLTYPE DragOver(DWORD, POINTL, DWORD* effect) override {
        if (effect != nullptr) {
            *effect = acceptable_ ? DROPEFFECT_COPY : DROPEFFECT_NONE;
        }
        return S_OK;
    }

    HRESULT STDMETHODCALLTYPE DragLeave() override {
        acceptable_ = false;
        return S_OK;
    }

    HRESULT STDMETHODCALLTYPE Drop(IDataObject* data, DWORD, POINTL, DWORD* effect) override {
        acceptable_ = false;
        if (effect != nullptr) {
            *effect = DROPEFFECT_NONE;
        }
        if (data == nullptr) {
            return S_OK;
        }

        FORMATETC format = hdrop_format();
        STGMEDIUM medium{};
        if (FAILED(data->GetData(&format, &medium))) {
            return S_OK;
        }

        std::vector<std::string> paths;
        if (medium.tymed == TYMED_HGLOBAL && medium.hGlobal != nullptr) {
            const auto drop = static_cast<HDROP>(GlobalLock(medium.hGlobal));
            if (drop != nullptr) {
                const UINT count = DragQueryFileW(drop, 0xFFFFFFFF, nullptr, 0);
                for (UINT index = 0; index < count; ++index) {
                    const UINT length = DragQueryFileW(drop, index, nullptr, 0);
                    if (length == 0) {
                        continue;
                    }
                    std::wstring path(static_cast<std::size_t>(length) + 1, L'\0');
                    const UINT copied =
                        DragQueryFileW(drop, index, path.data(), static_cast<UINT>(path.size()));
                    if (copied == 0) {
                        continue;
                    }
                    path.resize(copied);
                    paths.push_back(utf16_to_utf8(path));
                }
                GlobalUnlock(medium.hGlobal);
            }
        }
        ReleaseStgMedium(&medium);

        if (paths.empty()) {
            return S_OK;
        }
        if (effect != nullptr) {
            *effect = DROPEFFECT_COPY;
        }
        if (callback_) {
            callback_(std::move(paths));
        }
        return S_OK;
    }

   private:
    static FORMATETC hdrop_format() {
        FORMATETC format{};
        format.cfFormat = CF_HDROP;
        format.ptd = nullptr;
        format.dwAspect = DVASPECT_CONTENT;
        format.lindex = -1;
        format.tymed = TYMED_HGLOBAL;
        return format;
    }

    static bool accepts(IDataObject* data) {
        if (data == nullptr) {
            return false;
        }
        FORMATETC format = hdrop_format();
        return data->QueryGetData(&format) == S_OK;
    }

    std::atomic<ULONG> refs_{1};
    bool acceptable_ = false;
    Callback callback_;
};

}  // namespace fns::kernel::win32_detail
