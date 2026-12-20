#include "screen_target.h"

namespace nui {
namespace win32 {

ScreenTarget::~ScreenTarget() { release(); }

void ScreenTarget::release() {
    if (mem_) {
        if (oldBitmap_) SelectObject(mem_, oldBitmap_);
        oldBitmap_ = nullptr;
        DeleteDC(mem_);
        mem_ = nullptr;
    }
    if (bitmap_) {
        DeleteObject(bitmap_);
        bitmap_ = nullptr;
    }
    bits_ = nullptr;
    width_ = 0;
    height_ = 0;
    stride_ = 0;
}

void ScreenTarget::ensure(int width, int height) {
    if (width <= 0 || height <= 0) return;
    if (mem_ && width == width_ && height == height_ && bitmap_) return;

    release();

    BITMAPINFO bi{};
    bi.bmiHeader.biSize = sizeof(BITMAPINFOHEADER);
    bi.bmiHeader.biWidth = width;
    bi.bmiHeader.biHeight = -height;  // 自上而下
    bi.bmiHeader.biPlanes = 1;
    bi.bmiHeader.biBitCount = 32;
    bi.bmiHeader.biCompression = BI_RGB;

    void* bits = nullptr;
    HDC screen = GetDC(nullptr);
    HDC mem = CreateCompatibleDC(screen);
    HBITMAP bmp = CreateDIBSection(mem, &bi, DIB_RGB_COLORS, &bits, nullptr, 0);
    ReleaseDC(nullptr, screen);

    if (!mem || !bmp) {
        if (bmp) DeleteObject(bmp);
        if (mem) DeleteDC(mem);
        return;
    }

    oldBitmap_ = static_cast<HBITMAP>(SelectObject(mem, bmp));
    mem_ = mem;
    bitmap_ = bmp;
    bits_ = bits;
    width_ = width;
    height_ = height;
    stride_ = width;

    // 32bpp DIB 无 alpha 语义，先刷成不透明黑，避免首帧花屏
    clear(0xFF000000u);
}

void ScreenTarget::clear(uint32_t pixel) {
    if (!bits_ || width_ <= 0 || height_ <= 0) return;
    auto* p = static_cast<uint32_t*>(bits_);
    const size_t n = static_cast<size_t>(width_) * static_cast<size_t>(height_);
    for (size_t i = 0; i < n; ++i) p[i] = pixel;
}

void ScreenTarget::clearRects(const std::vector<Rect>& rects, uint32_t pixel) {
    if (!bits_ || width_ <= 0 || height_ <= 0) return;
    auto* base = static_cast<uint32_t*>(bits_);
    const Rect bounds(0, 0, width_, height_);
    for (const Rect& raw : rects) {
        const Rect r = raw.intersected(bounds);
        if (r.isEmpty()) continue;
        for (int y = r.y; y < r.bottom(); ++y) {
            uint32_t* row = base + static_cast<size_t>(y) * static_cast<size_t>(stride_) + r.x;
            for (int x = 0; x < r.w; ++x) row[x] = pixel;
        }
    }
}

Surface ScreenTarget::surface() const {
    Surface s;
    s.width = width_;
    s.height = height_;
    s.stride = stride_;
    s.format = PixelFormat::BGRA8;  // Windows DIB 内存顺序 B,G,R,A
    s.pixels = static_cast<uint32_t*>(bits_);
    s.clip = Rect(0, 0, width_, height_);
    return s;
}

void ScreenTarget::present(HDC dest, int width, int height) const {
    if (!mem_ || !dest) return;
    const int w = width < width_ ? width : width_;
    const int h = height < height_ ? height : height_;
    if (w <= 0 || h <= 0) return;
    BitBlt(dest, 0, 0, w, h, mem_, 0, 0, SRCCOPY);
}

void ScreenTarget::present(HDC dest, const std::vector<Rect>& rects) const {
    if (!mem_ || !dest) return;
    for (const Rect& r : rects) {
        const Rect c = r.intersected(Rect(0, 0, width_, height_));
        if (c.isEmpty()) continue;
        BitBlt(dest, c.x, c.y, c.w, c.h, mem_, c.x, c.y, SRCCOPY);
    }
}

} // namespace win32
} // namespace nui