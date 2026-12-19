// NakedUI - Windows Shell 文件类型图标（SHGetFileInfoW + 系统图像列表）
//
// 与 PipeUI 的 ShellFileIconProvider 同源，两处踩过的坑直接继承：
//   1. IID_IImageList 自带，不用 libuuid 导出的符号（MinGW 工具链不一定有）；
//   2. 分两层缓存、按 iIcon 索引去重 —— 几千个 .dll 在系统图像列表里是同一个索引，
//      按路径缓存会全 miss。WinSxS 那 25000 个目录就是 19 秒的实测数字。
#include "nakedui/platform/shell_icon.h"
#include "platform/platform.h"

#if defined(_WIN32)

#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#ifndef NOMINMAX
#define NOMINMAX
#endif

#include <windows.h>
#include <shellapi.h>        // SHGetFileInfoW / SHGetImageList / SHIL_*
#include <shlobj.h>
#include <shobjidl.h>
#include <commoncontrols.h>  // IImageList

#include <cctype>
#include <cstring>
#include <list>
#include <memory>
#include <mutex>
#include <string>
#include <unordered_map>
#include <utility>
#include <vector>

namespace nui {

namespace {
std::wstring utf8ToWide(std::string_view s);
}

namespace detail {

std::vector<std::string> platformDriveRoots() {
    const DWORD drives = GetLogicalDrives();
    std::vector<std::string> roots;
    for (int index = 0; index < 26; ++index) {
        if ((drives & (1u << index)) == 0) continue;
        std::string root = "A:\\";
        root[0] = static_cast<char>('A' + index);
        roots.push_back(std::move(root));
    }
    return roots;
}

bool platformRecyclePath(const std::string& path) {
    // SHCreateItemFromParsingName 只接受原生绝对路径。
    const int chars = MultiByteToWideChar(CP_UTF8, MB_ERR_INVALID_CHARS, path.data(),
                                          static_cast<int>(path.size()), nullptr, 0);
    if (chars <= 0) return false;
    std::wstring wide(static_cast<size_t>(chars), L'\0');
    if (!MultiByteToWideChar(CP_UTF8, MB_ERR_INVALID_CHARS, path.data(),
                            static_cast<int>(path.size()), wide.data(), chars)) return false;

    // 不向没有可用回收站的卷提交删除操作，尤其是 UNC 共享和映射的网络磁盘。
    wchar_t volume[MAX_PATH]{};
    SHQUERYRBINFO bin{};
    bin.cbSize = sizeof(bin);
    if (!GetVolumePathNameW(wide.c_str(), volume, MAX_PATH) || GetDriveTypeW(volume) == DRIVE_REMOTE ||
        FAILED(SHQueryRecycleBinW(volume, &bin))) return false;

    IShellItem* item = nullptr;
    if (FAILED(SHCreateItemFromParsingName(wide.c_str(), nullptr, IID_PPV_ARGS(&item)))) return false;
    constexpr CLSID fileOperation = {0x3ad05575, 0x8857, 0x4850,
                                     {0x92, 0x77, 0x11, 0xb8, 0x5b, 0xdb, 0x8e, 0x09}};
    IFileOperation* operation = nullptr;
    const HRESULT creation = CoCreateInstance(fileOperation, nullptr, CLSCTX_INPROC_SERVER,
                                               IID_PPV_ARGS(&operation));
    BOOL aborted = TRUE;
    const bool ok = SUCCEEDED(creation) &&
        SUCCEEDED(operation->SetOperationFlags(FOFX_RECYCLEONDELETE | FOF_NO_UI | FOFX_EARLYFAILURE)) &&
        SUCCEEDED(operation->DeleteItem(item, nullptr)) &&
        SUCCEEDED(operation->PerformOperations()) &&
        SUCCEEDED(operation->GetAnyOperationsAborted(&aborted)) && !aborted;
    if (operation) operation->Release();
    item->Release();
    return ok;
}

bool platformRenamePath(const std::string& from, const std::string& to) {
    const auto source = utf8ToWide(from);
    const auto destination = utf8ToWide(to);
    return !source.empty() && !destination.empty() &&
        MoveFileW(source.c_str(), destination.c_str()) != FALSE;
}

} // namespace detail

namespace {

// MinGW 的 commoncontrols.h 有完整 IImageList，但没有导出 IID_IImageList 这个常量。
// 值取自 SDK：{46EB5926-582E-4017-9FDF-E8998DAA0950}。
constexpr IID kImageListIid = {0x46EB5926,
                               0x582E,
                               0x4017,
                               {0x9F, 0xDF, 0xE8, 0x99, 0x8D, 0xAA, 0x09, 0x50}};

// ---------------------------------------------------------------- 缓存
//
// 容量按"一个目录列表里能出现的不同类型数"给的：扩展名撑死几百种，
// 索引缓存 4096 足够覆盖整天操作；图像缓存 1024 是因为每个索引还要按 4 档尺寸分开存。
template <typename V>
class LruCache {
public:
    explicit LruCache(std::size_t capacity) : capacity_(capacity) {}

    // 命中时把节点挪到表头（最近使用）。返回的指针只在下次调用前有效。
    const V* get(const std::string& key) {
        auto it = index_.find(key);
        if (it == index_.end()) return nullptr;
        entries_.splice(entries_.begin(), entries_, it->second);
        return &it->second->second;
    }

    void put(const std::string& key, V value) {
        auto it = index_.find(key);
        if (it != index_.end()) {
            it->second->second = std::move(value);
            entries_.splice(entries_.begin(), entries_, it->second);
            return;
        }
        entries_.emplace_front(key, std::move(value));
        index_[key] = entries_.begin();
        while (index_.size() > capacity_) {
            index_.erase(entries_.back().first);
            entries_.pop_back();
        }
    }

    void clear() {
        entries_.clear();
        index_.clear();
    }

private:
    std::size_t capacity_;
    std::list<std::pair<std::string, V>> entries_;
    std::unordered_map<std::string, typename std::list<std::pair<std::string, V>>::iterator> index_;
};

std::mutex& cacheMutex() {
    static std::mutex m;
    return m;
}

// key -> iIcon。-1 也要缓存：取不到的路径没必要每次重试。
LruCache<int>& indexCache() {
    static LruCache<int> c(4096);
    return c;
}

// "iIcon|size" -> ImageRef
LruCache<ImageRef>& imageCache() {
    static LruCache<ImageRef> c(1024);
    return c;
}

// 系统图像列表：SHGetImageList 成功即已 AddRef。
//
// **故意不在析构里 Release**：静态对象析构发生在 main 之后，那时 UI 线程的
// OleUninitialize 早已跑完、shell 的 dll 可能已卸载，这时候调 Release 是确切的
// 崩溃风险，比泄漏严重得多。进程退出时 OS 统一回收。真要干净，就在
// Application 关闭流程里显式调用，别指望静态析构。
struct ImageListCache {
    std::unordered_map<int, IImageList*> lists;
};

ImageListCache& imageListCache() {
    static ImageListCache cache;
    return cache;
}

IImageList* systemImageList(int shil) {
    ImageListCache& cache = imageListCache();
    auto it = cache.lists.find(shil);
    if (it != cache.lists.end()) return it->second;

    IImageList* images = nullptr;
    if (SUCCEEDED(::SHGetImageList(shil, kImageListIid, reinterpret_cast<void**>(&images))) &&
        images != nullptr) {
        cache.lists.emplace(shil, images);
        return images;
    }
    return nullptr;
}

// ---------------------------------------------------------------- 小工具

std::wstring utf8ToWide(std::string_view s) {
    if (s.empty()) return {};
    const int n = ::MultiByteToWideChar(CP_UTF8, 0, s.data(), static_cast<int>(s.size()), nullptr, 0);
    if (n <= 0) return {};
    std::wstring w(static_cast<std::size_t>(n), L'\0');
    ::MultiByteToWideChar(CP_UTF8, 0, s.data(), static_cast<int>(s.size()), w.data(), n);
    return w;
}

int toShil(ShellIconSize size) {
    switch (size) {
    case ShellIconSize::Small: return SHIL_SMALL;
    case ShellIconSize::Large: return SHIL_LARGE;
    case ShellIconSize::ExtraLarge: return SHIL_EXTRALARGE;
    case ShellIconSize::Jumbo: return SHIL_JUMBO;
    }
    return SHIL_LARGE;
}

// 不含点的扩展名，小写。"a/b.c\0" → "c"
std::string lowerExt(std::string_view path) {
    const std::size_t slash = path.find_last_of("/\\");
    const std::size_t dot = path.find_last_of('.');
    if (dot == std::string_view::npos) return {};
    if (slash != std::string_view::npos && dot < slash) return {};
    std::string e(path.substr(dot + 1));
    for (char& c : e) c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
    return e;
}

// 这几类"一个文件一个图标"（程序自带、快捷方式指向的目标、图标容器），
// 按扩展名缓存会把所有 .exe 画成同一个 —— 用户一眼就看出来不对。
bool isPerFileIconType(std::string_view ext) {
    return ext == "exe" || ext == "lnk" || ext == "ico" || ext == "url" || ext == "scr" ||
           ext == "cur" || ext == "ani" || ext == "icns" || ext == "msi" || ext == "dll";
}

// SHGetImageList 需要 COM。UI 线程通常已经被 OleInitialize 设成 STA，
// 这时 CoInitializeEx 返回 S_FALSE —— 仍然要配对 CoUninitialize，否则引用计数会漏。
// RPC_E_CHANGED_MODE 表示线程已是别的套间模型：借用，不配对。
class ComBorrow {
public:
    ComBorrow() : hr_(::CoInitializeEx(nullptr, COINIT_APARTMENTTHREADED)) {}
    ~ComBorrow() {
        if (hr_ == S_OK || hr_ == S_FALSE) ::CoUninitialize();
    }
    ComBorrow(const ComBorrow&) = delete;
    ComBorrow& operator=(const ComBorrow&) = delete;
    bool ok() const { return hr_ == S_OK || hr_ == S_FALSE || hr_ == RPC_E_CHANGED_MODE; }

private:
    HRESULT hr_;
};

// HICON -> 预乘 BGRA ImageRef
ImageRef iconToImage(HICON icon, int w, int h) {
    if (!icon || w <= 0 || h <= 0) return nullptr;
    if (w > 1024 || h > 1024) return nullptr;  // 防御：系统不该给出这种尺寸

    BITMAPINFO bmi{};
    bmi.bmiHeader.biSize = sizeof(BITMAPINFOHEADER);
    bmi.bmiHeader.biWidth = w;
    bmi.bmiHeader.biHeight = -h;  // 负数 = top-down，省一次上下翻转
    bmi.bmiHeader.biPlanes = 1;
    bmi.bmiHeader.biBitCount = 32;
    bmi.bmiHeader.biCompression = BI_RGB;

    void* bits = nullptr;
    HBITMAP dib = ::CreateDIBSection(nullptr, &bmi, DIB_RGB_COLORS, &bits, nullptr, 0);
    if (!dib || !bits) {
        if (dib) ::DeleteObject(dib);
        return nullptr;
    }
    std::memset(bits, 0, static_cast<std::size_t>(w) * static_cast<std::size_t>(h) * 4);

    HDC dc = ::CreateCompatibleDC(nullptr);
    if (!dc) {
        ::DeleteObject(dib);
        return nullptr;
    }
    HGDIOBJ old = ::SelectObject(dc, dib);
    // 用 DrawIconEx 画一遍，而不是 GetDIBits 直接读：
    // XP 时代的老图标 32bpp 位图 alpha 经常全 0，真透明度在 AND mask 里，
    // 自己反推要覆盖 8 种组合且容易错。让 GDI 合成一次，alpha 和 mask 都由系统兜住。
    ::DrawIconEx(dc, 0, 0, icon, w, h, 0, nullptr, DI_NORMAL);
    ::SelectObject(dc, old);
    ::DeleteDC(dc);

    std::vector<uint32_t> px(static_cast<std::size_t>(w) * static_cast<std::size_t>(h));
    std::memcpy(px.data(), bits, px.size() * sizeof(uint32_t));  // DeleteObject 前必须拷出来
    ::DeleteObject(dib);

    // DIB 的 32bpp 是直通 BGRA，绘制路径要预乘
    for (uint32_t& p : px) {
        const uint32_t a = p >> 24;
        if (a == 255) continue;
        if (a == 0) {
            p = 0;
            continue;
        }
        const uint32_t r = (((p >> 16) & 0xFF) * a + 127) / 255;
        const uint32_t g = (((p >> 8) & 0xFF) * a + 127) / 255;
        const uint32_t b = ((p & 0xFF) * a + 127) / 255;
        p = (a << 24) | (r << 16) | (g << 8) | b;
    }

    auto img = std::make_shared<ImageData>();
    img->width = w;
    img->height = h;
    img->pixels = std::move(px);
    return ImageRef(img);
}

int indexFor(const std::wstring& path, DWORD attributes, bool useAttributes, const std::string& key) {
    {
        std::lock_guard<std::mutex> lock(cacheMutex());
        if (const int* hit = indexCache().get(key)) return *hit;
    }

    SHFILEINFOW sfi{};
    const DWORD flags = SHGFI_SYSICONINDEX | (useAttributes ? SHGFI_USEFILEATTRIBUTES : 0);
    int index = -1;
    if (::SHGetFileInfoW(path.c_str(), attributes, &sfi, sizeof(sfi), flags)) index = sfi.iIcon;

    {
        std::lock_guard<std::mutex> lock(cacheMutex());
        indexCache().put(key, index);
    }
    return index;
}

ImageRef iconByIndex(int index, ShellIconSize size) {
    if (index < 0) return nullptr;

    const std::string key =
        std::to_string(index) + "|" + std::to_string(static_cast<int>(size));
    {
        std::lock_guard<std::mutex> lock(cacheMutex());
        if (const ImageRef* hit = imageCache().get(key)) return *hit;
    }

    ComBorrow com;
    if (!com.ok()) return nullptr;

    IImageList* list = systemImageList(toShil(size));
    // Jumbo 在低版本系统上拿不到，回落一档总比没有强
    if (!list && size == ShellIconSize::Jumbo) list = systemImageList(SHIL_EXTRALARGE);
    if (!list) return nullptr;

    HICON handle = nullptr;
    if (FAILED(list->GetIcon(index, ILD_NORMAL, &handle)) || handle == nullptr) return nullptr;

    int w = 0;
    int h = 0;
    if (FAILED(list->GetIconSize(&w, &h)) || w <= 0 || h <= 0) {
        ::DestroyIcon(handle);
        return nullptr;
    }

    ImageRef img = iconToImage(handle, w, h);
    ::DestroyIcon(handle);
    if (!img) return nullptr;

    {
        std::lock_guard<std::mutex> lock(cacheMutex());
        imageCache().put(key, img);
    }
    return img;
}

}  // namespace

// ---------------------------------------------------------------- 公共 API

ImageRef shellIconForPath(std::string_view path, ShellIconSize size) {
    if (path.empty()) return shellIconFile(size);

    const std::wstring wide = utf8ToWide(path);
    if (wide.empty()) return nullptr;

    // 用 GetFileAttributesW 而不是 std::filesystem：中文路径在 MinGW 的
    // filesystem::path 上会抛 "Illegal byte sequence"（本仓库已有多处测试栽在这）。
    const DWORD attr = ::GetFileAttributesW(wide.c_str());
    const bool exists = attr != INVALID_FILE_ATTRIBUTES;
    const bool isDir = exists && (attr & FILE_ATTRIBUTE_DIRECTORY) != 0;

    const std::string ext = lowerExt(path);

    // 缓存键分级（继承 PipeUI 的结论）：
    //   目录 → 全路径（可能有自定义图标 / desktop.ini）
    //   目录外的"一个文件一个图标"类型 → 全路径
    //   其余 → 扩展名（几千个 .zip 共用一个索引）
    //   不存在 → "X|" 前缀，和真实文件的 "E|" 分开，免得保存对话框预填名污染真图标
    std::string key;
    if (isDir) {
        key = "D|";
        key.append(path);
    } else if (exists && isPerFileIconType(ext)) {
        key = "F|";
        key.append(path);
    } else {
        key = exists ? "E|" : "X|";
        key.append(ext);
    }

    const DWORD attributes = isDir ? FILE_ATTRIBUTE_DIRECTORY : FILE_ATTRIBUTE_NORMAL;
    // 文件存在就不加 USEFILEATTRIBUTES：exe / lnk / 自定义图标只有真查才拿得到
    return iconByIndex(indexFor(wide, attributes, !exists, key), size);
}

ImageRef shellIconForExtension(std::string_view extension, ShellIconSize size) {
    std::string ext(extension);
    if (!ext.empty() && ext.front() == '.') ext.erase(0, 1);
    for (char& c : ext) c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));

    if (ext.empty()) return shellIconFile(size);

    // USEFILEATTRIBUTES 下扩展名就够了，文件不必存在
    const std::wstring fake = L"file." + utf8ToWide(ext);
    return iconByIndex(indexFor(fake, FILE_ATTRIBUTE_NORMAL, true, "E|" + ext), size);
}

ImageRef shellIconFolder(ShellIconSize size) {
    // 名字必须非空：传空串 + USEFILEATTRIBUTES，Shell 会返回"此电脑"那个通用图标
    // 而不是文件夹图标（PipeUI 里实测过）。
    return iconByIndex(
        indexFor(L"folder", FILE_ATTRIBUTE_DIRECTORY, true, "T|folder"), size);
}

ImageRef shellIconFile(ShellIconSize size) {
    return iconByIndex(indexFor(L"file", FILE_ATTRIBUTE_NORMAL, true, "T|file"), size);
}

ImageRef shellIconDrive(ShellIconSize size) {
    wchar_t winDir[MAX_PATH] = {};
    if (::GetWindowsDirectoryW(winDir, MAX_PATH) == 0) return shellIconFolder(size);
    std::wstring root(winDir, 3);  // "C:\"
    return iconByIndex(indexFor(root, 0, false, "T|drive"), size);
}

void clearShellIconCache() {
    std::lock_guard<std::mutex> lock(cacheMutex());
    indexCache().clear();
    imageCache().clear();
}

}  // namespace nui

#endif  // _WIN32
