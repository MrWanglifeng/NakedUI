// NakedUI - 文件改动监视（轮询实现，无平台依赖）
//
// 对齐 QFileSystemWatcher 的用途（"这个 PDF 被别的程序改了，提示重载"），实现方式是
// 每 700ms 比一次 (修改时间, 字节数)。为什么不用 ReadDirectoryChangesW：
//   - 它要一个独立线程 + 句柄生命周期管理，出问题就是整个库的后台线程崩；
//   - 本库的消费者（文档类应用）只关心"变没变"，700ms 的延迟完全够；
//   - 轮询跑在 UI 线程的定时器里，一次两次 stat 的成本可忽略（<10µs）。
//
// 用法：
//   nui::FileWatcher w;
//   w.changed.connect(guard, [this](const std::string& path){ askReload(path); });
//   w.setPath(file); w.start();
#pragma once

#include "nakedui/data/file.h"
#include "nakedui/core/signal.h"
#include "nakedui/core/timer.h"

#include <cstdint>
#include <string>

namespace nui {

class FileWatcher {
public:
    FileWatcher() = default;
    FileWatcher(const FileWatcher&) = delete;
    FileWatcher& operator=(const FileWatcher&) = delete;

    // 换目标文件：同时把"当前指纹"重取一遍，避免刚设上就误报一次
    void setPath(const std::string& path) {
        path_ = path;
        snapshot();
    }
    const std::string& path() const { return path_; }

    void setInterval(int intervalMs) {
        interval_ = intervalMs > 0 ? intervalMs : 700;
        if (running_) timer_.restart(interval_);
    }

    void start() {
        if (path_.empty()) return;
        snapshot();
        running_ = true;
        timer_.startRepeating(interval_, [this] { poll(); });
    }

    void stop() {
        running_ = false;
        timer_.stop();
    }

    bool isActive() const { return running_; }

    // 立刻比一次；真变了就发 changed 并刷新指纹。返回是否变化。
    bool poll() {
        if (path_.empty()) return false;
        const std::uint64_t mtime = file::modifiedTimeMs(path_);
        const std::uint64_t size = file::fileSize(path_);
        if (mtime == mtime_ && size == size_) return false;
        mtime_ = mtime;
        size_ = size;
        // 文件被删或被替换的瞬间可能读到 0：这种情况也算"变了"，让宿主自己判断存在性
        changed.emit(path_);
        return true;
    }

    // 目标变化（路径被外部改写、内容被替换、"另存为"之后要重新对齐）
    Signal<const std::string&> changed;

private:
    void snapshot() {
        mtime_ = path_.empty() ? 0 : file::modifiedTimeMs(path_);
        size_ = path_.empty() ? 0 : file::fileSize(path_);
    }

    std::string path_;
    std::uint64_t mtime_ = 0;
    std::uint64_t size_ = 0;
    int interval_ = 700;
    bool running_ = false;
    Timer timer_;
};

} // namespace nui
