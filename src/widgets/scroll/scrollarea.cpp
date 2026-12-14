#include "nakedui/widgets/scrollarea.h"


#include "nakedui/core/layout.h"

#include <algorithm>

namespace nui {

ScrollArea::ScrollArea(Widget* parent) : ScrollView(parent) {}

void ScrollArea::setContent(Widget* content) {
    if (content_ == content) return;
    if (content_) {
        releaseChild(content_);  // 释放所有权，调用方自己决定还要不要
        content_ = nullptr;
    }
    content_ = content;
    if (content_) {
        content_->setParent(this);  // 进 children_：所有权 + 析构级联 + childAt 链
        content_->setGeometry(Rect(0, 0, std::max(1, viewport().w), std::max(1, viewport().h)));
    }
    updateContentGeometry();
    setScrollOffset(0, 0);
    update();
}

void ScrollArea::updateContentGeometry() {
    if (!content_) return;
    // 走两趟：内容一旦变高，竖条就占位，视口变窄，内容宽度得跟着按新视口再算一遍。
    // 只算一趟就会出现"内容比视口宽 12px"的假横向可滚（条子宽度白算进内容里）。
    for (int pass = 0; pass < 3; ++pass) {
        const Rect vp = viewport();
        const Size hint = content_->sizeHint();
        const Size min = content_->minimumSize();
        const int w = std::max(vp.w, std::max(hint.w, min.w));
        const int h = std::max(vp.h, std::max(hint.h, min.h));
        const Rect want(0, 0, w, h);
        if (content_->geometry() == want) break;   // 条子占位已收敛
        content_->setGeometry(want);
    }
}

Size ScrollArea::contentSize() const {
    if (!content_) return Size();
    return Size(content_->width(), content_->height());
}

int ScrollArea::totalChildren() const { return content_ ? static_cast<int>(content_->children().size()) : 0; }

void ScrollArea::ensureVisible(Widget* w) { ScrollView::ensureVisible(contentRectOf(w)); }

Rect ScrollArea::contentRectOf(const Widget* w) const {
    if (!content_ || !w) return Rect();
    Rect r(0, 0, w->width(), w->height());
    for (const Widget* it = w; it && it != content_; it = it->parent()) {
        r.x += it->geometry().x;
        r.y += it->geometry().y;
    }
    return r;
}

// ------------------------------------------------------------------ 绘制

void ScrollArea::paintContent(Canvas& c, const Rect& view) {
    paintedChildren_ = 0;
    if (!content_ || !content_->isVisible()) return;
    // 统计：内容里真正落进视口的顶层子控件（滚动视图"省了多少"的直观证据）
    int painted = 0;
    for (Widget* ch : content_->children()) {
        if (ch->isVisible() && !ch->geometry().intersected(view).isEmpty()) ++painted;
    }
    paintedChildren_ = painted;
    // 内容在内容坐标系里固定在 (0,0)，位移完全由 canvas 的平移给出
    paintChildrenInView(c, view, nullptr);
}

Widget* ScrollArea::hitTestContent(const Point& contentPos) const {
    if (!content_ || !content_->isVisible()) return nullptr;
    if (!content_->geometry().contains(contentPos)) return nullptr;
    if (Widget* deep = content_->childAt(contentPos)) return deep;
    return content_;
}

void ScrollArea::onViewportResized() { updateContentGeometry(); }

} // namespace nui