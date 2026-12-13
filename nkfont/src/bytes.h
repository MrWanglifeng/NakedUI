// NakedFont 内部：字体字节来源（内存 / 内存映射）
//
// 为什么要这一层：loadFile 原先整文件读进 std::vector，系统字体里 msyh.ttc 有 20MB，
// 一次 20MB 的 malloc + memcpy 在启动路径上很显眼，且进程常驻多一份副本。
// 这里改成 Windows CreateFileMapping / POSIX mmap 只读映射：解析代码拿到的仍然是
// 一段 const uint8_t*，语义不变，但零拷贝，页按需换入。
// loadMemory 路径保持原样，映射失败（网络盘、FAT、权限）也自动退回整读。
#pragma once

#include <cstddef>
#include <cstdint>
#include <string>
#include <utility>
#include <vector>

namespace nfont {
namespace detail {

// 一段只读字节：要么借用外部映射，要么自己持有一份 vector。
// 只提供解析需要的读接口，故意不给可写入口。
class ByteBlock {
public:
    ByteBlock() = default;
    ~ByteBlock() = default;

    ByteBlock(ByteBlock&& o) noexcept { take(o); }
    ByteBlock& operator=(ByteBlock&& o) noexcept {
        if (this != &o) {
            take(o);
        }
        return *this;
    }
    ByteBlock(const ByteBlock&) = delete;
    ByteBlock& operator=(const ByteBlock&) = delete;

    void assignOwned(std::vector<uint8_t> v) {
        owned_ = std::move(v);
        p_ = owned_.empty() ? nullptr : owned_.data();
        n_ = owned_.size();
    }
    void assignBorrowed(const uint8_t* p, std::size_t n) {
        owned_.clear();
        p_ = p;
        n_ = n;
    }
    void reset() {
        owned_.clear();
        owned_.shrink_to_fit();
        p_ = nullptr;
        n_ = 0;
    }

    const uint8_t* data() const { return p_; }
    std::size_t size() const { return n_; }
    bool empty() const { return n_ == 0; }
    uint8_t operator[](std::size_t i) const { return p_[i]; }
    const uint8_t* begin() const { return p_; }
    const uint8_t* end() const { return p_ + n_; }
    // 是否借用外部内存（映射）
    bool borrowed() const { return p_ != nullptr && owned_.empty(); }

private:
    void take(ByteBlock& o) noexcept {
        owned_ = std::move(o.owned_);
        // 拥有内存时指针必须重新指向自己这份 vector，否则会指向已释放的旧地址
        if (!owned_.empty()) {
            p_ = owned_.data();
            n_ = owned_.size();
        } else {
            p_ = o.p_;
            n_ = o.n_;
        }
        o.p_ = nullptr;
        o.n_ = 0;
    }

    std::vector<uint8_t> owned_;
    const uint8_t* p_ = nullptr;
    std::size_t n_ = 0;
};

// 只读文件映射。Windows 用 CreateFileMapping，POSIX 用 mmap。
class MappedFile {
public:
    MappedFile() = default;
    ~MappedFile();
    MappedFile(MappedFile&& o) noexcept;
    MappedFile& operator=(MappedFile&& o) noexcept;
    MappedFile(const MappedFile&) = delete;
    MappedFile& operator=(const MappedFile&) = delete;

    // 映射整个文件；失败返回 false 并给出原因（调用方应退回整读）
    bool open(const std::string& path, std::string* detail);
    bool openWide(const std::wstring& path, std::string* detail);  // 仅 Windows 有意义
    void close();

    const uint8_t* data() const { return p_; }
    std::size_t size() const { return n_; }
    bool isOpen() const { return p_ != nullptr; }

private:
    void* handle_ = nullptr;  // Windows: 文件句柄；POSIX: 不用
    void* mapping_ = nullptr; // Windows: 映射对象；POSIX: 不用
    const uint8_t* p_ = nullptr;
    std::size_t n_ = 0;
};

} // namespace detail
} // namespace nfont