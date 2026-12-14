// NakedUI - 脏区跟踪（内核，与平台无关）
// 以 tile 为最小单位记录"本帧哪些地方需要重画"。
// 用 tile 而非任意矩形，是因为重画成本按 tile 粒度摊平，
// 一像素的移动光标和一条 3px 的线代价一样，避免出现细长条形的病态情况。
#pragma once

#include "nakedui/graphics/geometry.h"

#include <cstdint>
#include <vector>

namespace nui {

class TileGrid {
public:
    // 尺寸或 tile 边长变化时会重建；已有脏区被丢弃（视作需要整窗重画）
    void configure(int width, int height, int tileSize);

    void mark(const Rect& r);
    // 取消标记（只清掉 r 覆盖的 tile）
    void unmark(const Rect& r);
    void markAll();
    void clear();

    bool empty() const { return marked_ == 0; }
    int tileSize() const { return tileSize_; }
    int markedTiles() const { return marked_; }
    int tileColumns() const { return cols_; }
    int tileRows() const { return rows_; }

    // 把脏 tile 合并成尽量少的矩形（同行相邻合并），out 会被清空
    void collect(std::vector<Rect>& out) const;

    // 遍历每个脏 tile 的设备矩形
    template <typename Fn>
    void forEachTile(Fn&& fn) const {
        for (int row = 0; row < rows_; ++row) {
            for (int col = 0; col < cols_; ++col) {
                if (!bits_[static_cast<size_t>(row) * static_cast<size_t>(cols_) + static_cast<size_t>(col)]) continue;
                const int x = col * tileSize_;
                const int y = row * tileSize_;
                fn(Rect(x, y, std::min(tileSize_, width_ - x), std::min(tileSize_, height_ - y)));
            }
        }
    }

private:
    int width_ = 0;
    int height_ = 0;
    int tileSize_ = 256;
    int cols_ = 0;
    int rows_ = 0;
    int marked_ = 0;
    std::vector<uint8_t> bits_;
};

} // namespace nui