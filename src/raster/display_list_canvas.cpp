#include <stdexcept>
#include "display_list_canvas.h"

#include "nakedui/graphics/font.h"
#include "graphics/shapes.h"
#include "shadow.h"

#include <algorithm>
#include <cmath>
#include <cstdlib>

namespace nui {

// ---------------------------------------------------------------- 变换策略
//
// 所有命令最终都是**设备像素**，所以变换在录制阶段就烘进几何，渲染端只有一套坐标系：
//   · 纯平移（控件树 99% 的调用）：整数平移，逐像素与以前完全一致；
//   · 轴对齐（缩放、90° 整数倍旋转）：矩形仍是矩形，继续走矩形/椭圆/描边快路；
//   · 任意角度：矩形→填充路径、描边→轮廓路径、位图→带矩阵的采样指令、文字→角度+字号。
// 为什么不把矩阵一路带到光栅器：那样每条掩码/裁剪/图层缓存都要感知矩阵，代价是把
// 已经跑通的 tile 化、图层缓存、字形图集全部重写一遍，收益只是"少烘一次点"。

DisplayListCanvas::DisplayListCanvas(DisplayList& list, const Rect& bounds, float scale)
    : list_(list), cur_(&list), scale_(scale), clip_(bounds), bounds_(bounds) {}

namespace {

Rect inflateToPixels(const RectF& b) {
    const int x0 = static_cast<int>(std::floor(b.x));
    const int y0 = static_cast<int>(std::floor(b.y));
    const int x1 = static_cast<int>(std::ceil(b.right()));
    const int y1 = static_cast<int>(std::ceil(b.bottom()));
    return Rect(x0, y0, std::max(0, x1 - x0), std::max(0, y1 - y0));
}

Point translationOf(const Mat2x3& m) {
    return Point(static_cast<int>(std::lround(m.e)), static_cast<int>(std::lround(m.f)));
}

} // namespace

Rect DisplayListCanvas::toDevice(const Rect& r) const {
    // 纯平移走整数快路：这一步每次绘制都要过，别让它变成浮点四角变换
    if (m_.isTranslation()) return r.translated(translationOf(m_));
    return inflateToPixels(m_.mapRectF(r));
}

void DisplayListCanvas::save() {
    State st;
    st.m = m_;
    st.clip = clip_;
    st.roundCount = roundCount_;
    for (int i = 0; i < 2; ++i) st.rounds[i] = rounds_[i];
    st.pathClip = pathClip_;
    st.mask = mask_;
    st.stroke = stroke_;
    st.blend = blend_;
    st.fillRule = fillRule_;
    st.surfaceFillOpacity = surfaceFillOpacity_;
    stack_.push_back(st);
}

void DisplayListCanvas::restore() {
    if (stack_.empty()) return;
    m_ = stack_.back().m;
    clip_ = stack_.back().clip;
    roundCount_ = stack_.back().roundCount;
    for (int i = 0; i < 2; ++i) rounds_[i] = stack_.back().rounds[i];
    pathClip_ = stack_.back().pathClip;
    mask_ = stack_.back().mask;
    stroke_ = stack_.back().stroke;
    blend_ = stack_.back().blend;
    fillRule_ = stack_.back().fillRule;
    surfaceFillOpacity_ = stack_.back().surfaceFillOpacity;
    stack_.pop_back();
}

void DisplayListCanvas::setSurfaceFillOpacity(float alpha) {
    surfaceFillOpacity_ = std::clamp(alpha, 0.f, 1.f);
}

void DisplayListCanvas::translate(int dx, int dy) {
    m_ = m_ * Mat2x3::translation(static_cast<float>(dx), static_cast<float>(dy));
}

CanvasCaps DisplayListCanvas::caps() const {
    // 只翻录制端与渲染端都真按语义做了的项（每项都对应一条能录下来的 CmdType）
    CanvasCaps c;
    c.clipPath = true;
    c.clipRoundCorners = true;
    c.corners = true;
    c.strokeAlign = true;
    c.shadow = true;
    c.ninePatch = true;
    c.imageXform = true;
    c.imageQuality = true;
    c.backdropBlur = true;    // S7 drawBackdropBlur（抓已画内容 -> 三次盒式模糊 -> 圆角合成）
    c.rotatedText = true;
    c.richText = true;        // S3b drawRichText（渲染端真排版：共享基线 + 跨片段换行）
    // 还没做的，一个都不许提前翻 true：
    c.mask = true;            // S5 beginMask（渐变 / 图像 alpha）已实现
    c.blendModes = true;     // C2 未做
    c.mipmap = false;         // I1 未做
    c.subpixel = true;        // G3：RectF/PointF 几何真的不取整（fillRectSub + 浮点轮廓）
    c.gradientStroke = true;  // C6：四种描边形状 + 任意路径都能带 Brush，旋转也不再退化成中点色
    c.anisotropic = true;     // I2：Anisotropic 档按椭圆足迹采样（轴对齐时等价 Lanczos3）
    c.fillRule = true;        // G7：fillPath / 路径裁剪按 setFillRule 走奇偶（自交轮廓才看得出区别）
    c.strokeClip = c.pdfBlendModes = c.areaCoverage = true;
    c.curvePath = true;       // CurvePath 由录制端展平后进入同一套路径光栅化
    c.nestedMask = true;      // MaskSpec 以不可变 parent 链记录并在渲染端逐层相乘
    c.maxGradientStops = kMaxGradientStops;   // brush.h 的 kMaxGradientStops（C4 起 16）
    return c;
}
void DisplayListCanvas::scale(float sx, float sy) { m_ = m_ * Mat2x3::scaling(sx, sy); }

void DisplayListCanvas::rotate(float degrees) { m_ = m_ * Mat2x3::rotation(degrees); }

void DisplayListCanvas::clipRect(const Rect& r) { clip_ = toDevice(r).intersected(clip_); }

void DisplayListCanvas::clipRoundRect(const Rect& r, int radius) {
    const Rect d = toDevice(r);
    if (d.isEmpty()) return;
    clip_ = clip_.intersected(d);
    // 旋转后"轴对齐矩形 + 一个半径"表达不了圆角：退化成矩形裁剪，
    // 视觉上只是角变方，不会切掉内容（宁可少切，不可多切）
    if (m_.hasRotation()) return;
    const float rad = static_cast<float>(dp(radius)) * m_.scaleAvg();
    if (rad <= 0.f) return;
    // 只留两层：第三层起退化成矩形裁剪（调用方最多是"卡片 > 内部小圆角"）
    if (roundCount_ < 2) {
        rounds_[roundCount_].rect = d;
        rounds_[roundCount_].radius = rad;
        rounds_[roundCount_].corners = Corners(rad);
        ++roundCount_;
    }
}

Corners DisplayListCanvas::cornersToDevice(const Corners& c) const {
    // 口径与 int 版一致：先经 dp() 取整到设备像素，再乘一次变换平均缩放。
    // 四角都用同一个式子，避免"某一个角跟别的角取整方式不同"。
    auto f = [this](float r) {
        if (r <= 0.f) return 0.f;
        return static_cast<float>(dp(static_cast<int>(std::lround(r)))) * m_.scaleAvg();
    };
    return Corners(f(c.tl), f(c.tr), f(c.br), f(c.bl));
}

void DisplayListCanvas::clipRoundRect(const Rect& r, const Corners& corners) {
    if (corners.uniform()) {
        clipRoundRect(r, static_cast<int>(std::lround(corners.tl)));
        return;
    }
    const Rect d = toDevice(r);
    if (d.isEmpty()) return;
    clip_ = clip_.intersected(d);
    if (m_.hasRotation()) return;
    const Corners dc = cornersToDevice(corners);
    if (dc.empty()) return;
    if (roundCount_ < 2) {
        rounds_[roundCount_].rect = d;
        rounds_[roundCount_].radius = dc.tl;
        rounds_[roundCount_].corners = dc;
        ++roundCount_;
    }
}

void DisplayListCanvas::fillRoundRect(const Rect& r, const Corners& corners, const Color& c) {
    if (corners.uniform()) {
        fillRoundRect(r, static_cast<int>(std::lround(corners.tl)), c);
        return;
    }
    const Color sc = c;
    const Corners dc = cornersToDevice(corners);
    if (m_.hasRotation()) {
        PathData rr;
        fillRoundRectPath(r, dc, rr);
        emitPath(rr, sc, false, Point(0, 0));
        return;
    }
    const Rect d = toDevice(r);
    if (!visible(d)) return;
    DrawCmd& cmd = push(CmdType::FillRoundRect);
    cmd.rect = d;
    cmd.radius = dc.tl;
    cmd.corners = dc;
    cmd.color = sc;
}

void DisplayListCanvas::fillRoundRect(const Rect& r, const Corners& corners, const Brush& b) {
    if (!b.valid()) return;
    if (b.kind == BrushKind::Solid) {
        fillRoundRect(r, corners, b.color);
        return;
    }
    if (corners.uniform()) {
        fillRoundRect(r, static_cast<int>(std::lround(corners.tl)), b);
        return;
    }
    const Corners dc = cornersToDevice(corners);
    if (m_.hasRotation()) {
        PathData rr;
        fillRoundRectPath(r, dc, rr);
        emitPath(rr, b, false, Point(0, 0));
        return;
    }
    const Rect d = toDevice(r);
    if (!visible(d)) return;
    DrawCmd& cmd = push(CmdType::FillRoundRect);
    cmd.rect = d;
    cmd.radius = dc.tl;
    cmd.corners = dc;
    cmd.brush = b.toDevice(m_);
}

void DisplayListCanvas::strokeRoundRect(const Rect& r, const Corners& corners, const Color& c, int width) {
    if (corners.uniform()) {
        strokeRoundRect(r, static_cast<int>(std::lround(corners.tl)), c, width);
        return;
    }
    const float scaledW = static_cast<float>(std::max(1, width)) * m_.scaleAvg();
    const Corners dc = cornersToDevice(corners);
    if (m_.hasRotation() || stroke_.dashed()) {
        PathData outline;
        strokeRoundRectPath(r, dc, scaledW, stroke_, outline);
        emitPath(outline, c, false, Point(0, 0));
        return;
    }
    const Rect d = toDevice(r);
    if (!visible(d)) return;
    DrawCmd& cmd = push(CmdType::StrokeRoundRect);
    cmd.rect = d;
    cmd.radius = dc.tl;
    cmd.corners = dc;
    cmd.thickness = scaledW;
    cmd.color = c;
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

// 在调用 clipPath 时固定设备轮廓。后续 setTransform 不应改变已经建立的裁剪。
void DisplayListCanvas::clipPath(const PathRef& path, const Point& at) {
    if (!path || path->empty() || clip_.isEmpty()) return;
    const float ox = static_cast<float>(at.x);
    const float oy = static_cast<float>(at.y);
    const auto mapped = m_.isIdentity() ? nullptr : std::make_shared<PathData>(*path);
    float minX = 3.4e38f, minY = 3.4e38f, maxX = -3.4e38f, maxY = -3.4e38f;
    for (size_t i = 0; i < path->pts.size(); ++i) {
        const PointF& p = path->pts[i];
        const PointF d = m_.apply(PointF{p.x + ox, p.y + oy});
        if (mapped) mapped->pts[i] = d;
        if (d.x < minX) minX = d.x;
        if (d.y < minY) minY = d.y;
        if (d.x > maxX) maxX = d.x;
        if (d.y > maxY) maxY = d.y;
    }
    if (maxX < minX || maxY < minY) return;
    clip_ = clip_.intersected(Rect::fromLTRB(static_cast<int>(std::floor(minX)),
                                            static_cast<int>(std::floor(minY)),
                                            static_cast<int>(std::ceil(maxX)),
                                            static_cast<int>(std::ceil(maxY))));
    if (clip_.isEmpty()) return;
    if (mapped) mapped->computeBounds();
    PathClip next;
    next.path = mapped ? PathRef(mapped) : path;
    next.at = mapped ? Point() : at;
    next.bounds = clip_;
    next.rule = fillRule_;
    if (pathClip_.valid()) next.parent = std::make_shared<const PathClip>(pathClip_);
    next.fingerprint = next.computeFingerprint();
    pathClip_ = std::move(next);
}

DrawCmd& DisplayListCanvas::push(CmdType t) {
    DrawCmd& c = cur_->push(t);
    c.clip = clip_;
    // 圆角裁剪跟着每条指令走：渲染器据此挂遮罩，指令之间互不干扰
    c.roundCount = roundCount_;
    for (int i = 0; i < roundCount_ && i < 2; ++i) c.rounds[i] = rounds_[i];
    c.pathClip = pathClip_;
    if (mask_.valid()) {
        c.mask = mask_;
        for (const auto* m = &c.mask; m; ) {
            c.clip = c.clip.intersected(m->rect);
            if (!m->parent) break;
            m = m->parent.get();
        }
    }
    c.blend = blend_;
    return c;
}

// ---------------------------------------------------------------- 软遮罩（S5）

static std::shared_ptr<const MaskSpec> pushMask(const MaskSpec& current) {
    if (!current.valid()) return {};
    size_t n = 0;
    for (auto* p = &current; p; p = p->parent.get())
        if (++n >= 64) throw std::length_error("mask nesting limit");
    return std::make_shared<const MaskSpec>(current);
}

void DisplayListCanvas::beginMask(const Rect& dst, const Brush& gradient) {
    if (!gradient.isGradient()) throw std::invalid_argument("expected gradient mask");
    const Rect d = toDevice(dst);
    if (d.isEmpty()) throw std::invalid_argument("empty mask destination");
    auto parent = pushMask(mask_);
    mask_ = MaskSpec{};
    mask_.parent = std::move(parent);
    mask_.rect = d;
    mask_.brush = gradient.toDevice(m_);
    mask_.isImage = false;
}

void DisplayListCanvas::beginMask(const ImageRef& alpha, const Rect& src, const Rect& dst) {
    if (!alpha || alpha->empty() || src.isEmpty() || src.x<0 || src.y<0 ||
        int64_t(src.x)+src.w>alpha->width || int64_t(src.y)+src.h>alpha->height ||
        size_t(alpha->width)*alpha->height>alpha->pixels.size())
        throw std::invalid_argument("invalid image mask source");
    const Rect d = toDevice(dst);
    if (d.isEmpty()) throw std::invalid_argument("empty mask destination");
    auto parent = pushMask(mask_);
    mask_ = MaskSpec{};
    mask_.parent = std::move(parent);
    mask_.rect = d;
    mask_.image = alpha;
    mask_.src = src;
    mask_.isImage = true;
}

void DisplayListCanvas::endMask() {
    if (mask_.parent) {
        auto previous = *mask_.parent;
        mask_ = std::move(previous);
    } else {
        mask_ = MaskSpec{};
    }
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
    f.prevM = m_;
    f.prevClip = clip_;
    f.prevPathClip = pathClip_;
    f.prevRoundCount = roundCount_;
    for (int i = 0; i < 2; ++i) f.prevRounds[i] = rounds_[i];
    f.owned = slot;
    layerStack_.push_back(f);

    cur_ = slot.get();
    // 图层内部以 localRect 左上角为原点，坐标系与控件本地坐标一致，
    // 于是"控件没变、只是被平移"时整层内容完全一致，可以命中缓存。
    // 层内不继承外部变换：图层缓存按"局部像素"哈希，带矩阵会让缓存永不命中。
    m_ = Mat2x3::translation(static_cast<float>(-localRect.x), static_cast<float>(-localRect.y));
    clip_ = Rect(0, 0, localRect.w, localRect.h);
    // 父级裁剪使用设备坐标，只在整层合成时应用一次。
    pathClip_ = {};
    roundCount_ = 0;
    return true;
}

void DisplayListCanvas::endLayer() {
    if (layerStack_.empty()) return;

    LayerFrame f = layerStack_.back();
    layerStack_.pop_back();

    cur_ = layerStack_.empty() ? &list_ : layerStack_.back().owned.get();
    m_ = f.prevM;
    clip_ = f.prevClip;
    pathClip_ = f.prevPathClip;
    roundCount_ = f.prevRoundCount;
    for (int i = 0; i < 2; ++i) rounds_[i] = f.prevRounds[i];

    // 整块都在裁剪区外：连这条指令都不用记（子列表下一帧会被复用池清掉）
    if (f.deviceRect.intersected(f.prevClip).isEmpty()) return;

    DrawCmd& c = push(CmdType::Layer);
    c.rect = f.deviceRect;
    c.layerId = f.id;
    c.layer = f.owned;
}

// ---------------------------------------------------------------- 路径烘焙

void DisplayListCanvas::transformPath(const PathData& src, const Mat2x3& m, PathData& out) {
    out.clear();
    int offset = 0;
    for (int n : src.counts) {
        out.beginContour();
        for (int i = 0; i < n; ++i) {
            const PointF p = m.apply(src.pts[static_cast<size_t>(offset + i)]);
            out.addPoint(p.x, p.y);
        }
        offset += n;
    }
    out.computeBounds(1);
}

void DisplayListCanvas::emitPath(const PathData& geometry, const Color& c, bool deviceCoords, const Point& at,
                                 FillRule rule) {
    PathData mapped;
    const PathData* use = &geometry;
    if (!deviceCoords) {
        transformPath(geometry, m_, mapped);
        use = &mapped;
    }
    if (use->empty()) return;
    const Rect b = use->bounds.translated(at);
    if (!visible(b)) return;

    auto shared = std::make_shared<PathData>(*use);
    DrawCmd& cmd = push(CmdType::FillPath);
    cmd.path = shared;
    cmd.p0 = at;
    cmd.rect = b;
    cmd.color = c;
    cmd.fillRule = rule;
}

void DisplayListCanvas::emitPath(const PathData& geometry, const Brush& b, bool deviceCoords, const Point& at,
                                 FillRule rule) {
    // 纯色：逐字节沿用老出口（C6 之前的所有调用点都必须保持原样）
    if (b.kind == BrushKind::Solid) {
        emitPath(geometry, b.color, deviceCoords, at, rule);
        return;
    }
    if (!b.valid()) return;
    PathData mapped;
    const PathData* use = &geometry;
    if (!deviceCoords) {
        transformPath(geometry, m_, mapped);
        use = &mapped;
    }
    if (use->empty()) return;
    const Rect bnd = use->bounds.translated(at);
    if (!visible(bnd)) return;

    auto shared = std::make_shared<PathData>(*use);
    DrawCmd& cmd = push(CmdType::FillPath);
    cmd.path = shared;
    cmd.p0 = at;
    cmd.rect = bnd;
    // color 只是"降级用的代表色"（渲染端走 brush 时它不参与像素），
    // 但必须给中位色而不是留空：留空是默认的不透明黑，一旦哪条降级链读到它就整块涂黑。
    cmd.color = b.representativeColor();
    cmd.brush = b.toDevice(m_);
    cmd.fillRule = rule;
}

void DisplayListCanvas::strokePath(const PathRef& path, const Point& at, const Color& c, int width) {
    if (!path || path->empty()) return;
    const float w = static_cast<float>(std::max(1, width));
    PathData outline;
    std::vector<PointF> pts;
    int offset = 0;
    // 多子轮廓按"每条独立折线"描边（是否闭合由 StrokeStyle 之外的信息决定不了，
    // 这里一律按开放折线处理：闭合图形应该直接用 strokeEllipse/strokeRoundRect 或自带闭合路径）
    for (int n : path->counts) {
        pts.assign(path->pts.begin() + offset, path->pts.begin() + offset + n);
        offset += n;
        if (pts.size() < 2) continue;
        PathData one;
        strokeOutline(pts.data(), static_cast<int>(pts.size()), w, stroke_, false, one);
        for (int cnt : one.counts) outline.counts.push_back(cnt);
        outline.pts.insert(outline.pts.end(), one.pts.begin(), one.pts.end());
    }
    if (outline.counts.empty()) return;
    outline.computeBounds(1);
    outline.translate(static_cast<float>(at.x), static_cast<float>(at.y));
    emitPath(outline, c, false, Point(0, 0));
}

// ---------------------------------------------------------------- 渐变描边（C6）
//
// 三件事按这个顺序判定，和纯色版的形状分支一一对应，保证"换成 Brush::solid 就逐位回老路"：
//   1. 纯色画刷 → 直接转调纯色重载（一个字节都不变）；
//   2. 旋转 / 虚线 / 线帽拐角 → 先算轮廓，再作为一条带 brush 的 FillPath 落下来；
//   3. 都没有 → 录带 brush 的 StrokeRect / StrokeRoundRect / StrokeEllipse / Line。

void DisplayListCanvas::strokePath(const PathRef& path, const Point& at, const Brush& b, int width) {
    if (!path || path->empty() || !b.valid()) return;
    if (b.kind == BrushKind::Solid) {
        strokePath(path, at, b.color, width);
        return;
    }
    const float w = static_cast<float>(std::max(1, width));
    PathData outline;
    std::vector<PointF> pts;
    int offset = 0;
    for (int n : path->counts) {
        pts.assign(path->pts.begin() + offset, path->pts.begin() + offset + n);
        offset += n;
        if (pts.size() < 2) continue;
        PathData one;
        strokeOutline(pts.data(), static_cast<int>(pts.size()), w, stroke_, false, one);
        for (int cnt : one.counts) outline.counts.push_back(cnt);
        outline.pts.insert(outline.pts.end(), one.pts.begin(), one.pts.end());
    }
    if (outline.counts.empty()) return;
    outline.computeBounds(1);
    outline.translate(static_cast<float>(at.x), static_cast<float>(at.y));
    emitPath(outline, b, false, Point(0, 0));
}

void DisplayListCanvas::strokeRect(const Rect& r, const Brush& b, int width) {
    if (!b.valid()) return;
    if (b.kind == BrushKind::Solid) {
        strokeRect(r, b.color, width);
        return;
    }
    const float scaledW = static_cast<float>(std::max(1, width)) * m_.scaleAvg();
    if (m_.hasRotation() || stroke_.dashed() || stroke_.cap != StrokeCap::Butt ||
        stroke_.join != StrokeJoin::Miter) {
        PathData outline;
        strokeRectOutline(r, scaledW, stroke_, outline);
        emitPath(outline, b, false, Point(0, 0));
        return;
    }
    const Rect d = toDevice(r);
    if (!visible(d)) return;
    DrawCmd& cmd = push(CmdType::StrokeRect);
    cmd.rect = d;
    cmd.thickness = scaledW;
    cmd.color = b.representativeColor();
    cmd.brush = b.toDevice(m_);
}

void DisplayListCanvas::strokeRoundRect(const Rect& r, int radius, const Brush& b, int width) {
    if (!b.valid()) return;
    if (b.kind == BrushKind::Solid) {
        strokeRoundRect(r, radius, b.color, width);
        return;
    }
    const float scaledW = static_cast<float>(std::max(1, width)) * m_.scaleAvg();
    if (m_.hasRotation() || stroke_.dashed()) {
        PathData outline;
        strokeRoundRectPath(r, static_cast<float>(dp(radius)), scaledW, stroke_, outline);
        emitPath(outline, b, false, Point(0, 0));
        return;
    }
    const Rect d = toDevice(r);
    if (!visible(d)) return;
    DrawCmd& cmd = push(CmdType::StrokeRoundRect);
    cmd.rect = d;
    cmd.radius = static_cast<float>(dp(radius)) * m_.scaleAvg();
    cmd.corners = Corners(cmd.radius);
    cmd.thickness = scaledW;
    cmd.color = b.representativeColor();
    cmd.brush = b.toDevice(m_);
}

void DisplayListCanvas::strokeRoundRect(const Rect& r, const Corners& corners, const Brush& b, int width) {
    if (!b.valid()) return;
    if (b.kind == BrushKind::Solid) {
        strokeRoundRect(r, corners, b.color, width);
        return;
    }
    if (corners.uniform()) {
        strokeRoundRect(r, static_cast<int>(std::lround(corners.tl)), b, width);
        return;
    }
    const float scaledW = static_cast<float>(std::max(1, width)) * m_.scaleAvg();
    const float k = m_.scaleAvg();
    const Corners dc(corners.tl * k, corners.tr * k, corners.br * k, corners.bl * k);
    if (m_.hasRotation() || stroke_.dashed()) {
        PathData outline;
        strokeRoundRectPath(r, dc, scaledW, stroke_, outline);
        emitPath(outline, b, false, Point(0, 0));
        return;
    }
    const Rect d = toDevice(r);
    if (!visible(d)) return;
    DrawCmd& cmd = push(CmdType::StrokeRoundRect);
    cmd.rect = d;
    cmd.radius = dc.tl;
    cmd.corners = dc;
    cmd.thickness = scaledW;
    cmd.color = b.representativeColor();
    cmd.brush = b.toDevice(m_);
}

void DisplayListCanvas::strokeEllipse(const Rect& r, const Brush& b, int width) {
    if (!b.valid()) return;
    if (b.kind == BrushKind::Solid) {
        strokeEllipse(r, b.color, width);
        return;
    }
    const float scaledW = static_cast<float>(std::max(1, width)) * m_.scaleAvg();
    if (m_.hasRotation() || stroke_.dashed()) {
        PathData outline;
        strokeEllipsePath(r, scaledW, stroke_, outline);
        emitPath(outline, b, false, Point(0, 0));
        return;
    }
    const Rect d = toDevice(r);
    if (!visible(d)) return;
    DrawCmd& cmd = push(CmdType::StrokeEllipse);
    cmd.rect = d;
    cmd.thickness = scaledW;
    cmd.color = b.representativeColor();
    cmd.brush = b.toDevice(m_);
}

// ---------------------------------------------------------------- 填充

void DisplayListCanvas::fillRect(const Rect& r, const Brush& b) {
    if (!b.valid()) return;
    if (b.kind == BrushKind::Solid) {
        fillRect(r, b.color);
        return;
    }
    // 旋转/斜切：形状必须走轮廓，否则会按 AABB 涂出一块比矩形大的方块（C6 之前的表现）。
    // 渐变坐标照旧过矩阵，于是"转 45° 的卡片"里渐变方向跟着一起转。
    if (m_.hasRotation()) {
        PathData quad;
        fillRectPath(r, quad);
        emitPath(quad, b, false, Point(0, 0));
        return;
    }
    const Rect d = toDevice(r);
    if (!visible(d)) return;
    DrawCmd& cmd = push(CmdType::FillRect);
    cmd.rect = d;
    // 渐变按"变换后的包围盒"采样（旋转时角度会跟着变，不会错位到画面外）
    cmd.brush = b.toDevice(m_);
}

void DisplayListCanvas::fillRoundRect(const Rect& r, int radius, const Brush& b) {
    if (!b.valid()) return;
    if (b.kind == BrushKind::Solid) {
        fillRoundRect(r, radius, b.color);
        return;
    }
    if (m_.hasRotation()) {
        PathData rr;
        fillRoundRectPath(r, static_cast<float>(dp(radius)), rr);
        emitPath(rr, b, false, Point(0, 0));
        return;
    }
    const Rect d = toDevice(r);
    if (!visible(d)) return;
    DrawCmd& cmd = push(CmdType::FillRoundRect);
    cmd.rect = d;
    cmd.radius = static_cast<float>(dp(radius)) * m_.scaleAvg();
    cmd.corners = Corners(cmd.radius);
    cmd.brush = b.toDevice(m_);
}

void DisplayListCanvas::fillEllipse(const Rect& r, const Brush& b) {
    if (!b.valid()) return;
    if (b.kind == BrushKind::Solid) {
        fillEllipse(r, b.color);
        return;
    }
    if (m_.hasRotation()) {
        PathData el;
        fillEllipsePath(r, el);
        emitPath(el, b, false, Point(0, 0));
        return;
    }
    const Rect d = toDevice(r);
    if (!visible(d)) return;
    DrawCmd& cmd = push(CmdType::FillEllipse);
    cmd.rect = d;
    cmd.brush = b.toDevice(m_);
}

void DisplayListCanvas::fillRect(const Rect& r, const Color& c) {
    const Color sc = c;
    if (m_.hasRotation()) {
        PathData quad;
        fillRectPath(r, quad);
        emitPath(quad, sc, false, Point(0, 0));
        return;
    }
    const Rect d = toDevice(r).intersected(clip_);
    if (d.isEmpty()) return;
    DrawCmd& cmd = push(CmdType::FillRect);
    cmd.rect = d;
    cmd.color = sc;
}

void DisplayListCanvas::fillRoundRect(const Rect& r, int radius, const Color& c) {
    const Color sc = c;
    if (m_.hasRotation()) {
        PathData rr;
        fillRoundRectPath(r, static_cast<float>(dp(radius)), rr);
        emitPath(rr, sc, false, Point(0, 0));
        return;
    }
    const Rect d = toDevice(r);
    if (!visible(d)) return;
    DrawCmd& cmd = push(CmdType::FillRoundRect);
    cmd.rect = d;
    cmd.radius = static_cast<float>(dp(radius)) * m_.scaleAvg();
    cmd.corners = Corners(cmd.radius);
    cmd.color = sc;
}

void DisplayListCanvas::strokeRect(const Rect& r, const Color& c, int width) {
    const float scaledW = static_cast<float>(std::max(1, width)) * m_.scaleAvg();
    if (m_.hasRotation() || stroke_.dashed() || stroke_.cap != StrokeCap::Butt ||
        stroke_.join != StrokeJoin::Miter) {
        PathData outline;
        strokeRectOutline(r, scaledW, stroke_, outline);
        emitPath(outline, c, false, Point(0, 0));
        return;
    }
    const Rect d = toDevice(r);
    if (!visible(d)) return;
    DrawCmd& cmd = push(CmdType::StrokeRect);
    cmd.rect = d;
    cmd.thickness = scaledW;
    cmd.color = c;
}

void DisplayListCanvas::strokeRoundRect(const Rect& r, int radius, const Color& c, int width) {
    const float scaledW = static_cast<float>(std::max(1, width)) * m_.scaleAvg();
    if (m_.hasRotation() || stroke_.dashed()) {
        PathData outline;
        strokeRoundRectPath(r, static_cast<float>(dp(radius)), scaledW, stroke_, outline);
        emitPath(outline, c, false, Point(0, 0));
        return;
    }
    const Rect d = toDevice(r);
    if (!visible(d)) return;
    DrawCmd& cmd = push(CmdType::StrokeRoundRect);
    cmd.rect = d;
    cmd.radius = static_cast<float>(dp(radius)) * m_.scaleAvg();
    cmd.corners = Corners(cmd.radius);
    cmd.thickness = scaledW;
    cmd.color = c;
}

void DisplayListCanvas::drawLine(const Point& a, const Point& b, const Color& c, int width) {
    const float w = static_cast<float>(std::max(1, width));
    const float scaledW = w * m_.scaleAvg();
    if (m_.hasRotation() || stroke_.dashed() || stroke_.cap != StrokeCap::Butt) {
        const PointF pts[2] = {PointF{static_cast<float>(a.x), static_cast<float>(a.y)},
                               PointF{static_cast<float>(b.x), static_cast<float>(b.y)}};
        PathData outline;
        strokeOutline(pts, 2, scaledW, stroke_, false, outline);
        emitPath(outline, c, false, Point(0, 0));
        return;
    }
    const Point p0 = toDevice(a);
    const Point p1 = toDevice(b);
    const Rect bound(std::min(p0.x, p1.x), std::min(p0.y, p1.y), std::abs(p1.x - p0.x) + 1,
                     std::abs(p1.y - p0.y) + 1);
    if (!visible(bound)) return;
    DrawCmd& cmd = push(CmdType::Line);
    cmd.p0 = p0;
    cmd.p1 = p1;
    cmd.thickness = scaledW;
    cmd.color = c;
}

void DisplayListCanvas::drawShadow(const Rect& rect, int radius, const ShadowSpec& spec) {
    // 旋转/斜切下阴影的外扩方向不是轴对齐的，模糊遮罩也没法定向：退化成"硬阴影"
    // （把形状本体的路径按偏移落一遍）。宁可失去模糊，也不要画一块方向错误的软影。
    if (m_.hasRotation()) {
        PathData rr;
        fillRoundRectPath(Rect(rect.x + static_cast<int>(spec.dx), rect.y + static_cast<int>(spec.dy), rect.w, rect.h),
                          static_cast<float>(dp(radius)), rr);
        emitPath(rr, spec.color, false, Point(0, 0));
        return;
    }
    const Rect d = toDevice(rect);
    const float s = m_.scaleAvg();
    // 阴影范围 = 形状(含 spread) + 模糊支撑 + 偏移。判"可不可见"必须用这个盒子，
    // 不能用卡片本身：卡片在视口上沿之外、dy 往下时，阴影照样会落进视口。
    const int pad = shadowPadFor(spec.blur * s);
    const int sp = static_cast<int>(std::ceil(spec.spread * s));
    const Rect ext(d.x - sp - pad + static_cast<int>(std::lround(spec.dx * s)),
                   d.y - sp - pad + static_cast<int>(std::lround(spec.dy * s)),
                   spec.inset ? d.w : d.w + 2 * (sp + pad), spec.inset ? d.h : d.h + 2 * (sp + pad));
    if (!visible(ext)) return;
    DrawCmd& cmd = push(CmdType::Shadow);
    cmd.rect = d;
    cmd.radius = static_cast<float>(dp(radius)) * s;
    cmd.color = spec.color;
    cmd.shDx = spec.dx * s;
    cmd.shDy = spec.dy * s;
    cmd.shBlur = spec.blur * s;
    cmd.shSpread = spec.spread * s;
    cmd.shInset = spec.inset;
}

void DisplayListCanvas::drawBackdropBlur(const Rect& rect, float blur, const Corners& corners, float alpha) {
    if (!(blur > 0.f) || alpha <= 0.f) return;
    // 旋转/斜切下"抓一块矩形再做圆角合成"没有意义（模糊区会跟着转），
    // 但也绝不能静默不画 —— 那样浮层会露出底下没糊的清晰内容。退化成一个半透明蒙层：
    // 视觉意图（"这里和背景隔一层"）保住了，几何也不歪。
    if (m_.hasRotation()) {
        fillRoundRect(rect, corners, Color(255, 255, 255, static_cast<uint8_t>(alpha * 24.f)));
        return;
    }
    const Rect d = toDevice(rect);
    if (!visible(d)) return;
    const float s = m_.scaleAvg();
    DrawCmd& cmd = push(CmdType::BackdropBlur);
    cmd.rect = d;
    cmd.shBlur = blur * s;            // 模糊量是设备像素：跟着当前变换走
    cmd.radius = corners.tl * s;
    cmd.corners = Corners(corners.tl * s, corners.tr * s, corners.br * s, corners.bl * s);
    cmd.imageAlpha = alpha;
}

void DisplayListCanvas::fillEllipse(const Rect& r, const Color& c) {
    const Color sc = c;
    if (m_.hasRotation()) {
        PathData el;
        fillEllipsePath(r, el);
        emitPath(el, sc, false, Point(0, 0));
        return;
    }
    const Rect d = toDevice(r);
    if (!visible(d)) return;
    DrawCmd& cmd = push(CmdType::FillEllipse);
    cmd.rect = d;
    cmd.color = sc;
}

void DisplayListCanvas::strokeEllipse(const Rect& r, const Color& c, int width) {
    const float scaledW = static_cast<float>(std::max(1, width)) * m_.scaleAvg();
    if (m_.hasRotation() || stroke_.dashed()) {
        PathData outline;
        strokeEllipsePath(r, scaledW, stroke_, outline);
        emitPath(outline, c, false, Point(0, 0));
        return;
    }
    const Rect d = toDevice(r);
    if (!visible(d)) return;
    DrawCmd& cmd = push(CmdType::StrokeEllipse);
    cmd.rect = d;
    cmd.thickness = scaledW;
    cmd.color = c;
}

void DisplayListCanvas::drawPolyline(const Point* pts, int count, const Color& c, int width) {
    if (!pts || count < 2) return;
    if (stroke_.dashed() || m_.hasRotation()) {
        // 虚线必须整段算相位：拆成单段的话每段都从"实"重新开始，看起来是点阵而不是虚线
        std::vector<PointF> v;
        v.reserve(static_cast<size_t>(count));
        for (int i = 0; i < count; ++i) {
            v.push_back(PointF{static_cast<float>(pts[i].x), static_cast<float>(pts[i].y)});
        }
        const float scaledW = static_cast<float>(std::max(1, width)) * m_.scaleAvg();
        PathData outline;
        strokeOutline(v.data(), count, scaledW, stroke_, false, outline);
        emitPath(outline, c, false, Point(0, 0));
        return;
    }
    for (int i = 1; i < count; ++i) drawLine(pts[i - 1], pts[i], c, width);
}

void DisplayListCanvas::drawLine(const Point& a, const Point& b, const Brush& br, int width) {
    if (!br.valid()) return;
    if (br.kind == BrushKind::Solid) {
        drawLine(a, b, br.color, width);
        return;
    }
    const float scaledW = static_cast<float>(std::max(1, width)) * m_.scaleAvg();
    if (m_.hasRotation() || stroke_.dashed() || stroke_.cap != StrokeCap::Butt) {
        const PointF pts[2] = {PointF{static_cast<float>(a.x), static_cast<float>(a.y)},
                               PointF{static_cast<float>(b.x), static_cast<float>(b.y)}};
        PathData outline;
        strokeOutline(pts, 2, scaledW, stroke_, false, outline);
        emitPath(outline, br, false, Point(0, 0));
        return;
    }
    const Point p0 = toDevice(a);
    const Point p1 = toDevice(b);
    const Rect bound(std::min(p0.x, p1.x), std::min(p0.y, p1.y), std::abs(p1.x - p0.x) + 1,
                     std::abs(p1.y - p0.y) + 1);
    if (!visible(bound)) return;
    DrawCmd& cmd = push(CmdType::Line);
    cmd.p0 = p0;
    cmd.p1 = p1;
    cmd.thickness = scaledW;
    cmd.color = br.representativeColor();
    cmd.brush = br.toDevice(m_);
}

void DisplayListCanvas::drawPolyline(const Point* pts, int count, const Brush& b, int width) {
    if (!pts || count < 2 || !b.valid()) return;
    if (b.kind == BrushKind::Solid) {
        drawPolyline(pts, count, b.color, width);
        return;
    }
    // 与纯色版同一取舍：虚线/旋转必须整段算相位与轮廓，否则每段都从"实"重新开始
    if (stroke_.dashed() || m_.hasRotation()) {
        std::vector<PointF> v;
        v.reserve(static_cast<size_t>(count));
        for (int i = 0; i < count; ++i) v.push_back(PointF{static_cast<float>(pts[i].x), static_cast<float>(pts[i].y)});
        const float scaledW = static_cast<float>(std::max(1, width)) * m_.scaleAvg();
        PathData outline;
        strokeOutline(v.data(), count, scaledW, stroke_, false, outline);
        emitPath(outline, b, false, Point(0, 0));
        return;
    }
    for (int i = 1; i < count; ++i) drawLine(pts[i - 1], pts[i], b, width);
}

void DisplayListCanvas::fillStrokeBatch(const PathRef& path, const Color& c) {
    if (!path || path->empty()) return;
    if (!m_.isTranslation() || blend_ != BlendMode::SourceOver)
        return Canvas::fillStrokeBatch(path,c);
    const auto before=cur_->cmds.size();
    fillPath(path,Point(),c,FillRule::NonZero);
    if (before<cur_->cmds.size()) cur_->cmds.back().independentPaths=true;
}

void DisplayListCanvas::fillPath(const PathRef& path, const Point& at, const Color& c) {
    if (!path || path->empty()) return;
    if (m_.isTranslation()) {
        const Rect b = path->bounds.translated(at).translated(translationOf(m_));
        if (!visible(b)) return;
        DrawCmd& cmd = push(CmdType::FillPath);
        cmd.path = path;  // 共享：不做任何点变换
        cmd.p0 = Point(at.x + translationOf(m_).x, at.y + translationOf(m_).y);
        cmd.rect = b;     // 包围盒顺便记进 rect，命中裁剪与调试都方便
        cmd.color = c;
        cmd.fillRule = fillRule_;
        return;
    }
    PathData moved = *path;
    moved.translate(static_cast<float>(at.x), static_cast<float>(at.y));
    emitPath(moved, c, false, Point(0, 0), fillRule_);
}

void DisplayListCanvas::fillPath(const PathRef& path, const Point& at, const Brush& b) {
    if (!path || path->empty() || !b.valid()) return;
    if (b.kind == BrushKind::Solid) {
        fillPath(path, at, b.color);
        return;
    }
    if (m_.isTranslation()) {
        const Rect bd = path->bounds.translated(at).translated(translationOf(m_));
        if (!visible(bd)) return;
        DrawCmd& cmd = push(CmdType::FillPath);
        cmd.path = path;
        cmd.p0 = Point(at.x + translationOf(m_).x, at.y + translationOf(m_).y);
        cmd.rect = bd;
        cmd.color = b.representativeColor();
        cmd.brush = b.toDevice(m_);
        cmd.fillRule = fillRule_;
        return;
    }
    PathData moved = *path;
    moved.translate(static_cast<float>(at.x), static_cast<float>(at.y));
    emitPath(moved, b, false, Point(0, 0), fillRule_);
}

void DisplayListCanvas::fillPath(const PathRef& path, const PointF& at, const Brush& b) {
    if (!path || path->empty() || !b.valid()) return;
    if (b.kind == BrushKind::Solid) {
        fillPath(path, at, b.color);
        return;
    }
    if (isIntegralPoint(at)) {
        fillPath(path, Point(static_cast<int>(std::lround(at.x)), static_cast<int>(std::lround(at.y))), b);
        return;
    }
    if (m_.hasRotation()) {
        PathData mapped;
        transformPath(*path, m_, mapped);
        mapped.translate(at.x, at.y);
        emitPath(mapped, b, true, Point(0, 0), fillRule_);
        return;
    }
    const RectF d = RectF(static_cast<float>(path->bounds.x) + at.x, static_cast<float>(path->bounds.y) + at.y,
                          static_cast<float>(path->bounds.w), static_cast<float>(path->bounds.h));
    if (d.intersected(RectF(clip_)).isEmpty()) return;
    auto shared = std::make_shared<PathData>(*path);
    DrawCmd& cmd = push(CmdType::FillPath);
    cmd.path = shared;
    cmd.p0f = at;
    cmd.p0 = Point(static_cast<int>(std::floor(at.x)), static_cast<int>(std::floor(at.y)));
    cmd.rf = d;
    cmd.rect = coveringRect(d);
    cmd.subpixel = true;
    cmd.color = b.representativeColor();
    cmd.brush = b.toDevice(m_);
    cmd.fillRule = fillRule_;
}

void DisplayListCanvas::drawImage(const ImageRef& img, const Rect& src, const Rect& dst, float alpha,
                                  ImageQuality quality) {
    if (!img || img->empty()) return;
    const Rect d = toDevice(dst);
    if (!visible(d)) return;
    DrawCmd& cmd = push(CmdType::Image);
    cmd.image = img;
    cmd.srcRect = src;
    cmd.rect = d;  // 设备目标矩形；带变换时是包围盒，真正的映射看 xform
    cmd.imageAlpha = alpha;
    cmd.quality = quality;
    if (!m_.isAxisAligned() || m_.a<0 || m_.d<0) {
        // 90° 整数倍也会换长宽：不带 xform 的画法会把图躺倒/翻错方向
        cmd.localRect = dst;
        cmd.xform = m_;
        cmd.hasXform = true;
    }
}

void DisplayListCanvas::drawNinePatch(const ImageRef& img, const Rect& src, const Margins& insets, const Rect& dst,
                                      float alpha, ImageQuality quality) {
    if (!img || img->empty()) return;
    // 旋转/斜切下九宫格没有定义（角块会被拉成平行四边形），退回基类的 9 次 drawImage：
    // 那样每块各自走 xform 逆映射，至少方向是对的。
    if (!m_.isAxisAligned()) {
        Canvas::drawNinePatch(img, src, insets, dst, alpha, quality);
        return;
    }
    const Rect d = toDevice(dst);
    if (!visible(d)) return;
    // insets 与 dst 同一个口径：几何到这一层已经是设备像素（scale_ 只进字号和 dp 换算），
    // 所以这里只跟变换的缩放走，跟 scale_ 无关。多乘一个 scale_ 会让 150% 下边框变粗。
    const float k = m_.scaleAvg();
    DrawCmd& cmd = push(CmdType::NinePatch);
    cmd.image = img;
    cmd.srcRect = src.isEmpty() ? Rect(0, 0, img->width, img->height) : src;
    cmd.rect = d;
    cmd.imageAlpha = alpha;
    cmd.quality = quality;
    cmd.insets = Margins(static_cast<int>(std::lround(static_cast<float>(insets.left) * k)),
                         static_cast<int>(std::lround(static_cast<float>(insets.top) * k)),
                         static_cast<int>(std::lround(static_cast<float>(insets.right) * k)),
                         static_cast<int>(std::lround(static_cast<float>(insets.bottom) * k)));
}

void DisplayListCanvas::drawText(const Rect& r, const std::string& utf8, const Color& c, int flags) {    if (utf8.empty()) return;
    const Rect d = toDevice(r);
    if (!visible(d)) return;
    DrawCmd& cmd = push(CmdType::Text);
    if (!m_.isAxisAligned()) {
        // 旋转文字绕"变换后的中心"转，尺寸取未旋转的框 × 缩放：
        // 直接把 AABB 当矩形再转，会得到长宽互换的错位结果
        const int nw = std::max(1, static_cast<int>(std::lround(static_cast<float>(r.w) * m_.scaleX())));
        const int nh = std::max(1, static_cast<int>(std::lround(static_cast<float>(r.h) * m_.scaleY())));
        const RectF box = m_.mapRectF(r);
        const int cx = static_cast<int>(std::lround(box.x + box.w * 0.5f));
        const int cy = static_cast<int>(std::lround(box.y + box.h * 0.5f));
        cmd.rect = Rect(cx - nw / 2, cy - nh / 2, nw, nh);
        cmd.angle = m_.angleDegrees();
        cmd.scale = scale_ * m_.scaleAvg();
    } else {
        cmd.rect = d;
        cmd.scale = scale_ * m_.scaleAvg();
    }
    cmd.color = c;
    cmd.textFlags = flags;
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
        // 与当前变换的角度叠加：变换已经把矩形转过去了，这里只补"文字自己的"那部分
        if (cmd.type == CmdType::Text) cmd.angle += degrees;
    }
}

std::vector<TextSpan> DisplayListCanvas::resolveSpans(const std::vector<TextSpan>& spans) const {
    std::vector<TextSpan> out;
    out.reserve(spans.size());
    for (const TextSpan& s : spans) {
        if (s.text.empty()) continue;
        TextSpan r;
        r.text = s.text;
        r.color = s.color;
        r.font = resolveTextSpanFont(s.font, fontSpec_);
        out.push_back(std::move(r));
    }
    return out;
}

void DisplayListCanvas::drawRichText(const Rect& r, const std::vector<TextSpan>& spans, int flags) {
    std::vector<TextSpan> resolved = resolveSpans(spans);
    if (resolved.empty()) return;
    // 旋转/斜切下的富文本退回"逐片段 drawText"：每个片段的落点要先各自烘进设备坐标，
    // 硬拼进一条指令会让基线与字距全对不上。宁可不转，也不画歪（与 TextRotate90 同一取舍）。
    if (!m_.isAxisAligned()) {
        const FontSpec base = fontSpec_;
        int x = r.x;
        for (const TextSpan& s : resolved) {
            setFont(s.font);
            const Size m = measureText(s.text, -1, 0);
            drawText(Rect(x, r.y, std::max(0, r.right() - x), r.h), s.text, s.color, flags & ~TextWordWrap);
            x += m.w;
        }
        setFont(base);
        return;
    }
    const Rect d = toDevice(r);
    if (!visible(d)) return;
    DrawCmd& cmd = push(CmdType::RichText);
    cmd.rect = d;
    cmd.scale = scale_ * m_.scaleAvg();
    cmd.textFlags = flags;
    cmd.spans.clear();
    cmd.spans.reserve(resolved.size());
    for (const TextSpan& s : resolved) {
        RichTextSpan rs;
        rs.text = s.text;
        rs.color = s.color;
        rs.family = s.font.family;
        rs.pointSize = s.font.pointSize;
        rs.bold = s.font.bold;
        rs.italic = s.font.italic;
        rs.axes = s.font.axes;
        cmd.spans.push_back(std::move(rs));
    }
}

Size DisplayListCanvas::measureRichText(const std::vector<TextSpan>& spans, int maxWidth, int flags) {
    const std::vector<TextSpan> resolved = resolveSpans(spans);
    if (resolved.empty()) return Size(0, 0);
    // 与 measureText 同一口径：排版在设备像素上做，结果再乘一次变换缩放（老行为，照抄）
    const RichTextLayout l = layoutRichText(resolved, scale_ * m_.scaleAvg(), maxWidth, (flags & TextWordWrap) != 0);
    const float k = m_.scaleAvg();
    return Size(static_cast<int>(std::lround(static_cast<float>(l.width) * k)),
                static_cast<int>(std::lround(static_cast<float>(l.height) * k)));
}

Size DisplayListCanvas::measureText(const std::string& utf8, int maxWidth, int flags) {
    const Font f(fontSpec_, scale_);
    if (!f.valid()) return Size(0, 0);
    const TextLayout l = layoutText(utf8, f, maxWidth, (flags & TextWordWrap) != 0);
    const float k = m_.scaleAvg();
    return Size(static_cast<int>(std::lround(static_cast<float>(l.width) * k)),
                static_cast<int>(std::lround(static_cast<float>(l.height) * k)));
}

// ---------------------------------------------------------------- 亚像素几何（G3）
//
// 这一组的坐标是"几何位置的边"而不是像素索引；四条边全在整像素上时**一律**转调整数
// 重载，所以老调用方看到的像素一个都不会变（[A] 组单测钉的就是这条）。
//
// 三条统一规则：
//   1. 整数 → 整数重载（逐位不变，且不用付浮点的代价）；
//   2. 有旋转/斜切 → 烘成路径（与整数版同一策略：p 空间的矩形已经不是矩形了）；
//   3. 轴对齐带小数 → 录 rf + 覆盖盒（subpixel=true），渲染端走 fillRectSub / 浮点轮廓。

namespace {

// 本地轮廓整体过一遍变换（旋转/斜切下才用得到）
void mapContours(const Mat2x3& m, Contours& cs) {
    for (auto& c : cs) {
        for (auto& p : c) p = m.apply(p);
    }
}

PathData toPathData(const Contours& cs) {
    PathData pd;
    for (const auto& c : cs) {
        if (c.size() < 3) continue;
        pd.beginContour();
        for (const PointF& p : c) pd.addPoint(p.x, p.y);
    }
    pd.computeBounds(1);
    return pd;
}

// 整数半径/线宽的重载与浮点重载共用的取整（只有"确实都是整数"时才交给整数版）
inline bool wholeNumber(float v) {
    return std::fabs(v - std::round(v)) < 1e-4f;
}

} // namespace

void DisplayListCanvas::emitContoursDevice(const Contours& deviceCs, const Color& c) {
    if (deviceCs.empty()) return;
    emitPath(toPathData(deviceCs), c, true, Point(0, 0));
}

void DisplayListCanvas::emitContoursTransformed(Contours cs, const Color& c) {
    mapContours(m_, cs);
    emitContoursDevice(cs, c);
}

void DisplayListCanvas::emitContoursDevice(const Contours& deviceCs, const Brush& b) {
    if (deviceCs.empty()) return;
    emitPath(toPathData(deviceCs), b, true, Point(0, 0));
}

void DisplayListCanvas::emitContoursTransformed(Contours cs, const Brush& b) {
    mapContours(m_, cs);
    emitContoursDevice(cs, b);
}

void DisplayListCanvas::fillRect(const RectF& r, const Color& c) {
    if (isIntegralRect(r)) {
        fillRect(roundedRect(r), c);
        return;
    }
    const Color sc = c;
    if (m_.hasRotation()) {
        emitContoursTransformed(makeRectContour(r), sc);
        return;
    }
    const RectF d = m_.mapRectF(r).intersected(RectF(clip_));
    if (d.isEmpty()) return;
    DrawCmd& cmd = push(CmdType::FillRect);
    cmd.rect = coveringRect(d);
    cmd.rf = d;
    cmd.subpixel = true;
    cmd.color = sc;
}

void DisplayListCanvas::fillRect(const RectF& r, const Brush& b) {
    if (!b.valid()) return;
    if (b.kind == BrushKind::Solid) {
        fillRect(r, b.color);
        return;
    }
    if (isIntegralRect(r)) {
        fillRect(roundedRect(r), b);
        return;
    }
    if (m_.hasRotation()) {
        // 旋转下的渐变：形状走轮廓，渐变坐标跟着矩阵转，两者在设备空间对齐（C6）
        emitContoursTransformed(makeRectContour(r), b);
        return;
    }
    const RectF d = m_.mapRectF(r).intersected(RectF(clip_));
    if (d.isEmpty()) return;
    DrawCmd& cmd = push(CmdType::FillRect);
    cmd.rect = coveringRect(d);
    cmd.rf = d;
    cmd.subpixel = true;
    cmd.brush = b.toDevice(m_);
}

void DisplayListCanvas::fillRoundRect(const RectF& r, float radius, const Color& c) {
    const float rad = std::max(0.f, radius) * scale_ * m_.scaleAvg();
    if (isIntegralRect(r) && wholeNumber(radius)) {
        fillRoundRect(roundedRect(r), static_cast<int>(std::lround(radius)), c);
        return;
    }
    const Color sc = c;
    const Corners oc(rad);
    if (m_.hasRotation()) {
        emitContoursTransformed(makeRoundRectContour(r, oc), sc);
        return;
    }
    const RectF d = m_.mapRectF(r).intersected(RectF(clip_));
    if (d.isEmpty()) return;
    DrawCmd& cmd = push(CmdType::FillRoundRect);
    cmd.rect = coveringRect(d);
    cmd.rf = d;
    cmd.subpixel = true;
    cmd.radius = rad;
    cmd.corners = oc;
    cmd.color = sc;
}

void DisplayListCanvas::fillRoundRect(const RectF& r, float radius, const Brush& b) {
    if (!b.valid()) return;
    if (b.kind == BrushKind::Solid) {
        fillRoundRect(r, radius, b.color);
        return;
    }
    if (isIntegralRect(r) && wholeNumber(radius)) {
        fillRoundRect(roundedRect(r), static_cast<int>(std::lround(radius)), b);
        return;
    }
    const float rad = std::max(0.f, radius) * scale_ * m_.scaleAvg();
    const Corners oc(rad);
    if (m_.hasRotation()) {
        emitContoursTransformed(makeRoundRectContour(r, oc), b);
        return;
    }
    const RectF d = m_.mapRectF(r).intersected(RectF(clip_));
    if (d.isEmpty()) return;
    DrawCmd& cmd = push(CmdType::FillRoundRect);
    cmd.rect = coveringRect(d);
    cmd.rf = d;
    cmd.subpixel = true;
    cmd.radius = rad;
    cmd.corners = oc;
    cmd.brush = b.toDevice(m_);
}

void DisplayListCanvas::fillRoundRect(const RectF& r, const Corners& corners, const Color& c) {
    if (corners.uniform()) {
        fillRoundRect(r, corners.tl, c);
        return;
    }
    const Color sc = c;
    const float k = scale_ * m_.scaleAvg();
    const Corners dc(corners.tl * k, corners.tr * k, corners.br * k, corners.bl * k);
    if (isIntegralRect(r)) {
        fillRoundRect(roundedRect(r), dc, c);
        return;
    }
    if (m_.hasRotation()) {
        emitContoursTransformed(makeRoundRectContour(r, dc), sc);
        return;
    }
    const RectF d = m_.mapRectF(r).intersected(RectF(clip_));
    if (d.isEmpty()) return;
    DrawCmd& cmd = push(CmdType::FillRoundRect);
    cmd.rect = coveringRect(d);
    cmd.rf = d;
    cmd.subpixel = true;
    cmd.radius = dc.tl;
    cmd.corners = dc;
    cmd.color = sc;
}

void DisplayListCanvas::fillRoundRect(const RectF& r, const Corners& corners, const Brush& b) {
    if (!b.valid()) return;
    if (b.kind == BrushKind::Solid) {
        fillRoundRect(r, corners, b.color);
        return;
    }
    if (corners.uniform()) {
        fillRoundRect(r, corners.tl, b);
        return;
    }
    const float k = scale_ * m_.scaleAvg();
    const Corners dc(corners.tl * k, corners.tr * k, corners.br * k, corners.bl * k);
    if (isIntegralRect(r)) {
        fillRoundRect(roundedRect(r), dc, b);
        return;
    }
    if (m_.hasRotation()) {
        emitContoursTransformed(makeRoundRectContour(r, dc), b);
        return;
    }
    const RectF d = m_.mapRectF(r).intersected(RectF(clip_));
    if (d.isEmpty()) return;
    DrawCmd& cmd = push(CmdType::FillRoundRect);
    cmd.rect = coveringRect(d);
    cmd.rf = d;
    cmd.subpixel = true;
    cmd.radius = dc.tl;
    cmd.corners = dc;
    cmd.brush = b.toDevice(m_);
}

void DisplayListCanvas::strokeRect(const RectF& r, const Color& c, float width) {
    const float w = std::max(0.25f, width) * m_.scaleAvg();
    if (isIntegralRect(r) && wholeNumber(w)) {
        strokeRect(roundedRect(r), c, std::max(1, static_cast<int>(std::lround(width))));
        return;
    }
    if (stroke_.dashed() || stroke_.cap != StrokeCap::Butt || stroke_.join != StrokeJoin::Miter) {
        // G9：虚线/圆头/圆角拐角不再退化成"实心环"，把矩形边界当中心线真描边
        // （dash 相位、线帽、拐角一律生效）。整数版走 strokeRectOutline，这里没有浮点版本，
        // 直接用 makeRectContour 取边界点，口径与整数版一致：中心线在画布空间、
        // 线宽在设备空间，emitPath(deviceCoords=false) 负责把轮廓过矩阵。
        const Contours bd = makeRectContour(r);
        if (bd.empty() || bd.front().size() < 2) return;
        PathData outline;
        strokeOutline(bd.front().data(), static_cast<int>(bd.front().size()), w, stroke_, true, outline);
        emitPath(outline, c, false, Point(0, 0));
        return;
    }
    if (m_.hasRotation()) {
        // 只是转了角度：轮廓式"外环"比 96 段折线描边便宜，也不必引入折线拐角
        const float t = std::max(0.5f, w);
        const RectF inner = r.adjusted(t, t, t, t);
        Contours cs = makeRing(makeRectContour(r), makeRectContour(inner));
        emitContoursTransformed(std::move(cs), c);
        return;
    }
    const RectF d = m_.mapRectF(r).intersected(RectF(clip_));
    if (d.isEmpty()) return;
    DrawCmd& cmd = push(CmdType::StrokeRect);
    cmd.rect = coveringRect(d);
    cmd.rf = d;
    cmd.subpixel = true;
    cmd.thickness = w;
    cmd.color = c;
}

void DisplayListCanvas::strokeRoundRect(const RectF& r, float radius, const Color& c, float width) {
    const float rad = std::max(0.f, radius) * scale_ * m_.scaleAvg();
    const float w = std::max(0.25f, width) * m_.scaleAvg();
    if (isIntegralRect(r) && wholeNumber(radius) && wholeNumber(w)) {
        strokeRoundRect(roundedRect(r), static_cast<int>(std::lround(radius)), c,
                        std::max(1, static_cast<int>(std::lround(width))));
        return;
    }
    const Corners oc(rad);
    if (stroke_.dashed() || stroke_.cap != StrokeCap::Butt || stroke_.join != StrokeJoin::Miter) {
        // G9：同 strokeRect(F) —— 圆角矩形边界就是描边中心线，相位/线帽/拐角都生效。
        // 注意半径用画布空间的 radius（不是已乘过缩放的 rad），边界点随后整体过矩阵。
        const Contours bd = makeRoundRectContour(r, Corners(std::max(0.f, radius)));
        if (bd.empty() || bd.front().size() < 2) return;
        PathData outline;
        strokeOutline(bd.front().data(), static_cast<int>(bd.front().size()), w, stroke_, true, outline);
        emitPath(outline, c, false, Point(0, 0));
        return;
    }
    if (m_.hasRotation()) {
        const float t = std::max(0.5f, w);
        Contours cs = makeRing(makeRoundRectContour(r, oc), makeRoundRectContour(r.adjusted(t, t, t, t), oc.shrunk(t)));
        emitContoursTransformed(std::move(cs), c);
        return;
    }
    const RectF d = m_.mapRectF(r).intersected(RectF(clip_));
    if (d.isEmpty()) return;
    DrawCmd& cmd = push(CmdType::StrokeRoundRect);
    cmd.rect = coveringRect(d);
    cmd.rf = d;
    cmd.subpixel = true;
    cmd.radius = rad;
    cmd.corners = oc;
    cmd.thickness = w;
    cmd.color = c;
}

void DisplayListCanvas::fillEllipse(const RectF& r, const Color& c) {
    if (isIntegralRect(r)) {
        fillEllipse(roundedRect(r), c);
        return;
    }
    const Color sc = c;
    if (m_.hasRotation()) {
        emitContoursTransformed(makeEllipseContour(r), sc);
        return;
    }
    const RectF d = m_.mapRectF(r).intersected(RectF(clip_));
    if (d.isEmpty()) return;
    DrawCmd& cmd = push(CmdType::FillEllipse);
    cmd.rect = coveringRect(d);
    cmd.rf = d;
    cmd.subpixel = true;
    cmd.color = sc;
}

void DisplayListCanvas::fillEllipse(const RectF& r, const Brush& b) {
    if (!b.valid()) return;
    if (b.kind == BrushKind::Solid) {
        fillEllipse(r, b.color);
        return;
    }
    if (isIntegralRect(r)) {
        fillEllipse(roundedRect(r), b);
        return;
    }
    if (m_.hasRotation()) {
        emitContoursTransformed(makeEllipseContour(r), b);
        return;
    }
    const RectF d = m_.mapRectF(r).intersected(RectF(clip_));
    if (d.isEmpty()) return;
    DrawCmd& cmd = push(CmdType::FillEllipse);
    cmd.rect = coveringRect(d);
    cmd.rf = d;
    cmd.subpixel = true;
    cmd.brush = b.toDevice(m_);
}

void DisplayListCanvas::strokeEllipse(const RectF& r, const Color& c, float width) {
    const float w = std::max(0.25f, width) * m_.scaleAvg();
    if (isIntegralRect(r) && wholeNumber(w)) {
        strokeEllipse(roundedRect(r), c, std::max(1, static_cast<int>(std::lround(width))));
        return;
    }
    if (stroke_.dashed() || stroke_.cap != StrokeCap::Butt || stroke_.join != StrokeJoin::Miter) {
        // G9：椭圆边界（同一份折线，弦高 < 0.25px）当中心线做真描边
        const Contours bd = makeEllipseContour(r, arcSegmentsFor(std::max(r.w, r.h) * 0.5f));
        if (bd.empty() || bd.front().size() < 2) return;
        PathData outline;
        strokeOutline(bd.front().data(), static_cast<int>(bd.front().size()), w, stroke_, true, outline);
        emitPath(outline, c, false, Point(0, 0));
        return;
    }
    if (m_.hasRotation()) {
        // 只是转了角度：仍走轮廓式"外环"（与整数版同一策略，逐位不变）
        const float t = std::max(0.5f, w);
        Contours cs = makeRing(makeEllipseContour(r), makeEllipseContour(r.adjusted(t, t, t, t)));
        emitContoursTransformed(std::move(cs), c);
        return;
    }
    const RectF d = m_.mapRectF(r).intersected(RectF(clip_));
    if (d.isEmpty()) return;
    DrawCmd& cmd = push(CmdType::StrokeEllipse);
    cmd.rect = coveringRect(d);
    cmd.rf = d;
    cmd.subpixel = true;
    cmd.thickness = w;
    cmd.color = c;
}

void DisplayListCanvas::drawLine(const PointF& a, const PointF& b, const Color& c, float width) {
    const float w = std::max(0.25f, width) * m_.scaleAvg();
    if (isIntegralPoint(a) && isIntegralPoint(b) && wholeNumber(w)) {
        drawLine(Point(static_cast<int>(std::lround(a.x)), static_cast<int>(std::lround(a.y))),
                 Point(static_cast<int>(std::lround(b.x)), static_cast<int>(std::lround(b.y))), c,
                 std::max(1, static_cast<int>(std::lround(width))));
        return;
    }
    if (stroke_.dashed() || stroke_.cap != StrokeCap::Butt || stroke_.join != StrokeJoin::Miter) {
        // 虚线 / 非平头线帽 / 非尖角：必须在录制期就烘成轮廓（与整数版同一策略），
        // 相位也在这里一次性生效。中心线用画布空间，线宽用设备空间，
        // emitPath(deviceCoords=false) 负责过矩阵。
        const PointF pts[2] = {a, b};
        PathData outline;
        strokeOutline(pts, 2, w, stroke_, false, outline);
        if (outline.empty()) return;
        emitPath(outline, c, false, Point(0, 0));
        return;
    }
    const PointF p0 = m_.apply(a);
    const PointF p1 = m_.apply(b);
    const float half = w;
    const RectF bb(std::min(p0.x, p1.x) - half, std::min(p0.y, p1.y) - half, std::fabs(p1.x - p0.x) + 2 * half,
                   std::fabs(p1.y - p0.y) + 2 * half);
    const RectF d = bb.intersected(RectF(clip_));
    if (d.isEmpty()) return;
    DrawCmd& cmd = push(CmdType::Line);
    cmd.p0f = p0;
    cmd.p1f = p1;
    cmd.p0 = Point(static_cast<int>(std::lround(p0.x)), static_cast<int>(std::lround(p0.y)));
    cmd.p1 = Point(static_cast<int>(std::lround(p1.x)), static_cast<int>(std::lround(p1.y)));
    cmd.rect = coveringRect(d);
    cmd.rf = RectF(static_cast<float>(cmd.rect.x), static_cast<float>(cmd.rect.y),
                   static_cast<float>(cmd.rect.w), static_cast<float>(cmd.rect.h));
    cmd.subpixel = true;
    cmd.thickness = w;
    cmd.color = c;
}

void DisplayListCanvas::fillPath(const PathRef& path, const PointF& at, const Color& c) {
    if (!path || path->empty()) return;
    if (isIntegralPoint(at)) {
        fillPath(path, Point(static_cast<int>(std::lround(at.x)), static_cast<int>(std::lround(at.y))), c);
        return;
    }
    // 几何本体本来就是浮点，这里只是把"落点也带小数"录进去
    if (m_.hasRotation()) {
        PathData mapped;
        transformPath(*path, m_, mapped);
        mapped.translate(at.x, at.y);
        emitPath(mapped, c, true, Point(0, 0), fillRule_);
        return;
    }
    const RectF d = RectF(static_cast<float>(path->bounds.x) + at.x, static_cast<float>(path->bounds.y) + at.y,
                          static_cast<float>(path->bounds.w), static_cast<float>(path->bounds.h));
    if (d.intersected(RectF(clip_)).isEmpty()) return;
    auto shared = std::make_shared<PathData>(*path);
    DrawCmd& cmd = push(CmdType::FillPath);
    cmd.path = shared;
    cmd.p0f = at;
    cmd.p0 = Point(static_cast<int>(std::floor(at.x)), static_cast<int>(std::floor(at.y)));
    cmd.rf = d;
    cmd.rect = coveringRect(d);
    cmd.subpixel = true;
    cmd.color = c;
    cmd.fillRule = fillRule_;
}

void DisplayListCanvas::strokePath(const PathRef& path, const PointF& at, const Color& c, float width) {
    if (!path || path->empty()) return;
    if (isIntegralPoint(at) && wholeNumber(width)) {
        strokePath(path, Point(static_cast<int>(std::lround(at.x)), static_cast<int>(std::lround(at.y))), c,
                   std::max(1, static_cast<int>(std::lround(width))));
        return;
    }
    std::vector<PointF> pts;
    pts.reserve(path->pts.size());
    const float ox = at.x;
    const float oy = at.y;
    for (const PointF& p : path->pts) pts.push_back(PointF{p.x + ox, p.y + oy});
    PathData outline;
    strokeOutline(pts.data(), static_cast<int>(pts.size()), width * m_.scaleAvg(), stroke_, false, outline);
    if (outline.empty()) return;
    transformPath(outline, m_, outline);
    emitPath(outline, c, true, Point(0, 0));
}

void DisplayListCanvas::strokePath(const PathRef& path, const PointF& at, const Brush& b, float width) {
    if (!path || path->empty() || !b.valid()) return;
    if (b.kind == BrushKind::Solid) {
        strokePath(path, at, b.color, width);
        return;
    }
    std::vector<PointF> pts;
    pts.reserve(path->pts.size());
    const float ox = at.x;
    const float oy = at.y;
    for (const PointF& p : path->pts) pts.push_back(PointF{p.x + ox, p.y + oy});
    PathData outline;
    strokeOutline(pts.data(), static_cast<int>(pts.size()), width * m_.scaleAvg(), stroke_, false, outline);
    if (outline.empty()) return;
    transformPath(outline, m_, outline);
    emitPath(outline, b, true, Point(0, 0));
}
} // namespace nui
