// NakedUI - 树视图实现（视图层：模型给数据，这里只算几何 / 画画 / 收事件）
#include "nakedui/widgets/treeview.h"

#include "nakedui/vector_tree_model.h"

#include <algorithm>
#include <utility>

namespace nui {

namespace {
constexpr int kChevronLogical = 14;
constexpr int kCheckLogical = 13;
constexpr int kIconLogical = 16;
constexpr int kPadLeftLogical = 6;
constexpr int kPadRightLogical = 6;
constexpr int kCellPadLogical = 6;
}   // namespace

TreeView::TreeView(Widget* parent) : ScrollView(parent) {
    // 树不横向滚：长文字走省略号，比一条横条更好用
    setHorizontalScrollBarPolicy(BarPolicy::AlwaysOff);
    owned_ = std::make_unique<VectorTreeModel>();
    setModel(nullptr);
}

// ------------------------------------------------------------------ 模型接线

void TreeView::setModel(TreeModel* m) {
    if (model_ && changedConn_) model_->changed.disconnect(changedConn_);
    if (model_ && nodeConn_) model_->nodeChanged.disconnect(nodeConn_);
    if (model_ && checkConn_) model_->checkChanged.disconnect(checkConn_);
    changedConn_ = nodeConn_ = checkConn_ = 0;

    external_ = m;
    if (!external_ && !owned_) owned_ = std::make_unique<VectorTreeModel>();
    model_ = external_ ? external_ : owned_.get();

    changedConn_ = model_->changed.connect([this] { onStructureChanged(); });
    nodeConn_ = model_->nodeChanged.connect([this](int id) { onNodeChanged(id); });
    checkConn_ = model_->checkChanged.connect([this](int id, bool on) { checkChanged.emit(id, on); });

    // 内置模型时才谈"勾选档"：外部模型自己决定每个节点可不可勾
    if (usingDefaultModel()) {
        owned_->setCheckAggregation(checkMode_ == CheckMode::TriState);
        owned_->setAllCheckable(checkMode_ != CheckMode::None);
    }

    collapsed_.clear();
    current_ = 0;
    hoverRow_ = -1;
    onStructureChanged();
}

void TreeView::onStructureChanged() {
    if (current_ != 0 && model_->indexOf(current_) < 0) current_ = 0;
    rebuild();
    updateGeometry();
    update();
}

void TreeView::onNodeChanged(int id) {
    (void)id;
    update();
}

// ------------------------------------------------------------------ 结构（内置模型）

int TreeView::addNode(int parentId, const std::string& text) {
    return insertNode(parentId, -1, text);
}

int TreeView::insertNode(int parentId, int index, const std::string& text) {
    if (!owned_ || !usingDefaultModel()) return 0;
    const int id = owned_->insertNode(parentId, index, text);
    if (id != 0 && checkMode_ != CheckMode::None) owned_->setCheckable(id, true);
    return id;
}

bool TreeView::removeNode(int id) {
    if (!owned_ || !usingDefaultModel()) return false;
    return owned_->removeNode(id);
}

void TreeView::clear() {
    if (!owned_ || !usingDefaultModel()) return;
    owned_->clear();
    collapsed_.clear();
    current_ = 0;
    hoverRow_ = -1;
    setScrollOffset(0, 0);
}

int TreeView::nodeCount() const {
    const VectorTreeModel* v = defaultModel();
    return v ? v->nodeCount() : 0;
}

bool TreeView::contains(int id) const { return id != 0 && model_ && model_->indexOf(id) >= 0; }

int TreeView::parentOf(int id) const { return model_ ? model_->parentOf(id) : 0; }

int TreeView::childCount(int id) const { return model_ ? model_->childCount(id) : 0; }

int TreeView::childIdAt(int id, int index) const { return model_ ? model_->childAt(id, index) : 0; }

int TreeView::depthOf(int id) const {
    int d = 0;
    int cur = id;
    while (cur != 0 && d < 64) {
        const int p = model_->parentOf(cur);
        if (p == 0) break;
        ++d;
        cur = p;
    }
    return d;
}

void TreeView::setText(int id, const std::string& text, int col) {
    if (!owned_ || !usingDefaultModel()) return;
    owned_->setText(id, text, col);
}

std::string TreeView::text(int id, int col) const {
    const VectorTreeModel* v = defaultModel();
    if (!v || !usingDefaultModel()) return {};
    return std::string(v->cellText(id, col));
}

void TreeView::setIcon(int id, IconId icon) {
    if (!owned_ || !usingDefaultModel()) return;
    owned_->setIcon(id, icon);
}

IconId TreeView::icon(int id) const {
    const VectorTreeModel* v = defaultModel();
    return v ? v->nodeIcon(id) : IconId::None;
}

void TreeView::setData(int id, const std::string& data) {
    if (!owned_ || !usingDefaultModel()) return;
    owned_->setData(id, data);
}

std::string TreeView::data(int id) const {
    const VectorTreeModel* v = defaultModel();
    return v ? v->data(id) : std::string();
}

void TreeView::setDim(int id, bool dim) {
    if (!owned_ || !usingDefaultModel()) return;
    owned_->setDim(id, dim);
}

bool TreeView::isDim(int id) const {
    const VectorTreeModel* v = defaultModel();
    return v && v->nodeDim(id);
}

// ------------------------------------------------------------------ 列

void TreeView::setColumnWidth(int col, int logicalPx) {
    if (col < 0) return;
    if (static_cast<int>(colWidthLogical_.size()) <= col) colWidthLogical_.resize(static_cast<size_t>(col) + 1, 0);
    logicalPx = std::max(0, logicalPx);
    if (colWidthLogical_[static_cast<size_t>(col)] == logicalPx) return;
    colWidthLogical_[static_cast<size_t>(col)] = logicalPx;
    update();
}

int TreeView::columnWidth(int col) const {
    if (col < 0 || col >= static_cast<int>(colWidthLogical_.size())) return 0;
    return dp(colWidthLogical_[static_cast<size_t>(col)]);
}

int TreeView::columnCount() const { return model_ ? model_->columnCount() : 1; }

// ------------------------------------------------------------------ 展开

void TreeView::setExpanded(int id, bool on) {
    if (!contains(id)) return;
    auto it = std::find(collapsed_.begin(), collapsed_.end(), id);
    const bool wasExpanded = it == collapsed_.end();
    if (wasExpanded == on) return;
    if (on) {
        collapsed_.erase(it);
    } else {
        collapsed_.push_back(id);
    }
    rebuild();
    updateGeometry();
    update();
    expandedChanged.emit(id, on);
}

bool TreeView::isExpanded(int id) const {
    if (!contains(id) || model_->childCount(id) == 0) return false;
    return std::find(collapsed_.begin(), collapsed_.end(), id) == collapsed_.end();
}

void TreeView::setAllExpanded(bool on) {
    collapsed_.clear();
    if (!on) {
        std::vector<int> stack;
        for (int i = model_->rootCount() - 1; i >= 0; --i) stack.push_back(model_->childAt(0, i));
        while (!stack.empty()) {
            const int id = stack.back();
            stack.pop_back();
            if (id == 0) continue;
            const int cc = model_->childCount(id);
            if (cc > 0) collapsed_.push_back(id);
            for (int i = cc - 1; i >= 0; --i) stack.push_back(model_->childAt(id, i));
        }
    }
    rebuild();
    updateGeometry();
    update();
}

// ------------------------------------------------------------------ 勾选

void TreeView::setCheckMode(CheckMode m) {
    if (checkMode_ == m) return;
    checkMode_ = m;
    if (usingDefaultModel() && owned_) {
        owned_->setCheckAggregation(m == CheckMode::TriState);
        owned_->setAllCheckable(m != CheckMode::None);
    }
    update();
}

void TreeView::setCheckState(int id, CheckState st) {
    if (!model_ || !model_->checkable(id)) return;
    if (usingDefaultModel() && owned_) {
        owned_->setCheckState(id, st == CheckState::Checked ? 1 : (st == CheckState::Partial ? 2 : 0));
        return;
    }
    model_->setChecked(id, st == CheckState::Checked);
}

TreeView::CheckState TreeView::checkState(int id) const {
    if (!model_ || !model_->checkable(id)) return CheckState::Unchecked;
    if (model_->indeterminate(id)) return CheckState::Partial;
    return model_->checked(id) ? CheckState::Checked : CheckState::Unchecked;
}

// ------------------------------------------------------------------ 选择

void TreeView::setCurrentId(int id) {
    if (id != 0 && !contains(id)) return;
    if (current_ == id) return;
    current_ = id;
    if (id != 0) {
        const int row = rowOfId(id);
        if (row >= 0) scrollRowIntoView(row);
    }
    update();
    currentChanged.emit(id);
}

int TreeView::rowOfId(int id) const {
    for (size_t i = 0; i < rows_.size(); ++i) {
        if (rows_[i] == id) return static_cast<int>(i);
    }
    return -1;
}

int TreeView::idAtRow(int row) const {
    if (row < 0 || row >= static_cast<int>(rows_.size())) return 0;
    return rows_[static_cast<size_t>(row)];
}

Rect TreeView::rowRect(int id) const {
    const int row = rowOfId(id);
    if (row < 0) return Rect();
    const int rh = rowHeight();
    return Rect(0, row * rh, std::max(1, width()), rh);
}

// ------------------------------------------------------------------ 度量

void TreeView::setRowHeight(int logicalPx) {
    logicalPx = std::max(14, logicalPx);
    if (logicalPx == rowLogical_) return;
    rowLogical_ = logicalPx;
    updateGeometry();
    setScrollOffset(scrollX(), scrollY());
    update();
}

int TreeView::rowHeight() const { return dp(rowLogical_); }

void TreeView::setIndent(int logicalPx) {
    logicalPx = std::max(8, logicalPx);
    if (logicalPx == indentLogical_) return;
    indentLogical_ = logicalPx;
    update();
}

int TreeView::indent() const { return dp(indentLogical_); }

void TreeView::setEmptyText(const std::string& text) {
    emptyText_ = text;
    update();
}

Size TreeView::sizeHint() const { return Size(dp(240), dp(240)); }

Size TreeView::contentSize() const {
    const int h = static_cast<int>(rows_.size()) * rowHeight() + dp(4);
    return Size(std::max(1, width()), std::max(0, h));
}

// ------------------------------------------------------------------ 内部

void TreeView::rebuild() {
    rows_.clear();
    depths_.clear();
    if (!model_) return;
    struct Task {
        int id;
        int depth;
    };
    std::vector<Task> st;
    for (int i = model_->rootCount() - 1; i >= 0; --i) st.push_back(Task{model_->childAt(0, i), 0});
    while (!st.empty()) {
        const Task t = st.back();
        st.pop_back();
        if (t.id == 0) continue;
        rows_.push_back(t.id);
        depths_.push_back(t.depth);
        if (!isExpanded(t.id)) continue;
        for (int i = model_->childCount(t.id) - 1; i >= 0; --i) {
            st.push_back(Task{model_->childAt(t.id, i), t.depth + 1});
        }
    }
}

int TreeView::rowAtContentY(int y) const {
    const int rh = rowHeight();
    if (rh <= 0 || y < 0) return -1;
    const int row = y / rh;
    if (row >= static_cast<int>(rows_.size())) return -1;
    return row;
}

std::vector<int> TreeView::columnWidths(const Rect& view) const {
    const int n = std::max(1, columnCount());
    std::vector<int> w(static_cast<size_t>(n), 0);
    int used = 0;
    int stretch = -1;
    for (int c = 0; c < n; ++c) {
        const int logical = c < static_cast<int>(colWidthLogical_.size())
                                ? colWidthLogical_[static_cast<size_t>(c)]
                                : 0;
        if (logical > 0) {
            w[static_cast<size_t>(c)] = dp(logical);
            used += w[static_cast<size_t>(c)];
        } else if (stretch < 0) {
            stretch = c;
        }
    }
    if (stretch >= 0) w[static_cast<size_t>(stretch)] = std::max(0, view.w - used);
    return w;
}

int TreeView::columnAtX(int x, const Rect& contentView) const {
    const std::vector<int> w = columnWidths(contentView);
    int left = 0;
    for (size_t c = 0; c < w.size(); ++c) {
        if (x >= left && x < left + w[c]) return static_cast<int>(c);
        left += w[c];
    }
    return static_cast<int>(w.size()) - 1;
}

TreeView::RowGeom TreeView::geomOfRow(int row, const Rect& view) const {
    RowGeom g;
    const int rh = rowHeight();
    const int w = std::max(0, view.w);
    g.row = Rect(0, row * rh, w, rh);
    g.depth = row >= 0 && row < static_cast<int>(depths_.size()) ? depths_[static_cast<size_t>(row)] : 0;

    const std::vector<int> cw = columnWidths(view);
    g.cells.resize(cw.size());
    int left = 0;
    for (size_t c = 0; c < cw.size(); ++c) {
        g.cells[c] = Rect(left, g.row.y, cw[c], rh);
        left += cw[c];
    }

    const int col0 = cw.empty() ? w : cw[0];
    const int x0 = dp(kPadLeftLogical) + g.depth * indent();
    const int cs = dp(kChevronLogical);
    g.chevron = Rect(x0, g.row.y + (rh - cs) / 2, cs, cs);
    int x = x0 + dp(kChevronLogical + 2);
    const int id = row >= 0 && row < static_cast<int>(rows_.size()) ? rows_[static_cast<size_t>(row)] : 0;
    if (id != 0 && model_->checkable(id)) {
        const int cb = dp(kCheckLogical);
        g.check = Rect(x, g.row.y + (rh - cb) / 2, cb, cb);
        x += cb + dp(6);
    }
    if (id != 0 && model_->nodeIcon(id) != IconId::None) x += dp(kIconLogical + 4);
    g.textX = x;
    if (!g.cells.empty()) {
        g.cells[0] = Rect(0, g.row.y, col0, rh);
    }
    return g;
}

void TreeView::scrollRowIntoView(int row) {
    if (row < 0) return;
    const int rh = rowHeight();
    ensureVisible(Rect(0, row * rh, 1, rh));
}

void TreeView::moveCurrent(int delta) {
    const int n = static_cast<int>(rows_.size());
    if (n == 0) return;
    int row = rowOfId(current_);
    if (row < 0) row = delta >= 0 ? -1 : n;
    row = std::clamp(row + delta, 0, n - 1);
    setCurrentId(rows_[static_cast<size_t>(row)]);
}

// ------------------------------------------------------------------ 绘制

void TreeView::paintContent(Canvas& c, const Rect& view) {
    const Theme& th = theme();
    const int rh = rowHeight();
    const int n = static_cast<int>(rows_.size());
    FontSpec f;
    f.family = th.fontFamily;
    f.pointSize = th.fontNormal;
    c.setFont(f);

    if (n == 0) {
        c.drawText(Rect(dp(8), dp(6), std::max(0, view.w - dp(16)), rh), emptyText_, th.textDisabled,
                   AlignVCenter | AlignLeft | TextClip);
        return;
    }

    const std::vector<int> cw = columnWidths(view);
    const int first = std::max(0, view.y / std::max(1, rh));
    const int last = std::min(n - 1, (view.bottom() - 1) / std::max(1, rh));
    for (int row = first; row <= last; ++row) {
        const int id = rows_[static_cast<size_t>(row)];
        const RowGeom g = geomOfRow(row, view);
        const bool sel = id == current_;
        if (sel) c.fillRect(g.row, th.selection);
        else if (row == hoverRow_) c.fillRect(g.row, th.controlHover);

        const int cc = model_->childCount(id);
        if (cc > 0) {
            const int cx = g.chevron.x + g.chevron.w / 2;
            const int cy = g.chevron.y + g.chevron.h / 2;
            Point pts[3];
            if (isExpanded(id)) {
                pts[0] = Point(cx - dp(3), cy - dp(2));
                pts[1] = Point(cx + dp(3), cy - dp(2));
                pts[2] = Point(cx, cy + dp(2));
            } else {
                pts[0] = Point(cx - dp(2), cy - dp(3));
                pts[1] = Point(cx + dp(2), cy);
                pts[2] = Point(cx - dp(2), cy + dp(3));
            }
            c.drawPolyline(pts, 3, sel ? th.textPrimary : th.textSecondary, 1);
        }

        if (model_->checkable(id)) {
            const CheckState st = checkState(id);
            if (st == CheckState::Unchecked) {
                c.strokeRoundRect(g.check, dp(2), th.borderStrong);
            } else {
                c.fillRoundRect(g.check, dp(2), th.accent);
                const int cx = g.check.x + g.check.w / 2;
                const int cy = g.check.y + g.check.h / 2;
                if (st == CheckState::Checked) {
                    Point pts[3] = {Point(cx - dp(3), cy),
                                    Point(cx - dp(1), cy + dp(3)),
                                    Point(cx + dp(4), cy - dp(3))};
                    c.drawPolyline(pts, 3, th.textOnAccent, 2);
                } else {
                    c.fillRect(Rect(cx - dp(3), cy - dp(1), dp(7), dp(2)), th.textOnAccent);
                }
            }
        }

        const bool dim = model_->nodeDim(id);
        const IconId ic = model_->nodeIcon(id);
        if (ic != IconId::None) {
            const int ip = dp(kIconLogical);
            const Rect at(g.textX - dp(kIconLogical + 4), g.row.y + (rh - ip) / 2, ip, ip);
            if (const PathRef path = iconGeometry(ic, ip, std::max(1.f, ip / 12.f))) {
                c.fillPath(path, Point(static_cast<float>(at.x), static_cast<float>(at.y)),
                           dim ? th.textDisabled : (sel ? th.textPrimary : th.textSecondary));
            }
        }

        const Color fg = dim ? th.textDisabled : th.textPrimary;
        // 第 0 列（树列）
        if (!g.cells.empty()) {
            const Rect tr(g.textX, g.row.y, std::max(0, g.cells[0].right() - g.textX - dp(kPadRightLogical)), rh);
            c.drawText(tr, std::string(model_->cellText(id, 0)), fg,
                       AlignVCenter | AlignLeft | TextClip | TextEllipsis);
        }
        // 其余列：从各自矩形左内边距开始，对齐由 Model 给
        for (size_t col = 1; col < g.cells.size() && col < static_cast<size_t>(cw.size()); ++col) {
            if (cw[col] <= 0) continue;
            const Rect cell(g.cells[col].x + dp(kCellPadLogical), g.row.y,
                            std::max(0, cw[col] - dp(kCellPadLogical) - dp(kPadRightLogical)), rh);
            const int align = model_->columnAlign(static_cast<int>(col));
            c.drawText(cell, std::string(model_->cellText(id, static_cast<int>(col))), fg,
                       AlignVCenter | (align & (AlignHCenter | AlignRight)) | TextClip | TextEllipsis);
        }

        if (sel && hasFocus()) {
            c.strokeRect(Rect(g.row.x, g.row.y, std::max(0, g.row.w - 1), std::max(0, g.row.h - 1)), th.focusRing);
        }
    }
}

// ------------------------------------------------------------------ 交互

bool TreeView::mousePressEvent(MouseEvent& e) {
    if (ScrollView::mousePressEvent(e)) return true;   // 滚动条优先
    if (e.button() != MouseButton::Left) return false;
    const Point lp = e.pos();
    const int row = rowAtContentY(lp.y + scrollY());
    if (row < 0) return false;
    const int id = rows_[static_cast<size_t>(row)];
    const Rect view(scrollX(), scrollY(), viewport().w, viewport().h);
    const RowGeom g = geomOfRow(row, view);
    const Point cp(lp.x + scrollX(), lp.y + scrollY());
    const int col = columnAtX(cp.x, view);

    if (col > 0) {
        setCurrentId(id);
        cellClicked.emit(id, col);
        e.accept();
        return true;
    }
    if (model_->childCount(id) > 0 && g.chevron.contains(cp)) {
        setExpanded(id, !isExpanded(id));
        e.accept();
        return true;
    }
    if (model_->checkable(id) && g.check.contains(cp)) {
        const bool want = checkState(id) != CheckState::Checked;
        if (usingDefaultModel() && owned_) {
            owned_->setChecked(id, want);
        } else {
            model_->setChecked(id, want);
        }
        setCurrentId(id);
        e.accept();
        return true;
    }
    setCurrentId(id);
    e.accept();
    return true;
}

bool TreeView::mouseDoubleClickEvent(MouseEvent& e) {
    if (e.button() != MouseButton::Left) return false;
    const Point lp = e.pos();
    const int row = rowAtContentY(lp.y + scrollY());
    if (row < 0) return false;
    const int id = rows_[static_cast<size_t>(row)];
    const Rect view(scrollX(), scrollY(), viewport().w, viewport().h);
    const int col = columnAtX(lp.x + scrollX(), view);
    setCurrentId(id);
    if (col > 0) {
        cellDoubleClicked.emit(id, col);
    } else {
        nodeDoubleClicked.emit(id);
        if (model_->childCount(id) > 0) {
            setExpanded(id, !isExpanded(id));
        } else {
            activated.emit(id);
        }
    }
    e.accept();
    return true;
}

bool TreeView::mouseMoveEvent(MouseEvent& e) {
    const bool base = ScrollView::mouseMoveEvent(e);
    const int row = rowAtContentY(e.pos().y + scrollY());
    if (row != hoverRow_) {
        hoverRow_ = row;
        update();
    }
    return base || row >= 0;
}

void TreeView::leaveEvent() {
    ScrollView::leaveEvent();
    if (hoverRow_ != -1) {
        hoverRow_ = -1;
        update();
    }
}

bool TreeView::keyPressEvent(KeyEvent& e) {
    const int n = static_cast<int>(rows_.size());
    if (n == 0) return false;
    const int cc = model_->childCount(current_);
    switch (e.key()) {
    case Key_Down:
        moveCurrent(1);
        e.accept();
        return true;
    case Key_Up:
        moveCurrent(-1);
        e.accept();
        return true;
    case Key_PageDown:
        moveCurrent(std::max(1, viewport().h / std::max(1, rowHeight())));
        e.accept();
        return true;
    case Key_PageUp:
        moveCurrent(-std::max(1, viewport().h / std::max(1, rowHeight())));
        e.accept();
        return true;
    case Key_Home:
        setCurrentId(rows_.front());
        e.accept();
        return true;
    case Key_End:
        setCurrentId(rows_.back());
        e.accept();
        return true;
    case Key_Left:
        if (current_ == 0) break;
        if (cc > 0 && isExpanded(current_)) {
            setExpanded(current_, false);
        } else if (model_->parentOf(current_) != 0) {
            setCurrentId(model_->parentOf(current_));
        }
        e.accept();
        return true;
    case Key_Right:
        if (current_ == 0) break;
        if (cc > 0 && !isExpanded(current_)) {
            setExpanded(current_, true);
        } else if (cc > 0) {
            setCurrentId(model_->childAt(current_, 0));
        }
        e.accept();
        return true;
    case Key_Space:
        if (model_->checkable(current_)) {
            const bool want = checkState(current_) != CheckState::Checked;
            if (usingDefaultModel() && owned_) {
                owned_->setChecked(current_, want);
            } else {
                model_->setChecked(current_, want);
            }
        }
        e.accept();
        return true;
    case Key_Return:
        if (current_ != 0) activated.emit(current_);
        e.accept();
        return true;
    default:
        break;
    }
    return false;
}

}   // namespace nui