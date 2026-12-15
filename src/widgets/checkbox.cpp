#include "nakedui/widgets/checkbox.h"
#include "nakedui/core/visual.h"

#include "nakedui/anim/anim.h"
#include "nakedui/core/color_util.h"
#include "nakedui/graphics/icon.h"

#include <algorithm>

namespace nui {

CheckBox::CheckBox(const std::string& text, Widget* parent) : Widget(parent), text_(text) {
    setCursor(CursorShape::Hand);
}

void CheckBox::setText(const std::string& text) {
    if (text_ == text) return;
    text_ = text;
    updateGeometry();
    update();
}

void CheckBox::setChecked(bool on) {
    if (checked_ == on) return;
    checked_ = on;
    if (on) indeterminate_ = false;
    animateCheckTo(on ? 1.f : 0.f);
    check01_ = on ? 1.f : 0.f;  // 程序设置不播动画（回填数据时不该有一串动画在跑）
    update();
}

void CheckBox::setTristate(bool on) {
    if (tristate_ == on) return;
    tristate_ = on;
    if (!on) indeterminate_ = false;
    update();
}

void CheckBox::setIndeterminate(bool on) {
    if (!tristate_ || indeterminate_ == on) return;
    indeterminate_ = on;
    if (on) {
        checked_ = false;
        check01_ = 1.f;  // 半选也要能看到一个"记号"
    }
    update();
}

void CheckBox::toggle() {
    if (!isEnabled()) return;
    activate();
}

void CheckBox::activate() {
    if (tristate_) {
        // 三态循环：空 → 勾 → 半选 → 空
        if (!checked_ && !indeterminate_) {
            checked_ = true;
            animateCheckTo(1.f);
        } else if (checked_) {
            checked_ = false;
            indeterminate_ = true;
        } else {
            indeterminate_ = false;
            check01_ = 0.f;
        }
    } else {
        checked_ = !checked_;
        animateCheckTo(checked_ ? 1.f : 0.f);
    }
    update();
    // 顺序照 QAbstractButton：状态已落定 → clicked → toggled
    clicked.emit();
    toggled.emit(checked_);
}

void CheckBox::setStyle(const CheckStyle& s) {
    style_ = s;
    hasStyle_ = true;
    styleDirty_ = false;
    update();
}

void CheckBox::clearStyle() {
    if (!hasStyle_) return;
    hasStyle_ = false;
    styleDirty_ = true;
    update();
}

void CheckBox::notifyStyleChanged() {
    styleDirty_ = true;
    Widget::notifyStyleChanged();
}

const CheckStyle& CheckBox::style() const {
    ensureStyle();
    return style_;
}

void CheckBox::ensureStyle() const {
    if (!styleDirty_) return;
    styleDirty_ = false;
    if (!hasStyle_) style_ = resolveCheck(theme());
}

void CheckBox::animateHoverTo(float target) {
    if (hover01_ == target) return;
    const CheckStyle& s = style();
    anim::tween(&hover01_, hover01_, target, s.hover.ms, s.hover.ease)->attach(this)->start();
}

void CheckBox::animateCheckTo(float target) {
    if (check01_ == target) return;
    const CheckStyle& s = style();
    anim::tween(&check01_, check01_, target, s.check.ms, s.check.ease)->attach(this)->start();
}

Rect CheckBox::boxRect() const {
    const CheckStyle& s = style();
    const int side = dp(s.boxSize);
    const Rect r = rect();
    return Rect(r.x, r.y + (r.h - side) / 2, side, side);
}

Size CheckBox::sizeHint() const {
    const CheckStyle& s = style();
    FontSpec f;
    f.family = theme().fontFamily;
    f.pointSize = fontSize_ > 0 ? fontSize_ : s.fontPt;
    const float sc = scaleFactor();
    const Size m = measureTextStandalone(text_, f, sc);
    const int w = dp(s.boxSize) + dp(s.gap) + m.w;
    const int textH = m.h + dp(4);
    return Size(w, std::max(dp(s.boxSize) + dp(6), std::max(textH, dp(theme().controlHeightSmall))));
}

Size CheckBox::minimumSizeHint() const {
    const CheckStyle& s = style();
    return Size(dp(s.boxSize) + dp(s.gap) + dp(24), dp(s.boxSize) + dp(6));
}

void CheckBox::paint(Canvas& c) {
    const CheckStyle& s = style();
    const bool en = isEnabled();
    const Rect box = boxRect();

    VisualState st;
    st.enabled = en;
    st.hovered = hover01_ > 0.001f;
    st.hover01 = hover01_;

    // 文字区的 x 由控件布局决定（盒子右边 + gap），外观函数只负责画
    const int textX = box.right() + dp(s.gap);
    const Rect labelRect(textX, rect().y, std::max(0, rect().right() - textX), rect().h);

    paintCheckVisual(c, box, theme(), s, st, check01_, indeterminate_, shape(), text_, labelRect,
                     fontSize_);
}

bool CheckBox::mousePressEvent(MouseEvent& e) {
    if (!isEnabled()) return false;
    if (e.button() != MouseButton::Left) return false;
    if (!rect().contains(e.pos())) return false;
    pressed_ = true;
    update();
    e.accept();
    return true;
}

bool CheckBox::mouseReleaseEvent(MouseEvent& e) {
    if (!pressed_) return false;
    pressed_ = false;
    update();
    if (isEnabled() && rect().contains(e.pos())) toggle();
    e.accept();
    return true;
}

bool CheckBox::mouseMoveEvent(MouseEvent& e) {
    if (!pressed_) return false;
    const bool inside = rect().contains(e.pos());
    if (inside != hovered_) {
        hovered_ = inside;
        animateHoverTo(inside ? 1.f : 0.f);
        update();
    }
    e.accept();
    return true;
}

bool CheckBox::keyPressEvent(KeyEvent& e) {
    if (!isEnabled()) return false;
    if (e.key() == Key_Space) {
        toggle();
        e.accept();
        return true;
    }
    return false;
}

void CheckBox::enterEvent() {
    hovered_ = true;
    animateHoverTo(1.f);
    update();
}

void CheckBox::leaveEvent() {
    hovered_ = false;
    animateHoverTo(0.f);
    update();
}

// ---------------------------------------------------------------- 单选框

RadioButton::RadioButton(const std::string& text, Widget* parent) : CheckBox(text, parent) {}

void RadioButton::activate() {
    // 单选框在点击时不能被"取消"：再点一次仍然是选中的
    checked_ = true;
    indeterminate_ = false;
    animateCheckTo(1.f);

    // 同父互斥：兄弟里其他 RadioButton 全部置空（不递归进子容器，
    // 子容器里的单选框属于另一组——这正是 Qt 的分组规则）
    if (Widget* p = parent()) {
        for (Widget* sib : p->children()) {
            if (sib == this) continue;
            if (auto* other = dynamic_cast<RadioButton*>(sib)) {
                if (other->isChecked()) other->setChecked(false);
            }
        }
    }
    update();
    toggled.emit(true);
}

} // namespace nui