#include "nakedui/widgets/colorpicker.h"

#include "color_internal.h"
#include "nakedui/core/visual.h"

#include <algorithm>
#include <cmath>

namespace nui {

namespace {
// 逻辑尺寸（dp）。面板宽度固定，宿主按 sizeHint 排即可。
constexpr int kPanelW = 232;
constexpr int kBoardH = 150;
constexpr int kGap = 10;
constexpr int kBarH = 12;
constexpr int kBarGap = 6;
constexpr int kPresetGapTop = 12;
constexpr int kCell = 22;
constexpr int kCellGap = 4;
constexpr int kMarkerR = 6;

Color hueAt(int degrees) {
    return hsvToRgb(Hsv(static_cast<float>(degrees), 1.f, 1.f));
}
} // namespace

ColorPickerPanel::ColorPickerPanel(Widget* parent) : Widget(parent) {
    // 预设：中性色 + 一轮色相。够用就好，不给"品牌色板"留位置（那是宿主的事）
    presets_ = {
        Color::fromHex(0x000000), Color::fromHex(0x40464F), Color::fromHex(0x8A919C),
        Color::fromHex(0xD0D4DA), Color::fromHex(0xFFFFFF), Color::fromHex(0xE81123),
        Color::fromHex(0xE8A33D), Color::fromHex(0xF2E750), Color::fromHex(0x2FC18C),
        Color::fromHex(0x2EC4B6), Color::fromHex(0x3AC7E8), Color::fromHex(0x4C8DFF),
        Color::fromHex(0x6C5CE7), Color::fromHex(0xA55EEA), Color::fromHex(0xE84393),
        Color::fromHex(0xB03060),
    };
    color_ = Color::fromHex(0x4C8DFF);
    syncFromColor(color_);
}

void ColorPickerPanel::setColor(const Color& c) {
    syncFromColor(c);
    update();
}

void ColorPickerPanel::setAlphaVisible(bool on) {
    if (alphaVisible_ == on) return;
    alphaVisible_ = on;
    updateGeometry();
    update();
}

void ColorPickerPanel::setPresets(std::vector<Color> colors) {
    presets_ = std::move(colors);
    updateGeometry();
    update();
}

// ---------------------------------------------------------------- 几何

Rect ColorPickerPanel::svRect() const {
    return Rect(0, 0, dp(kPanelW), dp(kBoardH));
}

Rect ColorPickerPanel::hueRect() const {
    const int y = dp(kBoardH) + dp(kGap);
    return Rect(0, y, dp(kPanelW), dp(kBarH));
}

Rect ColorPickerPanel::alphaRect() const {
    const int y = hueRect().bottom() + dp(kBarGap);
    return Rect(0, y, dp(kPanelW), dp(kBarH));
}

int ColorPickerPanel::presetCount() const {
    return static_cast<int>(presets_.size());
}

Rect ColorPickerPanel::presetRect(int index) const {
    if (index < 0 || index >= presetCount()) return Rect();
    const int cols = presetColumns();
    const int margin = (dp(kPanelW) - (cols * dp(kCell) + (cols - 1) * dp(kCellGap))) / 2;
    const int top = (alphaVisible_ ? alphaRect().bottom() : hueRect().bottom()) + dp(kPresetGapTop);
    const int col = index % cols;
    const int row = index / cols;
    return Rect(margin + col * (dp(kCell) + dp(kCellGap)), top + row * (dp(kCell) + dp(kCellGap)), dp(kCell),
                dp(kCell));
}

Size ColorPickerPanel::sizeHint() const {
    int h = (alphaVisible_ ? alphaRect().bottom() : hueRect().bottom()) + dp(kPresetGapTop);
    const int n = presetCount();
    if (n > 0) {
        const int rows = (n + presetColumns() - 1) / presetColumns();
        h += rows * dp(kCell) + (rows - 1) * dp(kCellGap);
    } else {
        h -= dp(kPresetGapTop);
    }
    return Size(dp(kPanelW), h);
}

// ---------------------------------------------------------------- 状态

Color ColorPickerPanel::computeColor() const {
    return hsvToRgb(hsv_, alpha_);
}

void ColorPickerPanel::syncFromColor(const Color& c) {
    Hsv nh = rgbToHsv(c);
    // 灰阶/纯黑里读不出色相和饱和度：保留上一次的值，否则拖回明度时色相跳回红
    if (nh.s <= 0.0001f) nh.h = hsv_.h;
    if (nh.v <= 0.0001f) {
        nh.h = hsv_.h;
        nh.s = hsv_.s;
    }
    hsv_ = nh;
    alpha_ = c.a;
    color_ = c;  // 精确保留输入值，不拿往返结果覆盖（误差 1 也不该在 setColor 时出现）
}

void ColorPickerPanel::applySv(const Point& p) {
    const Rect sv = svRect();
    const float s = sv.w <= 1 ? 0.f : static_cast<float>(p.x - sv.x) / static_cast<float>(sv.w - 1);
    const float v = sv.h <= 1 ? 0.f : 1.f - static_cast<float>(p.y - sv.y) / static_cast<float>(sv.h - 1);
    hsv_.s = std::clamp(s, 0.f, 1.f);
    hsv_.v = std::clamp(v, 0.f, 1.f);
    color_ = computeColor();

    // 只脏色板（含指示器）和透明度条（它的预览色跟着变），预设格/底板不动
    Rect dirty = sv;
    dirty = dirty.adjusted(-(dp(kMarkerR) + 2), -(dp(kMarkerR) + 2), dp(kMarkerR) + 2, dp(kMarkerR) + 2);
    update(dirty);
    if (alphaVisible_) update(alphaRect());
    colorChanged.emit(color_);
}

void ColorPickerPanel::applyHue(const Point& p) {
    const Rect hue = hueRect();
    const float t = hue.w <= 1 ? 0.f : static_cast<float>(p.x - hue.x) / static_cast<float>(hue.w - 1);
    hsv_.h = std::clamp(t, 0.f, 0.9999f) * 360.f;
    color_ = computeColor();

    Rect dirty = svRect();
    dirty = dirty.adjusted(-(dp(kMarkerR) + 2), -(dp(kMarkerR) + 2), dp(kMarkerR) + 2, dp(kMarkerR) + 2);
    update(dirty);
    Rect hd = hue;
    hd = hd.adjusted(-dp(6), -dp(4), dp(6), dp(4));
    update(hd);
    if (alphaVisible_) update(alphaRect());
    colorChanged.emit(color_);
}

void ColorPickerPanel::applyAlpha(const Point& p) {
    const Rect al = alphaRect();
    const float t = al.w <= 1 ? 0.f : static_cast<float>(p.x - al.x) / static_cast<float>(al.w - 1);
    alpha_ = static_cast<int>(std::clamp(t, 0.f, 1.f) * 255.f + 0.5f);
    color_ = computeColor();

    Rect hd = al;
    hd = hd.adjusted(-dp(6), -dp(4), dp(6), dp(4));
    update(hd);
    colorChanged.emit(color_);
}

// ---------------------------------------------------------------- 绘制

void ColorPickerPanel::paint(Canvas& c) {
    const Theme& t = theme();
    const Rect sv = svRect();
    const Rect hue = hueRect();
    const Rect al = alphaRect();
    const int radius = dp(4);

    // ---- 饱和度/明度板：白 → 纯色（横），透明 → 黑（竖）----
    const Color pure = hueAt(static_cast<int>(hsv_.h));
    c.fillRoundRect(sv, radius,
                    Brush::linear(sv, false).stop(0.f, Color::rgb(255, 255, 255)).stop(1.f, pure));
    c.fillRoundRect(sv, radius,
                    Brush::linear(sv, true)
                        .stop(0.f, Color::rgba(0, 0, 0, 0))
                        .stop(1.f, Color::rgba(0, 0, 0, 255)));
    c.strokeRoundRect(Rect::fromLTRB(sv.left(), sv.top(), sv.right() - 1, sv.bottom() - 1), radius, t.border,
                      visualStroke(c, 1));

    // 指示器中心夹进板内：v=1 / s=0 时圆心原本会落在边界上，白圈被切掉半个很难看
    const int mr = dp(kMarkerR);
    const int mx = std::clamp(sv.x + static_cast<int>(hsv_.s * static_cast<float>(sv.w - 1) + 0.5f), sv.x + mr,
                              sv.right() - 1 - mr);
    const int my = std::clamp(sv.y + static_cast<int>((1.f - hsv_.v) * static_cast<float>(sv.h - 1) + 0.5f),
                              sv.y + mr, sv.bottom() - 1 - mr);
    detail::paintRingMarker(c, Point(mx, my), mr, Color::rgb(255, 255, 255), Color::rgba(0, 0, 0, 140));

    // ---- 色相条：两段四色标（四色标上限下最接近连续色相）----
    c.save();
    c.clipRoundRect(hue, radius);
    const Rect left(hue.x, hue.y, hue.w / 2, hue.h);
    const Rect right(hue.x + hue.w / 2, hue.y, hue.w - hue.w / 2, hue.h);
    c.fillRect(left, Brush::linear(left, false)
                         .stop(0.f, hueAt(0))
                         .stop(1.f / 3.f, hueAt(60))
                         .stop(2.f / 3.f, hueAt(120))
                         .stop(1.f, hueAt(180)));
    c.fillRect(right, Brush::linear(right, false)
                          .stop(0.f, hueAt(180))
                          .stop(1.f / 3.f, hueAt(240))
                          .stop(2.f / 3.f, hueAt(300))
                          .stop(1.f, hueAt(360)));
    c.restore();
    c.strokeRoundRect(Rect::fromLTRB(hue.left(), hue.top(), hue.right() - 1, hue.bottom() - 1), radius,
                      t.border, visualStroke(c, 1));
    {
        const int x = hue.x + static_cast<int>(hsv_.h / 360.f * static_cast<float>(hue.w - 1) + 0.5f);
        detail::paintBarMarker(c, hue, x, Color::rgb(255, 255, 255), Color::rgba(0, 0, 0, 150));
    }

    // ---- 透明度条：棋盘格 + 从 0 到 255 的渐变 ----
    if (alphaVisible_) {
        c.save();
        c.clipRoundRect(al, radius);
        detail::paintChecker(c, al, dp(6));
        const Color rgb = computeColor();
        c.fillRect(al, Brush::linear(al, false)
                           .stop(0.f, rgb.withAlpha(0))
                           .stop(1.f, rgb.withAlpha(255)));
        c.restore();
        c.strokeRoundRect(Rect::fromLTRB(al.left(), al.top(), al.right() - 1, al.bottom() - 1), radius,
                          t.border, visualStroke(c, 1));
        const int x = al.x + static_cast<int>(static_cast<float>(alpha_) / 255.f * static_cast<float>(al.w - 1) + 0.5f);
        detail::paintBarMarker(c, al, x, Color::rgb(255, 255, 255), Color::rgba(0, 0, 0, 150));
    }

    // ---- 预设色格 ----
    for (int i = 0; i < presetCount(); ++i) {
        const Rect r = presetRect(i);
        const Color pc = presets_[static_cast<size_t>(i)];
        // 只有本身半透明的预设才铺棋盘格：不透明的色块铺了也看不见，白付十几条指令
        if (pc.a < 255) detail::paintChecker(c, r, dp(6));
        c.fillRoundRect(r, dp(3), pc);
        const bool selected = pc == color_;
        c.strokeRoundRect(r, dp(3), selected ? Color::rgb(255, 255, 255) : t.border,
                          visualStroke(c, selected ? 2 : 1));
    }
}

// ---------------------------------------------------------------- 输入

bool ColorPickerPanel::mousePressEvent(MouseEvent& e) {
    if (e.button() != MouseButton::Left) return false;
    const Point p = e.pos();
    if (svRect().contains(p)) {
        grab_ = Grab::Sv;
        applySv(p);
        e.accept();
        return true;
    }
    if (hueRect().contains(p)) {
        grab_ = Grab::Hue;
        applyHue(p);
        e.accept();
        return true;
    }
    if (alphaVisible_ && alphaRect().contains(p)) {
        grab_ = Grab::Alpha;
        applyAlpha(p);
        e.accept();
        return true;
    }
    for (int i = 0; i < presetCount(); ++i) {
        if (!presetRect(i).contains(p)) continue;
        syncFromColor(presets_[static_cast<size_t>(i)]);
        update();
        colorChanged.emit(color_);
        colorCommitted.emit(color_);
        e.accept();
        return true;
    }
    return false;
}

bool ColorPickerPanel::mouseMoveEvent(MouseEvent& e) {
    if (grab_ == Grab::None) return false;
    if ((e.buttons() & LeftButton) == 0) {
        // 鼠标在面板外松开时收不到 release：用"移动时左键已抬起"兜底
        grab_ = Grab::None;
        return false;
    }
    switch (grab_) {
    case Grab::Sv: applySv(e.pos()); break;
    case Grab::Hue: applyHue(e.pos()); break;
    case Grab::Alpha: applyAlpha(e.pos()); break;
    default: break;
    }
    e.accept();
    return true;
}

bool ColorPickerPanel::mouseReleaseEvent(MouseEvent& e) {
    if (grab_ == Grab::None) return false;
    grab_ = Grab::None;
    colorCommitted.emit(color_);
    e.accept();
    return true;
}

} // namespace nui
