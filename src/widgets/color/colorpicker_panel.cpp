#include "nakedui/widgets/colorpicker.h"

#include "color_internal.h"
#include "../motion_util.h"
#include "nakedui/core/visual.h"

#include <algorithm>
#include <cmath>

namespace nui {

namespace {
// 逻辑尺寸（dp）—— 对齐 PipeUI ColorPickerPanel 的 CPTune：
// SV 最小 240×180、圆角 8；滑轨槽厚 16、圆角 5，控件高 30（上下各留 3）；
// 圆形滑块半径 12（直径 24）；左列各块垂直间距 8。
constexpr int kPanelW = 240;
constexpr int kBoardH = 180;
constexpr int kBoardFrame = 3;    // 取色板外侧留给外边框的紧贴空间（dp），边框画在板外不盖住渐变色
constexpr int kLeftGap = 8;
constexpr int kSliderH = 30;
constexpr int kGrooveH = 16;
constexpr int kGrooveR = 5;
constexpr int kHandleR = 12;
constexpr int kSvRadius = 8;
constexpr int kSvCircleR = 7;
constexpr int kPresetGapTop = 8;
constexpr int kCell = 22;
constexpr int kCellGap = 4;

Color hueAt(int degrees) {
    return hsvToRgb(Hsv(static_cast<float>(degrees), 1.f, 1.f));
}

int hueBucket(float h) {
    int v = static_cast<int>(std::lround(std::fmod(std::fmod(h, 360.f) + 360.f, 360.f)));
    return std::clamp(v, 0, 359);
}
} // namespace

ColorPickerPanel::ColorPickerPanel(Widget* parent) : Widget(parent) {
    // 默认不带品牌色板（PipeUI ColorPickerPanel 只有 SV + Hue + Alpha）；需要预设的宿主自己 setPresets。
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
    const int frame = dp(kBoardFrame);
    return Rect(frame, frame, dp(kPanelW), dp(kBoardH));
}

namespace {
Rect sliderBoxRect(int leftPx, int topPx, int widthPx, int sliderH, int grooveH) {
    const int gy = topPx + (sliderH - grooveH) / 2;
    return Rect(leftPx, gy, widthPx, grooveH);
}
} // namespace

Rect ColorPickerPanel::hueRect() const {
    const Rect sv = svRect();
    const int top = sv.bottom() + dp(kLeftGap);
    return sliderBoxRect(sv.x, top, sv.w, dp(kSliderH), dp(kGrooveH));
}

Rect ColorPickerPanel::alphaRect() const {
    const Rect sv = svRect();
    const int hueBoxTop = sv.bottom() + dp(kLeftGap);
    const int alphaBoxTop = hueBoxTop + dp(kSliderH) + dp(kLeftGap);
    return sliderBoxRect(sv.x, alphaBoxTop, sv.w, dp(kSliderH), dp(kGrooveH));
}

int ColorPickerPanel::presetCount() const {
    return static_cast<int>(presets_.size());
}

Rect ColorPickerPanel::presetRect(int index) const {
    if (index < 0 || index >= presetCount()) return Rect();
    const Rect sv = svRect();
    const int cols = presetColumns();
    const int margin = sv.x + (sv.w - (cols * dp(kCell) + (cols - 1) * dp(kCellGap))) / 2;
    const Rect last = alphaVisible_ ? alphaRect() : hueRect();
    const int top = last.y + dp(kGrooveH) / 2 + dp(kSliderH) / 2 + dp(kPresetGapTop);
    const int col = index % cols;
    const int row = index / cols;
    return Rect(margin + col * (dp(kCell) + dp(kCellGap)), top + row * (dp(kCell) + dp(kCellGap)), dp(kCell),
                dp(kCell));
}

Size ColorPickerPanel::sizeHint() const {
    int h = svRect().bottom() + dp(kLeftGap) + dp(kSliderH);
    if (alphaVisible_) h += dp(kLeftGap) + dp(kSliderH);
    const int n = presetCount();
    if (n > 0) {
        const int rows = (n + presetColumns() - 1) / presetColumns();
        h += dp(kPresetGapTop) + rows * dp(kCell) + (rows - 1) * dp(kCellGap);
    }
    return Size(dp(kPanelW) + dp(kBoardFrame) * 2, h);
}

// ---------------------------------------------------------------- 状态

Color ColorPickerPanel::computeColor() const {
    return hsvToRgb(hsv_, alpha_);
}

void ColorPickerPanel::syncFromColor(const Color& c) {
    Hsv nh = rgbToHsv(c);
    if (nh.s <= 0.0001f) nh.h = hsv_.h;
    if (nh.v <= 0.0001f) {
        nh.h = hsv_.h;
        nh.s = hsv_.s;
    }
    hsv_ = nh;
    alpha_ = c.a;
    color_ = c;
}

namespace {
float ratioFromX(const Rect& groove, int x, int radius, int sliderH) {
    const int track = std::max(1, groove.w - 2 * radius);
    const float t = static_cast<float>(x - (groove.x + radius)) / static_cast<float>(track);
    return std::clamp(t, 0.f, 1.f);
}
} // namespace

void ColorPickerPanel::applySv(const Point& p) {
    const Rect sv = svRect();
    const float s = sv.w <= 1 ? 0.f : static_cast<float>(p.x - sv.x) / static_cast<float>(sv.w - 1);
    const float v = sv.h <= 1 ? 0.f : 1.f - static_cast<float>(p.y - sv.y) / static_cast<float>(sv.h - 1);
    hsv_.s = std::clamp(s, 0.f, 1.f);
    hsv_.v = std::clamp(v, 0.f, 1.f);
    color_ = computeColor();

    Rect dirty = sv;
    dirty = dirty.adjusted(-(dp(kSvCircleR) + 2), -(dp(kSvCircleR) + 2), -(dp(kSvCircleR) + 2),
                           -(dp(kSvCircleR) + 2));
    update(dirty);
    if (alphaVisible_) update(alphaRect().adjusted(0, -dp(kHandleR), 0, -dp(kHandleR)));
    colorChanged.emit(color_);
}

void ColorPickerPanel::applyHue(const Point& p) {
    const Rect gr = hueRect();
    const float t = ratioFromX(gr, p.x, dp(kHandleR), dp(kSliderH));
    hsv_.h = t * 359.f;
    color_ = computeColor();

    Rect dirty = svRect();
    dirty = dirty.adjusted(-(dp(kSvCircleR) + 2), -(dp(kSvCircleR) + 2), -(dp(kSvCircleR) + 2),
                           -(dp(kSvCircleR) + 2));
    update(dirty);
    update(gr.adjusted(-dp(kHandleR), -dp(kHandleR), -dp(kHandleR), -dp(kHandleR)));
    if (alphaVisible_) update(alphaRect().adjusted(0, -dp(kHandleR), 0, -dp(kHandleR)));
    colorChanged.emit(color_);
}

void ColorPickerPanel::applyAlpha(const Point& p) {
    const Rect gr = alphaRect();
    const float t = ratioFromX(gr, p.x, dp(kHandleR), dp(kSliderH));
    alpha_ = static_cast<int>(t * 255.f + 0.5f);
    color_ = computeColor();

    update(gr.adjusted(-dp(kHandleR), -dp(kHandleR), -dp(kHandleR), -dp(kHandleR)));
    colorChanged.emit(color_);
}

// ---------------------------------------------------------------- 绘制

namespace {
void paintSliderHandleHue(Canvas& c, const Point& center, int radius, const Color& fill) {
    const Color outline = Color::rgb(60, 60, 64);
    c.fillEllipse(Rect(center.x - radius, center.y - radius, radius * 2, radius * 2), fill);
    c.strokeEllipse(Rect(center.x - radius, center.y - radius, radius * 2, radius * 2), outline, 2);
    c.strokeEllipse(Rect(center.x - radius + 2, center.y - radius + 2, (radius - 2) * 2, (radius - 2) * 2),
                    Color::rgb(255, 255, 255), 2);
}
} // namespace

void ColorPickerPanel::paint(Canvas& c) {
    const Theme& t = theme();
    const Rect sv = svRect();
    const Rect hue = hueRect();
    const Rect al = alphaRect();
    // Canvas 圆角参数统一用逻辑 dp：SV 板 / 轨道 / 预设色格都不能先 dp 再交给画布。
    const int svR = std::max(0, kSvRadius);

    // ---- SV 板：白→纯色（横）、透明→黑（竖），圆角 8 ----
    const Color pure = hueAt(hueBucket(hsv_.h));
    c.fillRoundRect(sv, svR, Brush::linear(sv, false).stop(0.f, Color::rgb(255, 255, 255)).stop(1.f, pure));
    c.fillRoundRect(sv, svR, Brush::linear(sv, true)
                                   .stop(0.f, Color::rgba(0, 0, 0, 0))
                                   .stop(1.f, Color::rgba(0, 0, 0, 255)));
    // 外框画在取色板外侧（Outer）：内沿紧贴渐变色板，边框完全在板外，不再压住取色区域。
    // 宽度按逻辑 2dp 传入，由 Canvas 的 Outer 路径统一乘缩放因子，高 DPI 下保持 2dp。
    const int svBorderPx = 2;
    c.strokeRoundRect(sv, svR, t.border, svBorderPx, StrokeAlign::Outer);

    // 选择光标：圆半径 7，白色 2px 描边 + 内填当前色 + 暗描边（PipeUI SvPickArea）
    const int cr = dp(kSvCircleR);
    const int mx = std::clamp(sv.x + 1 + static_cast<int>(hsv_.s * static_cast<float>(sv.w - 3) + 0.5f),
                              sv.x + 1 + cr, sv.right() - 2 - cr);
    const int my = std::clamp(sv.y + 1 + static_cast<int>((1.f - hsv_.v) * static_cast<float>(sv.h - 3) + 0.5f),
                              sv.y + 1 + cr, sv.bottom() - 2 - cr);
    const Rect cursor(mx - cr, my - cr, cr * 2, cr * 2);
    c.fillEllipse(cursor, hsvToRgb(Hsv(hsv_.h, hsv_.s, hsv_.v), 255));
    c.strokeEllipse(cursor, Color::rgb(255, 255, 255), 2);
    c.strokeEllipse(Rect(cursor.x - 1, cursor.y - 1, cursor.w + 2, cursor.h + 2), Color::rgba(0, 0, 0, 120), 1);

    // ---- Hue 滑轨：槽厚 16、圆角 5，红→黄→绿→青→蓝→品红→红 ----
    const int grR = std::max(0, kGrooveR);
    const int hr = dp(kHandleR);
    c.save();
    c.clipRoundRect(hue, grR);
    c.fillRect(hue, Brush::linear(hue, false)
                         .stop(0.f, hueAt(0))
                         .stop(1.f / 6.f, hueAt(60))
                         .stop(2.f / 6.f, hueAt(120))
                         .stop(3.f / 6.f, hueAt(180))
                         .stop(4.f / 6.f, hueAt(240))
                         .stop(5.f / 6.f, hueAt(300))
                         .stop(1.f, hueAt(360)));
    c.restore();
    c.strokeRoundRect(hue, grR, Color::rgba(80, 80, 80, 180), visualStroke(c, 1));
    {
        const float ratio = std::clamp(hsv_.h / 359.f, 0.f, 1.f);
        const int track = std::max(0, hue.w - 2 * hr);
        const int cx = hue.x + hr + static_cast<int>(ratio * static_cast<float>(track) + 0.5f);
        const int cy = hue.y + hue.h / 2;
        const Color hf = hueAt(hueBucket(hsv_.h));
        paintSliderHandleHue(c, Point(cx, cy), hr, hf);
    }

    // ---- Alpha 滑轨：棋盘格底 + 当前色 alpha 0→255 渐变；滑块内含棋盘格+alpha 色 ----
    if (alphaVisible_) {
        c.save();
        c.clipRoundRect(al, grR);
        detail::paintChecker(c, al, dp(6));
        const Color rgb = computeColor();
        c.fillRect(al, Brush::linear(al, false).stop(0.f, rgb.withAlpha(0)).stop(1.f, rgb.withAlpha(255)));
        c.restore();
        c.strokeRoundRect(al, grR, Color::rgba(80, 80, 80, 180), visualStroke(c, 1));

        const float ratio = std::clamp(static_cast<float>(alpha_) / 255.f, 0.f, 1.f);
        const int track = std::max(0, al.w - 2 * hr);
        const int cx = al.x + hr + static_cast<int>(ratio * static_cast<float>(track) + 0.5f);
        const int cy = al.y + al.h / 2;
        const Rect hb(cx - hr, cy - hr, hr * 2, hr * 2);
        c.save();
        c.clipRoundRect(hb, hr);
        detail::paintChecker(c, hb, dp(4));
        c.fillRect(hb, rgb.withAlpha(static_cast<int>(ratio * 255.f + 0.5f)));
        c.restore();
        c.strokeEllipse(hb, Color::rgb(60, 60, 64), 2);
        c.strokeEllipse(Rect(cx - hr + 2, cy - hr + 2, (hr - 2) * 2, (hr - 2) * 2), Color::rgb(255, 255, 255), 2);
    }

    // ---- 可选预设色格（默认没有；宿主 setPresets 才出现）----
    for (int i = 0; i < presetCount(); ++i) {
        const Rect r = presetRect(i);
        const Color pc = presets_[static_cast<size_t>(i)];
        if (pc.a < 255) detail::paintChecker(c, r, dp(6));
        const bool selected = pc == color_;
        const SurfaceGeometry pg =
            makeSurfaceGeometry(r, 3, selected ? 2 : 1, true, c.scaleFactor());
        c.fillRoundRect(pg.fill, pg.fillRadius, pc);
        paintSurfaceBorder(c, pg, selected ? Color::rgb(255, 255, 255) : t.border);
    }
}

// ---------------------------------------------------------------- 悬停 / 光效

int ColorPickerPanel::partAt(const Point& p, int* presetIndex) const {
    if (presetIndex) *presetIndex = -1;
    for (int i = 0; i < presetCount(); ++i) {
        if (presetRect(i).contains(p)) {
            if (presetIndex) *presetIndex = i;
            return 0;
        }
    }
    if (svRect().contains(p)) return 1;
    const auto hitsSlider = [&](const Rect& groove) {
        return groove.adjusted(0, -dp(kHandleR), 0, -dp(kHandleR)).contains(p);
    };
    if (hitsSlider(hueRect())) return 2;
    if (alphaVisible_ && hitsSlider(alphaRect())) return 3;
    return 0;
}

void ColorPickerPanel::updateHoverAt(const Point& p) {
    int pi = -1;
    const int part = partAt(p, &pi);
    if (part == hoverPart_ && pi == hoverPreset_) return;
    hoverPart_ = part;
    hoverPreset_ = pi;
    if (part != 0) {
        lastHoverPart_ = part;
        lastHoverPreset_ = -1;
    } else if (pi >= 0) {
        lastHoverPart_ = 0;
        lastHoverPreset_ = pi;
    }
    const Motion m{theme().motionFastMs, ease::outCubic()};
    if (part != 0 || pi >= 0) detail::fadeIn01(this, hover01_, m);
    else detail::animate01(this, hover01_, false, m);
    update();
}

void ColorPickerPanel::leaveEvent() {
    if (grab_ != Grab::None) return;
    if (hoverPart_ == 0 && hoverPreset_ < 0 && hover01_ <= 0.001f) return;
    hoverPart_ = 0;
    hoverPreset_ = -1;
    detail::animate01(this, hover01_, false, Motion{theme().motionFastMs, ease::outCubic()});
    update();
}

bool ColorPickerPanel::focusGlow(FocusGlowSpec& out) const {
    if (!isVisible() || !isEnabled()) return false;
    int part = 0;
    int preset = -1;
    if (grab_ == Grab::Sv) part = 1;
    else if (grab_ == Grab::Hue) part = 2;
    else if (grab_ == Grab::Alpha) part = 3;
    else if (hoverPart_ != 0 || hoverPreset_ >= 0) {
        part = hoverPart_;
        preset = hoverPreset_;
    } else {
        part = lastHoverPart_;
        preset = lastHoverPreset_;
    }
    if (part == 0 && preset < 0) return false;
    const float strength = std::max(hover01_ * 0.45f, grab_ != Grab::None ? 0.85f : 0.f);
    if (strength <= 0.001f) return false;
    const Color glow = theme().focusRing;
    if (glow.a <= 0) return false;
    Rect target;
    int radius = 0;
    if (part == 1) {
        const Rect sv = svRect();
        const int cr = dp(kSvCircleR);
        const int mx = std::clamp(sv.x + 1 + static_cast<int>(hsv_.s * static_cast<float>(sv.w - 3) + 0.5f),
                                  sv.x + 1 + cr, sv.right() - 2 - cr);
        const int my = std::clamp(sv.y + 1 + static_cast<int>((1.f - hsv_.v) * static_cast<float>(sv.h - 3) + 0.5f),
                                  sv.y + 1 + cr, sv.bottom() - 2 - cr);
        target = Rect(mx - cr, my - cr, cr * 2, cr * 2);
        radius = kSvCircleR;
    } else if (part == 2 || part == 3) {
        const Rect gr = part == 2 ? hueRect() : alphaRect();
        const int hr = dp(kHandleR);
        const float ratio = part == 2 ? std::clamp(hsv_.h / 359.f, 0.f, 1.f)
                                     : std::clamp(static_cast<float>(alpha_) / 255.f, 0.f, 1.f);
        const int track = std::max(0, gr.w - 2 * hr);
        const int cx = gr.x + hr + static_cast<int>(ratio * static_cast<float>(track) + 0.5f);
        const int cy = gr.y + gr.h / 2;
        target = Rect(cx - hr, cy - hr, hr * 2, hr * 2);
        radius = kHandleR;
    } else {
        target = presetRect(preset);
        radius = 3;
    }
    if (target.isEmpty()) return false;
    out.rect = target;
    // target 是像素矩形，radius 已经是逻辑 dp（与 paint / Window 的共同口径一致）。
    out.radius = std::max(1, radius);
    out.color = glow;
    out.strength = std::min(strength, 0.95f);
    return true;
}

// ---------------------------------------------------------------- 输入

bool ColorPickerPanel::mousePressEvent(MouseEvent& e) {
    if (e.button() != MouseButton::Left) return false;
    const Point p = e.pos();
    hoverPart_ = 0;
    hoverPreset_ = -1;
    if (svRect().contains(p)) {
        grab_ = Grab::Sv;
        applySv(p);
        e.accept();
        return true;
    }
    // 滑轨命中区按圆形滑块外接框（槽上下各外扩 handle 半径）判断
    const auto hitsSlider = [&](const Rect& groove) {
        const Rect hit = groove.adjusted(0, -dp(kHandleR), 0, -dp(kHandleR));
        return hit.contains(p);
    };
    if (hitsSlider(hueRect())) {
        grab_ = Grab::Hue;
        applyHue(p);
        e.accept();
        return true;
    }
    if (alphaVisible_ && hitsSlider(alphaRect())) {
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
    if (grab_ == Grab::None) {
        updateHoverAt(e.pos());
        return false;
    }
    if ((e.buttons() & LeftButton) == 0) {
        grab_ = Grab::None;
        updateHoverAt(e.pos());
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
    updateHoverAt(e.pos());
    colorCommitted.emit(color_);
    e.accept();
    return true;
}

} // namespace nui