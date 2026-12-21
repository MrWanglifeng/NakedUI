#include "nakedui/graphics/scene.h"

#include <algorithm>
#include <cmath>
#include <limits>
#include <unordered_set>

namespace nui {
namespace {
bool finite(PointD p) { return std::isfinite(p.x) && std::isfinite(p.y); }
bool valid(RectD box) {
    return box.w >= 0 && box.h >= 0 && finite({box.x, box.y}) && finite({box.right(), box.bottom()});
}
bool overlap(RectD a, RectD b) {
    return a.x <= b.right() && a.right() >= b.x && a.y <= b.bottom() && a.bottom() >= b.y;
}
double distanceToBox(PointD p, RectD box) {
    return std::hypot(p.x - std::clamp(p.x, box.x, box.right()),
                      p.y - std::clamp(p.y, box.y, box.bottom()));
}
double distanceToLine(PointD point, PointD a, PointD b) {
    const auto v = b - a;
    const double length = std::hypot(v.x, v.y);
    if (!length) return std::hypot(point.x - a.x, point.y - a.y);
    const auto unit = v * (1.0 / length);
    const auto p = point - a;
    const auto t = std::clamp(p.x * unit.x + p.y * unit.y, 0.0, length);
    return std::hypot(p.x - unit.x * t, p.y - unit.y * t);
}

// 参数线段裁剪。仅包围盒相交的斜线不应参与框选或绘制。
bool crosses(PointD a, PointD b, RectD box) {
    double first = 0, last = 1;
    const auto clip = [&](double start, double end, double lo, double hi) {
        if (start == end) return start >= lo && start <= hi;
        const double t1 = (lo - start) / (end - start);
        const double t2 = (hi - start) / (end - start);
        first = std::max(first, std::min(t1, t2));
        last = std::min(last, std::max(t1, t2));
        return first <= last;
    };
    return clip(a.x, b.x, box.x, box.right()) && clip(a.y, b.y, box.y, box.bottom());
}
} // namespace

RectD GraphicsScene::Item::bounds() const {
    const auto r = RectD::fromPoints(a, b);
    const double d = strokeWidth * .5;
    return {r.x - d, r.y - d, r.w + strokeWidth, r.h + strokeWidth};
}

bool GraphicsScene::Item::contains(PointD p, double tolerance) const {
    if (!finite(p) || tolerance < 0 || !std::isfinite(tolerance)) return false;
    if (kind == Kind::Line) return distanceToLine(p, a, b) <= strokeWidth * .5 + tolerance;
    return distanceToBox(p, bounds()) <= tolerance;
}

bool GraphicsScene::Item::intersects(RectD box) const {
    if (!valid(box) || !overlap(bounds(), box)) return false;
    if (kind != Kind::Line || crosses(a, b, box)) return true;
    // 线的圆端或侧边擦过矩形，最短距离出现在端点或矩形的某个顶点。
    const double r = strokeWidth * .5;
    if (distanceToBox(a, box) <= r || distanceToBox(b, box) <= r) return true;
    for (auto x : {box.x, box.right()})
        for (auto y : {box.y, box.bottom()})
            if (distanceToLine({x, y}, a, b) <= r) return true;
    return false;
}

void GraphicsScene::invalidate() {
    dirty_ = true;
    moveDamage_.clear();
    ++revision_;
    changed.emit();
}

GraphicsScene::Id GraphicsScene::insert(Item value) {
    if (!next_ || !finite(value.a) || !finite(value.b) || !valid(value.bounds())) return 0;
    const Id id = next_++;
    value.id = id;
    items_.emplace(id, std::move(value));
    invalidate();
    return id;
}

GraphicsScene::Id GraphicsScene::addLine(PointD a, PointD b, Color color, double width, int layer) {
    if (!std::isfinite(width) || width <= 0) return 0;
    return insert({0, Kind::Line, a, b, color, layer, width, {}});
}

GraphicsScene::Id GraphicsScene::addRect(RectD box, Color fill, int layer) {
    if (!valid(box) || box.isEmpty()) return 0;
    return insert({0, Kind::Rectangle, {box.x,box.y}, {box.right(),box.bottom()}, fill, layer, 0, {}});
}

GraphicsScene::Id GraphicsScene::addText(RectD box, std::string text, Color color, int fontSize, int layer) {
    if (!valid(box) || box.isEmpty() || text.empty() || fontSize <= 0) return 0;
    return insert({0, Kind::Text, {box.x,box.y}, {box.right(),box.bottom()}, color, layer, 0,
                   std::move(text), fontSize});
}

const GraphicsScene::Item* GraphicsScene::item(Id id) const {
    const auto it = items_.find(id);
    return it == items_.end() ? nullptr : &it->second;
}

bool GraphicsScene::setLayer(Id id, int layer) {
    auto it = items_.find(id);
    if (it == items_.end()) return false;
    if (it->second.layer != layer) {
        it->second.layer = layer;
        moveDamage_.clear();
        ++revision_;
        changed.emit();
    }
    return true;
}

bool GraphicsScene::remove(Id id) {
    if (!items_.erase(id)) return false;
    invalidate();
    return true;
}

void GraphicsScene::clear() {
    if (items_.empty()) return;
    items_.clear();
    invalidate();
}

bool GraphicsScene::below(Id a, Id b) const {
    const int left = items_.at(a).layer, right = items_.at(b).layer;
    return left != right ? left < right : a < b;
}

void GraphicsScene::ensureIndex() const {
    if (!dirty_) return;
    index_.clear();
    index_.reserve(items_.size());
    for (const auto& [id, item] : items_) index_.push_back({id, item.bounds(), 0});
    std::sort(index_.begin(), index_.end(), [](const Entry& l, const Entry& r) { return l.box.x < r.box.x; });
    double right = -std::numeric_limits<double>::infinity();
    for (auto& entry : index_) entry.maxRight = right = std::max(right, entry.box.right());
    dirty_ = false;
}

template<class Visitor>
void GraphicsScene::candidates(RectD area, Visitor visitor) const {
    if (!valid(area)) return;
    ensureIndex();
    // 按左端点二分，在前缀最右边界已离开查询范围时停止反向遍历。
    auto it = std::upper_bound(index_.begin(), index_.end(), area.right(),
                               [](double x, const Entry& e) { return x < e.box.x; });
    while (it != index_.begin()) {
        const auto& entry = *--it;
        if (entry.maxRight < area.x) break;
        if (overlap(entry.box, area)) visitor(items_.at(entry.id));
    }
}

GraphicsScene::Id GraphicsScene::pick(PointD p, double tolerance) const {
    Id found = 0;
    candidates({p.x - tolerance, p.y - tolerance, 2 * tolerance, 2 * tolerance}, [&](const Item& item) {
        if ((!found || below(found, item.id)) && item.contains(p, tolerance)) found = item.id;
    });
    return found;
}

std::vector<GraphicsScene::Id> GraphicsScene::itemsIn(RectD area) const {
    // 框选数万项时，排序比较器反复查哈希表的开销会超过几何测试。
    std::vector<std::pair<int,Id>> order;
    candidates(area, [&](const Item& item) {
        if (item.intersects(area)) order.emplace_back(item.layer, item.id);
    });
    std::sort(order.begin(), order.end());
    std::vector<Id> found;
    found.reserve(order.size());
    for (const auto& entry : order) found.push_back(entry.second);
    return found;
}

UndoResult GraphicsScene::moveItems(const std::vector<Id>& ids, PointD delta, UndoStack* history) {
    if (!finite(delta) || ids.empty()) return {UndoError::Rejected};
    struct Move { Id id; PointD a, b, nextA, nextB; };
    std::vector<Move> changes;
    std::unordered_set<Id> seen;
    for (Id id : ids) {
        if (!seen.insert(id).second) continue;
        const auto* p = item(id);
        if (!p) return {UndoError::MissingTarget, id, "position"};
        const auto a = p->a + delta, b = p->b + delta;
        if (!finite(a) || !finite(b)) return {UndoError::Rejected, id, "position"};
        if (a != p->a || b != p->b) changes.push_back({id, p->a, p->b, a, b});
    }
    if (changes.empty()) return {};
    auto move = [this, life = guard(), changes = std::move(changes)](bool redo) -> UndoResult {
        if (!life.alive()) return {UndoError::MissingTarget};
        for (const auto& change : changes) {
            const auto* p = item(change.id);
            if (!p) return {UndoError::MissingTarget, change.id, "position"};
            if (p->a != (redo ? change.a : change.nextA) || p->b != (redo ? change.b : change.nextB))
                return {UndoError::Conflict, change.id, "position"};
        }
        moveDamage_.clear();
        const bool local = changes.size() <= 16;
        if (local) moveDamage_.reserve(2 * changes.size());
        for (const auto& change : changes) {
            auto& p = items_.at(change.id);
            if (local) moveDamage_.push_back(p.bounds());
            p.a = redo ? change.nextA : change.a;
            p.b = redo ? change.nextB : change.b;
            if (local) moveDamage_.push_back(p.bounds());
        }
        dirty_ = true;
        ++revision_;
        changed.emit();
        return {};
    };
    return history ? history->execute({"move", std::move(move)}) : move(true);
}

} // namespace nui
