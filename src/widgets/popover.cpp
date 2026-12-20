#include "nakedui/widgets/popover.h"

#include "nakedui/core/visual.h"
#include "nakedui/core/window.h"
#include "nakedui/widgets/popup_window.h"

#include <algorithm>

namespace nui {

Popover::Popover(Widget* content, Widget* parent) : Widget(parent), content_(content) {
    if (content_) addChild(content_);
}

Popover::~Popover() = default;

void Popover::setPadding(int logicalPx) {
    padding_ = std::max(0, logicalPx);
    layoutContent();
    update();
}

void Popover::setStyle(const MenuStyle& s) {
    style_ = s;
    hasStyle_ = true;
    styleDirty_ = false;
    update();
}

void Popover::notifyStyleChanged() {
    styleDirty_ = true;
    Widget::notifyStyleChanged();
}

const MenuStyle& Popover::style() const {
    if (styleDirty_) {
        styleDirty_ = false;
        if (!hasStyle_) style_ = resolveMenu(theme());
    }
    return style_;
}

Size Popover::sizeHint() const {
    if (!content_) return Size(0, 0);
    // 内容自己有明确尺寸就听它的；否则问它的 sizeHint（面板/编辑器都实现了）
    const Size inner = content_->hasExplicitSize() ? content_->explicitSize() : content_->sizeHint();
    return Size(inner.w + dp(padding_) * 2, inner.h + dp(padding_) * 2);
}

void Popover::layoutContent() {
    if (!content_) return;
    const int p = dp(padding_);
    const Rect r(p, p, std::max(0, width() - p * 2), std::max(0, height() - p * 2));
    content_->setGeometry(r);
}

void Popover::resizeEvent(const Size& oldSize) {
    Widget::resizeEvent(oldSize);
    layoutContent();
}

void Popover::paint(Canvas& c) {
    const MenuStyle& st = style();
    const Rect r = rect();
    const int radius = std::max(0, st.radius);
    c.fillRoundRect(r, radius, st.background);
    c.strokeRoundRect(Rect::fromLTRB(r.left(), r.top(), r.right() - 1, r.bottom() - 1), radius, st.border,
                      visualStroke(c, st.borderWidth));
}

std::vector<Widget*> Popover::focusables() const {
    std::vector<Widget*> out;
    // 只收自己这棵子树：浮层不挂在窗口的 children_ 里，主链（Tab）根本看不见它
    std::vector<Widget*> stack;
    if (content_) stack.push_back(content_);
    while (!stack.empty()) {
        Widget* w = stack.back();
        stack.pop_back();
        if (!w || !w->isVisible() || !w->isEnabled()) continue;
        if (w->acceptsFocus()) out.push_back(w);
        const std::vector<Widget*>& kids = w->children();
        for (size_t i = kids.size(); i-- > 0;) stack.push_back(kids[i]);
    }
    return out;
}

bool Popover::focusFirstInside() {
    std::vector<Widget*> chain = focusables();
    if (!chain.empty()) {
        chain.front()->setFocus();
        return true;
    }
    setFocus();
    return false;
}

bool Popover::focusNextInside(bool forward) {
    std::vector<Widget*> chain = focusables();
    if (chain.empty()) return false;
    Window* w = window();
    Widget* cur = w ? w->focusWidget() : nullptr;
    int at = -1;
    for (size_t i = 0; i < chain.size(); ++i) {
        if (chain[i] == cur) {
            at = static_cast<int>(i);
            break;
        }
    }
    // 焦点在浮层外面（或丢在容器上）：从第一/最后一项开始
    int next;
    if (at < 0) {
        next = forward ? 0 : static_cast<int>(chain.size()) - 1;
    } else {
        next = at + (forward ? 1 : -1);
        if (next < 0) next = static_cast<int>(chain.size()) - 1;
        if (next >= static_cast<int>(chain.size())) next = 0;
    }
    chain[static_cast<size_t>(next)]->setFocus();
    return true;
}

bool Popover::keyPressEvent(KeyEvent& e) {
    if (e.key() == Key_Tab) {
        if (focusNextInside((e.modifiers() & ShiftModifier) == 0)) {
            e.accept();
            return true;
        }
    }
    // 兜底：焦点不在 LineEdit 上时 Esc 也要能关（Window 一般已经先处理了）
    if (e.key() == Key_Escape) {
        dismiss();
        e.accept();
        return true;
    }
    return Widget::keyPressEvent(e);
}

void Popover::dismiss() {
    if (popupHost_ && popupHost_->guard().alive()) {
        popupHost_->dismiss();
        return;
    }
    if (Window* w = window()) {
        if (w->hasOverlay(this)) {
            w->closeOverlay(this);
            return;
        }
    }
    // 还没挂上窗口（构造完立刻 dismiss）：自己收尾，交给调用方 delete
    overlayClosing();
}

void Popover::overlayClosing() {
    dismissed.emit();
    Window* w = ownerWindow_ ? ownerWindow_ : window();
    if (!w) return;
    if (owner_ && owner_->window() == w) {
        owner_->setFocus();
    } else if (prevFocus_ && prevFocus_->window() == w) {
        prevFocus_->setFocus();
    }
}

Popover* Popover::popup(Widget* anchor, Widget* content, Placement pref) {
    if (!anchor) return nullptr;
    return popupAt(anchor, anchor->windowRect(), content, pref);
}

Popover* Popover::popupAt(Widget* owner, const Rect& anchorRect, Widget* content, Placement pref) {
    if (!owner || !owner->window() || !content) return nullptr;
    Window* w = owner->window();
    if (w->usesTopLevelPopups()) {
        auto* p = new Popover(content, nullptr);
        p->owner_ = owner;
        p->prevFocus_ = w->focusWidget();
        p->ownerWindow_ = w;
        const Point org = w->screenOrigin();
        const Rect anchorGlobal(org.x + anchorRect.x, org.y + anchorRect.y, anchorRect.w, anchorRect.h);
        PopupWindow* host = createTopLevelPanel(w, p, anchorGlobal, pref, 4, 8, 0, true, true);
        if (!host) {
            delete p;
            return nullptr;
        }
        // 跟随触发控件：所在滚动区域滚动时 Popover 一起移动。
        const Rect ownerWr = owner->windowRect();
        const Rect anchorLocal(anchorRect.x - ownerWr.x, anchorRect.y - ownerWr.y, anchorRect.w, anchorRect.h);
        host->followAnchorWidget(owner, anchorLocal, pref, 4, 8, 0);
        p->popupHost_ = host;
        host->dismissed.connect(p->guard(), [p]() { p->overlayClosing(); });
        host->show();
        p->focusFirstInside();
        return p;
    }

    auto* p = new Popover(content, nullptr);
    p->owner_ = owner;
    p->prevFocus_ = w->focusWidget();
    p->ownerWindow_ = w;

    Size want = p->sizeHint();
    // 再大也不许超出客户区（留给边缘至少 8dp）：超了就压小，内容自己按尺寸排
    const int maxW = std::max(p->dp(40), w->width() - p->dp(16));
    const int maxH = std::max(p->dp(40), w->height() - p->dp(16));
    want.w = std::min(want.w, maxW);
    want.h = std::min(want.h, maxH);

    const PlacementResult pr = placeOverlay(anchorRect, want, Size(w->width(), w->height()), pref);
    p->setGeometry(Rect(pr.pos.x, pr.pos.y, want.w, want.h));

    w->addOverlay(p, Window::OverlayPolicy::DismissOnOutsideClick);
    p->focusFirstInside();
    return p;
}

} // namespace nui
