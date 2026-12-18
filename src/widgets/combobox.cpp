#include "nakedui/widgets/combobox.h"
#include "nakedui/core/visual.h"

#include "nakedui/anim/anim.h"
#include "nakedui/core/color_util.h"
#include "nakedui/graphics/font.h"
#include "nakedui/graphics/icon.h"
#include "nakedui/core/placement.h"
#include "nakedui/core/window.h"

#include <algorithm>
#include <functional>
#include <utility>

namespace nui {

// ---------------------------------------------------------------- 下拉列表（浮层）
//
// 刻意不复用 Menu：菜单是"命令列表"，选中即执行、有图标/分隔线/子菜单；
// 下拉框是"值列表"，要显示当前值、要能滚动、选中后按钮上的文字要跟着变。
// 两者共用的只有浮层机制本身（addOverlay + placeOverlay），那部分本来就复用了。
class ComboPopup : public Widget {
public:
    ComboPopup(std::vector<std::string> items, int current, const ComboStyle& style, int rowHeight, int fontPt,
               int maxRows)
        : items_(std::move(items)),
          current_(current),
          style_(style),
          rowH_(rowHeight),
          fontPt_(fontPt),
          maxRows_(maxRows) {
        setCursor(CursorShape::Hand);
        hovered_ = current >= 0 ? current : 0;
        ensureVisible(hovered_);
    }

    // 宽度至少跟按钮一样宽（下拉列表比按钮窄会显得没对齐），高度按可见行算
    Size wantedSize(int minWidth) const {
        FontSpec f;
        f.family = theme().fontFamily;
        f.pointSize = fontPt_;
        int w = 0;
        for (const std::string& it : items_) {
            const Size m = measureTextStandalone(it, f, scaleFactor());
            w = std::max(w, m.w);
        }
        const int rows = visibleRows();
        return Size(std::max(minWidth, w + dp(style_.padX * 2)), dp(style_.popupPadY * 2) + rows * rowH_);
    }

    Size sizeHint() const override { return wantedSize(0); }
    Size minimumSizeHint() const override { return sizeHint(); }
    bool acceptsFocus() const override { return true; }
    bool usesBackdropBlur() const override { return true; }
    int overlayCornerRadius() const override { return dp(style_.radius); }

    void paint(Canvas& c) override {
        const Rect r = rect();
        const int radius = dp(style_.radius);
        c.fillRoundRect(r, radius, style_.popupBg);
        c.save();
        c.clipRoundRect(r, radius);

        FontSpec f;
        f.family = theme().fontFamily;
        f.pointSize = fontPt_;
        c.setFont(f);

        const int padY = dp(style_.popupPadY);
        const int viewH = r.h - padY * 2;
        const int first = offsetY_ / std::max(1, rowH_);
        const int rows = visibleRows() + 1;
        for (int i = first; i < std::min(static_cast<int>(items_.size()), first + rows); ++i) {
            const Rect row(r.x, r.y + padY + i * rowH_ - offsetY_, r.w, rowH_);
            if (row.bottom() < r.y || row.y > r.bottom()) continue;
            // adjusted() 的右/下是“从右/下边往里收”的正数，左右各收 2、上下各收 1 都写正数。
            if (i == hovered_) c.fillRoundRect(row.adjusted(dp(2), dp(1), dp(2), dp(1)), dp(3), style_.itemHover);
            const bool cur = (i == current_);
            const Color fg = cur ? style_.itemTextCurrent : style_.itemText;
            c.drawText(Rect(row.x + dp(style_.padX), row.y, row.w - dp(style_.padX * 2), row.h), items_[size_t(i)],
                       fg, AlignLeft | AlignVCenter);
            if (cur) {
                // 当前项右侧打勾：颜色之外再给一个形状线索（色弱用户也能分辨）
                const PathRef g = iconGeometry(IconId::Check, dp(11), 2.f);
                if (g) c.fillPath(g, Point(row.right() - dp(style_.padX) - dp(11), row.y + (row.h - dp(11)) / 2), fg);
            }
        }

        // 滚动指示：只画两条细线，不做完整滚动条（列表通常只露出几行）
        const int total = static_cast<int>(items_.size()) * rowH_;
        if (total > viewH && viewH > 0) {
            const int barH = std::max(dp(16), viewH * viewH / total);
            const int travel = viewH - barH;
            const int maxOff = std::max(1, total - viewH);
            const int y = r.y + padY + travel * offsetY_ / maxOff;
            c.fillRoundRect(Rect(r.right() - dp(4), y, dp(2), barH), dp(1), style_.itemTextCurrent.withAlpha(120));
        }
        c.restore();

        if (style_.popupBorder.a > 0) {
            c.strokeRoundRect(Rect::fromLTRB(r.left(), r.top(), r.right() - 1, r.bottom() - 1), radius,
                              style_.popupBorder, visualStroke(c, style_.borderWidth));
        }
    }

    bool mouseMoveEvent(MouseEvent& e) override {
        const int i = indexAt(e.pos());
        if (i >= 0 && i != hovered_) {
            hovered_ = i;
            update();
        }
        e.accept();
        return true;
    }

    bool mousePressEvent(MouseEvent& e) override {
        if (e.button() == MouseButton::Left) {
            pressed_ = true;
            e.accept();
            return true;
        }
        return false;
    }

    bool mouseReleaseEvent(MouseEvent& e) override {
        if (!pressed_) return false;
        pressed_ = false;
        const int i = indexAt(e.pos());
        if (i >= 0) {
            if (onPick) onPick(i);
        } else if (onDismiss) {
            onDismiss();
        }
        e.accept();
        return true;
    }

    // 滚轮：一格 120 折三行，别一格一行地挪
    bool wheelEvent(MouseEvent& e) override {
        const int total = static_cast<int>(items_.size()) * rowH_;
        const int viewH = rect().h - dp(style_.popupPadY) * 2;
        if (total <= viewH) return false;
        const int lines = e.wheelDelta() / 120 * 3;
        offsetY_ = std::max(0, std::min(total - viewH, offsetY_ - lines * rowH_));
        update();
        e.accept();
        return true;
    }

    bool keyPressEvent(KeyEvent& e) override {
        const int n = static_cast<int>(items_.size());
        if (n == 0) return false;
        switch (e.key()) {
        case Key_Down:
            hovered_ = std::min(n - 1, hovered_ + 1);
            ensureVisible(hovered_);
            update();
            e.accept();
            return true;
        case Key_Up:
            hovered_ = std::max(0, hovered_ - 1);
            ensureVisible(hovered_);
            update();
            e.accept();
            return true;
        case Key_Home:
            hovered_ = 0;
            ensureVisible(hovered_);
            update();
            e.accept();
            return true;
        case Key_End:
            hovered_ = n - 1;
            ensureVisible(hovered_);
            update();
            e.accept();
            return true;
        case Key_Return:
        case Key_Space:
            if (hovered_ >= 0 && onPick) onPick(hovered_);
            e.accept();
            return true;
        case Key_Escape:
        case Key_Tab:
            if (onDismiss) onDismiss();
            e.accept();
            return true;
        default:
            return false;
        }
    }

    // 窗口关浮层（点外部 / Esc / 切窗口）之前回调：让 ComboBox 复位自己的状态
    void overlayClosing() override {
        if (onClosed) onClosed();
    }

    std::function<void(int)> onPick;
    std::function<void()> onDismiss;
    std::function<void()> onClosed;

private:
    int visibleRows() const {
        const int n = static_cast<int>(items_.size());
        if (n <= 0) return 1;
        return maxRows_ > 0 ? std::min(n, maxRows_) : n;
    }

    int indexAt(const Point& p) const {
        const int padY = dp(style_.popupPadY);
        const int y = p.y - padY + offsetY_;
        if (y < 0) return -1;
        const int i = y / std::max(1, rowH_);
        if (i < 0 || i >= static_cast<int>(items_.size())) return -1;
        return i;
    }

    void ensureVisible(int index) {
        if (index < 0) return;
        const int viewH = rect().h - dp(style_.popupPadY) * 2;
        if (viewH <= 0) return;
        const int top = index * rowH_;
        if (top < offsetY_) offsetY_ = top;
        if (top + rowH_ > offsetY_ + viewH) offsetY_ = top + rowH_ - viewH;
        const int total = static_cast<int>(items_.size()) * rowH_;
        offsetY_ = std::max(0, std::min(std::max(0, total - viewH), offsetY_));
    }

    std::vector<std::string> items_;
    int current_ = -1;
    ComboStyle style_;
    int rowH_ = 26;
    int fontPt_ = 10;
    int maxRows_ = 0;
    int hovered_ = 0;
    int offsetY_ = 0;
    bool pressed_ = false;
};

// ---------------------------------------------------------------- ComboBox

ComboBox::ComboBox(Widget* parent) : Widget(parent) { setCursor(CursorShape::Hand); }

ComboBox::~ComboBox() {
    // 浮层自己持有 items 的拷贝，不反向引用 ComboBox；但还开着的话要关掉，
    // 否则孤儿浮层会留在窗口里
    popup_ = nullptr;
}

void ComboBox::addItem(const std::string& text) {
    items_.push_back(text);
    if (current_ < 0) current_ = 0;
    updateGeometry();
    update();
}

void ComboBox::setItems(std::vector<std::string> items) {
    items_ = std::move(items);
    if (current_ >= static_cast<int>(items_.size())) current_ = items_.empty() ? -1 : static_cast<int>(items_.size()) - 1;
    updateGeometry();
    update();
}

void ComboBox::setCurrentIndex(int index) {
    const int n = static_cast<int>(items_.size());
    const int i = (index < 0 || index >= n) ? (n > 0 ? (index < 0 ? -1 : n - 1) : -1) : index;
    if (current_ == i) return;
    current_ = i;
    update();
}

std::string ComboBox::currentText() const {
    if (current_ >= 0 && current_ < static_cast<int>(items_.size())) return items_[size_t(current_)];
    return std::string();
}

void ComboBox::setPlaceholder(const std::string& text) {
    placeholder_ = text;
    update();
}

void ComboBox::applyIndex(int index, bool fromUser) {
    if (index < 0 || index >= static_cast<int>(items_.size())) return;
    if (current_ == index) {
        if (fromUser) activated.emit();
        return;
    }
    current_ = index;
    update();
    if (fromUser) {
        currentIndexChanged.emit(current_);
        activated.emit();
    }
}

void ComboBox::setStyle(const ComboStyle& s) {
    style_ = s;
    hasStyle_ = true;
    styleDirty_ = false;
    update();
}

void ComboBox::clearStyle() {
    if (!hasStyle_) return;
    hasStyle_ = false;
    styleDirty_ = true;
    update();
}

void ComboBox::notifyStyleChanged() {
    styleDirty_ = true;
    Widget::notifyStyleChanged();
}

const ComboStyle& ComboBox::style() const {
    ensureStyle();
    return style_;
}

void ComboBox::ensureStyle() const {
    if (!styleDirty_) return;
    styleDirty_ = false;
    if (!hasStyle_) style_ = resolveCombo(theme());
}

Size ComboBox::sizeHint() const {
    const ComboStyle& s = style();
    FontSpec f;
    f.family = theme().fontFamily;
    f.pointSize = fontSize_ > 0 ? fontSize_ : s.fontPt;
    const float sc = scaleFactor();
    int w = 0;
    for (const std::string& it : items_) w = std::max(w, measureTextStandalone(it, f, sc).w);
    if (w == 0) w = measureTextStandalone(placeholder_.empty() ? "请选择" : placeholder_, f, sc).w;
    return Size(w + dp(s.padX * 2 + s.arrowArea), dp(theme().controlHeight));
}

Size ComboBox::minimumSizeHint() const {
    const ComboStyle& s = style();
    return Size(dp(s.padX * 2 + s.arrowArea + 40), dp(theme().controlHeight));
}

void ComboBox::paint(Canvas& c) {
    VisualState st;
    st.enabled = isEnabled();
    st.hovered = hovered_;
    st.focused = hasFocus();
    st.hover01 = hover01_;
    const bool hasValue = current_ >= 0 && current_ < static_cast<int>(items_.size());
    const std::string& label = hasValue ? items_[size_t(current_)] : placeholder_;
    paintComboVisual(c, rect(), theme(), style(), st, label, hasValue, popup_ != nullptr, fontSize_);
}

bool ComboBox::mousePressEvent(MouseEvent& e) {
    if (!isEnabled()) return false;
    if (e.button() != MouseButton::Left) return false;
    if (!rect().contains(e.pos())) return false;
    e.accept();
    return true;
}

bool ComboBox::mouseReleaseEvent(MouseEvent& e) {
    if (!isEnabled()) return false;
    if (!rect().contains(e.pos())) return false;
    // 刚被这次点击自己的 dismiss 关掉了：保持关闭，别在 release 里又开回来
    if (std::chrono::steady_clock::now() - lastDismiss_ < std::chrono::milliseconds(250)) {
        e.accept();
        return true;
    }
    if (popup_) {
        closePopup();
    } else {
        openPopup();
    }
    e.accept();
    return true;
}

bool ComboBox::keyPressEvent(KeyEvent& e) {
    if (!isEnabled()) return false;
    const int n = static_cast<int>(items_.size());
    switch (e.key()) {
    case Key_Down:
        if (!popup_ && n > 0) {
            applyIndex(std::min(n - 1, current_ + 1), true);
            e.accept();
            return true;
        }
        return false;
    case Key_Up:
        if (!popup_ && n > 0) {
            applyIndex(std::max(0, current_ - 1), true);
            e.accept();
            return true;
        }
        return false;
    case Key_Return:
    case Key_Space:
        if (popup_)
            closePopup();
        else
            openPopup();
        e.accept();
        return true;
    case Key_Escape:
        if (popup_) {
            closePopup();
            e.accept();
            return true;
        }
        return false;
    default:
        return false;
    }
}

void ComboBox::enterEvent() {
    hovered_ = true;
    if (hover01_ != 1.f) {
        const ComboStyle& s = style();
        anim::tween(&hover01_, hover01_, 1.f, s.hover.ms, s.hover.ease)->attach(this)->start();
    }
    update();
}

void ComboBox::leaveEvent() {
    hovered_ = false;
    if (hover01_ != 0.f) {
        const ComboStyle& s = style();
        anim::tween(&hover01_, hover01_, 0.f, s.hover.ms, s.hover.ease)->attach(this)->start();
    }
    update();
}

void ComboBox::openPopup() {
    if (popup_ || items_.empty()) return;
    Window* w = window();
    if (!w) return;

    const ComboStyle& s = style();
    auto* p = new ComboPopup(items_, current_, s, dp(s.rowHeight), fontSize_ > 0 ? fontSize_ : s.fontPt, maxVisible_);
    popup_ = p;
    p->onPick = [this](int i) {
        applyIndex(i, true);
        closePopup();
    };
    p->onDismiss = [this]() { closePopup(); };
    p->onClosed = [this]() {
        // 点外部 / Esc 由窗口关掉浮层，这里只负责复位指针与焦点
        if (popup_) {
            // 走到这里说明是「外部点击 / Esc」把浮层关掉的：记时间戳，
            // 让同一次点击在 release 阶段不要再把浮层重新打开（否则会闪一下）
            popup_ = nullptr;
            lastDismiss_ = std::chrono::steady_clock::now();
            if (Window* win = window()) {
            setFocusVisible(false);   // 鼠标点开的下拉，不要焦点环
            win->setFocusWidget(this);
        }
            update();
        }
    };

    const Size want = p->wantedSize(width());
    const PlacementResult pr =
        placeOverlay(windowRect(), want, Size(w->width(), w->height()), Placement::Below, dp(4));
    p->setGeometry(Rect(pr.pos.x, pr.pos.y, want.w, want.h));
    w->addOverlay(p, Window::OverlayPolicy::DismissOnOutsideClick);
    update();
}

void ComboBox::closePopup() {
    if (!popup_) return;
    ComboPopup* p = popup_;
    popup_ = nullptr;
    if (Window* w = window()) w->closeOverlay(p);
    update();
}

} // namespace nui