#include "nakedui/widgets/graphicsview.h"
#include "nakedui/theme/theme.h"
#include "nakedui/core/engine.h"
#include "nakedui/graphics/font.h"
#include "raster/display_list_canvas.h"
#include "raster/renderer.h"
#include "raster/text_tuning.h"

#include <algorithm>
#include <cmath>

namespace nui {
namespace {
PointD localPoint(Point p) { return {double(p.x), double(p.y)}; }
int pixel(double value) {
    // 裁去离视口极远的坐标，避免浮点到整数越界，并给光栅器的边界扩张留下空间。
    return static_cast<int>(std::lround(std::clamp(value, -1.0e8, 1.0e8)));
}
bool valid(PointD p) { return std::isfinite(p.x) && std::isfinite(p.y); }
} // namespace

// 整幅图完全落入视口时，同一缩放下的整数平移可以直接搬移已栅格化的像素。
// 保留一张图，不缓存任意历史位置。动态选框与悬停反馈单独叠加。
struct GraphicsView::Overview {
    Bitmap image;
    std::uint64_t revision;
    Rect ink;
    PointD origin;
    double scale;
    float dpi;
    Color background;
    std::string family;
    std::uint64_t engine;
    TextTuning tuning;
    RasterAlgorithm aa;
    bool gamma;
};

GraphicsView::~GraphicsView() = default;

GraphicsView::GraphicsView(Widget* parent) : Widget(parent) {}
Size GraphicsView::sizeHint() const { return {dp(520), dp(300)}; }

void GraphicsView::setScene(GraphicsScene* scene) {
    if (scene_ == scene) return;
    overview_.reset();
    hover_.clear(this);
    cancelDrag();
    closing_.disconnect();
    changed_.disconnect();
    scene_ = scene;
    if (scene_) {
        closing_ = scene_->closing.scopedConnect(guard(), [this] { setScene(nullptr); });
        changed_ = scene_->changed.scopedConnect(guard(), [this] {
            if (overview_ && (scene_->moveDamage_.empty() || overview_->revision + 1 != scene_->revision_))
                overview_.reset();
            hover_.clear(this);
            cancelDrag();
            update();
            setSelection(selected_);
        });
    }
    painted_.clear();
    const auto life = guard();
    history_.clear();
    if (life.expired()) return;
    update();
    setSelection({});
}

double GraphicsView::factor() const { return zoom_ * scaleFactor(); }
PointD GraphicsView::mapToScene(PointD local) const { return (local - pan_) * (1.0 / factor()); }
PointD GraphicsView::mapFromScene(PointD point) const { return point * factor() + pan_; }
RectD GraphicsView::visibleSceneRect() const {
    return RectD::fromPoints(mapToScene({}), mapToScene({double(width()), double(height())}));
}
bool GraphicsView::setZoomAt(double zoom, PointD localAnchor) {
    if (!std::isfinite(zoom) || zoom <= 0 || !valid(localAnchor)) return false;
    const double next = std::clamp(zoom, .02, 64.0);
    if (next == zoom_) return true;
    const auto offset = localAnchor - mapToScene(localAnchor) * (next * scaleFactor());
    if (!valid(offset)) return false;
    cancelDrag();
    pan_ = offset;
    zoom_ = next;
    update();
    viewChanged.emit();
    return true;
}

void GraphicsView::panBy(PointD delta) {
    if (!valid(pan_ + delta) || delta.isNull()) return;
    pan_ = pan_ + delta;
    update();
    viewChanged.emit();
}

void GraphicsView::resetView() {
    cancelDrag();
    pan_ = {};
    zoom_ = 1;
    update();
    viewChanged.emit();
}

GraphicsView::Id GraphicsView::itemAt(Point local) const {
    if (!scene_ || !rect().contains(local)) return 0;
    return scene_->pick(mapToScene(localPoint(local)), dp(2) / factor());
}

bool GraphicsView::selected(Id id) const { return std::binary_search(selected_.begin(), selected_.end(), id); }

void GraphicsView::setSelection(std::vector<Id> ids) {
    std::erase_if(ids, [this](Id id) { return !scene_ || !scene_->item(id); });
    std::sort(ids.begin(), ids.end());
    ids.erase(std::unique(ids.begin(), ids.end()), ids.end());
    if (ids == selected_) return;
    cancelDrag();
    selected_ = std::move(ids);
    update();
    selectionChanged.emit();
}

Rect GraphicsView::deviceBox(RectD bounds) const {
    const auto a = mapFromScene({bounds.x, bounds.y});
    const auto b = mapFromScene({bounds.right(), bounds.bottom()});
    return {pixel(a.x), pixel(a.y), std::max(1, pixel(b.x) - pixel(a.x)), std::max(1, pixel(b.y) - pixel(a.y))};
}

void GraphicsView::paintItem(Canvas& c, const GraphicsScene::Item& item, PointD delta,
                             std::vector<Outline>& outlines, PaintPass pass) const {
    const bool baseOnly = pass == PaintPass::Base, outlineOnly = pass == PaintPass::Feedback;
    auto bounds = deviceBox(item.bounds().translated(delta));
    const bool chosen = !baseOnly && selected(item.id);
    const float glow = baseOnly ? 0.f : chosen ? 1.f : hover_.level(item.id) * .65f;
    const auto outline = !glow ? Color{} : theme().accent.withAlpha(static_cast<int>(255 * glow));
    switch (item.kind) {
    case GraphicsScene::Kind::Rectangle:
        if (!outlineOnly) c.fillRect(bounds.intersected(rect()), item.color);
        break;
    case GraphicsScene::Kind::Text: {
        if (outlineOnly) break;
        c.save();
        c.clipRect(bounds);
        const int points = std::clamp(pixel(item.fontSize * zoom_), 1, 512);
        c.setFont({theme().fontFamily, points, false, false});
        c.drawText(bounds, item.text, item.color, AlignLeft | AlignVCenter);
        c.restore();
        break;
    }
    case GraphicsScene::Kind::Line: {
        const auto a = mapFromScene(item.a + delta), b = mapFromScene(item.b + delta);
        const int pen = std::max(1, pixel(item.strokeWidth * factor()));
        const Point p(pixel(a.x), pixel(a.y)), q(pixel(b.x), pixel(b.y));
        // 轴向 drawLine 的起点是色带上沿或左沿。场景端点定义的是中心线。
        if (p.y == q.y || p.x == q.x) {
            const int dx = std::abs(q.x - p.x), dy = std::abs(q.y - p.y);
            // 端点按场景的圆端命中范围延伸，折线拐角不留缺口。
            bounds = Rect(std::min(p.x, q.x) - pen / 2, std::min(p.y, q.y) - pen / 2,
                          dx + pen, dy + pen);
            if (!outlineOnly) c.fillRoundRect(RectF(bounds), pen * .5f / scaleFactor(), item.color);
        } else {
            if (!outlineOnly) c.drawLine(p, q, item.color, pen);
            if (glow > 0) outlines.push_back({{}, outline, p, q, pen, item.color});
            return;
        }
        break;
    }
    }
    if (glow > 0) outlines.push_back({bounds, outline});
}

void GraphicsView::setOverviewCacheEnabled(bool enabled) {
    if (cacheEnabled_ == enabled) return;
    cacheEnabled_ = enabled;
    overview_.reset();
    update();
}

bool GraphicsView::paintPatch(Bitmap& image, Rect patch, PointD offset, PointD delta) const {
    const Rect source = patch.translated(-pixel(offset.x), -pixel(offset.y));
    if (!rect().contains(source)) return false;
    // 先擦净移动前后的区域，连同遮挡它的图元按原层级重画。查询放宽以包含像素取整边缘。
    const auto area = RectD::fromPoints(mapToScene({double(patch.x - 2), double(patch.y - 2)}),
                                        mapToScene({double(patch.right() + 2), double(patch.bottom() + 2)}));
    const auto ids = scene_->itemsIn(area);
    std::vector<Outline> ignored;
    DisplayList list;
    DisplayListCanvas c(list, rect(), scaleFactor());
    c.translate(-pixel(offset.x), -pixel(offset.y));
    c.fillRect(patch, theme().surface);
    for (Id id : ids)
        paintItem(c, *scene_->item(id), !delta.isNull() && selected(id) ? delta : PointD{}, ignored, PaintPass::Base);
    // 在光栅阶段再裁剪，否则录制阶段会丢失从区域外延伸进来的抗锯齿边缘。
    auto target = Surface::fromBuffer(image.mutablePixels(), width(), height(), width(), PixelFormat::BGRA8);
    target.clip = source;
    Renderer renderer;
    return renderer.renderFlatBatch(target, list);
}

bool GraphicsView::drawOverview(Canvas& c, bool build) {
    const auto transform = c.transform();
    if (!cacheEnabled_ || scene_->count() < 4096 || !transform.isTranslation() ||
        transform.e != std::round(transform.e) || transform.f != std::round(transform.f) ||
        !dynamic_cast<DisplayListCanvas*>(&c) || c.blendMode() != BlendMode::SourceOver ||
        c.scaleFactor() != scaleFactor() || theme().surface.a != 255 ||
        static_cast<int64_t>(width()) * height() > 8 * 1024 * 1024) return false;
    const bool moving = drag_ == Drag::Move;
    Rect patch;
    PointD delta;
    if (moving) {
        if (build || !overview_ || selected_.size() > 16) return false;
        delta = (cursor_ - press_) * (1.0 / factor());
        for (Id id : selected_) {
            const auto box = scene_->item(id)->bounds();
            patch = patch.united(deviceBox(box)).united(deviceBox(box.translated(delta)));
        }
        patch = patch.adjusted(-2, -2, -2, -2);
        if (!rect().contains(patch) || int64_t(patch.w) * patch.h > int64_t(width()) * height() / 4) return false;
    }
    const auto& cfg = engineConfig();
    const auto& t = theme();
    if (!build) {
        if (!overview_) return false;
        auto& o = *overview_;
        const PointD d = pan_ - o.origin;
        if (o.scale != zoom_ || o.dpi != scaleFactor() || o.background != t.surface ||
            o.family != t.fontFamily || o.engine != fontEngineGeneration() || o.tuning != textTuning() ||
            o.aa != cfg.rasterAlgorithm || o.gamma != cfg.gammaCorrectBlend ||
            o.image.width() != width() || o.image.height() != height() ||
            d.x != pixel(d.x) || d.y != pixel(d.y) ||
            !rect().contains(o.ink.translated(pixel(d.x), pixel(d.y)))) {
            overview_.reset();
            return false;
        }
        if (o.revision != scene_->revision_) {
            if (o.revision + 1 != scene_->revision_ || scene_->moveDamage_.empty()) return false;
            Rect dirty;
            for (auto box : scene_->moveDamage_) dirty = dirty.united(deviceBox(box));
            dirty = dirty.adjusted(-2, -2, -2, -2);
            const Rect source = dirty.translated(-pixel(d.x), -pixel(d.y));
            if (!rect().contains(dirty) || !rect().contains(source) ||
                int64_t(dirty.w) * dirty.h > int64_t(width()) * height() / 4) return false;
            if (!paintPatch(o.image, dirty, d, {})) return false;
            o.revision = scene_->revision_;
            o.ink = o.ink.united(source);
        }
    } else {
        if (painted_.size() != static_cast<size_t>(scene_->count())) return false;
        auto o = std::make_unique<Overview>();
        for (Id id : painted_) o->ink = o->ink.united(deviceBox(scene_->item(id)->bounds()));
        o->ink = o->ink.adjusted(-1, -1, -1, -1);
        if (!rect().contains(o->ink)) return false;
        o->image = Bitmap(width(), height());
        if (!o->image.valid()) return false;
        o->revision = scene_->revision_;
        o->origin = pan_;
        o->scale = zoom_;
        o->dpi = scaleFactor();
        o->background = t.surface;
        o->family = t.fontFamily;
        o->engine = fontEngineGeneration();
        o->tuning = textTuning();
        o->aa = cfg.rasterAlgorithm;
        o->gamma = cfg.gammaCorrectBlend;
        auto target = Surface::fromBuffer(o->image.mutablePixels(), width(), height(), width(), PixelFormat::BGRA8);
        DisplayList batch;
        batch.cmds.reserve(512);
        DisplayListCanvas recorder(batch, rect(), scaleFactor());
        recorder.fillRect(rect(), t.surface);
        Renderer renderer;
        std::vector<Outline> ignored;
        for (const auto id : painted_) {
            const auto& item = *scene_->item(id);
            paintItem(recorder, item, {}, ignored, PaintPass::Base);
            if (batch.cmds.size() >= 512) {
                if (!renderer.renderFlatBatch(target, batch)) return false;
                batch.clear();
            }
        }
        if (!renderer.renderFlatBatch(target, batch)) return false;
        overview_ = std::move(o);
    }
    const PointD d = pan_ - overview_->origin;
    Bitmap frame = overview_->image; // 只在拖动预览写入时分离像素，源图留给下一帧和取消操作。
    if (moving && !delta.isNull() && !paintPatch(frame, patch, d, delta)) return false;
    c.drawImage(frame.ref(), rect(), rect().translated(pixel(d.x), pixel(d.y)), 1.f, ImageQuality::Nearest);
    return true;
}

void GraphicsView::paint(Canvas& c) {
    const auto& t = theme();
    c.fillRect(rect(), t.surface);
    if (!scene_ || rect().isEmpty()) { painted_.clear(); return; }
    c.save();
    c.clipRect(rect());
    const auto area = visibleSceneRect();
    bool cached = drawOverview(c, false);
    if (!cached) {
        overview_.reset();
        painted_ = scene_->itemsIn(area);
        cached = drawOverview(c, true);
    }
    PointD delta;
    if (drag_ == Drag::Move) {
        delta = (cursor_ - press_) * (1.0 / factor());
        // 只预览，不在每次指针移动时改动源几何。预览仍遵守原层级和视口裁剪。
        if (!cached) {
            std::erase_if(painted_, [this](Id id) { return selected(id); });
            for (Id id : selected_)
                if (scene_->item(id)->intersects(area.translated(delta * -1))) painted_.push_back(id);
            std::sort(painted_.begin(), painted_.end(), [this](Id a, Id b) { return scene_->below(a, b); });
        }
    }
    std::vector<Outline> outlines;
    if (cached) {
        auto feedback = selected_;
        for (Id id : {hover_.active(), hover_.outgoing()})
            if (id && !selected(id)) feedback.push_back(id);
        std::sort(feedback.begin(), feedback.end(), [this](Id a, Id b) { return scene_->below(a, b); });
        for (Id id : feedback)
            paintItem(c, *scene_->item(id), selected(id) ? delta : PointD{}, outlines, PaintPass::Feedback);
    } else {
        for (Id id : painted_)
            paintItem(c, *scene_->item(id), drag_ == Drag::Move && selected(id) ? delta : PointD{}, outlines);
    }
    // 选框是交互反馈，放在所有图元上方，连接设备的管线也能看见完整轮廓。
    const int pad = dp(2);
    for (const auto& frame : outlines) {
        if (frame.pen) {
            c.drawLine(frame.p, frame.q, frame.color, frame.pen + 2 * pad);
            c.drawLine(frame.p, frame.q, frame.ink, frame.pen);
        } else {
            c.strokeRect(frame.rect.adjusted(-pad, -pad, -pad, -pad), frame.color, dp(1));
        }
    }
    if (drag_ == Drag::Select) {
        const auto box = RectD::fromPoints(press_, cursor_);
        const Rect marquee(pixel(box.x), pixel(box.y), pixel(box.w), pixel(box.h));
        c.fillRect(marquee, t.selection);
        c.strokeRect(marquee, t.accent, dp(1));
    }
    c.restore();
}

void GraphicsView::cancelDrag() {
    if (drag_ == Drag::Idle) return;
    if (drag_ == Drag::Pan) {
        pan_ = startPan_;
        setCursor(CursorShape::Arrow);
    }
    drag_ = Drag::Idle;
    update();
}

void GraphicsView::mouseCaptureLostEvent() { cancelDrag(); }
void GraphicsView::setEnabled(bool enabled) {
    if (!enabled) { hover_.clear(this); cancelDrag(); }
    Widget::setEnabled(enabled);
}
void GraphicsView::setVisible(bool visible) {
    if (!visible) { hover_.clear(this); cancelDrag(); }
    Widget::setVisible(visible);
}

bool GraphicsView::mousePressEvent(MouseEvent& e) {
    if (!scene_ || !isEnabled() || drag_ != Drag::Idle) return false;
    leaveEvent();
    press_ = cursor_ = localPoint(e.pos());
    if (e.button() == MouseButton::Middle) {
        drag_ = Drag::Pan;
        startPan_ = pan_;
        setCursor(CursorShape::SizeAll);
        e.accept();
        return true;
    }
    if (e.button() != MouseButton::Left) return false;
    e.accept();
    addSelection_ = (e.modifiers() & (ControlModifier | ShiftModifier)) != 0;
    const auto id = itemAt(e.pos());
    if (!id) {
        drag_ = Drag::Select;
        return true;
    }
    const auto life = guard();
    if (addSelection_) {
        auto next = selected_;
        if (selected(id)) std::erase(next, id);
        else next.push_back(id);
        setSelection(std::move(next));
    } else if (!selected(id)) setSelection({id});
    if (life.alive() && selected(id)) drag_ = Drag::Move;
    return true;
}

bool GraphicsView::mouseMoveEvent(MouseEvent& e) {
    if (drag_ == Drag::Idle) {
        if (scene_ && isEnabled()) {
            hover_.move(this, itemAt(e.pos()), {theme().motionFastMs, ease::outCubic()});
        }
        return false;
    }
    cursor_ = localPoint(e.pos());
    e.accept();
    if (drag_ == Drag::Pan) panBy(startPan_ + (cursor_ - press_) - pan_);
    else update();
    return true;
}

void GraphicsView::leaveEvent() {
    hover_.move(this, 0, {theme().motionFastMs, ease::outCubic()});
    update();
}

bool GraphicsView::mouseReleaseEvent(MouseEvent& e) {
    const auto drag = drag_;
    if (drag == Drag::Idle || e.button() != (drag == Drag::Pan ? MouseButton::Middle : MouseButton::Left))
        return false;
    e.accept();
    drag_ = Drag::Idle;
    cursor_ = localPoint(e.pos());
    update();
    if (drag == Drag::Pan) {
        setCursor(CursorShape::Arrow);
        panBy(startPan_ + (cursor_ - press_) - pan_);
    } else if (drag == Drag::Move) {
        scene_->moveItems(selected_, (cursor_ - press_) * (1.0 / factor()), &history_);
    } else {
        auto ids = scene_->itemsIn(RectD::fromPoints(mapToScene(press_), mapToScene(cursor_)));
        if (addSelection_) ids.insert(ids.end(), selected_.begin(), selected_.end());
        setSelection(std::move(ids));
    }
    return true;
}

bool GraphicsView::wheelEvent(MouseEvent& e) {
    if (!isEnabled() || drag_ != Drag::Idle || !e.wheelDelta()) return false;
    e.accept();
    return setZoomAt(zoom_ * std::pow(1.2, e.wheelDelta() / 120.0), localPoint(e.pos()));
}

bool GraphicsView::keyPressEvent(KeyEvent& e) {
    if (e.key() == Key_Escape && drag_ != Drag::Idle) {
        cancelDrag();
        e.accept();
        return true;
    }
    if (!isEnabled() || drag_ != Drag::Idle || e.modifiers() != ControlModifier) return false;
    if (e.key() == 'Z' && history_.canUndo()) { e.accept(); history_.undo(); return true; }
    if (e.key() == 'Y' && history_.canRedo()) { e.accept(); history_.redo(); return true; }
    return false;
}
} // namespace nui
