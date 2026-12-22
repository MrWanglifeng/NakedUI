// NakedUI - TreeView 列布局、表头及可见内容绘制
#include "nakedui/widgets/treeview.h"
#include "nakedui/core/visual.h"
#include "nakedui/core/window.h"
#include "../motion_util.h"

#include <algorithm>
#include <cmath>
#include <limits>
#include <numeric>
#include <utility>

namespace nui {

namespace {
constexpr int kChevronLogical = 14;
// 箭头墨迹边长：和 ComboBox 右侧那个 chevron 同一档（11dp、2px 笔宽）
constexpr int kChevronGlyphLogical = 11;
// 勾选框边长：比 14dp 的独立 CheckBox 大一号，树行里不勾着费劲
constexpr int kCheckLogical = 16;
constexpr int kIconLogical = 16;
constexpr int kCellPadLogical = 6;
constexpr int kHeaderMinColumnLogical = 24;
constexpr int kMaxLogicalSize = 100000;
}

int TreeView::columnCount() const { return model_->columnCount(); }

void TreeView::setColumnWidth(int col, int logicalPx) {
    if (col < 0) return;
    const size_t index = static_cast<size_t>(col);
    if (colWidthLogical_.size() <= index) colWidthLogical_.resize(index + 1);
    logicalPx = std::clamp(logicalPx, 0, kMaxLogicalSize);
    if (colWidthLogical_[index] == logicalPx) return;
    colWidthLogical_[index] = logicalPx;
    refreshLayout();
}

int TreeView::columnWidth(int col) const {
    return col >= 0 && static_cast<size_t>(col) < colWidthLogical_.size()
               ? dp(colWidthLogical_[static_cast<size_t>(col)]) : 0;
}

void TreeView::setHeaderVisible(bool on) {
    if (headerVisible_ == on) return;
    headerVisible_ = on;
    clearCellToolTip();
    refreshLayout();
}

void TreeView::setHeaderHeight(int logicalPx) {
    headerLogical_ = std::clamp(logicalPx, 14, kMaxLogicalSize);
    refreshLayout();
}

int TreeView::headerHeight() const {
    return headerVisible_ ? std::clamp(dp(headerLogical_), 0, std::max(0, height() - 1)) : 0;
}

void TreeView::setColumnTitle(int col, std::string title) {
    if (col < 0) return;
    const size_t index = static_cast<size_t>(col);
    if (columnTitles_.size() <= index) columnTitles_.resize(index + 1);
    columnTitles_[index] = std::move(title);
    update();
}

std::string_view TreeView::columnTitle(int col) const {
    return col >= 0 && static_cast<size_t>(col) < columnTitles_.size()
               ? std::string_view(columnTitles_[static_cast<size_t>(col)]) : std::string_view{};
}

void TreeView::setColumnHidden(int col, bool hidden) {
    if (col < 0 || col >= columnCount() || hidden == isColumnHidden(col)) return;
    if (hidden) {
        int remaining = 0;
        for (int i = 0; i < columnCount(); ++i) {
            if (i != col && !isColumnHidden(i)) ++remaining;
        }
        if (remaining == 0) return;
        hiddenColumns_.insert(col);
    } else {
        hiddenColumns_.erase(col);
    }
    clearCellToolTip();
    refreshLayout();
}

void TreeView::setSortingEnabled(bool on) {
    if (sortingEnabled_ == on) return;
    sortingEnabled_ = on;
    if (!on) ordered_.sortByColumn(-1);
    update();
}

void TreeView::sortByColumn(int col, bool ascending) {
    ordered_.sortByColumn(col, ascending);
    update();
}

void TreeView::setCellDecorator(int col, CellDecorator decorator) {
    if (col < 0) return;
    if (decorator) decorators_.insert_or_assign(col, std::move(decorator));
    else decorators_.erase(col);
    clearCellToolTip();
    update();
}

void TreeView::setAlternatingRowColors(bool on) {
    if (alternatingRows_ == on) return;
    alternatingRows_ = on;
    update();
}

void TreeView::setRootDecorationLines(bool on) {
    if (rootLines_ == on) return;
    rootLines_ = on;
    update();
}

void TreeView::setGridLines(bool horizontal, bool vertical) {
    if (horizontalGrid_ == horizontal && verticalGrid_ == vertical) return;
    horizontalGrid_ = horizontal;
    verticalGrid_ = vertical;
    update();
}

std::vector<int> TreeView::columnWidths() const {
    const int count = std::max(0, columnCount());
    std::vector<int> widths(static_cast<size_t>(count));
    int fixed = 0;
    int stretches = 0;
    for (int col = 0; col < count; ++col) {
        if (isColumnHidden(col)) continue;
        const int width = columnWidth(col);
        widths[static_cast<size_t>(col)] = width;
        fixed += width;
        if (width == 0) ++stretches;
    }
    if (stretches != 0) {
        const int minimum = headerVisible_ ? dp(kHeaderMinColumnLogical) : 0;
        const int stretchSpace = std::max(stretches * minimum, viewport().w - fixed);
        const int each = stretchSpace / stretches;
        int extra = stretchSpace % stretches;
        for (int col = 0; col < count; ++col) {
            int& width = widths[static_cast<size_t>(col)];
            if (width != 0 || isColumnHidden(col)) continue;
            width = each;
            if (extra > 0) {
                ++width;
                --extra;
            }
        }
    }
    return widths;
}

int TreeView::columnAtX(int x, const std::vector<int>& widths) const {
    if (x < 0) return -1;
    for (size_t col = 0; col < widths.size(); ++col) {
        if (x < widths[col]) return static_cast<int>(col);
        x -= widths[col];
    }
    return -1;
}

int TreeView::columnBoundaryAt(const Point& local) const {
    if (!columnResizeEnabled_ || (!headerContains(local) && !viewport().contains(local))) return -1;
    const int contentX = local.x + scrollX();
    const auto widths = columnWidths();
    int edge = 0;
    int result = -1;
    int best = dp(4) + 1;
    for (size_t col = 0; col < widths.size(); ++col) {
        if (widths[col] == 0) continue;
        edge += widths[col];
        const int distance = std::abs(contentX - edge);
        if (distance < best) {
            result = static_cast<int>(col);
            best = distance;
        }
    }
    return result;
}

TreeView::RowGeom TreeView::geomOfRow(int row, const std::vector<int>& widths, int viewWidth) const {
    RowGeom geom;
    const int top = rowTop(row);
    const int height = rowHeightAt(row);
    const int id = idAtRow(row);
    geom.depth = rows_[static_cast<size_t>(row)].depth;
    geom.cells.reserve(widths.size());

    int left = 0;
    for (int width : widths) {
        geom.cells.emplace_back(left, top, width, height);
        left += width;
    }
    geom.row = Rect(0, top, std::max(viewWidth, left), height);

    const int chevron = dp(kChevronLogical);
    const int x = dp(kCellPadLogical) + geom.depth * indent();
    geom.chevron = Rect(x, top + (height - chevron) / 2, chevron, chevron);
    geom.labelX = x + dp(kChevronLogical + 2);
    if (model_->checkable(id)) {
        const int box = dp(kCheckLogical);
        geom.check = Rect(geom.labelX, top + (height - box) / 2, box, box);
        geom.labelX += box + dp(kCellPadLogical);
    }
    return geom;
}

Rect TreeView::labelRect(const RowGeom& geom, int id, int col) const {
    const Rect& cell = geom.cells[static_cast<size_t>(col)];
    int x = col == 0 ? geom.labelX : cell.x + dp(kCellPadLogical);
    if (model_->cellIcon(id, col) != IconId::None) x += dp(kIconLogical + 4);
    return Rect(x, cell.y, std::max(0, cell.right() - x - dp(kCellPadLogical)), cell.h);
}

Rect TreeView::cellLabelRect(int id, int col) const {
    const int row = rowOfId(id);
    if (row < 0 || col < 0 || col >= columnCount() || isColumnHidden(col)) return {};
    return labelRect(geomOfRow(row, columnWidths(), viewport().w), id, col);
}

Rect TreeView::cellRect(int id, int col) const {
    const int row = rowOfId(id);
    if (row < 0 || col < 0 || col >= columnCount() || isColumnHidden(col)) return {};
    const auto widths = columnWidths();
    const auto end = widths.begin() + col;
    return Rect(std::accumulate(widths.begin(), end, 0), rowTop(row), *end, rowHeightAt(row));
}

FontSpec TreeView::defaultFont() const {
    FontSpec font;
    font.family = theme().fontFamily;
    font.pointSize = theme().fontNormal;
    return font;
}

void TreeView::resizeColumnToContents(int col) {
    if (col < 0 || col >= columnCount() || isColumnHidden(col)) return;
    auto font = defaultFont();
    const float scale = std::max(0.01f, scaleFactor());
    const int pad = dp(kCellPadLogical) * 2;
    font.bold = true;
    int widest = headerVisible_
        ? measureTextStandalone(std::string(columnTitle(col)), font, scale).w + pad + dp(14) : 0;
    font.bold = false;

    std::vector<std::pair<int, int>> pending;
    for (int i = model_->rootCount() - 1; i >= 0; --i) pending.emplace_back(model_->childAt(0, i), 0);
    while (!pending.empty()) {
        const auto [id, depth] = pending.back();
        pending.pop_back();
        if (id == 0) continue;
        const auto cellFont = model_->cellFont(id, col);
        int width = measureTextStandalone(std::string(model_->cellText(id, col)),
                                          cellFont ? *cellFont : font, scale).w + pad;
        if (col == 0) {
            width += depth * indent() + dp(kChevronLogical + 2);
            if (model_->checkable(id)) width += dp(kCheckLogical) + dp(kCellPadLogical);
        }
        if (model_->cellIcon(id, col) != IconId::None) width += dp(kIconLogical + 4);
        widest = std::max(widest, width);
        for (int i = model_->childCount(id) - 1; i >= 0; --i) pending.emplace_back(model_->childAt(id, i), depth + 1);
    }
    const int logical = static_cast<int>(std::min(static_cast<float>(kMaxLogicalSize),
                                                  std::ceil(static_cast<float>(widest) / scale)));
    setColumnWidth(col, std::max(kHeaderMinColumnLogical, logical));
}

bool TreeView::headerContains(const Point& local) const {
    return local.y >= 0 && local.y < headerHeight() && local.x >= 0 && local.x < viewport().w;
}

void TreeView::setStyle(const TreeViewStyle& s) {
    style_ = s;
    hasStyle_ = true;
    update();
}

void TreeView::clearStyle() {
    hasStyle_ = false;
    update();
}

const ItemViewStyle& TreeView::itemViewStyle() const {
    if (hasItemView_) return itemView_;
    return window()->itemViewStyle();
}

const TreeViewStyle& TreeView::style() const {
    if (hasStyle_) return style_;   // 控件自己的样式最优先，整份接管
    cached_ = resolveTreeView(theme());
    // 合并样式作备用：先看本实例，再看窗口级；都没设就完全不叠加
    if (hasItemView_) {
        applyItemView(cached_, itemView_);
    } else if (Window* w = window(); w && w->hasItemViewStyle()) {
        applyItemView(cached_, w->itemViewStyle());
    }
    return cached_;
}

void TreeView::paint(Canvas& c) {
    ScrollView::paint(c);
    const int height = headerHeight();
    if (height <= 0) return;
    const TreeViewStyle& s = style();
    const int width = viewport().w;
    const auto widths = columnWidths();
    auto font = defaultFont();
    font.bold = true;
    c.save();
    c.clipRect(Rect(0, 0, width, height));
    const Rect headerRect(0, 0, width, height);
    if (s.headerShape) {
        VisualState vs;
        vs.enabled = isEnabled();
        s.headerShape.call(c, headerRect, vs);
    } else {
        c.fillRect(headerRect, c.deriveSurfaceFill(s.headerBg));
    }
    c.setFont(font);
    int x = -scrollX();
    for (size_t col = 0; col < widths.size(); ++col) {
        const int w = widths[col];
        const Rect cell(x, 0, w, height);
        x += w;
        if (w <= 0 || x <= 0 || cell.x >= width) continue;
        c.save();
        c.clipRect(cell);
        if (static_cast<int>(col) == headerPressColumn_) c.fillRect(cell, s.headerPressedBg);
        const bool sorted = ordered_.sortColumn() == static_cast<int>(col);
        const int padding = dp(kCellPadLogical);
        const Rect label(cell.x + padding, 0, std::max(0, w - padding * 2 - (sorted ? dp(12) : 0)), height);
        c.drawText(label, std::string(columnTitle(static_cast<int>(col))), s.headerText,
                   AlignLeft | AlignVCenter | TextClip | TextEllipsis);
        if (sorted) {
            const int cx = cell.right() - dp(10);
            const int cy = height / 2;
            const int side = ordered_.ascending() ? 1 : -1;
            const Point arrow[] = {Point(cx - dp(3), cy + side * dp(2)), Point(cx, cy - side * dp(2)),
                                   Point(cx + dp(3), cy + side * dp(2))};
            c.drawPolyline(arrow, 3, s.sortArrow, 1);
        }
        c.fillRect(Rect(cell.right() - 1, 0, 1, height), s.headerBorder);
        c.restore();
    }
    c.fillRect(Rect(0, height - 1, width, 1), s.headerBorderStrong);
    c.restore();
}

void TreeView::paintTreeColumn(Canvas& c, const RowGeom& geom, int id, bool selected) {
    const Theme& th = theme();
    const TreeViewStyle& ts = style();
    if (rootLines_) {
        const int dash = std::max(1, dp(2));
        const int padding = dp(kCellPadLogical) + geom.chevron.w / 2;
        for (int level = 0; level < geom.depth; ++level) {
            const int x = padding + level * indent();
            if (x >= geom.cells[0].right()) break;
            for (int y = geom.row.y; y < geom.row.bottom(); y += dash * 2) {
                c.fillRect(Rect(x, y, 1, std::min(dash, geom.row.bottom() - y)), ts.treeLine);
            }
        }
    }
    if (model_->hasChildren(id)) {
        // 与 ComboBox 同一个 chevron：展开朝下、折叠朝右；用填充路径而不是 1px 折线，
        // 小字号下才不发虚（折线在 125%/150% 缩放上会被取整成断断续续的毛边）。
        // 箭头本身是绘制内容（不是实体控件），展开/收起时按 TreeViewStyle.expand 旋转过渡。
        const bool open = isOpen(id);
        const float wantOpen = open ? 1.f : 0.f;
        auto [it, inserted] = chevronAnim01_.try_emplace(id, wantOpen);
        if (branch_.id == id) {
            anim::stopTransition(this, &it->second);
            it->second = reveal_;
        } else if (!inserted) detail::animateTo01(this, it->second, wantOpen, ts.expand);
        const int px = dp(kChevronGlyphLogical);
        const int gx = geom.chevron.x + (geom.chevron.w - px) / 2;
        const int gy = geom.chevron.y + (geom.chevron.h - px) / 2;
        const PathRef g = iconGeometry(IconId::ChevronRight, px, 2.f);
        if (g) {
            const Color color = selected ? ts.chevronSelected : ts.chevron;
            if (it->second <= 0.001f) {
                c.fillPath(g, Point(gx, gy), color);
            } else if (it->second >= 0.999f) {
                const PathRef down = iconGeometry(IconId::ChevronDown, px, 2.f);
                if (down) c.fillPath(down, Point(gx, gy), color);
            } else {
                c.save();
                c.translate(gx + px / 2, gy + px / 2);
                c.rotate(it->second * 90.f);
                c.fillPath(g, Point(-px / 2, -px / 2), color);
                c.restore();
            }
        }
    }
    if (geom.check.isEmpty()) return;
    // 勾选框直接复用 CheckBox 的那套外观：实心底 + 图标对勾，和下拉框、属性栏里的勾选框一致。
    // 同样是绘制内容，勾选进度按 TreeViewStyle.expand 淡入淡出。
    const CheckState state = checkState(id);
    const float want = state == CheckState::Unchecked ? 0.f : 1.f;
    auto [it, inserted] = checkAnim01_.try_emplace(id, want);
    if (!inserted) detail::animateTo01(this, it->second, want, ts.expand);
    const CheckStyle cs = resolveCheck(th);
    VisualState vs;
    vs.enabled = isEnabled();
    const bool hovPart = hoverPartId_ == id && hoverPartKind_ == 2 && hoverPart01_ > 0.001f;
    const bool prsPart = pressPartId_ == id && pressPartKind_ == 2 && pressPart01_ > 0.001f;
    vs.hovered = hovPart;
    const bool leaving = !hoverPartId_ && lastHoverPartId_ == id && lastHoverPartKind_ == 2;
    vs.hover01 = hovPart || leaving ? hoverPart01_ : 0.f;
    vs.pressed = prsPart;
    vs.press01 = prsPart ? pressPart01_ : 0.f;
    paintCheckVisual(c, geom.check, th, cs, vs, it->second,
                     state == CheckState::Partial, CheckShape::Box, std::string(), Rect(), 0);
}

void TreeView::paintCellIcon(Canvas& c, const Rect& bounds, int, int, IconId icon, Color fg) {
    const auto path = iconGeometry(icon, bounds.w, std::max(1.f, static_cast<float>(bounds.w) / 12.f));
    if (path) c.fillPath(path, Point(bounds.x, bounds.y), fg);
}

void TreeView::paintCell(Canvas& c, const RowGeom& geom, int id, int col, bool selected,
                         bool hovered, const FontSpec& font) {
    const Rect cell = geom.cells[static_cast<size_t>(col)];
    const TreeViewStyle& ts = style();
    c.save();
    c.clipRect(cell);
    if (!selected && !hovered) {
        if (const auto background = model_->cellBackground(id, col)) c.fillRect(cell, *background);
    }
    if (col == 0) paintTreeColumn(c, geom, id, selected);
    const bool dim = model_->nodeDim(id);
    const auto foreground = model_->cellForeground(id, col);
    const Color fg = foreground.value_or(dim ? ts.textDisabled : ts.text);
    const auto icon = model_->cellIcon(id, col);
    if (icon != IconId::None) {
        const int size = dp(kIconLogical);
        const int x = col == 0 ? geom.labelX : cell.x + dp(kCellPadLogical);
        paintCellIcon(c, Rect(x, cell.y + (cell.h - size) / 2, size, size), id, col, icon, fg);
    }

    const auto decorator = decorators_.find(col);
    const Rect label = labelRect(geom, id, col);
    if (!label.isEmpty() && editing_ != CellKey{id, col} && !cellWidget(id, col)) {
        const auto cellFont = model_->cellFont(id, col);
        c.setFont(cellFont ? *cellFont : font);
        if (decorator != decorators_.end()) {
            c.save();
            c.clipRect(label);
            decorator->second(c, label, id);
            c.restore();
        } else {
            const int align = col == 0 ? AlignLeft : model_->columnAlign(col) & (AlignHCenter | AlignRight);
            c.drawText(label, std::string(model_->cellText(id, col)), fg,
                       AlignVCenter | align | TextClip | TextEllipsis);
        }
    }
    if (verticalGrid_) c.fillRect(Rect(cell.right() - 1, cell.y, 1, cell.h), ts.gridLine);
    c.restore();
}

void TreeView::paintContent(Canvas& c, const Rect& view) {
    const Theme& th = theme();
    const FontSpec font = defaultFont();
    const int viewWidth = viewport().w;
    c.setFont(font);
    if (rows_.empty()) {
        c.drawText(Rect(dp(8), dp(6), std::max(0, viewWidth - dp(16)), rowHeight()), emptyText_, th.textDisabled,
                   AlignVCenter | AlignLeft | TextClip);
    } else {
        const auto widths = columnWidths();
        const TreeViewStyle& s = style();
        const auto [first, end] = visibleRows(view);
        auto drawRow = [&](int row, int id, const RowGeom& geom, const Rect& clip) {
            const bool selected = isSelected(id);
            const float fade = rowHover_.level(id);
            const bool hovered = id == idAtRow(hoverRow_);
            // 行底板可以整体交给外观函数；不给就按"选中 > 悬停 > 当前 > 斑马"的次序铺色
            if (s.rowShape) {
                VisualState vs;
                vs.enabled = isEnabled();
                vs.hovered = hovered;
                vs.focused = id == current_ && hasFocus();
                vs.hover01 = fade;
                vs.checkT = selected ? 1.f : 0.f;   // 选中程度走 checkT，外观函数据此决定"整行高亮"还是"左侧色条"
                s.rowShape.call(c, geom.row, vs);
            } else if (selected) {
                c.fillRect(geom.row, s.rowSelected);
            } else if (fade > 0) {
                const Color& hb = s.rowHover;
                c.fillRect(geom.row, detail::mix01(Color(hb.r, hb.g, hb.b, 0), hb, fade));
            } else if (id == current_ && hasFocus()) {
                // 键盘移动当前行但未选中：用一层淡色代替原来的焦点描边
                c.fillRect(geom.row, s.rowCurrent);
            } else if (alternatingRows_ && row % 2 != 0) {
                c.fillRect(geom.row, s.rowAltBg);
            } else if (s.rowBg.a > 0) {
                c.fillRect(geom.row, s.rowBg);
            }
            for (size_t col = 0; col < geom.cells.size(); ++col) {
                if (!geom.cells[col].intersected(clip).isEmpty()) {
                    paintCell(c, geom, id, static_cast<int>(col), selected, hovered, font);
                }
            }
            // 选中行指示条：与 TableView 同一口径（最左列左缘 2dp 主题色竖条，上下各内收 1px）。
            // 树的缩进/展开箭头已经把左边搞得很热闹，但"哪一行是当前行"仍需要一条稳定的竖直锚点。
            if (selected && geom.row.h > 2) {
                const Rect bar(geom.row.x, geom.row.y + 1, std::max(1, dp(2)), geom.row.h - 2);
                const Rect vis = bar.intersected(clip);
                if (vis.w > 0 && vis.h > 0) c.fillRect(bar, theme().accent);
            }
            if (horizontalGrid_) c.fillRect(Rect(0, geom.row.bottom() - 1, geom.row.w, 1), s.gridLine);
        };
        auto drawRange = [&](int start, int limit, Rect clip) {
            for (int row = start; row < limit; ++row)
                drawRow(row, idAtRow(row), geomOfRow(row, widths, viewWidth), clip);
        };
        if (!branch_.id) {
            drawRange(first, end, view);
        } else {
            // 分支真的画到屏幕上了：起步宽限期到此结束，之后的滚动/结构事件按正常语义处理。
            branchPainted_ = true;
            const auto& b = branch_;
            drawRange(first, std::min(end, b.parent + 1), view);
            const int h = revealedHeight();
            if (h > 0) {
                c.save();
                c.clipRect(Rect(view.x, b.top, view.w, h));
                if (b.opening) {
                    drawRange(b.parent + 1, std::min(end, b.tail), view);
                } else {
                    int row = b.parent + 1;
                    for (const auto& [id, geom] : b.children) {
                        if (geom.row.y >= b.top + h) break;
                        drawRow(row++, id, geom, view);
                    }
                }
                c.restore();
            }
            if (b.top + h < view.bottom() && b.tail < visibleRowCount()) {
                const int dy = h - (b.opening ? b.height : 0);
                const Rect shifted(view.x, view.y - dy, view.w, view.h);
                const auto [lo, hi] = visibleRows(shifted);
                c.save();
                c.translate(0, dy);
                drawRange(std::max(lo, b.tail), hi, shifted);
                c.restore();
            }
        }
    }

    paintChildrenInView(c, view, nullptr);
    paintDragIndicator(c, std::max(viewWidth, contentSize().w));
}

void TreeView::paintDragIndicator(Canvas& c, int width) {
    const TreeViewStyle& s = style();
    if (dropTarget_) {
        const auto& target = *dropTarget_;
        const int y = target.row < 0 ? rowTop(visibleRowCount()) : rowTop(target.row);
        if (target.onRow) {
            const Rect rect(1, y + 1, std::max(1, width - 2), std::max(1, rowHeightAt(target.row) - 2));
            c.fillRect(rect, s.dropBg);
            c.strokeRect(rect, s.dropBorder, std::max(1, dp(2)));
        } else {
            const int lineY = target.after && target.row >= 0 ? rowTop(subtreeEnd(target.row)) : y;
            c.fillRect(Rect(0, lineY - (target.after ? 1 : 0), width, std::max(1, dp(2))), s.dropLine);
        }
    }
    if (rubberBandActive_ && !rubberRect_.isEmpty()) {
        c.fillRect(rubberRect_, s.rubberBg);
        c.strokeRect(rubberRect_, s.rubberBorder);
    }
    if (s.decor) {
        VisualState vs;
        vs.enabled = isEnabled();
        s.decor.call(c, Rect(0, 0, width, contentSize().h), vs);
    }
}

}   // namespace nui
