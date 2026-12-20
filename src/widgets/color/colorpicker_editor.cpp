#include "nakedui/widgets/colorpicker.h"

#include "color_internal.h"
#include "../motion_util.h"
#include "nakedui/theme/theme.h"
#include "nakedui/core/visual.h"
#include "../../platform/platform.h"

#include <algorithm>
#include <cmath>
#include <cstdio>

namespace nui {

namespace {
// 逻辑尺寸（dp）—— 对齐 PipeUI ColorPickerPanel 右栏：
// 头部：40×32 圆角预览 + 高 32、最小宽 50 的"拾取"按钮，间距 8；
// 表单：R/G/B/A/# 五行，行高 32、行距/标签间距 8，输入框固定宽 80。
constexpr int kCtrlH = 32;
constexpr int kPreviewW = 40;
constexpr int kPreviewR = 6;
constexpr int kPickW = 52;
constexpr int kPickGap = 8;
constexpr int kRowGap = 8;
constexpr int kLabelW = 12;
constexpr int kEditW = 80;
constexpr int kEditR = 6;
constexpr int kRows = 5;  // R G B A #

int clampInt(int v, int lo, int hi) {
    return v < lo ? lo : (v > hi ? hi : v);
}

bool parseInt(const std::string& s, int* out) {
    size_t a = 0, b = s.size();
    while (a < b && (s[a] == ' ' || s[a] == '\t')) ++a;
    while (b > a && (s[b - 1] == ' ' || s[b - 1] == '\t')) --b;
    if (a == b) return false;
    int v = 0;
    for (size_t i = a; i < b; ++i) {
        if (s[i] < '0' || s[i] > '9') return false;
        v = v * 10 + (s[i] - '0');
        if (v > 1000000) return false;
    }
    if (out) *out = v;
    return true;
}

std::string num(int v) {
    char buf[16];
    std::snprintf(buf, sizeof(buf), "%d", v);
    return buf;
}

int rowTop(int row) {
    return kCtrlH + kRowGap + row * (kCtrlH + kRowGap);
}
} // namespace

ColorEditor::ColorEditor(Widget* parent) : Widget(parent) {
    for (int i = 0; i < 3; ++i) {
        fields_[i] = new LineEdit(this);
        fields_[i]->setInnerPadding(4);
    }
    hex_ = new LineEdit(this);
    hex_->setInnerPadding(4);
    alphaField_ = new LineEdit(this);
    alphaField_->setInnerPadding(4);

    for (int i = 0; i < 3; ++i) {
        LineEdit* f = fields_[i];
        f->textChanged.connect([this](const std::string&) { commitNumbers(); });
        f->returnPressed.connect([this]() { commitNumbers(); });
    }
    hex_->textChanged.connect([this](const std::string&) { commitHex(); });
    hex_->returnPressed.connect([this]() { commitHex(); });
    alphaField_->textChanged.connect([this](const std::string&) { commitAlpha(); });
    alphaField_->returnPressed.connect([this]() { commitAlpha(); });

    refreshFields(false);
}

ColorEditor::~ColorEditor() = default;

Rect ColorEditor::modelRect(ColorModel) const {
    // PipeUI 右栏没有 RGB/HSV 模式切换，保留接口返回空矩形
    return Rect();
}

Rect ColorEditor::hexRect() const {
    return Rect(dp(kLabelW + kRowGap), dp(rowTop(4)), dp(kEditW), dp(kCtrlH));
}

Rect ColorEditor::alphaFieldRect() const {
    return Rect(dp(kLabelW + kRowGap), dp(rowTop(3)), dp(kEditW), dp(kCtrlH));
}

Rect ColorEditor::pickRect() const {
    return Rect(dp(kPreviewW + kPickGap), 0, dp(kPickW), dp(kCtrlH));
}

Size ColorEditor::sizeHint() const {
    return Size(dp(kLabelW + kRowGap + kEditW), dp(rowTop(kRows - 1) + kCtrlH));
}

LineEdit* ColorEditor::numberField(int index) const {
    if (index < 0 || index > 2) return nullptr;
    return fields_[index];
}

void ColorEditor::layoutFields() {
    for (int i = 0; i < 3; ++i) {
        fields_[i]->setGeometry(Rect(dp(kLabelW + kRowGap), dp(rowTop(i)), dp(kEditW), dp(kCtrlH)));
    }
    hex_->setGeometry(hexRect());
    alphaField_->setGeometry(alphaFieldRect());
}

void ColorEditor::resizeEvent(const Size& oldSize) {
    Widget::resizeEvent(oldSize);
    layoutFields();
}

void ColorEditor::notifyStyleChanged() {
    Widget::notifyStyleChanged();
    for (LineEdit* f : fields_) f->notifyStyleChanged();
    if (hex_) hex_->notifyStyleChanged();
    if (alphaField_) alphaField_->notifyStyleChanged();
    update();
}

void ColorEditor::setModel(ColorModel m) {
    model_ = m;
    refreshFields(false);
    update();
}

void ColorEditor::setAlphaVisible(bool on) {
    if (alphaVisible_ == on) return;
    alphaVisible_ = on;
    alphaField_->setVisible(on);
    update();
}

void ColorEditor::setColor(const Color& c) {
    applyColor(c, false);
}

// ---------------------------------------------------------------- 同步

void ColorEditor::applyColor(const Color& c, bool emit) {
    Color cc = c;
    Hsv nh = rgbToHsv(cc);
    if (nh.s <= 0.0001f) nh.h = hsv_.h;
    if (nh.v <= 0.0001f) {
        nh.h = hsv_.h;
        nh.s = hsv_.s;
    }
    hsv_ = nh;
    alpha_ = cc.a;
    color_ = cc;
    refreshFields(true);
    update();
    if (emit) colorChanged.emit(color_);
}

void ColorEditor::applyHsv(const Hsv& h, bool emit) {
    hsv_.h = std::fmod(h.h, 360.f);
    if (hsv_.h < 0.f) hsv_.h += 360.f;
    hsv_.s = std::clamp(h.s, 0.f, 1.f);
    hsv_.v = std::clamp(h.v, 0.f, 1.f);
    color_ = hsvToRgb(hsv_, alpha_);
    refreshFields(true);
    update();
    if (emit) colorChanged.emit(color_);
}

std::string ColorEditor::fieldText(int index) const {
    if (index < 0 || index > 2) return {};
    const uint8_t v[3] = {color_.r, color_.g, color_.b};
    return num(v[index]);
}

void ColorEditor::refreshFields(bool skipFocused) {
    if (!hex_ || !alphaField_) return;
    syncing_ = true;
    for (int i = 0; i < 3; ++i) {
        LineEdit* f = fields_[i];
        if (!(skipFocused && f->hasFocus())) {
            const std::string t = fieldText(i);
            if (f->text() != t) f->setText(t);
        }
    }
    if (!(skipFocused && hex_->hasFocus())) {
        const std::string h = formatHexColor(color_, false);
        if (hex_->text() != h) hex_->setText(h);
    }
    if (!(skipFocused && alphaField_->hasFocus())) {
        const std::string a = num(alpha_);
        if (alphaField_->text() != a) alphaField_->setText(a);
    }
    syncing_ = false;
}

// ---------------------------------------------------------------- 输入提交

void ColorEditor::commitNumbers() {
    if (syncing_) return;
    int v[3];
    for (int i = 0; i < 3; ++i) {
        if (!parseInt(fields_[i]->text(), &v[i])) return;
    }
    Color c(clampInt(v[0], 0, 255), clampInt(v[1], 0, 255), clampInt(v[2], 0, 255), color_.a);
    if (c == color_) return;
    applyColor(c, true);
}

void ColorEditor::commitHex() {
    if (syncing_) return;
    Color c;
    if (!parseHexColor(hex_->text(), &c)) return;
    std::string t;
    for (char ch : hex_->text())
        if (ch != '#' && ch != ' ') t.push_back(ch);
    if (t.size() == 6) c.a = static_cast<uint8_t>(alpha_);
    if (c == color_) return;
    applyColor(c, true);
}

void ColorEditor::commitAlpha() {
    if (syncing_) return;
    int a = 0;
    if (!parseInt(alphaField_->text(), &a)) return;
    a = clampInt(a, 0, 255);
    if (a == alpha_) return;
    Color c = color_;
    c.a = static_cast<uint8_t>(a);
    applyColor(c, true);
}

// ---------------------------------------------------------------- 绘制

void ColorEditor::paint(Canvas& c) {
    const Theme& t = theme();
    const int ctrlH = dp(kCtrlH);

    // ---- 头部：颜色预览 40×32 圆角 6 + "拾取"按钮 ----
    // 不透明色直接一次 fillRoundRect 画完：圆角由同一次抗锯齿覆盖处理，边缘不会混入别的颜色。
    // 半透明色才铺棋盘格，并且把棋盘的裁剪内缩 1px —— 若棋盘格与色块用同一个圆角裁剪各画一遍，
    // 抗锯齿边缘会两次叠加（checker * c + bg * (1-c)，再盖色），深色边缘会渗出一圈浅色噪边。
    const Rect preview(0, 0, dp(kPreviewW), ctrlH);
    const int previewR = std::max(0, kPreviewR);
    if (color_.a < 255) {
        const Rect inner(preview.x + 1, preview.y + 1, std::max(0, preview.w - 2),
                         std::max(0, preview.h - 2));
        c.save();
        c.clipRoundRect(inner, std::max(0, previewR - 1));
        detail::paintChecker(c, inner, dp(4));
        c.restore();
    }
    c.fillRoundRect(preview, previewR, color_);

    const Rect pick = pickRect();
    const bool en = isEnabled();
    Color pickBg = en ? detail::mix01(t.controlBg, t.controlHover, hover01_) : t.surfaceAlt;
    if (en && press01_ > 0.001f) pickBg = detail::mix01(pickBg, t.controlPressed, press01_);
    const SurfaceGeometry g = makeSurfaceGeometry(pick, 6, 1, t.border.a > 0, c.scaleFactor());
    // “拾取”按钮属于表面控件：只派生底色填充；边框、文字、颜色预览保持原样。
    c.fillRoundRect(g.fill, g.fillRadius, c.deriveSurfaceFill(pickBg));
    paintSurfaceBorder(c, g, t.border);
    FontSpec f;
    f.family = t.fontFamily;
    // “拾取”按钮与行内输入框、标签统一使用界面正文大小，避免同一面板里出现两档字号。
    f.pointSize = t.fontNormal;
    f.bold = false;
    c.setFont(f);
    c.drawText(pick, "拾取", en ? t.textPrimary : t.textDisabled, AlignHCenter | AlignVCenter | TextEllipsis);

    // ---- 标签：R / G / B / A / #（右对齐到标签列）----
    static const char* labels[kRows] = {"R", "G", "B", "A", "#"};
    for (int i = 0; i < kRows; ++i) {
        if (i == 3 && !alphaVisible_) continue;
        const Rect lr(0, dp(rowTop(i)), dp(kLabelW), ctrlH);
        c.drawText(lr, labels[i], t.textSecondary, AlignRight | AlignVCenter);
    }
}

bool ColorEditor::focusGlow(FocusGlowSpec& out) const {
    if (!isVisible() || !isEnabled()) return false;
    const float strength = std::max(hover01_ * 0.45f, press01_ * 0.85f);
    if (strength <= 0.001f) return false;
    const Color glow = theme().focusRing;
    if (glow.a <= 0) return false;
    const SurfaceGeometry g = makeSurfaceGeometry(pickRect(), 6, 1, theme().border.a > 0, scaleFactor());
    out.rect = g.outer;
    out.radius = g.glowRadius;
    out.color = glow;
    out.strength = std::min(strength, 0.95f);
    return true;
}

bool ColorEditor::mousePressEvent(MouseEvent& e) {
    if (!isEnabled()) return Widget::mousePressEvent(e);
    const Rect pick = pickRect();
    if (e.button() == MouseButton::Left && pick.contains(e.pos())) {
        hoverPick_ = true;
        pressedPick_ = true;
        hover01_ = 1.f;
        const Motion m{theme().motionFastMs, ease::outCubic()};
        detail::animateTo01(this, press01_, 1.f, m);
        update();
        beginPick();
        pressedPick_ = false;
        detail::animate01(this, press01_, false, Motion{theme().motionFastMs, ease::outCubic()});
        update();
        e.accept();
        return true;
    }
    // 其余（含输入框区域）交给子输入框 / 默认处理
    return Widget::mousePressEvent(e);
}

bool ColorEditor::mouseReleaseEvent(MouseEvent& e) {
    if (pressedPick_) {
        pressedPick_ = false;
        detail::animate01(this, press01_, false, Motion{theme().motionFastMs, ease::outCubic()});
        update();
        e.accept();
        return true;
    }
    return Widget::mouseReleaseEvent(e);
}

bool ColorEditor::mouseMoveEvent(MouseEvent& e) {
    const bool on = isEnabled() && pickRect().contains(e.pos());
    if (on != hoverPick_) {
        hoverPick_ = on;
        detail::animate01(this, hover01_, on, Motion{theme().motionFastMs, ease::outCubic()});
        update();
    }
    return Widget::mouseMoveEvent(e);
}

void ColorEditor::leaveEvent() {
    if (hoverPick_ || hover01_ > 0.001f) {
        hoverPick_ = false;
        detail::animate01(this, hover01_, false, Motion{theme().motionFastMs, ease::outCubic()});
        update();
    }
    if (pressedPick_ || press01_ > 0.001f) {
        pressedPick_ = false;
        detail::animate01(this, press01_, false, Motion{theme().motionFastMs, ease::outCubic()});
        update();
    }
}

void ColorEditor::beginPick() {
    if (!isEnabled()) return;
    // 截屏后弹出全屏遮罩拾色（与 PipeUI ColorPickerOverlay 一致）：
    // 遮罩里移动鼠标看实时色卡，左键确认写入颜色，右键 / Esc 取消。
    int r = 0, g = 0, b = 0;
    if (!detail::platformPickScreenColor(&r, &g, &b)) return;
    const Color c(static_cast<uint8_t>(clampInt(r, 0, 255)), static_cast<uint8_t>(clampInt(g, 0, 255)),
                  static_cast<uint8_t>(clampInt(b, 0, 255)), color_.a);
    applyColor(c, true);
}

} // namespace nui