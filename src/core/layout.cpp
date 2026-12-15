#include "nakedui/core/layout.h"

#include "nakedui/core/widget.h"

#include <algorithm>
#include <cmath>
#include <vector>

namespace nui {

Layout::Layout(Direction dir, const Margins& margins, int spacing)
    : dir_(dir), margins_(margins), spacing_(spacing) {}

void Layout::touchPxScale() {
    if (owner_) pxScale_ = owner_->scaleFactor();
}

void Layout::addWidget(Widget* w, int stretch) {
    if (!w) return;
    // 与 Qt 一致：加入布局即挂到宿主控件下
    if (owner_ && w->parent() != owner_) w->setParent(owner_);
    items_.push_back(Item{w, stretch, 0, false});
    if (owner_) owner_->relayout();
}

void Layout::addSpacing(int amount) {
    items_.push_back(Item{nullptr, 0, amount, true});
    touchPxScale();
    if (owner_) owner_->relayout();
}

// 缩放比变了：把以设备像素记下的量按比例重算。
// 口径与 Widget::rebaseForScale 一致 —— 只乘比例，不改"调用方给的就是设备像素"这个约定。
void Layout::rebaseForScale(float factor) {
    if (factor <= 0.f || std::fabs(factor - 1.f) < 0.001f) return;
    const auto rr = [factor](int v) {
        return static_cast<int>(std::lround(static_cast<double>(v) * factor));
    };
    margins_ = Margins(rr(margins_.left), rr(margins_.top), rr(margins_.right), rr(margins_.bottom));
    spacing_ = rr(spacing_);
    for (Item& it : items_) {
        if (it.isSpacer) it.fixedSize = rr(it.fixedSize);
    }
    // 记下"重算到哪个比例了"：Widget::rebaseForScale 会直接调到这里，
    // 不记的话下一次 apply() 会以为还差一次、再折一遍。
    if (owner_) pxScale_ = owner_->scaleFactor();
    if (owner_) owner_->relayout();
}

void Layout::addStretch(int stretch) {
    items_.push_back(Item{nullptr, stretch < 1 ? 1 : stretch, 0, true});
    if (owner_) owner_->relayout();
}

void Layout::clear() {
    items_.clear();
    if (owner_) owner_->relayout();
}

Widget* Layout::itemWidget(int i) const {
    if (i < 0 || i >= static_cast<int>(items_.size())) return nullptr;
    return items_[static_cast<size_t>(i)].widget;
}

int Layout::itemStretch(int i) const {
    if (i < 0 || i >= static_cast<int>(items_.size())) return 0;
    return items_[static_cast<size_t>(i)].stretch;
}

int Layout::itemSpacingAfter(int i) const {
    if (i < 0 || i + 1 >= static_cast<int>(items_.size())) return 0;
    const Item& next = items_[static_cast<size_t>(i) + 1];
    // 间距项占位要算进"到下一项的距离"，否则按本接口遍历会比 apply() 少推一段
    return spacing_ + (next.isSpacer ? next.fixedSize : 0);
}

bool Layout::itemIsSpacer(int i) const {
    if (i < 0 || i >= static_cast<int>(items_.size())) return false;
    return items_[static_cast<size_t>(i)].isSpacer;
}

int Layout::itemFixedSize(int i) const {
    if (i < 0 || i >= static_cast<int>(items_.size())) return 0;
    const Item& it = items_[static_cast<size_t>(i)];
    return it.isSpacer ? it.fixedSize : 0;
}

Size Layout::sizeHint() const {
    const bool horiz = (dir_ == Horizontal);
    int mainSum = 0;
    int crossMax = 0;
    for (size_t i = 0; i < items_.size(); ++i) {
        if (i > 0) mainSum += spacing_;
        const Item& it = items_[i];
        Size s(0, 0);
        if (it.widget) {
            // 期望尺寸不能小于最小尺寸：否则 sizeHint 会算出一个"放不下"的高度，
            // 外层滚动视图据此定内容高度时就会把人挤爆（而不是给出可滚动的范围）。
            // 定死的固定尺寸优先 —— 口径统一收在 Widget::preferredSize()。
            s = it.widget->preferredSize();
        } else if (horiz) {
            s = Size(it.fixedSize, 0);
        } else {
            s = Size(0, it.fixedSize);
        }
        if (horiz) {
            mainSum += s.w;
            crossMax = std::max(crossMax, s.h);
        } else {
            mainSum += s.h;
            crossMax = std::max(crossMax, s.w);
        }
    }
    if (horiz) return Size(mainSum + margins_.horizontal(), crossMax + margins_.vertical());
    return Size(crossMax + margins_.horizontal(), mainSum + margins_.vertical());
}

Size Layout::minimumSize() const {
    const bool horiz = (dir_ == Horizontal);
    int mainSum = 0;
    int crossMax = 0;
    for (size_t i = 0; i < items_.size(); ++i) {
        if (i > 0) mainSum += spacing_;
        const Item& it = items_[i];
        Size s(0, 0);
        if (it.widget) {
            s = it.widget->minimumSize();
        } else if (horiz) {
            s = Size(it.fixedSize, 0);
        } else {
            s = Size(0, it.fixedSize);
        }
        if (horiz) {
            mainSum += s.w;
            crossMax = std::max(crossMax, s.h);
        } else {
            mainSum += s.h;
            crossMax = std::max(crossMax, s.w);
        }
    }
    if (horiz) return Size(mainSum + margins_.horizontal(), crossMax + margins_.vertical());
    return Size(crossMax + margins_.horizontal(), mainSum + margins_.vertical());
}

void Layout::apply(const Rect& widgetRect) {
    // 自查一遍比例：外边距 / 间距是建布局时 dp() 出来的设备像素，换屏后不会自己变。
    // 放在 apply() 门口而不是只靠 Widget::notifyStyleChanged 通知，是因为"控件在第一次
    // 换屏之前还没被通知过"这种情况一定存在，靠通知会整整漏掉一次。
    if (owner_) {
        const float sc = owner_->scaleFactor();
        if (pxScale_ <= 0.f) {
            pxScale_ = sc;
        } else if (std::fabs(sc - pxScale_) > 0.001f) {
            const float factor = sc / pxScale_;
            pxScale_ = sc;
            rebaseForScale(factor);
            // rebaseForScale 里会 relayout()；这一帧的口径已经是最新的，继续往下摆即可。
        }
    }
    Rect content = widgetRect.adjusted(margins_.left, margins_.top, margins_.right, margins_.bottom);
    if (content.isEmpty() || items_.empty()) return;

    const bool horiz = (dir_ == Horizontal);
    const int n = static_cast<int>(items_.size());
    const int avail = horiz ? content.w : content.h;
    const int spacingTotal = spacing_ * (n - 1);

    std::vector<int> sizes(static_cast<size_t>(n), 0);
    std::vector<int> mins(static_cast<size_t>(n), 0);
    int total = 0;
    int minTotal = 0;

    for (int i = 0; i < n; ++i) {
        const Item& it = items_[static_cast<size_t>(i)];
        int s = 0;
        int m = 0;
        if (it.widget) {
            const Size pref = it.widget->preferredSize();
            const Size minHint = it.widget->minimumSize();
            s = horiz ? pref.w : pref.h;
            m = horiz ? minHint.w : minHint.h;
            // 竖向排布时高度按**真实可用宽度**量：换行文本在窄容器里会多出一行，
            // 用 sizeHint() 的 320dp 折算值会把块高算少，字就叠到下一块上。
            // 定死高度的控件不参与这条折算，否则 setFixedSize 的 height 会被覆盖。
            if (!horiz && !it.widget->hasFixedSize()) {
                const int hfw = it.widget->heightForWidth(content.w);
                if (hfw >= 0) s = hfw;
            }
            // 显式最小尺寸优先于提示尺寸：min > hint 时以 min 为准（以前这里反过来把 min 截到 hint，
            // 结果 setMinimumSize 对"提示尺寸很小"的卡片完全无效）
            s = std::max(s, m);
        } else {
            s = it.fixedSize;
            m = it.fixedSize;
        }
        sizes[static_cast<size_t>(i)] = std::max(0, s);
        mins[static_cast<size_t>(i)] = std::max(0, m);
        total += sizes[static_cast<size_t>(i)];
        minTotal += mins[static_cast<size_t>(i)];
    }

    const int spaceForItems = std::max(0, avail - spacingTotal);

    if (total > spaceForItems) {
        const int reducible = total - minTotal;
        const int need = total - spaceForItems;
        if (reducible <= 0) {
            for (int i = 0; i < n; ++i) sizes[static_cast<size_t>(i)] = mins[static_cast<size_t>(i)];
        } else {
            for (int i = 0; i < n; ++i) {
                const int can = sizes[static_cast<size_t>(i)] - mins[static_cast<size_t>(i)];
                const int cut = static_cast<int>(std::llround(static_cast<double>(need) * can / reducible));
                sizes[static_cast<size_t>(i)] = std::max(mins[static_cast<size_t>(i)], sizes[static_cast<size_t>(i)] - cut);
            }
        }
    } else if (total < spaceForItems) {
        const int extra = spaceForItems - total;
        int totalStretch = 0;
        for (const auto& it : items_) totalStretch += it.stretch;

        if (totalStretch > 0) {
            int used = 0;
            for (int i = 0; i < n; ++i) {
                const int add = static_cast<int>(static_cast<long long>(extra) * items_[static_cast<size_t>(i)].stretch /
                                                 totalStretch);
                sizes[static_cast<size_t>(i)] += add;
                used += add;
            }
            int rest = extra - used;
            for (int i = 0; i < n && rest > 0; ++i) {
                if (items_[static_cast<size_t>(i)].stretch > 0) {
                    sizes[static_cast<size_t>(i)] += rest;
                    rest = 0;
                }
            }
        } else {
            int count = 0;
            for (const auto& it : items_) {
                if (it.widget) ++count;
            }
            if (count > 0) {
                const int each = extra / count;
                int used = 0;
                for (int i = 0; i < n; ++i) {
                    if (items_[static_cast<size_t>(i)].widget) {
                        sizes[static_cast<size_t>(i)] += each;
                        used += each;
                    }
                }
                int rest = extra - used;
                for (int i = 0; i < n && rest > 0; ++i) {
                    if (items_[static_cast<size_t>(i)].widget) {
                        sizes[static_cast<size_t>(i)] += rest;
                        rest = 0;
                    }
                }
            }
        }
    }

    // 分配完再兜一次最小尺寸：按 hint 等比分配时，显式设置了最小尺寸的项
    // 可能被分到比最小尺寸还小的份额（例如卡片给了 setMinimumSize 却仍被压扁）
    for (int i = 0; i < n; ++i) {
        if (sizes[static_cast<size_t>(i)] < mins[static_cast<size_t>(i)]) {
            sizes[static_cast<size_t>(i)] = mins[static_cast<size_t>(i)];
        }
    }

    int pos = horiz ? content.x : content.y;
    for (int i = 0; i < n; ++i) {
        if (Widget* w = items_[static_cast<size_t>(i)].widget) {
            if (horiz) {
                w->setGeometry(Rect(pos, content.y, sizes[static_cast<size_t>(i)], content.h));
            } else {
                w->setGeometry(Rect(content.x, pos, content.w, sizes[static_cast<size_t>(i)]));
            }
        }
        pos += sizes[static_cast<size_t>(i)] + spacing_;
    }
}

// ---------------------------------------------------------------------------
// GridLayout
// ---------------------------------------------------------------------------

namespace {

// 与盒式布局同一口径：定死的固定尺寸优先，其次 explicit minimum 压过 sizeHint
Size preferredSize(const Widget* w) { return w->preferredSize(); }

} // namespace

GridLayout::GridLayout(const Margins& margins, int hSpacing, int vSpacing)
    : Layout(Vertical, margins, vSpacing), hSpacing_(hSpacing), vSpacing_(vSpacing) {}

void GridLayout::addWidget(Widget* w, int row, int col, int rowSpan, int colSpan, int stretch) {
    if (!w || row < 0 || col < 0) return;
    const int rs = std::max(1, rowSpan);
    const int cs = std::max(1, colSpan);
    // 与 Layout::addWidget 一致：加入布局即挂到宿主控件下
    if (Widget* o = owner()) {
        if (w->parent() != o) w->setParent(o);
    }
    cells_.push_back(Cell{w, row, col, rs, cs, std::max(0, stretch)});
    usedRows_ = std::max(usedRows_, row + rs);
    usedCols_ = std::max(usedCols_, col + cs);
    if (Widget* o = owner()) o->relayout();
}

void GridLayout::setColumnMode(int col, TrackMode m, int value) {
    if (col < 0) return;
    if (static_cast<int>(colTracks_.size()) <= col) colTracks_.resize(static_cast<size_t>(col) + 1);
    colTracks_[static_cast<size_t>(col)] = Track{m, value};
}

void GridLayout::setRowMode(int row, TrackMode m, int value) {
    if (row < 0) return;
    if (static_cast<int>(rowTracks_.size()) <= row) rowTracks_.resize(static_cast<size_t>(row) + 1);
    rowTracks_[static_cast<size_t>(row)] = Track{m, value};
}

GridLayout::TrackMode GridLayout::columnMode(int col) const {
    return trackAt(colTracks_, col, Content).mode;
}

GridLayout::TrackMode GridLayout::rowMode(int row) const {
    return trackAt(rowTracks_, row, Content).mode;
}

int GridLayout::columnFixedSize(int col) const { return trackAt(colTracks_, col, Content).value; }

int GridLayout::rowFixedSize(int row) const { return trackAt(rowTracks_, row, Content).value; }

int GridLayout::columnCount() const {
    return std::max(usedCols_, static_cast<int>(colTracks_.size()));
}

int GridLayout::rowCount() const { return std::max(usedRows_, static_cast<int>(rowTracks_.size())); }

void GridLayout::clear() {
    cells_.clear();
    cellRects_.clear();
    usedRows_ = 0;
    usedCols_ = 0;
    if (Widget* o = owner()) o->relayout();
}

GridLayout::Track GridLayout::trackAt(const std::vector<Track>& tracks, int i, TrackMode def) const {
    if (i >= 0 && i < static_cast<int>(tracks.size())) return tracks[static_cast<size_t>(i)];
    return Track{def, 0};
}

void GridLayout::measure(std::vector<int>& colBase, std::vector<int>& colMin, std::vector<int>& rowBase,
                         std::vector<int>& rowMin) const {
    const int nc = columnCount();
    const int nr = rowCount();
    colBase.assign(static_cast<size_t>(std::max(0, nc)), 0);
    colMin.assign(static_cast<size_t>(std::max(0, nc)), 0);
    rowBase.assign(static_cast<size_t>(std::max(0, nr)), 0);
    rowMin.assign(static_cast<size_t>(std::max(0, nr)), 0);
    if (nc <= 0 || nr <= 0) return;

    int maxColSpan = 1;
    int maxRowSpan = 1;

    // 1) 单格（无跨度）决定所在轨道的内容尺寸
    for (const Cell& cell : cells_) {
        if (!cell.widget) continue;
        const Size need = preferredSize(cell.widget);
        const Size floorSize = cell.widget->minimumSize();
        if (cell.colSpan == 1 && cell.col < nc) {
            colBase[static_cast<size_t>(cell.col)] = std::max(colBase[static_cast<size_t>(cell.col)], need.w);
            colMin[static_cast<size_t>(cell.col)] = std::max(colMin[static_cast<size_t>(cell.col)], floorSize.w);
        }
        if (cell.rowSpan == 1 && cell.row < nr) {
            rowBase[static_cast<size_t>(cell.row)] = std::max(rowBase[static_cast<size_t>(cell.row)], need.h);
            rowMin[static_cast<size_t>(cell.row)] = std::max(rowMin[static_cast<size_t>(cell.row)], floorSize.h);
        }
        maxColSpan = std::max(maxColSpan, cell.colSpan);
        maxRowSpan = std::max(maxRowSpan, cell.rowSpan);
    }

    // 2) 轨道模式压过内容：Fixed 恒等于 value；Stretch 只保留下限；Content 取大
    for (int c = 0; c < nc; ++c) {
        const Track t = trackAt(colTracks_, c, Content);
        const int v = std::max(0, t.value);
        if (t.mode == Fixed || t.mode == Stretch) {
            colBase[static_cast<size_t>(c)] = v;
            colMin[static_cast<size_t>(c)] = v;
        } else {
            colBase[static_cast<size_t>(c)] = std::max(colBase[static_cast<size_t>(c)], v);
            colMin[static_cast<size_t>(c)] = std::min(colMin[static_cast<size_t>(c)], colBase[static_cast<size_t>(c)]);
        }
    }
    for (int r = 0; r < nr; ++r) {
        const Track t = trackAt(rowTracks_, r, Content);
        const int v = std::max(0, t.value);
        if (t.mode == Fixed || t.mode == Stretch) {
            rowBase[static_cast<size_t>(r)] = v;
            rowMin[static_cast<size_t>(r)] = v;
        } else {
            rowBase[static_cast<size_t>(r)] = std::max(rowBase[static_cast<size_t>(r)], v);
            rowMin[static_cast<size_t>(r)] = std::min(rowMin[static_cast<size_t>(r)], rowBase[static_cast<size_t>(r)]);
        }
    }

    // 3) 跨格：所需尺寸超过跨到的轨道之和时，把缺口平摊给非 Fixed 轨道
    auto spread = [&](std::vector<int>& sizes, const std::vector<Track>& tracks, int from, int to, int gap) {
        if (gap <= 0 || to < from) return;
        int eligible = 0;
        for (int i = from; i <= to; ++i) {
            if (trackAt(tracks, i, Content).mode != Fixed) ++eligible;
        }
        if (eligible == 0) {
            // 跨到的全是固定轨道：缺口压到最后一列，避免整格被裁
            sizes[static_cast<size_t>(to)] += gap;
            return;
        }
        int given = 0;
        for (int i = from; i <= to; ++i) {
            if (trackAt(tracks, i, Content).mode == Fixed) continue;
            const int add = gap / eligible;
            sizes[static_cast<size_t>(i)] += add;
            given += add;
        }
        int rest = gap - given;
        for (int i = from; i <= to && rest > 0; ++i) {
            if (trackAt(tracks, i, Content).mode == Fixed) continue;
            sizes[static_cast<size_t>(i)] += rest;
            rest = 0;
        }
    };

    for (int span = 2; span <= maxColSpan; ++span) {
        for (const Cell& cell : cells_) {
            if (!cell.widget || cell.colSpan != span) continue;
            const int c0 = cell.col;
            const int c1 = std::min(nc - 1, cell.col + span - 1);
            if (c1 <= c0) continue;
            int have = hSpacing_ * (c1 - c0);
            for (int c = c0; c <= c1; ++c) have += colBase[static_cast<size_t>(c)];
            spread(colBase, colTracks_, c0, c1, preferredSize(cell.widget).w - have);
        }
    }
    for (int span = 2; span <= maxRowSpan; ++span) {
        for (const Cell& cell : cells_) {
            if (!cell.widget || cell.rowSpan != span) continue;
            const int r0 = cell.row;
            const int r1 = std::min(nr - 1, cell.row + span - 1);
            if (r1 <= r0) continue;
            int have = vSpacing_ * (r1 - r0);
            for (int r = r0; r <= r1; ++r) have += rowBase[static_cast<size_t>(r)];
            spread(rowBase, rowTracks_, r0, r1, preferredSize(cell.widget).h - have);
        }
    }
}

void GridLayout::apply(const Rect& widgetRect) {
    const Margins m = margins();
    const Rect content = widgetRect.adjusted(m.left, m.top, m.right, m.bottom);
    const int nc = columnCount();
    const int nr = rowCount();

    cellRects_.assign(cells_.size(), Rect());
    colPos_.assign(static_cast<size_t>(std::max(0, nc)), 0);
    colSizes_.assign(static_cast<size_t>(std::max(0, nc)), 0);
    rowPos_.assign(static_cast<size_t>(std::max(0, nr)), 0);
    rowSizes_.assign(static_cast<size_t>(std::max(0, nr)), 0);
    if (content.isEmpty() || nc <= 0 || nr <= 0) return;

    std::vector<int> colBase, colMin, rowBase, rowMin;
    measure(colBase, colMin, rowBase, rowMin);

    // 弹性权重：同一条轨道上取最大的格子 stretch
    std::vector<int> colWeight(static_cast<size_t>(nc), 0);
    std::vector<int> rowWeight(static_cast<size_t>(nr), 0);
    for (const Cell& cell : cells_) {
        if (cell.col < nc) colWeight[static_cast<size_t>(cell.col)] = std::max(colWeight[static_cast<size_t>(cell.col)], cell.stretch);
        if (cell.row < nr) rowWeight[static_cast<size_t>(cell.row)] = std::max(rowWeight[static_cast<size_t>(cell.row)], cell.stretch);
    }

    // 剩余空间分配 / 空间不足压缩。规则与盒式布局同口径：
    // 富余给 Stretch 轨道（没有就留在右下侧），不足按可压缩量等比削减，压到 min 为止。
    auto allocate = [&](std::vector<int>& sizes, const std::vector<int>& mins, const std::vector<Track>& tracks,
                        const std::vector<int>& weights, int avail, int spacing) {
        const int n = static_cast<int>(sizes.size());
        if (n <= 0) return;
        long long used = static_cast<long long>(spacing) * (n - 1);
        for (int s : sizes) used += s;
        const long long freeSpace = static_cast<long long>(avail) - used;

        if (freeSpace > 0) {
            int totalWeight = 0;
            for (int i = 0; i < n; ++i) {
                if (trackAt(tracks, i, Content).mode == Stretch) totalWeight += std::max(1, weights[static_cast<size_t>(i)]);
            }
            if (totalWeight <= 0) return;  // 没有弹性轨道：剩余空间留在右下侧
            long long given = 0;
            for (int i = 0; i < n; ++i) {
                if (trackAt(tracks, i, Content).mode != Stretch) continue;
                const int add = static_cast<int>(freeSpace * std::max(1, weights[static_cast<size_t>(i)]) / totalWeight);
                sizes[static_cast<size_t>(i)] += add;
                given += add;
            }
            int rest = static_cast<int>(freeSpace - given);
            for (int i = 0; i < n && rest > 0; ++i) {
                if (trackAt(tracks, i, Content).mode != Stretch) continue;
                sizes[static_cast<size_t>(i)] += rest;
                rest = 0;
            }
            return;
        }
        if (freeSpace == 0) return;

        const int need = static_cast<int>(-freeSpace);
        long long totalSlack = 0;
        for (int i = 0; i < n; ++i) totalSlack += std::max(0, sizes[static_cast<size_t>(i)] - mins[static_cast<size_t>(i)]);
        if (totalSlack <= 0) return;  // 全不可压：溢出（与盒式布局一致，不硬挤）

        long long cutGiven = 0;
        for (int i = 0; i < n; ++i) {
            const int slack = std::max(0, sizes[static_cast<size_t>(i)] - mins[static_cast<size_t>(i)]);
            if (slack <= 0) continue;
            int cut = static_cast<int>(static_cast<long long>(need) * slack / totalSlack);
            if (cut > slack) cut = slack;
            sizes[static_cast<size_t>(i)] -= cut;
            cutGiven += cut;
        }
        int rest = need - static_cast<int>(cutGiven);
        for (int i = 0; i < n && rest > 0; ++i) {
            const int slack = sizes[static_cast<size_t>(i)] - mins[static_cast<size_t>(i)];
            if (slack <= 0) continue;
            const int cut = std::min(slack, rest);
            sizes[static_cast<size_t>(i)] -= cut;
            rest -= cut;
        }
    };

    allocate(colBase, colMin, colTracks_, colWeight, content.w, hSpacing_);
    allocate(rowBase, rowMin, rowTracks_, rowWeight, content.h, vSpacing_);

    int p = content.x;
    for (int c = 0; c < nc; ++c) {
        colPos_[static_cast<size_t>(c)] = p;
        colSizes_[static_cast<size_t>(c)] = colBase[static_cast<size_t>(c)];
        p += colBase[static_cast<size_t>(c)] + hSpacing_;
    }
    p = content.y;
    for (int r = 0; r < nr; ++r) {
        rowPos_[static_cast<size_t>(r)] = p;
        rowSizes_[static_cast<size_t>(r)] = rowBase[static_cast<size_t>(r)];
        p += rowBase[static_cast<size_t>(r)] + vSpacing_;
    }

    for (size_t i = 0; i < cells_.size(); ++i) {
        const Cell& cell = cells_[i];
        if (!cell.widget) continue;
        const int c0 = cell.col;
        const int c1 = std::min(nc - 1, cell.col + cell.colSpan - 1);
        const int r0 = cell.row;
        const int r1 = std::min(nr - 1, cell.row + cell.rowSpan - 1);
        const int x0 = colPos_[static_cast<size_t>(c0)];
        const int x1 = colPos_[static_cast<size_t>(c1)] + colSizes_[static_cast<size_t>(c1)];
        const int y0 = rowPos_[static_cast<size_t>(r0)];
        const int y1 = rowPos_[static_cast<size_t>(r1)] + rowSizes_[static_cast<size_t>(r1)];
        const Rect r(x0, y0, std::max(0, x1 - x0), std::max(0, y1 - y0));
        cellRects_[i] = r;
        cell.widget->setGeometry(r);
    }
}

Size GridLayout::sizeHint() const {
    std::vector<int> colBase, colMin, rowBase, rowMin;
    measure(colBase, colMin, rowBase, rowMin);
    int w = margins().horizontal();
    int h = margins().vertical();
    for (size_t i = 0; i < colBase.size(); ++i) w += colBase[i] + (i + 1 < colBase.size() ? hSpacing_ : 0);
    for (size_t i = 0; i < rowBase.size(); ++i) h += rowBase[i] + (i + 1 < rowBase.size() ? vSpacing_ : 0);
    return Size(w, h);
}

Size GridLayout::minimumSize() const {
    std::vector<int> colBase, colMin, rowBase, rowMin;
    measure(colBase, colMin, rowBase, rowMin);
    int w = margins().horizontal();
    int h = margins().vertical();
    for (size_t i = 0; i < colMin.size(); ++i) w += colMin[i] + (i + 1 < colMin.size() ? hSpacing_ : 0);
    for (size_t i = 0; i < rowMin.size(); ++i) h += rowMin[i] + (i + 1 < rowMin.size() ? vSpacing_ : 0);
    return Size(w, h);
}

Rect GridLayout::cellRect(int row, int col) const {
    for (size_t i = 0; i < cells_.size(); ++i) {
        if (cells_[i].row == row && cells_[i].col == col && i < cellRects_.size()) return cellRects_[i];
    }
    return Rect();
}

int GridLayout::columnPos(int col) const {
    if (col < 0 || col >= static_cast<int>(colPos_.size())) return 0;
    return colPos_[static_cast<size_t>(col)];
}

int GridLayout::columnWidth(int col) const {
    if (col < 0 || col >= static_cast<int>(colSizes_.size())) return 0;
    return colSizes_[static_cast<size_t>(col)];
}

int GridLayout::rowPos(int row) const {
    if (row < 0 || row >= static_cast<int>(rowPos_.size())) return 0;
    return rowPos_[static_cast<size_t>(row)];
}

int GridLayout::rowHeight(int row) const {
    if (row < 0 || row >= static_cast<int>(rowSizes_.size())) return 0;
    return rowSizes_[static_cast<size_t>(row)];
}

} // namespace nui