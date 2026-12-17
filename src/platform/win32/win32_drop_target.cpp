// NakedUI - Win32 OLE 拖放实现
//
// 结构就三块：DropTarget（收）、FileDataObject + FileDropSource（发）、以及把窗口
// 接进来的 install/uninstall。没有第四块，别在这里塞业务判断。
#include "win32_drop_target.h"

#if defined(_WIN32)

#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#ifndef NOMINMAX
#define NOMINMAX
#endif

#include <windows.h>
#include <objidl.h>
#include <ole2.h>
#include <oleidl.h>
#include <shellapi.h>
#include <shlobj.h>   // DROPFILES（MinGW 把它放在这儿，不放在 shellapi.h）

// rpcndr.h defines small as char, shadowing the Ribbon style member.
#ifdef small
#undef small
#endif
#include "nakedui/core/event.h"
#include "nakedui/core/window.h"

#include <algorithm>
#include <string>
#include <utility>
#include <vector>

namespace nui {
namespace win32drop {
namespace {

std::string wideToUtf8(const std::wstring& w) {
    if (w.empty()) return {};
    const int n = ::WideCharToMultiByte(CP_UTF8, 0, w.data(), static_cast<int>(w.size()), nullptr, 0,
                                        nullptr, nullptr);
    if (n <= 0) return {};
    std::string s(static_cast<std::size_t>(n), '\0');
    ::WideCharToMultiByte(CP_UTF8, 0, w.data(), static_cast<int>(w.size()), s.data(), n, nullptr,
                          nullptr);
    return s;
}

std::wstring utf8ToWide(const std::string& s) {
    if (s.empty()) return {};
    const int n = ::MultiByteToWideChar(CP_UTF8, 0, s.data(), static_cast<int>(s.size()), nullptr, 0);
    if (n <= 0) return {};
    std::wstring w(static_cast<std::size_t>(n), L'\0');
    ::MultiByteToWideChar(CP_UTF8, 0, s.data(), static_cast<int>(s.size()), w.data(), n);
    return w;
}

// OLE 的 grfKeyState 只有 MK_* 位，没有 Alt —— 和 Win32 一致，不去猜。
int modifiersFrom(DWORD keyState) {
    int mods = NoModifier;
    if (keyState & MK_SHIFT) mods |= ShiftModifier;
    if (keyState & MK_CONTROL) mods |= ControlModifier;
    return mods;
}

// 从 IDataObject 里取 CF_HDROP 的文件列表。
// 只在 DragEnter 时取一次：拖同一个东西时源方可能在 DragOver 阶段已经不放数据了
// （延迟渲染），每个 Over 都 GetData 既慢又可能失败。
bool readFileList(IDataObject* data, std::vector<std::string>& out) {
    out.clear();
    if (!data) return false;

    FORMATETC fmt{};
    fmt.cfFormat = CF_HDROP;
    fmt.ptd = nullptr;
    fmt.dwAspect = DVASPECT_CONTENT;
    fmt.lindex = -1;
    fmt.tymed = TYMED_HGLOBAL;

    STGMEDIUM medium{};
    if (FAILED(data->GetData(&fmt, &medium))) return false;

    bool ok = false;
    if (medium.tymed == TYMED_HGLOBAL && medium.hGlobal) {
        auto drop = static_cast<HDROP>(::GlobalLock(medium.hGlobal));
        if (drop) {
            const UINT count = ::DragQueryFileW(drop, 0xFFFFFFFFu, nullptr, 0);
            out.reserve(count);
            for (UINT i = 0; i < count; ++i) {
                const UINT len = ::DragQueryFileW(drop, i, nullptr, 0);
                if (len == 0) continue;
                std::wstring w(static_cast<std::size_t>(len) + 1, L'\0');
                const UINT got = ::DragQueryFileW(drop, i, w.data(), len + 1);
                if (got == 0) continue;
                w.resize(got);
                out.push_back(wideToUtf8(w));
            }
            ::GlobalUnlock(medium.hGlobal);
            ok = !out.empty();
        }
    }
    ::ReleaseStgMedium(&medium);
    return ok;
}

// ---------------------------------------------------------------- 放置目标

class DropTarget final : public IDropTarget {
public:
    DropTarget(HWND hwnd, Window* owner) : hwnd_(hwnd), owner_(owner) {}

    // ---- IUnknown ----
    HRESULT STDMETHODCALLTYPE QueryInterface(REFIID riid, void** ppv) override {
        if (!ppv) return E_POINTER;
        if (::IsEqualIID(riid, IID_IUnknown) || ::IsEqualIID(riid, IID_IDropTarget)) {
            *ppv = static_cast<IDropTarget*>(this);
            AddRef();
            return S_OK;
        }
        *ppv = nullptr;
        return E_NOINTERFACE;
    }
    ULONG STDMETHODCALLTYPE AddRef() override {
        return static_cast<ULONG>(::InterlockedIncrement(&ref_));
    }
    ULONG STDMETHODCALLTYPE Release() override {
        const ULONG n = static_cast<ULONG>(::InterlockedDecrement(&ref_));
        if (n == 0) delete this;
        return n;
    }

    // ---- IDropTarget ----
    HRESULT STDMETHODCALLTYPE DragEnter(IDataObject* data, DWORD keyState, POINTL pt,
                                        DWORD* effect) override {
        if (!effect) return E_INVALIDARG;
        *effect = DROPEFFECT_NONE;
        if (!owner_ || !hwnd_) return S_OK;
        if (!readFileList(data, files_)) return S_OK;  // 不是文件（纯文本、位图），不接

        const DWORD allowed = *effect;
        const Point local = toClient(pt);
        const unsigned eff = owner_->dragEnter(files_, local, modifiersFrom(keyState), allowed);
        if (eff == DropEffectNone) {
            files_.clear();
            return S_OK;
        }
        *effect = eff;
        return S_OK;
    }

    HRESULT STDMETHODCALLTYPE DragOver(DWORD keyState, POINTL pt, DWORD* effect) override {
        if (!effect) return E_INVALIDARG;
        *effect = DROPEFFECT_NONE;
        if (!owner_ || files_.empty()) return S_OK;

        const DWORD allowed = *effect;
        const Point local = toClient(pt);
        const unsigned eff = owner_->dragOver(files_, local, modifiersFrom(keyState), allowed);
        if (eff != DropEffectNone) *effect = eff;
        return S_OK;
    }

    HRESULT STDMETHODCALLTYPE DragLeave() override {
        files_.clear();
        if (owner_) owner_->dragLeave();
        return S_OK;
    }

    HRESULT STDMETHODCALLTYPE Drop(IDataObject* data, DWORD keyState, POINTL pt,
                                   DWORD* effect) override {
        if (!effect) return E_INVALIDARG;
        *effect = DROPEFFECT_NONE;
        if (!owner_ || !hwnd_) return S_OK;

        // 用 DragEnter 缓存的那份；缓存为空时才回源再取一次
        // （个别源在 Drop 阶段才真正提供数据）
        if (files_.empty() && !readFileList(data, files_)) return S_OK;

        const Point local = toClient(pt);
        const bool accepted = owner_->dropFiles(files_, local);
        files_.clear();
        if (!accepted) return S_OK;

        // **只返回 COPY，永远不返回 MOVE。**
        // 返回 MOVE 会让源方（资源管理器）把原文件删掉 —— 用户把压缩包拖进解压软件、
        // 解压软件回一个 MOVE，压缩包当场消失。这类"数据丢失"投诉无从解释，只能预防。
        *effect = DROPEFFECT_COPY;
        (void)keyState;
        return S_OK;
    }

private:
    Point toClient(POINTL pt) const {
        POINT p{pt.x, pt.y};
        ::ScreenToClient(hwnd_, &p);
        return Point(p.x, p.y);
    }

    LONG ref_ = 1;
    HWND hwnd_ = nullptr;
    Window* owner_ = nullptr;
    std::vector<std::string> files_;
};

// ---------------------------------------------------------------- 拖动源

// 最简 IEnumFORMATETC：只枚举 CF_HDROP 一项。
// 为什么不能直接返回 E_NOTIMPL：有些目标（旧版资源管理器、部分压缩软件）
// 靠 EnumFormatEtc 探测源能给什么格式，拿不到就整个拒绝这次拖放。
class SingleFormatEnum final : public IEnumFORMATETC {
public:
    explicit SingleFormatEnum(FORMATETC fmt) : fmt_(fmt) {}

    HRESULT STDMETHODCALLTYPE QueryInterface(REFIID riid, void** ppv) override {
        if (!ppv) return E_POINTER;
        if (::IsEqualIID(riid, IID_IUnknown) || ::IsEqualIID(riid, IID_IEnumFORMATETC)) {
            *ppv = static_cast<IEnumFORMATETC*>(this);
            AddRef();
            return S_OK;
        }
        *ppv = nullptr;
        return E_NOINTERFACE;
    }
    ULONG STDMETHODCALLTYPE AddRef() override {
        return static_cast<ULONG>(::InterlockedIncrement(&ref_));
    }
    ULONG STDMETHODCALLTYPE Release() override {
        const ULONG n = static_cast<ULONG>(::InterlockedDecrement(&ref_));
        if (n == 0) delete this;
        return n;
    }

    HRESULT STDMETHODCALLTYPE Next(ULONG count, FORMATETC* out, ULONG* fetched) override {
        if (!out) return E_POINTER;
        ULONG n = 0;
        while (n < count && index_ < 1) {
            out[n++] = fmt_;
            ++index_;
        }
        if (fetched) *fetched = n;
        return n == count ? S_OK : S_FALSE;
    }
    HRESULT STDMETHODCALLTYPE Skip(ULONG count) override {
        index_ = std::min<std::size_t>(index_ + count, 1);
        return index_ < 1 ? S_OK : S_FALSE;
    }
    HRESULT STDMETHODCALLTYPE Reset() override {
        index_ = 0;
        return S_OK;
    }
    HRESULT STDMETHODCALLTYPE Clone(IEnumFORMATETC** out) override {
        if (!out) return E_POINTER;
        auto* copy = new SingleFormatEnum(fmt_);
        copy->index_ = index_;
        *out = copy;
        return S_OK;
    }

private:
    LONG ref_ = 1;
    FORMATETC fmt_{};
    std::size_t index_ = 0;
};

// 只提供 CF_HDROP 的 IDataObject。
// CF_HDROP 的数据是一块 HGLOBAL：DROPFILES 头 + 一串双 \0 结尾的宽字符路径。
class FileDataObject final : public IDataObject {
public:
    explicit FileDataObject(std::vector<std::wstring> paths) : paths_(std::move(paths)) {
        fmt_.cfFormat = CF_HDROP;
        fmt_.ptd = nullptr;
        fmt_.dwAspect = DVASPECT_CONTENT;
        fmt_.lindex = -1;
        fmt_.tymed = TYMED_HGLOBAL;
    }

    HRESULT STDMETHODCALLTYPE QueryInterface(REFIID riid, void** ppv) override {
        if (!ppv) return E_POINTER;
        if (::IsEqualIID(riid, IID_IUnknown) || ::IsEqualIID(riid, IID_IDataObject)) {
            *ppv = static_cast<IDataObject*>(this);
            AddRef();
            return S_OK;
        }
        *ppv = nullptr;
        return E_NOINTERFACE;
    }
    ULONG STDMETHODCALLTYPE AddRef() override {
        return static_cast<ULONG>(::InterlockedIncrement(&ref_));
    }
    ULONG STDMETHODCALLTYPE Release() override {
        const ULONG n = static_cast<ULONG>(::InterlockedDecrement(&ref_));
        if (n == 0) delete this;
        return n;
    }

    HRESULT STDMETHODCALLTYPE GetData(FORMATETC* fmt, STGMEDIUM* medium) override {
        if (!fmt || !medium) return E_POINTER;
        if (fmt->cfFormat != CF_HDROP || fmt->tymed != TYMED_HGLOBAL) {
            return DV_E_FORMATETC;
        }
        HGLOBAL handle = buildDropFiles();
        if (!handle) return E_OUTOFMEMORY;

        medium->tymed = TYMED_HGLOBAL;
        medium->hGlobal = handle;
        medium->pUnkForRelease = nullptr;
        return S_OK;
    }

    HRESULT STDMETHODCALLTYPE GetDataHere(FORMATETC*, STGMEDIUM*) override { return E_NOTIMPL; }

    HRESULT STDMETHODCALLTYPE QueryGetData(FORMATETC* fmt) override {
        if (!fmt) return E_POINTER;
        return (fmt->cfFormat == CF_HDROP && fmt->tymed == TYMED_HGLOBAL) ? S_OK : DV_E_FORMATETC;
    }

    HRESULT STDMETHODCALLTYPE GetCanonicalFormatEtc(FORMATETC*, FORMATETC* out) override {
        if (!out) return E_POINTER;
        out->ptd = nullptr;
        return DATA_S_SAMEFORMATETC;
    }

    HRESULT STDMETHODCALLTYPE SetData(FORMATETC*, STGMEDIUM*, BOOL) override { return E_NOTIMPL; }

    HRESULT STDMETHODCALLTYPE EnumFormatEtc(DWORD direction, IEnumFORMATETC** out) override {
        if (!out) return E_POINTER;
        *out = nullptr;
        if (direction != DATADIR_GET) return E_NOTIMPL;
        *out = new SingleFormatEnum(fmt_);
        return S_OK;
    }

    HRESULT STDMETHODCALLTYPE DAdvise(FORMATETC*, DWORD, IAdviseSink*, DWORD*) override {
        return OLE_E_ADVISENOTSUPPORTED;
    }
    HRESULT STDMETHODCALLTYPE DUnadvise(DWORD) override { return OLE_E_ADVISENOTSUPPORTED; }
    HRESULT STDMETHODCALLTYPE EnumDAdvise(IEnumSTATDATA**) override {
        return OLE_E_ADVISENOTSUPPORTED;
    }

private:
    HGLOBAL buildDropFiles() const {
        std::size_t chars = 1;  // 末尾的额外 \0（DROPFILES 用双 \0 结尾）
        for (const std::wstring& p : paths_) chars += p.size() + 1;

        const std::size_t bytes = sizeof(DROPFILES) + chars * sizeof(wchar_t);
        HGLOBAL handle = ::GlobalAlloc(GMEM_MOVEABLE | GMEM_ZEROINIT, bytes);
        if (!handle) return nullptr;

        auto* df = static_cast<DROPFILES*>(::GlobalLock(handle));
        if (!df) {
            ::GlobalFree(handle);
            return nullptr;
        }
        df->pFiles = sizeof(DROPFILES);
        df->fWide = TRUE;

        auto* cursor = reinterpret_cast<wchar_t*>(reinterpret_cast<BYTE*>(df) + sizeof(DROPFILES));
        for (const std::wstring& p : paths_) {
            std::copy(p.begin(), p.end(), cursor);
            cursor += p.size();
            *cursor++ = L'\0';
        }
        *cursor = L'\0';  // 双 \0 结尾

        ::GlobalUnlock(handle);
        return handle;
    }

    LONG ref_ = 1;
    std::vector<std::wstring> paths_;
    FORMATETC fmt_{};
};

class FileDropSource final : public IDropSource {
public:
    HRESULT STDMETHODCALLTYPE QueryInterface(REFIID riid, void** ppv) override {
        if (!ppv) return E_POINTER;
        if (::IsEqualIID(riid, IID_IUnknown) || ::IsEqualIID(riid, IID_IDropSource)) {
            *ppv = static_cast<IDropSource*>(this);
            AddRef();
            return S_OK;
        }
        *ppv = nullptr;
        return E_NOINTERFACE;
    }
    ULONG STDMETHODCALLTYPE AddRef() override {
        return static_cast<ULONG>(::InterlockedIncrement(&ref_));
    }
    ULONG STDMETHODCALLTYPE Release() override {
        const ULONG n = static_cast<ULONG>(::InterlockedDecrement(&ref_));
        if (n == 0) delete this;
        return n;
    }

    HRESULT STDMETHODCALLTYPE QueryContinueDrag(BOOL escapePressed, DWORD keyState) override {
        if (escapePressed) return DRAGDROP_S_CANCEL;
        // 左键松开就是放下。只认左键：右键菜单拖放在解压软件里没有意义
        if ((keyState & MK_LBUTTON) == 0) return DRAGDROP_S_DROP;
        return S_OK;
    }
    HRESULT STDMETHODCALLTYPE GiveFeedback(DWORD) override {
        return DRAGDROP_S_USEDEFAULTCURSORS;
    }

private:
    LONG ref_ = 1;
};

}  // namespace

// ---------------------------------------------------------------- 对外

bool install(void* hwndRaw, Window* owner) {
    HWND hwnd = static_cast<HWND>(hwndRaw);
    if (!hwnd || !owner) return false;

    auto* target = new DropTarget(hwnd, owner);
    // RegisterDragDrop 成功时会自行 AddRef，所以这里要放掉自己的那份
    const HRESULT hr = ::RegisterDragDrop(hwnd, target);
    target->Release();
    return SUCCEEDED(hr);
}

void uninstall(void* hwndRaw) {
    HWND hwnd = static_cast<HWND>(hwndRaw);
    if (hwnd) ::RevokeDragDrop(hwnd);
}

bool beginFileDrag(void* hwndRaw, const std::vector<std::string>& utf8Paths, unsigned allowedEffects,
                   unsigned* resultEffect) {
    if (resultEffect) *resultEffect = 0;
    (void)hwndRaw;  // DoDragDrop 走当前线程的输入队列，不需要窗口句柄

    std::vector<std::wstring> wide;
    wide.reserve(utf8Paths.size());
    for (const std::string& p : utf8Paths) {
        std::wstring w = utf8ToWide(p);
        if (!w.empty()) wide.push_back(std::move(w));
    }
    if (wide.empty()) return false;

    auto* data = new FileDataObject(std::move(wide));
    auto* source = new FileDropSource();

    DWORD effect = allowedEffects;
    const HRESULT hr = ::DoDragDrop(data, source, allowedEffects, &effect);

    source->Release();
    data->Release();

    if (hr == DRAGDROP_S_DROP) {
        if (resultEffect) *resultEffect = effect;
        return true;
    }
    return false;
}

}  // namespace win32drop
}  // namespace nui

#endif  // _WIN32
