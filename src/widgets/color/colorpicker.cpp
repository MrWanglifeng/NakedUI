#include "nakedui/widgets/colorpicker.h"

#include "color_internal.h"
#include "../motion_util.h"
#include "nakedui/theme/theme.h"
#include "nakedui/core/visual.h"
#include "nakedui/core/window.h"

#include <algorithm>

namespace nui {

namespace {
constexpr int kGap = 10;   // PipeUI ColorPickerPanel 栏间距
constexpr int kPad = 8;    // PipeUI ColorPickerPanel 外边距
constexpr int kSwatchW = 28;  // 色块宽
constexpr int kBtnH = 26;
constexpr int kArrowW = 10;
constexpr int kBtnPadX = 8;   // 内容组与按钮左右边框的留白（左右对称，整组居中）
constexpr int kBtnGap = 6;    // 色块 / 文本 / 箭头之间的间距
constexpr int kSwatchInsetY = 4;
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
    return Size(std::max(dp(365), p.w + dp(kGap) + e.w + dp(kPad) * 2),
                std::max(dp(248), std::max(p.h, e.h) + dp(kPad) * 2));
}

void ColorPickerPopup::resizeEvent(const Size& oldSize) {
    Widget::resizeEvent(oldSize);
    if (!panel_ || !editor_) return;
    const Size p = panel_->sizeHint();
    const Size e = editor_->sizeHint();
    const int pad = dp(kPad);
    panel_->setGeometry(Rect(pad, pad, std::min(p.w, width() - pad * 2), std::min(p.h, height() - pad * 2)));
    editor_->setGeometry(Rect(p.w + pad + dp(kGap), pad, std::min(e.w, std::max(0, width() - p.w - pad * 2 - dp(kGap))),
                             std::min(e.h, height() - pad * 2)));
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

int ColorButton::hexTextWidthPx() const {
    if (!showHex_) return 0;
    FontSpec f;
    f.family = theme().fontMono;
    // 文本统一跟随界面字号设置（与按钮/输入框同一档），不要再用 fontSmall 单独缩一号。
    f.pointSize = theme().fontNormal;
    // 不透明时只显示六位：满屏 "#2FC18CFF" 里的 FF 是噪音
    const bool withAlpha = showAlpha_ && color_.a < 255;
    return measureTextStandalone(formatHexColor(color_, withAlpha), f, scaleFactor()).w;
}

Rect ColorButton::swatchRect() const {
    const int tw = hexTextWidthPx();
    const int gap = dp(kBtnGap);
    const int total = dp(kSwatchW) + gap + dp(kArrowW) + (tw > 0 ? gap + tw : 0);
    const int x = std::max(0, (width() - total) / 2);
    const int sh = std::max(dp(10), height() - dp(kSwatchInsetY * 2));
    return Rect(x, std::max(0, (height() - sh) / 2), dp(kSwatchW), sh);
}

Rect ColorButton::arrowRect() const {
    const int tw = hexTextWidthPx();
    const int gap = dp(kBtnGap);
    const int total = dp(kSwatchW) + gap + dp(kArrowW) + (tw > 0 ? gap + tw : 0);
    const int x = std::max(0, (width() - total) / 2);
    const int ax = x + dp(kSwatchW) + gap + (tw > 0 ? tw + gap : 0);
    return Rect(ax, 0, dp(kArrowW), height());
}

Size ColorButton::sizeHint() const {
    const int tw = hexTextWidthPx();
    const int gap = dp(kBtnGap);
    const int content = dp(kSwatchW) + gap + dp(kArrowW) + (tw > 0 ? gap + tw : 0);
    return Size(dp(kBtnPadX) * 2 + content, dp(kBtnH));
}

void ColorButton::animateHover(bool on) {
    if (!isEnabled()) on = false;
    if (hovered_ == on) return;
    hovered_ = on;
    detail::animate01(this, hover01_, on, Motion{theme().motionFastMs, ease::outCubic()});
    update();
}

void ColorButton::animatePress(bool on) {
    if (!isEnabled()) on = false;
    if (pressed_ == on) return;
    pressed_ = on;
    detail::animate01(this, press01_, on, Motion{theme().motionFastMs, ease::outCubic()});
    update();
}

void ColorButton::enterEvent() { animateHover(true); }

void ColorButton::leaveEvent() {
    animateHover(false);
    animatePress(false);
}

bool ColorButton::mouseMoveEvent(MouseEvent& e) {
    animateHover(isEnabled() && rect().contains(e.pos()));
    return false;
}

bool ColorButton::focusGlow(FocusGlowSpec& out) const {
    if (!isVisible() || !isEnabled()) return false;
    const float strength = std::max(hover01_ * 0.45f, press01_ * 0.85f);
    if (strength <= 0.001f) return false;
    const Color glow = theme().focusRing;
    if (glow.a <= 0) return false;
    const SurfaceGeometry g = makeSurfaceGeometry(rect(), 6, 1, theme().border.a > 0, scaleFactor());
    out.rect = g.outer;
    out.radius = g.glowRadius;
    out.color = glow;
    out.strength = std::min(strength, 0.95f);
    return true;
}

void ColorButton::paint(Canvas& c) {
    const Theme& t = theme();
    const Rect r = rect();
    const bool en = isEnabled();
    Color bg = en ? detail::mix01(t.controlBg, t.controlHover, hover01_) : t.surfaceAlt;
    if (en && press01_ > 0.001f) bg = detail::mix01(bg, t.controlPressed, press01_);
    const SurfaceGeometry g = makeSurfaceGeometry(r, 6, 1, t.border.a > 0, c.scaleFactor());
    // 只有按钮底板表面填充参与派生透明度；边框、色块、棋盘格、Hex 文本与箭头保持原样。
    c.fillRoundRect(g.fill, g.fillRadius, c.deriveSurfaceFill(bg));
    // 边框恢复绘制：外沿与光晕同矩形/同圆角，底色内收 1px，边框比底色每边大 1px。
    paintSurfaceBorder(c, g, t.border);

    // 色块：半透明时先铺棋盘格，再盖色（棋盘格的语义就是"这里是透明的"）。
    // 色块与箭头连同中间的 Hex 文本作为一个整体在按钮内居中，左右到边框留白相同。
    const Rect sw = swatchRect();
    // Canvas 圆角传逻辑 dp，避免高 DPI 下被换算两次。
    const int swR = 4;
    if (color_.a < 255) {
        // 棋盘格裁剪内缩 1px，避免棋盘格与色块两次抗锯齿叠加在圆角外沿渗出一圈浅边。
        const Rect inner(sw.x + 1, sw.y + 1, std::max(0, sw.w - 2), std::max(0, sw.h - 2));
        c.save();
        c.clipRoundRect(inner, std::max(0, swR - 1));
        detail::paintChecker(c, inner, dp(5));
        c.restore();
    }
    // 色块纯色填充，不描边
    c.fillRoundRect(sw, swR, color_);

    const Rect ar = arrowRect();

    // 十六进制文本
    if (showHex_) {
        FontSpec f;
        f.family = t.fontMono;
        f.pointSize = t.fontNormal;
        c.setFont(f);
        const int gap = dp(kBtnGap);
        const int tx = sw.right() + gap;
        const int tw = std::max(0, ar.left() - gap - tx);
        const Rect textRect(tx, 0, tw, height());
        c.drawText(textRect, formatHexColor(color_, showAlpha_ && color_.a < 255),
                   en ? t.textPrimary : t.textDisabled, AlignLeft | AlignVCenter | TextEllipsis);
    }

    // 下拉箭头（chevron，和 ComboBox 同一手感）
    const int cx = ar.x + ar.w / 2;
    const int cy = ar.y + ar.h / 2;
    const int stroke = visualStroke(c, 1);
    const Color arrowCol = en ? t.textSecondary : t.textDisabled;
    c.drawLine(Point(cx - dp(3), cy - dp(2)), Point(cx, cy + dp(1)), arrowCol, stroke);
    c.drawLine(Point(cx, cy + dp(1)), Point(cx + dp(3), cy - dp(2)), arrowCol, stroke);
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
    if (!isEnabled() || e.button() != MouseButton::Left) return false;
    animateHover(true);
    animatePress(true);
    openPopup();
    e.accept();
    return true;
}

bool ColorButton::mouseReleaseEvent(MouseEvent& e) {
    if (!isEnabled() || e.button() != MouseButton::Left) return false;
    const bool was = pressed_;
    animatePress(false);
    animateHover(rect().contains(e.pos()));
    if (!was) return false;
    e.accept();
    return true;
}

bool ColorButton::keyPressEvent(KeyEvent& e) {
    if (!isEnabled()) return false;
    const bool openKey = e.key() == Key_Space || e.key() == Key_Return ||
                         (e.key() == Key_Down && (e.modifiers() & AltModifier) != 0);
    if (!openKey) return false;
    openPopup();
    e.accept();
    return true;
}

} // namespace nui
