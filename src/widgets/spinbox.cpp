#include "nakedui/widgets/spinbox.h"

#include "nakedui/core/application.h"
#include "nakedui/graphics/font.h"
#include "nakedui/graphics/path.h"
#include "nakedui/core/visual.h"
#include "nakedui/widgets/lineedit.h"
#include "motion_util.h"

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
    std::function<void(bool)> focusHook;  // 焦点变化通知 SpinBox 做边框过渡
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
        if (focusHook) focusHook(false);
        if (blurHook) blurHook();
    }
    void focusInEvent() override {
        LineEdit::focusInEvent();
        if (Widget* p = parent()) p->update();
        if (focusHook) focusHook(true);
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

AbstractSpinBox::AbstractSpinBox(Widget* parent) : Widget(parent) {
    auto* f = new SpinField(this);
    edit_ = f;
    f->setInnerPadding(3);
    f->setCornerRadius(0);
    f->specialKey = [this](KeyEvent& e) -> bool {
        if (!isEnabled() || isReadOnly()) return false;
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
            stepPage(1);
            e.accept();
            return true;
        case Key_PageDown:
            stepPage(-1);
            e.accept();
            return true;
        default:
            return false;
        }
    };
    f->textChanged.connect([this](const std::string&) {
        if (!syncing_ && tracking_ && isEnabled() && !readOnly_) readField(false);
    });
    f->returnPressed.connect([this] { commitFromText(); });
    f->blurHook = [this] { commitFromText(); };
    f->clickHook = [this]() {
        const size_t begin = prefix_.size();
        const size_t length = edit_->text().size();
        if (length >= begin + suffix_.size()) edit_->selectRange(begin, length - suffix_.size());
    };
    f->focusHook = [this](bool on) { detail::animate01(this, focus01_, on, style().focus); };
    applyFieldStyle();
    placeField();
}

void AbstractSpinBox::applyFieldStyle() {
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

void AbstractSpinBox::notifyStyleChanged() {
    applyFieldStyle();
    Widget::notifyStyleChanged();
}

AbstractSpinBox::~AbstractSpinBox() {
    stopRepeat();
}

// ------------------------------------------------------------------ 值与文本

SpinBox::SpinBox(Widget* parent) : AbstractSpinBox(parent) { refreshText(); }

std::string SpinBox::formatValue(int v) const { return prefix() + std::to_string(v) + suffix(); }

std::string SpinBox::text() const { return formatValue(value_); }

bool AbstractSpinBox::numericPart(const std::string& raw, std::string& s) const {
    s = trim(raw);
    if (!prefix_.empty()) {
        if (s.rfind(prefix_, 0) != 0) return false;
        s.erase(0, prefix_.size());
    }
    if (!suffix_.empty()) {
        if (s.size() < suffix_.size() || s.compare(s.size() - suffix_.size(), suffix_.size(), suffix_) != 0)
            return false;
        s.resize(s.size() - suffix_.size());
    }
    s = trim(s);
    return !s.empty();
}

bool SpinBox::parseText(const std::string& raw, int& out) const {
    std::string s;
    if (!numericPart(raw, s)) return false;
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

void AbstractSpinBox::refreshText() {
    if (!edit_) return;
    // 前缀 / 后缀是只读装饰：光标、选区、删除、粘贴都不能进入这两段，
    // 只有中间数值区可选中可编辑。
    edit_->setReadOnlyPrefix(prefix_.size());
    edit_->setReadOnlySuffix(suffix_.size());
    const std::string want = text();
    if (edit_->text() == want) return;
    syncing_ = true;
    edit_->setText(want);
    syncing_ = false;
    edit_->setReadOnlyPrefix(prefix_.size());
    edit_->setReadOnlySuffix(suffix_.size());
    edit_->setCaret(want.size());
}

void AbstractSpinBox::commitFromText() {
    if (syncing_ || !isEnabled() || readOnly_) return;
    const auto life = guard();
    readField(true);
    if (life.expired()) return;
    refreshText();
    if (life.alive()) editingFinished.emit();
}

void SpinBox::readField(bool commit) {
    int n = 0;
    if (parseText(editor()->text(), n) && (commit || (n >= min_ && n <= max_))) applyValue(n);
}

void SpinBox::stepPage(int direction) {
    const auto life = guard();
    applyValue(value_ + std::int64_t(direction) * pageStep_);
    if (life.alive()) refreshText();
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

void SpinBox::applyValue(std::int64_t target) {
    if (wrapping() && max_ > min_) {
        const auto span = std::int64_t(max_) - min_ + 1;
        target = min_ + ((target - min_) % span + span) % span;
    } else {
        target = std::clamp<std::int64_t>(target, min_, max_);
    }
    if (target == value_) return;
    value_ = static_cast<int>(target);
    valueChanged.emit(value_);
}

void SpinBox::setValue(int v) {
    const auto life = guard();
    applyValue(v);
    if (life.alive()) refreshText();
}

void SpinBox::stepBy(int steps) {
    if (!isEnabled() || isReadOnly() || steps == 0) return;
    const auto life = guard();
    applyValue(value_ + std::int64_t(steps) * singleStep_);
    if (life.alive()) refreshText();
}

void SpinBox::setSingleStep(int s) {
    singleStep_ = s != 0 ? s : 1;
}

void SpinBox::setPageStep(int s) {
    pageStep_ = s != 0 ? s : singleStep_ * 10;
}

void AbstractSpinBox::setPrefix(const std::string& s) {
    prefix_ = s;
    refreshText();
    updateGeometry();
    update();
}

void AbstractSpinBox::setSuffix(const std::string& s) {
    suffix_ = s;
    refreshText();
    updateGeometry();
    update();
}

void AbstractSpinBox::setReadOnly(bool on) {
    readOnly_ = on;
    if (edit_) edit_->setReadOnly(on);
    update();
}

void AbstractSpinBox::setButtonSymbols(ButtonSymbols s) {
    if (symbols_ == s) return;
    symbols_ = s;
    placeField();
    updateGeometry();
    update();
}

void AbstractSpinBox::setFontSize(int pointSize) {
    fontSize_ = pointSize;
    updateGeometry();
    update();
}

// ------------------------------------------------------------------ 几何

Rect AbstractSpinBox::buttonColumnRect() const {
    if (symbols_ == ButtonSymbols::NoButtons) return Rect();
    const SpinBoxStyle& s = style();
    const int w = std::min(width(), dp(s.arrowColW));
    // 箭头列贴满右侧整高：输入框 / 上箭头 / 下箭头三等分同一块底板，
    // 不再在列外留 arrowColPad，按钮 hover / 按下底片才能铺满到外边框。
    return Rect(width() - w, 0, w, height());
}

Rect AbstractSpinBox::fieldRect() const {
    const Rect col = buttonColumnRect();
    if (col.isEmpty()) return Rect(0, 0, width(), height());
    return Rect(0, 0, std::max(0, col.x), height());
}

Rect AbstractSpinBox::upButtonRect() const {
    const Rect col = buttonColumnRect();
    if (col.isEmpty()) return Rect();
    return Rect(col.x, col.y, col.w, col.h / 2);
}

Rect AbstractSpinBox::downButtonRect() const {
    const Rect col = buttonColumnRect();
    if (col.isEmpty()) return Rect();
    return Rect(col.x, col.y + col.h / 2, col.w, col.h - col.h / 2);
}

void AbstractSpinBox::placeField() {
    if (edit_) edit_->setGeometry(fieldRect());
}

void AbstractSpinBox::resizeEvent(const Size& oldSize) {
    Widget::resizeEvent(oldSize);
    placeField();
}

// ------------------------------------------------------------------ 命中与交互

int AbstractSpinBox::buttonAt(const Point& p) const {
    if (symbols_ == ButtonSymbols::NoButtons) return 0;
    if (upButtonRect().contains(p)) return 1;
    if (downButtonRect().contains(p)) return 2;
    return 0;
}

bool AbstractSpinBox::mousePressEvent(MouseEvent& e) {
    if (!isEnabled() || readOnly_ || e.button() != MouseButton::Left) return false;
    const int b = buttonAt(e.pos());
    if (b == 0) return false;
    e.accept();
    pressedBtn_ = b;
    detail::animate01(this, press01_, true, style().press);
    const auto life = guard();
    pressButton(b);
    if (life.expired()) return true;
    // 按住连发：先等 300ms（避免手抖多跳），之后 50ms 一拍；accelerated 时每拍加速。
    // 之前是 400ms / 60ms：按住不放时手感明显"先卡一下、后面也跟不上"。
    repeatTicks_ = 0;
    stopRepeat();
    repeatTimer_ = Application::instance().startTimer(300, [this]() {
        repeatTimer_ = Application::instance().startTimer(50, [this]() {
            if (pressedBtn_ == 0) {
                stopRepeat();
                return;
            }
            ++repeatTicks_;
            int steps = 1;
            if (accelerated_ && repeatTicks_ > 6) steps = std::min(10, 1 + (repeatTicks_ - 6) / 3);
            stepBy(pressedBtn_ == 1 ? steps : -steps);
        });
        if (pressedBtn_ != 0) pressButton(pressedBtn_);
    });
    update();
    return true;
}

void AbstractSpinBox::pressButton(int which) {
    if (which == 1) {
        stepBy(1);
    } else if (which == 2) {
        stepBy(-1);
    }
}

bool AbstractSpinBox::mouseReleaseEvent(MouseEvent& e) {
    if (pressedBtn_ == 0) return false;
    e.accept();
    pressedBtn_ = 0;
    detail::animate01(this, press01_, false, style().press);
    stopRepeat();
    update();
    return true;
}

bool AbstractSpinBox::mouseMoveEvent(MouseEvent& e) {
    if (!isEnabled()) {
        if (hoverBtn_ != 0) {
            hoverBtn_ = 0;
            buttonHover_.move(this, 0, style().hover);
            setCursor(CursorShape::Arrow);
            update();
        }
        return false;
    }
    const int b = buttonAt(e.pos());
    if (b != hoverBtn_) {
        hoverBtn_ = b;
        buttonHover_.move(this, b, style().hover);
        setCursor(b != 0 ? CursorShape::Hand : CursorShape::Arrow);
        update();
    }
    return false;
}

void AbstractSpinBox::leaveEvent() {
    if (hoverBtn_ != 0) {
        hoverBtn_ = 0;
        buttonHover_.move(this, 0, style().hover);
        setCursor(CursorShape::Arrow);
        update();
    }
}

bool AbstractSpinBox::wheelEvent(MouseEvent& e) {
    if (!isEnabled() || readOnly_) return false;
    const int notches = e.wheelDelta() / 120;
    if (notches == 0) return false;
    stepBy(notches);
    e.accept();
    return true;
}

void AbstractSpinBox::stopRepeat() {
    if (repeatTimer_ != 0) {
        Application::instance().stopTimer(repeatTimer_);
        repeatTimer_ = 0;
    }
}

// ------------------------------------------------------------------ 绘制

Size AbstractSpinBox::sizeHint() const {
    const Theme& t = theme();
    const SpinBoxStyle& s = style();
    const int pt = fontSize_ > 0 ? fontSize_ : t.fontNormal;
    FontSpec f;
    f.family = t.fontFamily;
    f.pointSize = pt;
    const float sc = scaleFactor();
    const auto [smallest, largest] = rangeTexts();
    const int tw = std::max({measureTextStandalone(smallest, f, sc).w,
                             measureTextStandalone(largest, f, sc).w,
                             measureTextStandalone(text(), f, sc).w});
    const int extra = symbols_ == ButtonSymbols::NoButtons ? 0 : dp(s.arrowColW);
    const Size want(tw + dp(20) + extra, dp(s.heightLog > 0 ? s.heightLog : t.controlHeight));
    const Size min = minimumSizeHint();
    return Size(std::max(want.w, min.w), std::max(want.h, min.h));
}

Size AbstractSpinBox::minimumSizeHint() const {
    const SpinBoxStyle& s = style();
    const int extra = symbols_ == ButtonSymbols::NoButtons ? 0 : dp(s.arrowColW);
    const int h = s.heightLog > 0 ? s.heightLog : theme().controlHeight;
    return Size(dp(s.minWidth) + extra, dp(h));
}

void AbstractSpinBox::setStyle(const SpinBoxStyle& s) {
    style_ = s;
    hasStyle_ = true;
    updateGeometry();
    update();
}

void AbstractSpinBox::clearStyle() {
    hasStyle_ = false;
    updateGeometry();
    update();
}

const SpinBoxStyle& AbstractSpinBox::style() const {
    if (hasStyle_) return style_;
    cached_ = resolveSpinBox(theme());
    return cached_;
}

bool AbstractSpinBox::focusGlow(FocusGlowSpec& out) const {
    if (!isVisible() || !isEnabled() || focus01_ <= 0.001f) return false;
    const SpinBoxStyle& s = style();
    if (s.borderFocus.a <= 0) return false;
    const SurfaceGeometry g = makeSurfaceGeometry(
        rect(), s.radiusLog >= 0 ? s.radiusLog : theme().radiusSmall, 0, false, scaleFactor());
    out.rect = g.outer;
    out.radius = g.glowRadius;
    out.color = s.borderFocus;
    out.strength = focus01_;
    return true;
}

void AbstractSpinBox::paint(Canvas& c) {
    const Theme& t = theme();
    const SpinBoxStyle& s = style();
    const Rect r = rect();
    const bool focused = edit_ && edit_->hasFocus();
    const bool on = isEnabled();
    const Color outerBorder = detail::mix01(s.border, s.borderFocus, focus01_);
    const SurfaceGeometry g = makeSurfaceGeometry(
        r, s.radiusLog >= 0 ? s.radiusLog : t.radiusSmall, t.borderWidth,
        !s.shape && outerBorder.a > 0, c.scaleFactor());

    if (s.shape) {
        VisualState vs;
        vs.enabled = on;
        vs.focused = focused;
        s.shape.call(c, r, vs);
    } else {
        // 只有输入框表面底色参与派生透明度；边框、分隔线、箭头按钮与箭头保持原样。
        c.fillRoundRect(g.fill, g.fillRadius, c.deriveSurfaceFill(on ? s.bg : s.bgDisabled));
    }

    const Rect col = buttonColumnRect();
    if (!col.isEmpty()) {
        const Rect up = upButtonRect();
        const Rect dn = downButtonRect();
        const int midY = col.y + col.h / 2;
        // 按钮底片先铺在圆角框内（裁到外轮廓），再画分隔线，整格填满不留内缩缝。
        c.save();
        c.clipRoundRect(r, g.radius);
        const auto btnBg = [&](const Rect& rr, int which, const Color& full) {
            const bool hot = pressedBtn_ == which || (buttonHover_.level(which) > 0 && on);
            if (!hot) return;
            const Color col = pressedBtn_ == which
                                  ? detail::mix01(s.buttonHover, s.buttonPressed, press01_)
                                  : detail::mix01(Color(full.r, full.g, full.b, 0), full, buttonHover_.level(which));
            if (col.a > 0) c.fillRect(rr, col);
        };
        btnBg(up, 1, s.buttonHover);
        btnBg(dn, 2, s.buttonHover);
        c.restore();

        // 把外框分成三段：左侧输入区 | 右侧上箭头 / 下箭头（竖向分隔贯通，横向只跨箭头列）。
        const int lineW = visualStroke(c, 1);
        c.drawLine(Point(col.x, r.y), Point(col.x, r.bottom()), s.separator, lineW);
        c.drawLine(Point(col.x, midY), Point(r.right(), midY), s.separator, lineW);

        const Color arrow = on ? s.arrow : s.arrowDisabled;
        const Color arrowHot = on ? s.arrowHover : s.arrowDisabled;
        const int cx = col.x + col.w / 2;
        const int hw = std::max(2, dp(s.arrowW + 1));
        const int hh = std::max(2, dp(s.arrowH + 1));
        if (symbols_ == ButtonSymbols::UpDownArrows) {
            auto drawTriangle = [&](int cy, bool up, const Color& color) {
                auto p = std::make_shared<PathData>();
                p->beginContour();
                if (up) {
                    p->addPoint(static_cast<float>(cx - hw), static_cast<float>(cy + hh));
                    p->addPoint(static_cast<float>(cx + hw), static_cast<float>(cy + hh));
                    p->addPoint(static_cast<float>(cx), static_cast<float>(cy - hh));
                } else {
                    p->addPoint(static_cast<float>(cx - hw), static_cast<float>(cy - hh));
                    p->addPoint(static_cast<float>(cx + hw), static_cast<float>(cy - hh));
                    p->addPoint(static_cast<float>(cx), static_cast<float>(cy + hh));
                }
                p->computeBounds();
                c.fillPath(PathRef(p), Point(0, 0), color);
            };
            drawTriangle(up.y + up.h / 2, true, (on && hoverBtn_ == 1) || pressedBtn_ == 1 ? arrowHot : arrow);
            drawTriangle(dn.y + dn.h / 2, false, (on && hoverBtn_ == 2) || pressedBtn_ == 2 ? arrowHot : arrow);
        } else if (symbols_ == ButtonSymbols::PlusMinus) {
            const int uy = up.y + up.h / 2;
            const int dy = dn.y + dn.h / 2;
            const int lineHotW = visualStroke(c, 1);
            c.drawLine(Point(cx - hw, uy), Point(cx + hw, uy), (on && hoverBtn_ == 1) || pressedBtn_ == 1 ? arrowHot : arrow,
                       lineHotW);
            c.drawLine(Point(cx, uy - hh), Point(cx, uy + hh), (on && hoverBtn_ == 1) || pressedBtn_ == 1 ? arrowHot : arrow,
                       lineHotW);
            c.drawLine(Point(cx - hw, dy), Point(cx + hw, dy), (on && hoverBtn_ == 2) || pressedBtn_ == 2 ? arrowHot : arrow,
                       lineHotW);
        }
    }

    if (!s.shape) {
        paintSurfaceBorder(c, g, outerBorder);
    }

    if (s.decor) {
        VisualState vs;
        vs.enabled = on;
        vs.focused = focused;
        s.decor.call(c, r, vs);
    }
}

}  // namespace nui
