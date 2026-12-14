#include "nakedui/widgets/colorpicker.h"

#include "color_internal.h"
#include "nakedui/theme/theme.h"
#include "nakedui/core/visual.h"
#include "nakedui/core/window.h"

#include <algorithm>

namespace nui {

namespace {
constexpr int kGap = 12;      // 面板与数值编辑之间的间距
constexpr int kSwatchW = 40;  // 色块宽
constexpr int kBtnH = 26;
constexpr int kArrowW = 12;
} // namespace

// ---------------------------------------------------------------- 组合浮层

ColorPickerPopup::ColorPickerPopup(Widget* parent) : Widget(parent) {
    panel_ = new ColorPickerPanel(this);
    editor_ = new ColorEditor(this);
    panel_->colorChanged.connect([this](const Color& c) { syncFromPanel(c); });
    editor_->colorChanged.connect([this](const Color& c) { syncFromEditor(c); });
}

ColorPickerPopup::~ColorPickerPopup() = default;

Color ColorPickerPopup::color() const {
    return panel_ ? panel_->color() : Color();
}

void ColorPickerPopup::setColor(const Color& c) {
    if (!panel_ || !editor_) return;
    syncing_ = true;
    panel_->setColor(c);
    editor_->setColor(c);
    syncing_ = false;
    update();
}

void ColorPickerPopup::setAlphaVisible(bool on) {
    if (panel_) panel_->setAlphaVisible(on);
    if (editor_) editor_->setAlphaVisible(on);
    updateGeometry();
}

Size ColorPickerPopup::sizeHint() const {
    if (!panel_ || !editor_) return Size(0, 0);
    const Size p = panel_->sizeHint();
    const Size e = editor_->sizeHint();
    return Size(p.w + dp(kGap) + e.w, std::max(p.h, e.h));
}

void ColorPickerPopup::resizeEvent(const Size& oldSize) {
    Widget::resizeEvent(oldSize);
    if (!panel_ || !editor_) return;
    const Size p = panel_->sizeHint();
    panel_->setGeometry(Rect(0, 0, std::min(p.w, width()), std::min(p.h, height())));
    editor_->setGeometry(Rect(p.w + dp(kGap), 0, std::max(0, width() - p.w - dp(kGap)),
                              std::min(editor_->sizeHint().h, height())));
}

void ColorPickerPopup::syncFromPanel(const Color& c) {
    if (syncing_) return;
    syncing_ = true;
    editor_->setColor(c);
    syncing_ = false;
    colorChanged.emit(c);
}

void ColorPickerPopup::syncFromEditor(const Color& c) {
    if (syncing_) return;
    syncing_ = true;
    panel_->setColor(c);
    syncing_ = false;
    colorChanged.emit(c);
}

ColorPickerPopup* ColorPickerPopup::open(Widget* anchor, const Color& initial, Placement pref) {
    if (!anchor || !anchor->window()) return nullptr;
    auto* cp = new ColorPickerPopup(nullptr);
    cp->owner_ = anchor;
    cp->setColor(initial);
    Popover* p = Popover::popup(anchor, cp, pref);
    if (!p) {
        delete cp;
        return nullptr;
    }
    cp->setPopover(p);
    return cp;
}

// ---------------------------------------------------------------- 按钮

ColorButton::ColorButton(Widget* parent) : Widget(parent) {
    color_ = Color::fromHex(0x4C8DFF);
    setCursor(CursorShape::Hand);
}

ColorButton::~ColorButton() {
    // 窗口先死时浮层已经跟着窗口删掉了，findMine 会返回空，不会碰悬空指针
    if (window()) closePopup();
}

void ColorButton::setColor(const Color& c) {
    if (c == color_) return;
    const bool hadAlphaDigits = color_.a < 255;
    color_ = c;
    // 十六进制宽度会随"要不要显示 AA"变化，需求变了要请父布局重排
    if (hadAlphaDigits != (c.a < 255)) updateGeometry();
    update();
}

void ColorButton::setShowAlpha(bool on) {
    if (showAlpha_ == on) return;
    showAlpha_ = on;
    updateGeometry();
    update();
}

void ColorButton::setShowHex(bool on) {
    if (showHex_ == on) return;
    showHex_ = on;
    updateGeometry();
    update();
}

Rect ColorButton::swatchRect() const {
    return Rect(0, 0, dp(kSwatchW), height());
}

Rect ColorButton::arrowRect() const {
    return Rect(std::max(0, width() - dp(kArrowW)), 0, dp(kArrowW), height());
}

Size ColorButton::sizeHint() const {
    int w = dp(kSwatchW) + dp(8) + dp(kArrowW);
    if (showHex_) {
        FontSpec f;
        f.family = theme().fontMono;
        f.pointSize = theme().fontSmall;
        // 不透明时只显示六位：满屏 "#2FC18CFF" 里的 FF 是噪音
        const bool withAlpha = showAlpha_ && color_.a < 255;
        w += measureTextStandalone(formatHexColor(color_, withAlpha), f, scaleFactor()).w + dp(6);
    }
    return Size(w, dp(kBtnH));
}

void ColorButton::paint(Canvas& c) {
    const Theme& t = theme();
    const Rect r = rect();
    const int radius = dp(6);
    c.fillRoundRect(r, radius, t.controlBg);
    c.strokeRoundRect(Rect::fromLTRB(r.left(), r.top(), r.right() - 1, r.bottom() - 1), radius, t.border,
                      visualStroke(c, 1));

    // 色块：半透明时先铺棋盘格，再盖色（棋盘格的语义就是"这里是透明的"）
    const Rect sw = swatchRect();
    const Rect inner(sw.x + dp(3), sw.y + dp(3), sw.w - dp(6), sw.h - dp(6));
    if (color_.a < 255) {
        c.save();
        c.clipRoundRect(inner, dp(3));
        detail::paintChecker(c, inner, dp(5));
        c.restore();
    }
    c.fillRoundRect(inner, dp(3), color_);
    c.strokeRoundRect(inner, dp(3), t.borderStrong, visualStroke(c, 1));

    // 十六进制文本
    if (showHex_) {
        FontSpec f;
        f.family = t.fontMono;
        f.pointSize = t.fontSmall;
        c.setFont(f);
        const Rect textRect(sw.right() + dp(6), 0, std::max(0, arrowRect().left() - sw.right() - dp(6)), height());
        c.drawText(textRect, formatHexColor(color_, showAlpha_ && color_.a < 255), t.textPrimary,
                   AlignLeft | AlignVCenter | TextEllipsis);
    }

    // 下拉箭头（chevron，和 ComboBox 同一手感）
    const Rect ar = arrowRect();
    const int cx = ar.x + ar.w / 2;
    const int cy = ar.y + ar.h / 2;
    const int stroke = visualStroke(c, 1);
    c.drawLine(Point(cx - dp(3), cy - dp(2)), Point(cx, cy + dp(1)), t.textSecondary, stroke);
    c.drawLine(Point(cx, cy + dp(1)), Point(cx + dp(3), cy - dp(2)), t.textSecondary, stroke);
}

ColorPickerPopup* ColorButton::findMine() const {
    Window* w = window();
    if (!w) return nullptr;
    for (Widget* ov : w->overlays()) {
        auto* p = dynamic_cast<Popover*>(ov);
        if (!p) continue;
        auto* cp = dynamic_cast<ColorPickerPopup*>(p->content());
        if (cp && cp->owner() == this) return cp;
    }
    return nullptr;
}

bool ColorButton::isOpen() const {
    return findMine() != nullptr;
}

ColorPickerPopup* ColorButton::openPopup() {
    if (ColorPickerPopup* cur = findMine()) {
        if (Popover* p = cur->popover()) p->dismiss();
        return nullptr;
    }
    ColorPickerPopup* cp = ColorPickerPopup::open(this, color_, Placement::Auto);
    if (!cp) return nullptr;
    cp->colorChanged.connect([this](const Color& c) {
        if (c == color_) return;
        color_ = c;
        update();
        colorChanged.emit(color_);
    });
    return cp;
}

void ColorButton::closePopup() {
    if (ColorPickerPopup* cur = findMine()) {
        if (Popover* p = cur->popover()) p->dismiss();
    }
}

bool ColorButton::mousePressEvent(MouseEvent& e) {
    if (e.button() != MouseButton::Left) return false;
    openPopup();
    e.accept();
    return true;
}

bool ColorButton::keyPressEvent(KeyEvent& e) {
    const bool openKey = e.key() == Key_Space || e.key() == Key_Return ||
                         (e.key() == Key_Down && (e.modifiers() & AltModifier) != 0);
    if (!openKey) return false;
    openPopup();
    e.accept();
    return true;
}

} // namespace nui
