#include "bytes.h"

#if defined(_WIN32)
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#else
#include <fcntl.h>
#include <sys/mman.h>
#include <sys/stat.h>
#include <unistd.h>
#endif

namespace nfont {
namespace detail {

#if defined(_WIN32)

MappedFile::~MappedFile() { close(); }

MappedFile::MappedFile(MappedFile&& o) noexcept
    : handle_(o.handle_), mapping_(o.mapping_), p_(o.p_), n_(o.n_) {
    o.handle_ = nullptr;
    o.mapping_ = nullptr;
    o.p_ = nullptr;
    o.n_ = 0;
}

MappedFile& MappedFile::operator=(MappedFile&& o) noexcept {
    if (this != &o) {
        close();
        handle_ = o.handle_;
        mapping_ = o.mapping_;
        p_ = o.p_;
        n_ = o.n_;
        o.handle_ = nullptr;
        o.mapping_ = nullptr;
        o.p_ = nullptr;
        o.n_ = 0;
    }
    return *this;
}

void MappedFile::close() {
    if (p_ != nullptr) {
        ::UnmapViewOfFile(p_);
        p_ = nullptr;
    }
    if (mapping_ != nullptr) {
        ::CloseHandle(static_cast<HANDLE>(mapping_));
        mapping_ = nullptr;
    }
    if (handle_ != nullptr && handle_ != INVALID_HANDLE_VALUE) {
        ::CloseHandle(static_cast<HANDLE>(handle_));
        handle_ = nullptr;
    }
    n_ = 0;
}

bool MappedFile::open(const std::string& path, std::string* detail) {
    // 窄字符路径按 UTF-8 试一次，失败交给调用方处理（loadFile 的 std::string 版本
    // 在 Windows 上仍沿用 fopen，这里只做"能映射就映射"的优化）。
    const int wlen = ::MultiByteToWideChar(CP_UTF8, 0, path.c_str(), -1, nullptr, 0);
    if (wlen <= 1) {
        if (detail) *detail = "路径转换失败";
        return false;
    }
    std::wstring wide(static_cast<size_t>(wlen - 1), L'\0');
    ::MultiByteToWideChar(CP_UTF8, 0, path.c_str(), -1, wide.data(), wlen);
    return openWide(wide, detail);
}

bool MappedFile::openWide(const std::wstring& path, std::string* detail) {
    close();
    if (path.empty()) {
        if (detail) *detail = "路径为空";
        return false;
    }
    const HANDLE h = ::CreateFileW(path.c_str(), GENERIC_READ, FILE_SHARE_READ | FILE_SHARE_WRITE, nullptr,
                                   OPEN_EXISTING, FILE_ATTRIBUTE_NORMAL, nullptr);
    if (h == INVALID_HANDLE_VALUE) {
        if (detail) *detail = "打不开文件";
        return false;
    }
    LARGE_INTEGER size{};
    if (!::GetFileSizeEx(h, &size) || size.QuadPart <= 0) {
        ::CloseHandle(h);
        if (detail) *detail = "文件为空";
        return false;
    }
    // 512MB 上限，和整读路径保持一致，防止误传大文件
    if (size.QuadPart > static_cast<LONGLONG>(512u << 20)) {
        ::CloseHandle(h);
        if (detail) *detail = "文件过大";
        return false;
    }
    const HANDLE m = ::CreateFileMappingW(h, nullptr, PAGE_READONLY, 0, 0, nullptr);
    if (m == nullptr) {
        ::CloseHandle(h);
        if (detail) *detail = "创建映射失败";
        return false;
    }
    const void* view = ::MapViewOfFile(m, FILE_MAP_READ, 0, 0, 0);
    if (view == nullptr) {
        ::CloseHandle(m);
        ::CloseHandle(h);
        if (detail) *detail = "映射视图失败";
        return false;
    }
    handle_ = h;
    mapping_ = m;
    p_ = static_cast<const uint8_t*>(view);
    n_ = static_cast<std::size_t>(size.QuadPart);
    return true;
}

#else

MappedFile::~MappedFile() { close(); }

MappedFile::MappedFile(MappedFile&& o) noexcept : p_(o.p_), n_(o.n_) {
    o.p_ = nullptr;
    o.n_ = 0;
}

MappedFile& MappedFile::operator=(MappedFile&& o) noexcept {
    if (this != &o) {
        close();
        p_ = o.p_;
        n_ = o.n_;
        o.p_ = nullptr;
        o.n_ = 0;
    }
    return *this;
}

void MappedFile::close() {
    if (p_ != nullptr) {
        ::munmap(const_cast<uint8_t*>(p_), n_);
        p_ = nullptr;
    }
    n_ = 0;
}

bool MappedFile::open(const std::string& path, std::string* detail) {
    close();
    const int fd = ::open(path.c_str(), O_RDONLY);
    if (fd < 0) {
        if (detail) *detail = "打不开文件";
        return false;
    }
    struct stat st{};
    if (::fstat(fd, &st) != 0 || st.st_size <= 0) {
        ::close(fd);
        if (detail) *detail = "文件为空";
        return false;
    }
    if (static_cast<unsigned long long>(st.st_size) > (512ull << 20)) {
        ::close(fd);
        if (detail) *detail = "文件过大";
        return false;
    }
    void* view = ::mmap(nullptr, static_cast<size_t>(st.st_size), PROT_READ, MAP_PRIVATE, fd, 0);
    ::close(fd);
    if (view == MAP_FAILED) {
        if (detail) *detail = "映射失败";
        return false;
    }
    p_ = static_cast<const uint8_t*>(view);
    n_ = static_cast<size_t>(st.st_size);
    return true;
}

bool MappedFile::openWide(const std::wstring& path, std::string* detail) {
    // 非 Windows 平台用窄路径即可
    std::string narrow(path.begin(), path.end());
    return open(narrow, detail);
}

#endif

} // namespace detail
} // namespace nfont