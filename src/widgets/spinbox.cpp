#include "nakedui/widgets/spinbox.h"

#include "nakedui/core/application.h"
#include "nakedui/graphics/font.h"
#include "nakedui/core/visual.h"
#include "nakedui/widgets/lineedit.h"

#include <algorithm>
#include <cctype>
#include <cstdlib>
#include <functional>
#include <vector>

namespace nui {

namespace {

// 内部编辑框：只为一件事存在 —— 把 Up/Down/PageUp/PageDown 抢在 LineEdit 前面。
// LineEdit 自己不管这几个键，但焦点在它身上，按键是先给它、不会冒泡到父控件的，
// 所以必须在它这一层截住再交给 SpinBox。
class SpinField : public LineEdit {
public:
    explicit SpinField(Widget* parent) : LineEdit(parent) {}
    std::function<bool(KeyEvent&)> specialKey;
    std::function<void()> blurHook;  // 失焦 = 提交（Qt 里点走就等于确认）
    std::function<void()> clickHook; // 点进来后重定选区（数字段，不带前缀后缀）
    bool keyPressEvent(KeyEvent& e) override {
        if (specialKey && specialKey(e)) return true;
        return LineEdit::keyPressEvent(e);
    }
    bool mousePressEvent(MouseEvent& e) override {
        if (!LineEdit::mousePressEvent(e)) return false;
        // 先让基类按落点摆光标、抢焦点，再把选区改成"只有数字那段"：
        // 光标落在后缀里打字会变成 "120 mm9" 这种非法串，提交时只能整串退回，
        // 手感就是"点了打字没反应"。点一下 = 选中数值，直接敲就替换。
        if (clickHook) clickHook();
        return true;
    }
    void focusOutEvent() override {
        LineEdit::focusOutEvent();
        // 焦点环画在 SpinBox 上（边框由它画），但焦点变化只通知这个编辑框：
        // 不显式叫父控件重画，就会出现"点进来没有焦点框、鼠标离开才补上一圈"。
        if (Widget* p = parent()) p->update();
        if (blurHook) blurHook();
    }
    void focusInEvent() override {
        LineEdit::focusInEvent();
        if (Widget* p = parent()) p->update();
        if (clickHook) clickHook();  // Tab 进来也选中数值，直接敲就替换（QSpinBox 同款）
    }
};

std::string trim(const std::string& s) {
    size_t b = 0;
    size_t e = s.size();
    while (b < e && std::isspace(static_cast<unsigned char>(s[b]))) ++b;
    while (e > b && std::isspace(static_cast<unsigned char>(s[e - 1]))) --e;
    return s.substr(b, e - b);
}

}  // namespace

SpinBox::SpinBox(Widget* parent) : Widget(parent) {
    auto* f = new SpinField(this);
    edit_ = f;
    f->setInnerPadding(2);
    f->setCornerRadius(0);
    f->specialKey = [this](KeyEvent& e) -> bool {
        if (!isEnabled()) return false;
        switch (e.key()) {
        case Key_Up:
            stepBy(1);
            e.accept();
            return true;
        case Key_Down:
            stepBy(-1);
            e.accept();
            return true;
        case Key_PageUp:
            applyValue(value_ + pageStep_, true);
            refreshText();
            e.accept();
            return true;
        case Key_PageDown:
            applyValue(value_ - pageStep_, true);
            refreshText();
            e.accept();
            return true;
        default:
            return false;
        }
    };
    f->textChanged.connect([this](const std::string&) {
        if (syncing_ || !tracking_) return;
        static int dummy = 0;
        if (parseText(edit_->text(), dummy) && dummy >= min_ && dummy <= max_ && dummy != value_) {
            applyValue(dummy, true);  // 实时跟踪：不回写文本，别打断正在打的字
        }
    });
    f->returnPressed.connect([this]() {
        commitFromText();
        editingFinished.emit();
    });
    f->blurHook = [this]() {
        commitFromText();
        editingFinished.emit();
    };
    f->clickHook = [this]() {
        const std::string digits = std::to_string(value_);
        const size_t n0 = prefix_.size();
        edit_->selectRange(n0, n0 + digits.size());
    };
    applyFieldStyle();
    refreshText();
    placeField();
}

void SpinBox::applyFieldStyle() {
    if (!edit_) return;
    const Theme& t = theme();
    LineEditStyle ls;
    ls.bg = Color(0, 0, 0, 0);           // 边框和底色由 SpinBox 画，编辑框只是"透明的文字层"
    ls.border = Color(0, 0, 0, 0);
    ls.borderFocus = Color(0, 0, 0, 0);
    ls.text = t.textPrimary;
    ls.placeholder = t.textDisabled;
    ls.selection = t.selection;
    ls.caret = t.textPrimary;
    ls.radius = 0;
    ls.padX = 6;
    ls.padY = 0;
    ls.fontPt = fontSize_ > 0 ? fontSize_ : theme().fontNormal;
    edit_->setStyle(ls);
}

void SpinBox::notifyStyleChanged() {
    applyFieldStyle();
    Widget::notifyStyleChanged();
}

SpinBox::~SpinBox() {
    stopRepeat();
}

// ------------------------------------------------------------------ 值与文本

std::string SpinBox::formatValue(int v) const { return prefix_ + std::to_string(v) + suffix_; }

std::string SpinBox::text() const { return formatValue(value_); }

bool SpinBox::parseText(const std::string& raw, int& out) const {
    std::string s = trim(raw);
    if (!prefix_.empty()) {
        if (s.rfind(prefix_, 0) != 0) return false;
        s = trim(s.substr(prefix_.size()));
    }
    if (!suffix_.empty()) {
        if (s.size() < suffix_.size() || s.compare(s.size() - suffix_.size(), suffix_.size(), suffix_) != 0)
            return false;
        s = trim(s.substr(0, s.size() - suffix_.size()));
    }
    if (s.empty()) return false;
    // 只接受十进制整数（允许前导 + / -）。手打 "3abc" 不算数，整串必须吃完
    size_t i = 0;
    bool neg = false;
    if (s[0] == '+' || s[0] == '-') {
        neg = s[0] == '-';
        i = 1;
    }
    if (i >= s.size()) return false;
    long long acc = 0;
    for (; i < s.size(); ++i) {
        if (s[i] < '0' || s[i] > '9') return false;
        acc = acc * 10 + (s[i] - '0');
        if (acc > 2000000000LL) acc = 2000000000LL;  // 别溢出，反正会被夹
    }
    out = static_cast<int>(neg ? -acc : acc);
    return true;
}

void SpinBox::refreshText() {
    if (!edit_) return;
    const std::string want = formatValue(value_);
    if (edit_->text() == want) return;
    syncing_ = true;
    edit_->setText(want);
    syncing_ = false;
    edit_->setCaret(want.size());
}

void SpinBox::commitFromText() {
    int v = 0;
    if (!parseText(edit_->text(), v)) {
        refreshText();  // 解析不出来：退回上一个有效值
        return;
    }
    applyValue(v, true);
    refreshText();  // 规范化（去掉前导零、补前缀后缀、夹到范围）
}

void SpinBox::setRange(int minimum, int maximum) {
    if (minimum > maximum) std::swap(minimum, maximum);
    if (min_ == minimum && max_ == maximum) return;
    min_ = minimum;
    max_ = maximum;
    const int before = value_;
    value_ = std::clamp(value_, min_, max_);
    refreshText();
    if (value_ != before) valueChanged.emit(value_);
}

void SpinBox::applyValue(int v, bool fromUser) {
    (void)fromUser;  // 两者都发信号：QSpinBox 的 valueChanged 对程序设值同样发
    int target = v;
    if (wrapping_ && max_ > min_) {
        const int span = max_ - min_ + 1;
        target = min_ + ((target - min_) % span + span) % span;
    } else {
        target = std::clamp(v, min_, max_);
    }
    if (target == value_) return;
    value_ = target;
    valueChanged.emit(value_);
}

void SpinBox::setValue(int v) {
    applyValue(v, false);
    refreshText();
}

void SpinBox::stepBy(int steps) {
    if (!isEnabled() || steps == 0) return;
    // 用 long long 算，免得 singleStep 很大时溢出
    const long long delta = static_cast<long long>(steps) * singleStep_;
    long long target = static_cast<long long>(value_) + delta;
    if (!wrapping_) {
        target = std::clamp<long long>(target, min_, max_);
    }
    applyValue(static_cast<int>(target), true);
    refreshText();
}

void SpinBox::setSingleStep(int s) {
    singleStep_ = s != 0 ? s : 1;
}

void SpinBox::setPageStep(int s) {
    pageStep_ = s != 0 ? s : singleStep_ * 10;
}

void SpinBox::setPrefix(const std::string& s) {
    prefix_ = s;
    refreshText();
    updateGeometry();
    update();
}

void SpinBox::setSuffix(const std::string& s) {
    suffix_ = s;
    refreshText();
    updateGeometry();
    update();
}

void SpinBox::setReadOnly(bool on) {
    readOnly_ = on;
    if (edit_) edit_->setReadOnly(on);
    update();
}

void SpinBox::setButtonSymbols(ButtonSymbols s) {
    if (symbols_ == s) return;
    symbols_ = s;
    placeField();
    updateGeometry();
    update();
}

void SpinBox::setFontSize(int pointSize) {
    fontSize_ = pointSize;
    updateGeometry();
    update();
}

// ------------------------------------------------------------------ 几何

Rect SpinBox::buttonColumnRect() const {
    if (symbols_ == ButtonSymbols::NoButtons) return Rect();
    const SpinBoxStyle& s = style();
    const int w = dp(s.arrowColW);
    const int pad = dp(s.arrowColPad);
    return Rect(width() - w - pad, pad, w, std::max(0, height() - pad * 2));
}

Rect SpinBox::fieldRect() const {
    const Rect col = buttonColumnRect();
    const SpinBoxStyle& s = style();
    const int pad = dp(s.arrowColPad);
    const int right = col.isEmpty() ? width() - pad : col.x - dp(1);
    return Rect(pad, pad, std::max(0, right - pad), std::max(0, height() - pad * 2));
}

Rect SpinBox::upButtonRect() const {
    const Rect col = buttonColumnRect();
    if (col.isEmpty()) return Rect();
    return Rect(col.x, col.y, col.w, col.h / 2);
}

Rect SpinBox::downButtonRect() const {
    const Rect col = buttonColumnRect();
    if (col.isEmpty()) return Rect();
    return Rect(col.x, col.y + col.h / 2, col.w, col.h - col.h / 2);
}

void SpinBox::placeField() {
    if (edit_) edit_->setGeometry(fieldRect());
}

void SpinBox::resizeEvent(const Size& oldSize) {
    Widget::resizeEvent(oldSize);
    placeField();
}

// ------------------------------------------------------------------ 命中与交互

int SpinBox::buttonAt(const Point& p) const {
    if (symbols_ == ButtonSymbols::NoButtons) return 0;
    if (upButtonRect().contains(p)) return 1;
    if (downButtonRect().contains(p)) return 2;
    return 0;
}

bool SpinBox::mousePressEvent(MouseEvent& e) {
    if (!isEnabled() || e.button() != MouseButton::Left) return false;
    const int b = buttonAt(e.pos());
    if (b == 0) return false;
    e.accept();
    pressedBtn_ = b;
    pressButton(b);
    // 按住连发：先等 400ms（避免手抖多跳），之后 60ms 一拍；accelerated 时每拍加速
    repeatTicks_ = 0;
    stopRepeat();
    repeatTimer_ = Application::instance().startTimer(400, [this]() {
        repeatTimer_ = Application::instance().startTimer(60, [this]() {
            if (pressedBtn_ == 0) {
                stopRepeat();
                return;
            }
            ++repeatTicks_;
            int steps = 1;
            if (accelerated_ && repeatTicks_ > 8) steps = std::min(10, 1 + (repeatTicks_ - 8) / 4);
            stepBy(pressedBtn_ == 1 ? steps : -steps);
        });
        if (pressedBtn_ != 0) pressButton(pressedBtn_);
    });
    update();
    return true;
}

void SpinBox::pressButton(int which) {
    if (which == 1) {
        stepBy(1);
    } else if (which == 2) {
        stepBy(-1);
    }
}

bool SpinBox::mouseReleaseEvent(MouseEvent& e) {
    if (pressedBtn_ == 0) return false;
    e.accept();
    pressedBtn_ = 0;
    stopRepeat();
    update();
    return true;
}

bool SpinBox::mouseMoveEvent(MouseEvent& e) {
    const int b = buttonAt(e.pos());
    if (b != hoverBtn_) {
        hoverBtn_ = b;
        setCursor(b != 0 ? CursorShape::Hand : CursorShape::Arrow);
        update();
    }
    return false;
}

void SpinBox::leaveEvent() {
    if (hoverBtn_ != 0) {
        hoverBtn_ = 0;
        setCursor(CursorShape::Arrow);
        update();
    }
}

bool SpinBox::wheelEvent(MouseEvent& e) {
    if (!isEnabled()) return false;
    const int notches = e.wheelDelta() / 120;
    if (notches == 0) return false;
    stepBy(notches);
    e.accept();
    return true;
}

void SpinBox::stopRepeat() {
    if (repeatTimer_ != 0) {
        Application::instance().stopTimer(repeatTimer_);
        repeatTimer_ = 0;
    }
}

// ------------------------------------------------------------------ 绘制

Size SpinBox::sizeHint() const {
    const Theme& t = theme();
    const SpinBoxStyle& s = style();
    const int pt = fontSize_ > 0 ? fontSize_ : t.fontNormal;
    FontSpec f;
    f.family = t.fontFamily;
    f.pointSize = pt;
    const float sc = scaleFactor();
    const std::string widest = formatValue(std::max(std::abs(min_), std::abs(max_)));
    int tw = measureTextStandalone(widest, f, sc).w;
    tw = std::max(tw, measureTextStandalone(formatValue(value_), f, sc).w);
    const int extra = symbols_ == ButtonSymbols::NoButtons ? 0 : dp(s.arrowColW + s.arrowColPad);
    const Size want(tw + dp(20) + extra, dp(s.heightLog > 0 ? s.heightLog : t.controlHeight));
    const Size min = minimumSizeHint();
    return Size(std::max(want.w, min.w), std::max(want.h, min.h));
}

Size SpinBox::minimumSizeHint() const {
    const SpinBoxStyle& s = style();
    const int extra = symbols_ == ButtonSymbols::NoButtons ? 0 : dp(s.arrowColW);
    const int h = s.heightLog > 0 ? s.heightLog : theme().controlHeight;
    return Size(dp(s.minWidth) + extra, dp(h));
}

void SpinBox::setStyle(const SpinBoxStyle& s) {
    style_ = s;
    hasStyle_ = true;
    updateGeometry();
    update();
}

void SpinBox::clearStyle() {
    hasStyle_ = false;
    updateGeometry();
    update();
}

const SpinBoxStyle& SpinBox::style() const {
    if (hasStyle_) return style_;
    cached_ = resolveSpinBox(theme());
    return cached_;
}

void SpinBox::paint(Canvas& c) {
    const Theme& t = theme();
    const SpinBoxStyle& s = style();
    const Rect r = rect();
    const int radius = dp(s.radiusLog >= 0 ? s.radiusLog : t.radiusSmall);
    const bool focused = edit_ && edit_->hasFocus();
    const bool on = isEnabled();

    if (s.shape) {
        VisualState vs;
        vs.enabled = on;
        vs.focused = focused;
        s.shape.call(c, r, vs);
    } else {
        c.fillRoundRect(r, radius, on ? s.bg : s.bgDisabled);
        c.strokeRoundRect(Rect::fromLTRB(r.left(), r.top(), r.right() - 1, r.bottom() - 1), radius,
                          focused && on ? s.borderFocus : s.border, visualStroke(c, t.borderWidth));
    }

    const Rect col = buttonColumnRect();
    if (!col.isEmpty()) {
        // 分隔线 + 上下两个箭头格
        c.drawLine(Point(col.x, col.y), Point(col.x, col.y + col.h), s.separator, visualStroke(c, 1));
        const Color arrow = on ? s.arrow : s.arrowDisabled;
        const Color arrowHot = on ? s.arrowHover : s.arrowDisabled;
        const int cx = col.x + col.w / 2;
        const Rect up = upButtonRect();
        const Rect dn = downButtonRect();
        if (pressedBtn_ == 1) {
            c.fillRect(up, s.buttonPressed);
        } else if (hoverBtn_ == 1 && on) {
            c.fillRect(up, s.buttonHover);
        }
        if (pressedBtn_ == 2) {
            c.fillRect(dn, s.buttonPressed);
        } else if (hoverBtn_ == 2 && on) {
            c.fillRect(dn, s.buttonHover);
        }
        const int hw = dp(s.arrowW);
        const int hh = dp(s.arrowH);
        if (symbols_ == ButtonSymbols::UpDownArrows) {
            const int uy = up.y + up.h / 2;
            const Point upPts[3] = {Point(cx - hw, uy + hh / 2), Point(cx, uy - hh), Point(cx + hw, uy + hh / 2)};
            c.drawPolyline(upPts, 3, hoverBtn_ == 1 ? arrowHot : arrow, visualStroke(c, 1));
            const int dy = dn.y + dn.h / 2;
            const Point dnPts[3] = {Point(cx - hw, dy - hh / 2), Point(cx, dy + hh), Point(cx + hw, dy - hh / 2)};
            c.drawPolyline(dnPts, 3, hoverBtn_ == 2 ? arrowHot : arrow, visualStroke(c, 1));
        } else if (symbols_ == ButtonSymbols::PlusMinus) {
            const int uy = up.y + up.h / 2;
            const int dy = dn.y + dn.h / 2;
            c.drawLine(Point(cx - hw, uy), Point(cx + hw, uy), hoverBtn_ == 1 ? arrowHot : arrow,
                       visualStroke(c, 1));
            c.drawLine(Point(cx, uy - hh), Point(cx, uy + hh), hoverBtn_ == 1 ? arrowHot : arrow,
                       visualStroke(c, 1));
            c.drawLine(Point(cx - hw, dy), Point(cx + hw, dy), hoverBtn_ == 2 ? arrowHot : arrow,
                       visualStroke(c, 1));
        }
    }

    if (s.decor) {
        VisualState vs;
        vs.enabled = on;
        vs.focused = focused;
        s.decor.call(c, r, vs);
    }
}

}  // namespace nui