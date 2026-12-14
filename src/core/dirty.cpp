#include "nakedui/core/dirty.h"

#include <algorithm>

namespace nui {

void TileGrid::configure(int width, int height, int tileSize) {
    if (width < 0) width = 0;
    if (height < 0) height = 0;
    if (tileSize < 32) tileSize = 32;

    const int cols = tileSize > 0 ? (width + tileSize - 1) / tileSize : 0;
    const int rows = tileSize > 0 ? (height + tileSize - 1) / tileSize : 0;

    if (cols == cols_ && rows == rows_ && tileSize == tileSize_ && width == width_ && height == height_) return;

    width_ = width;
    height_ = height;
    tileSize_ = tileSize;
    cols_ = cols;
    rows_ = rows;
    bits_.assign(static_cast<size_t>(cols) * static_cast<size_t>(rows), 0);
    marked_ = 0;
}

void TileGrid::mark(const Rect& r) {
    if (cols_ <= 0 || rows_ <= 0) return;
    const Rect clipped = r.intersected(Rect(0, 0, width_, height_));
    if (clipped.isEmpty()) return;

    const int col0 = clipped.left() / tileSize_;
    const int col1 = (clipped.right() - 1) / tileSize_;
    const int row0 = clipped.top() / tileSize_;
    const int row1 = (clipped.bottom() - 1) / tileSize_;

    for (int row = row0; row <= row1 && row < rows_; ++row) {
        uint8_t* line = bits_.data() + static_cast<size_t>(row) * static_cast<size_t>(cols_);
        for (int col = col0; col <= col1 && col < cols_; ++col) {
            if (line[col]) continue;
            line[col] = 1;
            ++marked_;
        }
    }
}

void TileGrid::unmark(const Rect& r) {
    if (cols_ <= 0 || rows_ <= 0 || marked_ == 0) return;
    const Rect clipped = r.intersected(Rect(0, 0, width_, height_));
    if (clipped.isEmpty()) return;

    const int col0 = clipped.left() / tileSize_;
    const int col1 = (clipped.right() - 1) / tileSize_;
    const int row0 = clipped.top() / tileSize_;
    const int row1 = (clipped.bottom() - 1) / tileSize_;

    for (int row = row0; row <= row1 && row < rows_; ++row) {
        uint8_t* line = bits_.data() + static_cast<size_t>(row) * static_cast<size_t>(cols_);
        for (int col = col0; col <= col1 && col < cols_; ++col) {
            if (!line[col]) continue;
            line[col] = 0;
            --marked_;
        }
    }
}

void TileGrid::markAll() {
    if (marked_ == static_cast<int>(bits_.size())) return;
    std::fill(bits_.begin(), bits_.end(), static_cast<uint8_t>(1));
    marked_ = static_cast<int>(bits_.size());
}

void TileGrid::clear() {
    if (marked_ == 0) return;
    std::fill(bits_.begin(), bits_.end(), static_cast<uint8_t>(0));
    marked_ = 0;
}

void TileGrid::collect(std::vector<Rect>& out) const {
    out.clear();
    if (marked_ == 0) return;

    for (int row = 0; row < rows_; ++row) {
        const uint8_t* line = bits_.data() + static_cast<size_t>(row) * static_cast<size_t>(cols_);
        int col = 0;
        while (col < cols_) {
            if (!line[col]) {
                ++col;
                continue;
            }
            const int start = col;
            while (col < cols_ && line[col]) ++col;
            const int x0 = start * tileSize_;
            const int x1 = std::min(width_, col * tileSize_);
            const int y0 = row * tileSize_;
            const int y1 = std::min(height_, y0 + tileSize_);
            out.push_back(Rect(x0, y0, x1 - x0, y1 - y0));
        }
    }
}

} // namespace nui