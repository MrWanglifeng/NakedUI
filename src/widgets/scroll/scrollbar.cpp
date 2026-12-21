#include "nakedui/widgets/scrollbar.h"

#include "nakedui/anim/anim.h"
#include "nakedui/anim/easing.h"
#include "nakedui/core/widget.h"

#include <algorithm>
#include <cmath>
#include <cstdio>

namespace nui {

namespace {
int clampI(int v, int lo, int hi) {
    if (hi < lo) return lo;
    return v < lo ? lo : (v > hi ? hi : v);
}
} // namespace

ScrollBar::ScrollBar(BarOrientation o) : orient_(o) {}

int ScrollBar::dp(int logical) const {
    const float s = host_ ? host_->scaleFactor() : 1.f;
    const int r = static_cast<int>(std::lround(static_cast<float>(logical) * s));
    return r < 1 ? 1 : r;
}

int ScrollBar::idleThickness() const { return dp(idleLogical_); }
int ScrollBar::shownThickness() const { return dp(shownLogical_); }
int ScrollBar::reserveThickness() const { return shownThickness(); }
int ScrollBar::hitThickness() const { return dp(std::max(hitLogical_, shownLogical_)); }

int ScrollBar::thickness() const {
    // 两种摆放都"静止细、悬停/拖动加宽"：预留模式只在绘制上插值，
    // 预留格子（reserveThickness）恒为 shown，这样视口宽度不随 hover 抖动。
    const float t = reveal_ < 0.f ? 0.f : (reveal_ > 1.f ? 1.f : reveal_);
    return std::max(1, static_cast<int>(std::lround(
                           static_cast<float>(idleThickness()) * (1.f - t) +
                           static_cast<float>(shownThickness()) * t)));
}

void ScrollBar::setThickness(int idleLogicalPx, int shownLogicalPx) {
    const int idle = std::max(2, idleLogicalPx);
    const int shown = std::max(idle, shownLogicalPx);
    if (idle == idleLogical_ && shown == shownLogical_) return;
    idleLogical_ = idle;
    shownLogical_ = shown;
    updateThumb();
}

void ScrollBar::setHitThickness(int logicalPx) {
    const int v = std::max(1, logicalPx);
    if (v == hitLogical_) return;
    hitLogical_ = v;
}

void ScrollBar::setPolicy(BarPolicy p) {
    if (policy_ == p) return;
    policy_ = p;
    if (p == BarPolicy::AlwaysOff) {
        dragging_ = false;
        hover_ = false;
    }
}

void ScrollBar::setOverlay(bool on) {
    if (overlay_ == on) return;
    overlay_ = on;
    reveal_ = 0.f;
    revealWanted_ = false;
}

void ScrollBar::setRange(int contentExtent, int pageExtent) {
    contentExtent_ = std::max(0, contentExtent);
    pageExtent_ = std::max(0, pageExtent);
    scrollable = maximum() > 0;
    clampValue();
    updateThumb();
}

int ScrollBar::maximum() const { return std::max(0, contentExtent_ - pageExtent_); }

int ScrollBar::pageStep() const { return std::max(1, pageExtent_ - dp(40)); }

void ScrollBar::clampValue() {
    const int m = maximum();
    if (value_ < 0) value_ = 0;
    if (value_ > m) value_ = m;
}

void ScrollBar::setValue(int v) {
    const int before = value_;
    value_ = v;
    clampValue();
    updateThumb();
    if (value_ != before) valueChanged.emit(value_);
}

void ScrollBar::setVisible(bool on) {
    if (visible == on) return;
    visible = on;
    if (!on) {
        dragging_ = false;
        hover_ = false;
        thumb = Rect();
    } else {
        updateThumb();
    }
}

void ScrollBar::layout(const Rect& trackRect, const Rect& zoneRect) {
    track = trackRect;
    zone = zoneRect;
    updateThumb();
}

void ScrollBar::updateThumb() {
    if (!visible || track.isEmpty()) {
        thumb = Rect();
        return;
    }
    const int maxV = maximum();
    const int trackLen = vertical() ? track.h : track.w;
    const int contentLen = std::max(1, contentExtent_);
    // 滑块长度按"视口 / 内容"占比，短到一定程度就钉住最小值（再短就抓不住了）
    const int minThumb = dp(26);
    int thumbLen = static_cast<int>(static_cast<double>(trackLen) * pageExtent_ / contentLen);
    thumbLen = std::min(trackLen, std::max(minThumb, thumbLen));
    const int pos = maxV > 0
                        ? static_cast<int>(static_cast<double>(trackLen - thumbLen) * value_ / maxV)
                        : 0;
    // 细滑块在预留格子里居中：加宽时向两侧长，不带着内容一起挪。
    const int bw = thickness();
    const int res = reserveThickness();
    if (vertical()) {
        const int px = track.x + (res - bw) / 2;
        thumb = Rect(px, track.y + pos, bw, thumbLen);
    } else {
        const int py = track.y + (res - bw) / 2;
        thumb = Rect(track.x + pos, py, thumbLen, bw);
    }
}

Rect ScrollBar::visualThumb() const {
    if (thumb.isEmpty()) return Rect();
    // thumb 只负责"沿轨道的位置"，它的粗细是布局期算的定值；而显形进度 reveal 是
    // 每帧都在动的动画量。绘制若直接读 thumb.w，"悬停变宽"就永远画不出来 ——
    // 厚度必须在这里按当前 reveal 现算，并居中于预留格子（加宽向两侧长）。
    Rect r = thumb;
    const int bw = thickness();
    const int res = reserveThickness();
    if (vertical()) {
        r.x = track.x + (res - bw) / 2;
        r.w = bw;
    } else {
        r.y = track.y + (res - bw) / 2;
        r.h = bw;
    }
    return r;
}

void ScrollBar::paint(Canvas& c, const Theme& t) const {
    if (!visible || thumb.isEmpty()) return;
    const ScrollBarStyle& s = styleFor(t);
    const float k = reveal_ < 0.f ? 0.f : (reveal_ > 1.f ? 1.f : reveal_);
    // 浮层条不随 reveal 显隐：静止时也以半透明细条常驻，光标进入边缘带后加宽并加深。
    const float active = dragging_ ? 1.f : hover01_;
    const Rect bar = visualThumb();
    const int radius = std::max(1, std::min(bar.w, bar.h) / 2);
    int trackA = 0;
    int thumbA = 0;
    if (overlay_) {
        const float t = k;
        trackA = static_cast<int>(s.trackAlphaIdle * t);
        thumbA = static_cast<int>(s.thumbAlphaOverlayIdle +
                                  (s.thumbAlphaOverlayActive - s.thumbAlphaOverlayIdle) * t);
    } else {
        // 轨道：随显形淡入（预留模式静止时那条格子就是纯背景，看不见，也不显得空）
        trackA = static_cast<int>((s.trackAlphaIdle + active * (s.trackAlphaActive - s.trackAlphaIdle)) * k);
        // 滑块：平时也看得见（只是细），悬停再抬亮度
        thumbA = static_cast<int>(s.thumbAlphaBase +
                                  (s.thumbAlphaIdleGain + active * (s.thumbAlphaHoverGain - s.thumbAlphaIdleGain)) * k);
    }
    if (thumbA > 255) thumbA = 255;
    if (trackA > 0) c.fillRoundRect(track, radius, s.track.withAlpha(trackA));
    // 悬停/进入边缘带只加宽提亮（浮层模式同时加深并提高不透明度）
    c.fillRoundRect(bar, radius, Color::lerp(s.thumb, s.thumbHover, hover01_).withAlpha(thumbA));
}

bool ScrollBar::press(const Point& p) {
    if (!visible || !zone.contains(p)) return false;
    // 浮层条还在隐藏态（光标刚压上来、动画没起来）时不吃点击；
    // 但光标已经停在边缘带上（hover_）就照吃 —— 捕捉靠的是这条带，不是动画
    if (overlay_ && reveal_ <= 0.35f && !hover_) return false;

    // 滑块的抓取区按整条判定带算，只保留沿着轨道方向的 thumb 范围：
    // 4dp 的细条本身只有几个像素宽，硬拿 thumb 矩形去命中基本抓不住
    const int slack = dp(2);
    const bool onThumb = vertical()
                             ? (thumb.h > 0 && p.y >= thumb.y - slack && p.y <= thumb.y + thumb.h + slack)
                             : (thumb.w > 0 && p.x >= thumb.x - slack && p.x <= thumb.x + thumb.w + slack);
    if (onThumb) {
        dragging_ = true;
        grab_ = vertical() ? p.y - thumb.y : p.x - thumb.x;
        syncReveal();
        dragStarted.emit();
        return true;
    }
    // 落在轨道上但不在滑块：翻一页（方向由按点相对滑块判断）
    const int step = pageStep();
    if (vertical()) {
        setValue(value_ + (p.y < thumb.y ? -step : step));
    } else {
        setValue(value_ + (p.x < thumb.x ? -step : step));
    }
    return true;
}

bool ScrollBar::move(const Point& p) {
    if (!dragging_ || !visible) return false;
    const int maxV = maximum();
    const int trackLen = vertical() ? track.h : track.w;
    const int thumbLen = vertical() ? thumb.h : thumb.w;
    const int span = std::max(1, trackLen - thumbLen);
    const int rel = clampI((vertical() ? p.y : p.x) - grab_ - (vertical() ? track.y : track.x), 0, span);
    setValue(static_cast<int>(static_cast<double>(rel) * maxV / span));
    return true;
}

void ScrollBar::release() {
    if (!dragging_) return;
    dragging_ = false;
    syncReveal();  // 松手后光标可能已经不在条带上 → 回到隐藏态
    dragFinished.emit();
}

void ScrollBar::setHover(bool on) {
    if (hover_ == on) return;
    hover_ = on;
    syncReveal();
}

void ScrollBar::syncReveal() {
    const bool want = hover_ || dragging_;
    if (!overlay_ && !visible) {
        // 没条子可显形：直接收回到静止态，别留着动画在跑
        if (reveal_ != 0.f) {
            if (host_) anim::cancelFor(host_);
            reveal_ = 0.f;
        }
        revealWanted_ = false;
        return;
    }
    if (want == revealWanted_) return;
    revealWanted_ = want;
    const float target = want ? 1.f : 0.f;
    if (!host_) {
        reveal_ = target;
        hover01_ = target;
        return;
    }
    const ScrollBarStyle& s = styleFor(host_->theme());
    anim::tween(&reveal_, reveal_, target, s.reveal.ms, s.reveal.ease)->attach(host_)->start();
    anim::transition(host_, hover01_, want ? 1.f : 0.f, s.hover.ms, s.hover.ease);
}

} // namespace nui
