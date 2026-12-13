#include "display_list_canvas.h"

#include "nakedui/font.h"

#include <algorithm>
#include <cstdlib>

namespace nui {

DisplayListCanvas::DisplayListCanvas(DisplayList& list, const Rect& bounds, float scale)
    : list_(list), cur_(&list), scale_(scale), clip_(bounds), bounds_(bounds) {}

void DisplayListCanvas::save() {
    State st;
    st.origin = origin_;
    st.clip = clip_;
    st.roundCount = roundCount_;
    for (int i = 0; i < 2; ++i) st.rounds[i] = rounds_[i];
    stack_.push_back(st);
}

void DisplayListCanvas::restore() {
    if (stack_.empty()) return;
    origin_ = stack_.back().origin;
    clip_ = stack_.back().clip;
    roundCount_ = stack_.back().roundCount;
    for (int i = 0; i < 2; ++i) rounds_[i] = stack_.back().rounds[i];
    stack_.pop_back();
}

void DisplayListCanvas::translate(int dx, int dy) {
    origin_.x += dx;
    origin_.y += dy;
}

void DisplayListCanvas::clipRect(const Rect& r) { clip_ = toDevice(r).intersected(clip_); }

void DisplayListCanvas::clipRoundRect(const Rect& r, int radius) {
    const Rect d = toDevice(r);
    if (d.isEmpty()) return;
    clip_ = clip_.intersected(d);
    const float rad = static_cast<float>(dp(radius));
    if (rad <= 0.f) return;
    // 只留两层：第三层起退化成矩形裁剪（调用方最多是"卡片 > 内部小圆角"）
    if (roundCount_ < 2) {
        rounds_[roundCount_].rect = d;
        rounds_[roundCount_].radius = rad;
        ++roundCount_;
    }
}

void DisplayListCanvas::beginOpacity(float alpha) {
    // alpha >= 1 不产生离屏（渲染器那边 op 也不回落）；但要记一笔，
    // 保证 begin/end 的配对永远对得上，不会把 Pop 补到别人头上。
    if (alpha >= 0.999f) {
        opacityStack_.push_back(false);
        return;
    }
    DrawCmd& c = push(CmdType::PushOpacity);
    c.opacity = alpha < 0.f ? 0.f : alpha;
    opacityStack_.push_back(true);
}

void DisplayListCanvas::endOpacity() {
    if (opacityStack_.empty()) return;
    const bool pushed = opacityStack_.back();
    opacityStack_.pop_back();
    if (pushed) push(CmdType::PopOpacity);
}

bool DisplayListCanvas::visible(const Rect& deviceRect) const {
    return !deviceRect.isEmpty() && !deviceRect.intersected(clip_).isEmpty();
}

DrawCmd& DisplayListCanvas::push(CmdType t) {
    DrawCmd& c = cur_->push(t);
    c.clip = clip_;
    // 圆角裁剪跟着每条指令走：渲染器据此挂遮罩，指令之间互不干扰
    c.roundCount = roundCount_;
    for (int i = 0; i < roundCount_ && i < 2; ++i) c.rounds[i] = rounds_[i];
    return c;
}

// ---------------------------------------------------------------- 图层

bool DisplayListCanvas::beginLayer(int layerId, const Rect& localRect) {
    if (localRect.w <= 0 || localRect.h <= 0) return false;
    // 不支持嵌套：内层退回直接画，最终被外层一起烘焙进同一张位图（结果等价）
    if (!layerStack_.empty()) return false;

    auto& slot = layerPool_[layerId];
    if (!slot) slot = std::make_shared<DisplayList>();
    slot->clear();

    LayerFrame f;
    f.id = layerId;
    f.deviceRect = toDevice(localRect);
    f.prevOrigin = origin_;
    f.prevClip = clip_;
    f.prevRoundCount = roundCount_;
    for (int i = 0; i < 2; ++i) f.prevRounds[i] = rounds_[i];
    f.owned = slot;
    layerStack_.push_back(f);

    cur_ = slot.get();
    // 图层内部以 localRect 左上角为原点，坐标系与控件本地坐标一致，
    // 于是"控件没变、只是被平移"时整层内容完全一致，可以命中缓存。
    origin_ = Point(-localRect.x, -localRect.y);
    clip_ = Rect(0, 0, localRect.w, localRect.h);
    roundCount_ = 0;
    return true;
}

void DisplayListCanvas::endLayer() {
    if (layerStack_.empty()) return;

    LayerFrame f = layerStack_.back();
    layerStack_.pop_back();

    cur_ = layerStack_.empty() ? &list_ : layerStack_.back().owned.get();
    origin_ = f.prevOrigin;
    clip_ = f.prevClip;
    roundCount_ = f.prevRoundCount;
    for (int i = 0; i < 2; ++i) rounds_[i] = f.prevRounds[i];

    // 整块都在裁剪区外：连这条指令都不用记（子列表下一帧会被复用池清掉）
    if (f.deviceRect.intersected(f.prevClip).isEmpty()) return;

    DrawCmd& c = push(CmdType::Layer);
    c.rect = f.deviceRect;
    c.layerId = f.id;
    c.layer = f.owned;
}

void DisplayListCanvas::fillRect(const Rect& r, const Brush& b) {
    if (!b.valid()) return;
    if (b.kind == BrushKind::Solid) {
        fillRect(r, b.color);
        return;
    }
    const Rect d = toDevice(r);
    if (!visible(d)) return;
    DrawCmd& cmd = push(CmdType::FillRect);
    cmd.rect = d;
    cmd.brush = b.toDevice(origin_);
}

void DisplayListCanvas::fillRoundRect(const Rect& r, int radius, const Brush& b) {
    if (!b.valid()) return;
    if (b.kind == BrushKind::Solid) {
        fillRoundRect(r, radius, b.color);
        return;
    }
    const Rect d = toDevice(r);
    if (!visible(d)) return;
    DrawCmd& cmd = push(CmdType::FillRoundRect);
    cmd.rect = d;
    cmd.radius = static_cast<float>(dp(radius));
    cmd.brush = b.toDevice(origin_);
}

void DisplayListCanvas::fillEllipse(const Rect& r, const Brush& b) {
    if (!b.valid()) return;
    if (b.kind == BrushKind::Solid) {
        fillEllipse(r, b.color);
        return;
    }
    const Rect d = toDevice(r);
    if (!visible(d)) return;
    DrawCmd& cmd = push(CmdType::FillEllipse);
    cmd.rect = d;
    cmd.brush = b.toDevice(origin_);
}

void DisplayListCanvas::fillRect(const Rect& r, const Color& c) {
    const Rect d = toDevice(r).intersected(clip_);
    if (d.isEmpty()) return;
    DrawCmd& cmd = push(CmdType::FillRect);
    cmd.rect = d;
    cmd.color = c;
}

void DisplayListCanvas::fillRoundRect(const Rect& r, int radius, const Color& c) {
    const Rect d = toDevice(r);
    if (!visible(d)) return;
    DrawCmd& cmd = push(CmdType::FillRoundRect);
    cmd.rect = d;
    cmd.radius = static_cast<float>(dp(radius));
    cmd.color = c;
}

void DisplayListCanvas::strokeRect(const Rect& r, const Color& c, int width) {
    const Rect d = toDevice(r);
    if (!visible(d)) return;
    DrawCmd& cmd = push(CmdType::StrokeRect);
    cmd.rect = d;
    cmd.thickness = static_cast<float>(width < 1 ? 1 : width);
    cmd.color = c;
}

void DisplayListCanvas::strokeRoundRect(const Rect& r, int radius, const Color& c, int width) {
    const Rect d = toDevice(r);
    if (!visible(d)) return;
    DrawCmd& cmd = push(CmdType::StrokeRoundRect);
    cmd.rect = d;
    cmd.radius = static_cast<float>(dp(radius));
    cmd.thickness = static_cast<float>(width < 1 ? 1 : width);
    cmd.color = c;
}

void DisplayListCanvas::drawLine(const Point& a, const Point& b, const Color& c, int width) {
    const Point p0 = toDevice(a);
    const Point p1 = toDevice(b);
    const Rect bound(std::min(p0.x, p1.x), std::min(p0.y, p1.y), std::abs(p1.x - p0.x) + 1,
                     std::abs(p1.y - p0.y) + 1);
    if (!visible(bound)) return;
    DrawCmd& cmd = push(CmdType::Line);
    cmd.p0 = p0;
    cmd.p1 = p1;
    cmd.thickness = static_cast<float>(width < 1 ? 1 : width);
    cmd.color = c;
}

void DisplayListCanvas::fillEllipse(const Rect& r, const Color& c) {
    const Rect d = toDevice(r);
    if (!visible(d)) return;
    DrawCmd& cmd = push(CmdType::FillEllipse);
    cmd.rect = d;
    cmd.color = c;
}

void DisplayListCanvas::strokeEllipse(const Rect& r, const Color& c, int width) {
    const Rect d = toDevice(r);
    if (!visible(d)) return;
    DrawCmd& cmd = push(CmdType::StrokeEllipse);
    cmd.rect = d;
    cmd.thickness = static_cast<float>(width < 1 ? 1 : width);
    cmd.color = c;
}

void DisplayListCanvas::drawPolyline(const Point* pts, int count, const Color& c, int width) {
    if (!pts || count < 2) return;
    for (int i = 1; i < count; ++i) drawLine(pts[i - 1], pts[i], c, width);
}

void DisplayListCanvas::fillPath(const PathRef& path, const Point& at, const Color& c) {
    if (!path || path->empty()) return;
    const Rect b = path->bounds.translated(at).translated(origin_);
    if (!visible(b)) return;
    DrawCmd& cmd = push(CmdType::FillPath);
    cmd.path = path;  // 共享：不做任何点变换
    cmd.p0 = Point(at.x + origin_.x, at.y + origin_.y);
    cmd.rect = b;     // 包围盒顺便记进 rect，命中裁剪与调试都方便
    cmd.color = c;
}

void DisplayListCanvas::drawImage(const ImageRef& img, const Rect& src, const Rect& dst, float alpha, bool smooth) {
    if (!img || img->empty()) return;
    const Rect d = toDevice(dst);
    if (!visible(d)) return;
    DrawCmd& cmd = push(CmdType::Image);
    cmd.image = img;
    cmd.srcRect = src;
    cmd.rect = d;  // 目标矩形（设备像素）
    cmd.imageAlpha = alpha;
    cmd.smooth = smooth;
}

void DisplayListCanvas::drawText(const Rect& r, const std::string& utf8, const Color& c, int flags) {
    if (utf8.empty()) return;
    const Rect d = toDevice(r);
    if (!visible(d)) return;
    DrawCmd& cmd = push(CmdType::Text);
    cmd.rect = d;
    cmd.color = c;
    cmd.textFlags = flags;
    cmd.scale = scale_;
    cmd.text = utf8;
    cmd.family = fontSpec_.family;
    cmd.pointSize = fontSpec_.pointSize;
    cmd.bold = fontSpec_.bold;
    cmd.italic = fontSpec_.italic;
    cmd.axes = fontSpec_.axes;
}

void DisplayListCanvas::drawTextRotated(const Rect& r, const std::string& utf8, float degrees,
                                        const Color& c, int flags) {
    if (utf8.empty()) return;
    // 0° / 90° 整数倍不做特殊处理：交给渲染器按原路径走（90° 走图集转置，比逐字形填充快）
    const std::size_t before = cur_->cmds.size();
    drawText(r, utf8, c, flags);
    if (cur_->cmds.size() == before + 1) {
        DrawCmd& cmd = cur_->cmds.back();
        if (cmd.type == CmdType::Text) cmd.angle = degrees;
    }
}

Size DisplayListCanvas::measureText(const std::string& utf8, int maxWidth, int flags) {
    const Font f(fontSpec_, scale_);
    if (!f.valid()) return Size(0, 0);
    const TextLayout l = layoutText(utf8, f, maxWidth, (flags & TextWordWrap) != 0);
    return Size(l.width, l.height);
}

} // namespace nui