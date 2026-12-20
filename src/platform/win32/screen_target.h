// NakedUI Win32 后端：上屏目标（32bpp DIB + 内存 DC）
// 该层只做"像素缓冲 + 拷贝到窗口"，不含任何绘制。
#pragma once

#include "nakedui/graphics/surface.h"

#include <windows.h>

#include <vector>

namespace nui {
namespace win32 {

class ScreenTarget {
public:
    ScreenTarget() = default;
    ~ScreenTarget();

    ScreenTarget(const ScreenTarget&) = delete;
    ScreenTarget& operator=(const ScreenTarget&) = delete;

    void ensure(int width, int height);
    // 把整块像素缓冲刷成指定预乘色（独立分层弹窗需要透明 0 底；普通窗口是不透明黑底）
    void clear(uint32_t pixel);
    // 只清给定矩形（Acrylic 透明背景局部重绘前清底，避免半透明底色在旧像素上反复叠加）
    void clearRects(const std::vector<Rect>& rects, uint32_t pixel);
    HDC memoryDc() const { return mem_; }
    void present(HDC dest, int width, int height) const;
    // 只把给出的矩形拷到窗口（脏区局部上屏）
    void present(HDC dest, const std::vector<Rect>& rects) const;

    // 内核光栅器直接写这块内存
    Surface surface() const;

    void* bits() const { return bits_; }
    int width() const { return width_; }
    int height() const { return height_; }
    bool valid() const { return mem_ != nullptr && bits_ != nullptr; }

private:
    void release();

    HDC mem_ = nullptr;
    HBITMAP bitmap_ = nullptr;
    HBITMAP oldBitmap_ = nullptr;
    void* bits_ = nullptr;
    int width_ = 0;
    int height_ = 0;
    int stride_ = 0;
};

} // namespace win32
} // namespace nui