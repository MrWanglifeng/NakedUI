#include "nakedui/widgets/dockarea.h"

#include "nakedui/graphics/canvas.h"
#include "nakedui/graphics/icon.h"
#include "nakedui/core/visual.h"
#include "nakedui/widgets/dockcontainer.h"
#include "nakedui/widgets/dockmanager.h"
#include "nakedui/widgets/dockwidget.h"
#include "nakedui/core/window.h"
#include "dockpaint.h"
#include "../motion_util.h"
#include "../page_transition.h"

#include <algorithm>
#include <cmath>

namespace nui {

namespace {

constexpr int kTitleBarHeight = 25;
// 按钮边长：PipeUI 的 DockTitleBarButton 取 max(iconSizeExtraSmall + 10, 字高 - spacing/4)，
// 12 + 10 = 22，和这套主题的字高同档。收紧成正方形后，悬停底色才是"一小块"而不是长条。
constexpr int kButtonWidth = 30;
constexpr int kButtonIcon = 12;   // 与 PipeUI 的 theme.iconSizeExtraSmall 同一档
constexpr int kFrameRadius = 5;
constexpr int kFrameBorder = 1;   // 设备像素
constexpr int kTabMin = 76;
constexpr int kTabMax = 190;
constexpr int kTabLeftPadding = 10;
constexpr int kTabRightPadding = 12;
constexpr int kTabIconSize = 14;
constexpr int kTabIconGap = 6;
constexpr int kScrollArrowWidth = 18;
// 工作区页签自带的关闭键（仅工作区精简页签样式使用，普通 Dock 页签保持原样）
constexpr int kTabCloseSize = 16;
constexpr int kTabCloseGap = 4;
constexpr int kTabCloseMargin = 5;

FontSpec tabFont(const Theme& t, bool active) {
    FontSpec f;
    f.family = t.fontFamily;
    f.pointSize = t.fontNormal;
    // 活动页签加粗一档：深色主题下光靠底色深浅分不出来
    f.bold = active;
    return f;
}

// ---- 标题带按钮集合（照 PipeUI DockAreaTitleBar 的可见性规则） ----
//   停靠区：图钉(自动隐藏) + 浮动 + 关闭，各自受面板能力位约束；
//          中央工作区把 AutoHide/Floatable 能力位摘掉，所以图钉与浮动键自动消失。
//   浮窗组：保留图钉与关闭当前页，停靠回主窗在窗体标题栏。
struct TitleButtons {
    bool dock = false;
    bool pin = false;
    bool floating = false;
    bool close = false;
    int count() const {
        return (dock ? 1 : 0) + (pin ? 1 : 0) + (floating ? 1 : 0) + (close ? 1 : 0);
    }
};

TitleButtons titleButtonsFor(const DockArea* area) {
    TitleButtons b;
    if (!area) return b;
    DockManager* m = area->manager();
    // 工作区是不可拖出/不浮动的固定区域：标题带上不出现任何按钮，
    // 关闭入口只放在各个文档页签上（只关闭该页签本身）。
    if (m && m->isWorkspaceTabBarStyle()) return b;
    DockWidget* cur = area->currentDock();
    if (!cur) return b;
    // 区域级覆盖优先（工作区文档页签默认常显），没设过就按当前页的能力位走
    b.close = area->closeButtonVisible().value_or(cur->hasFeature(DockFeature::Closable));
    if (m && m->isDockAreaAutoHidden(area)) {
        b.dock = true;   // 自动隐藏弹出层可直接停回主容器
        return b;
    }
    b.pin = m && m->canAutoHideArea(area);
    b.floating = m && !m->isDockAreaFloating(area) && m->canFloatArea(area);
    return b;
}

// 从左到右的真实顺序（最右永远是关闭键）
int titleButtonOrder(const TitleButtons& plan, DockTitleButton* out) {
    int n = 0;
    if (plan.dock) out[n++] = DockTitleButton::Dock;
    if (plan.pin) out[n++] = DockTitleButton::AutoHide;
    if (plan.floating) out[n++] = DockTitleButton::Float;
    if (plan.close) out[n++] = DockTitleButton::Close;
    return n;
}

// 画一枚标题带图标。几何全部照搬 PipeUI：
//   Close / Float(Restore)：WindowIcons 那套（端点平头），
//   Dock  / Pin            ：SVG 路径，Pin 另有一条实心竖带。
//
// 关键：**按"墨迹"归一**，不是按 24 栅格整格缩放。四个图标在 24 栅格里的实际外框差很多
// （Close 只有 6..18，DockBack 是 1.2..22.8），直接同一 size 画出来就成了
// "叉特别小、箭头特别大"。这里先把每个图标的墨迹框缩到同一个边长，再按墨迹中心对齐按钮中心；
// 线宽也统一成同一个物理值，不再分"细一档 / SVG 那档"。
struct InkBox { float x0, y0, x1, y1; };

InkBox inkBoxOf(IconId id) {
    switch (id) {
    case IconId::Minimize:   return {4.f, 12.f, 20.f, 12.f};
    case IconId::Maximize:   return {4.f, 4.f, 20.f, 20.f};
    case IconId::Close:      return {6.f, 6.f, 18.f, 18.f};
    case IconId::Restore:    return {5.f, 5.f, 19.f, 19.f};
    case IconId::DockBack:   return {1.2f, 1.2f, 22.8f, 22.8f};
    case IconId::DockPin:    return {1.2f, 1.8f, 22.8f, 22.2f};
    default:                 return {0.f, 0.f, 24.f, 24.f};
    }
}

struct GlyphFrame {
    int size = 24;        // 传给 iconGeometry 的栅格像素（24 栅格整体缩放后的边长）
    Point origin;         // 该栅格左上角落在按钮里的位置
    float stroke = 1.5f;  // 统一的物理线宽
};

GlyphFrame glyphFrameFor(const Canvas& c, IconId id, const Rect& r) {
    const InkBox ink = inkBoxOf(id);
    const float inkW = std::max(0.001f, ink.x1 - ink.x0);
    const float inkH = std::max(0.001f, ink.y1 - ink.y0);
    // 目标墨迹：按钮里留 4dp 呼吸，且不超过 ICON 档位
    const int target = std::max(1, std::min(c.dp(kButtonIcon), std::min(r.w, r.h) - c.dp(4)));
    const float k = static_cast<float>(target) / std::max(inkW, inkH);
    GlyphFrame f;
    f.size = std::max(1, static_cast<int>(std::lround(24.f * k)));
    const float kk = static_cast<float>(f.size) / 24.f;
    const float inkCx = (ink.x0 + ink.x1) * 0.5f * kk;
    const float inkCy = (ink.y0 + ink.y1) * 0.5f * kk;
    f.origin = Point(static_cast<int>(std::lround(r.x + r.w * 0.5f - inkCx)),
                     static_cast<int>(std::lround(r.y + r.h * 0.5f - inkCy)));
    f.stroke = std::max(1.5f, 1.25f * c.scaleFactor());
    return f;
}

void drawTitleGlyph(Canvas& c, DockTitleButton b, const Rect& r, const Color& fg) {
    IconId id = IconId::None;
    switch (b) {
    case DockTitleButton::Close:    id = IconId::Close; break;
    case DockTitleButton::Float:    id = IconId::Restore; break;
    case DockTitleButton::AutoHide: id = IconId::DockPin; break;
    case DockTitleButton::Dock:     id = IconId::DockBack; break;
    case DockTitleButton::None:     return;
    }
    detail::paintDockButtonIcon(c, id, r, fg);
}

Rect lerpRect(const Rect& a, const Rect& b, float t) {
    t = std::clamp(t, 0.f, 1.f);
    auto mix = [t](int x, int y) { return static_cast<int>(std::lround(x + (y - x) * t)); };
    return Rect(mix(a.x, b.x), mix(a.y, b.y), std::max(1, mix(a.w, b.w)), mix(a.h, b.h));
}

}  // namespace

void detail::paintDockButtonIcon(Canvas& c, IconId id, const Rect& r, Color fg) {
    if (r.isEmpty()) return;
    const GlyphFrame f = glyphFrameFor(c, id, r);
    if (id == IconId::DockPin) {
        // 实心带与轮廓共用同一套 24 栅格坐标，必须用同一 frame 画，否则会错开
        if (PathRef band = iconFilledGeometry(IconId::DockPinBand, f.size)) c.fillPath(band, f.origin, fg);
    }
    if (PathRef g = iconGeometry(id, f.size, f.stroke)) c.fillPath(g, f.origin, fg);
}

// ================================================================ DockTitleBar

DockTitleBar::DockTitleBar(DockArea* area) : area_(area) {
    setCursor(CursorShape::Arrow);
    setToolTip("拖动标题带可移动；拖动页签可换位置");
}

bool DockTitleBar::workspaceTabStyle() const {
    return area_ && area_->manager() && area_->manager()->isWorkspaceTabBarStyle();
}

std::vector<int> DockTitleBar::naturalTabWidths() const {
    std::vector<int> out;
    if (!area_) return out;
    const Theme& t = theme();
    const bool ws = workspaceTabStyle();
    for (DockWidget* d : area_->docks()) {
        const FontSpec f = tabFont(t, false);
        const int textW = d ? measureTextStandalone(d->title(), f, scaleFactor(), -1, 0).w : 0;
        const int iconWidth = d && d->icon() != 0 ? dp(kTabIconSize) + dp(kTabIconGap) : 0;
        int padding = dp(kTabLeftPadding) + dp(kTabRightPadding);
        if (ws) padding += dp(kTabCloseSize) + dp(kTabCloseGap);
        out.push_back(std::clamp(textW + iconWidth + padding, dp(kTabMin), dp(kTabMax)));
    }
    return out;
}

Rect DockTitleBar::tabCloseRect(int index) const {
    if (!workspaceTabStyle() || !area_) return Rect();
    const int n = area_->count();
    if (index < 0 || index >= n || dragTab_ >= 0) return Rect();
    const TabLayout lay = layoutTabs();
    if (index >= static_cast<int>(lay.rects.size())) return Rect();
    const Rect r = lay.rects[static_cast<size_t>(index)];
    if (r.isEmpty()) return Rect();
    const std::vector<int> natural = naturalTabWidths();
    // 被页签条右边界截断的半枚页签不显示关闭键，避免点到被裁掉一半的叉
    if (index < static_cast<int>(natural.size()) && r.w < natural[static_cast<size_t>(index)]) return Rect();
    const int sz = std::min(dp(kTabCloseSize), std::max(0, r.h - dp(6)));
    if (sz <= 0 || r.w < sz + dp(8)) return Rect();
    return Rect(r.right() - dp(kTabCloseMargin) - sz, r.y + (r.h - sz) / 2, sz, sz);
}

int DockTitleBar::tabCloseAt(const Point& p) const {
    if (!workspaceTabStyle() || !area_) return -1;
    const TabLayout lay = layoutTabs();
    for (int slot : lay.order) {
        if (slot < 0) continue;
        const Rect cr = tabCloseRect(slot);
        if (!cr.isEmpty() && cr.contains(p)) return slot;
    }
    return -1;
}

// 排布规则（对齐 PipeUI PipeTabBar 的滚动键）：
//   放得下 → 全部平铺；
//   放不下 → 两端各让出一格给 « / »，页签从 scroll_ 开始按自然宽度铺，
//            铺到边界就停，剩下的靠滚动键翻。
// 占位拖动时（dragTab_ 有效）先把被拖的那枚摘出来，按落点位置插一个等宽空槽，
// 其余页签跟着回流 —— 条上看到的始终是"松手之后的样子"。
DockTitleBar::TabLayout DockTitleBar::layoutTabs() const { return layoutTabsForScroll(scroll_); }

DockTitleBar::TabLayout DockTitleBar::layoutTabsForScroll(int scrollIndex) const {
    TabLayout out;
    if (!area_) return out;
    const int n = area_->count();
    if (n <= 0) return out;

    const Rect strip = tabStripRect();
    const std::vector<int> natural = naturalTabWidths();

    // 条上的实际顺序：拖动时是"剩下的页签 + 一个 -1 空槽"
    std::vector<int> slots;
    int gapWidth = 0;
    const bool placeholder = dragTab_ >= 0 && dragTab_ < n;
    if (placeholder) {
        gapWidth = natural[static_cast<size_t>(dragTab_)];
        int at = dragInsert_ < 0 ? dragTab_ : std::clamp(dragInsert_, 0, n);
        int pos = 0;
        for (int i = 0; i < n; ++i) {
            if (i == dragTab_) continue;
            if (i >= at) break;
            ++pos;
        }
        for (int i = 0; i < n; ++i) {
            if (i == dragTab_) continue;
            slots.push_back(i);
        }
        slots.insert(slots.begin() + pos, -1);
    } else {
        for (int i = 0; i < n; ++i) slots.push_back(i);
    }
    out.order = slots;

    auto widthOf = [&](int slot) { return slot < 0 ? gapWidth : natural[static_cast<size_t>(slot)]; };
    int total = 0;
    for (int slot : slots) total += widthOf(slot);

    out.overflow = total > strip.w;
    const int arrow = dp(kScrollArrowWidth);
    int x = strip.x;
    int limit = strip.x + strip.w;
    if (out.overflow) {
        x += arrow;
        limit -= arrow;
    }

    const int count = static_cast<int>(slots.size());
    int first = out.overflow ? std::clamp(scrollIndex, 0, std::max(0, count - 1)) : 0;
    // 滚过头（面板关掉了）时兜回来
    while (first > 0 && widthOf(slots[static_cast<size_t>(first)]) > limit - x) --first;
    out.first = first;
    out.rects.assign(static_cast<size_t>(n), Rect());
    out.last = first - 1;
    if (limit - x <= 0) return out;

    for (int k = first; k < count; ++k) {
        const int slot = slots[static_cast<size_t>(k)];
        const int w = widthOf(slot);
        if (x >= limit) break;
        const int visible = std::min(w, limit - x);
        const Rect r(x, strip.y, std::max(1, visible), strip.h);
        // 空槽记在"被拖页签"自己的下标上：它就该是空的那一格
        const int key = slot < 0 ? dragTab_ : slot;
        out.rects[static_cast<size_t>(key)] = r;
        out.last = k;
        x += w;
        if (visible < w) break;   // 半枚页签不往后铺，读起来是"这里被切了"
    }
    return out;
}

bool DockTitleBar::scrollNeeded() const { return layoutTabs().overflow; }

Rect DockTitleBar::scrollRect(bool rightSide) const {
    if (!area_ || !scrollNeeded()) return Rect();
    const Rect strip = tabStripRect();
    const int w = dp(kScrollArrowWidth);
    return Rect(rightSide ? strip.x + strip.w - w : strip.x, strip.y, w, strip.h);
}

bool DockTitleBar::canScrollRight() const {
    if (!area_) return false;
    const TabLayout lay = layoutTabs();
    if (!lay.overflow) return false;
    return lay.last < static_cast<int>(lay.order.size()) - 1;
}

void DockTitleBar::resetScrollAnimation() {
    scrollFromRects_.clear();
    scroll01_ = 1.f;
    scrollShiftPx_ = 0;
}

void DockTitleBar::startScrollTo(int next) {
    if (!area_) return;
    const int n = area_->count();
    if (n <= 0) return;
    next = std::clamp(next, 0, n - 1);
    if (next == scroll_) return;

    const Motion m = detail::dockStyleOf(*this).tab;
    if (m.ms <= 0 || !anim::allowsMotion(this)) {
        scroll_ = next;
        resetScrollAnimation();
        update();
        return;
    }

    // 快照当前画面（如果上一次翻页动画还没结束，先把它当前的位移算进去，避免连点跳回）。
    TabLayout oldLay = layoutTabsForScroll(scroll_);
    if (scroll01_ < 0.999f) {
        const int curShift = static_cast<int>(std::lround(static_cast<float>(scrollShiftPx_) * (1.f - scroll01_)));
        for (Rect& r : oldLay.rects) {
            if (!r.isEmpty()) r.x += curShift;
        }
    }

    TabLayout pureOld = layoutTabsForScroll(scroll_);
    TabLayout pureNew = layoutTabsForScroll(next);
    const auto widthOfSlot = [&](const TabLayout& lay, int slot) -> int {
        if (slot >= 0 && slot < static_cast<int>(lay.rects.size()) && !lay.rects[static_cast<size_t>(slot)].isEmpty())
            return lay.rects[static_cast<size_t>(slot)].w;
        return dp(kScrollArrowWidth);
    };
    int shift = 0;
    if (next > scroll_) {
        const int slot = pureOld.first < static_cast<int>(pureOld.order.size())
            ? pureOld.order[static_cast<size_t>(pureOld.first)] : -1;
        shift = widthOfSlot(pureOld, slot);
    } else {
        const int slot = pureNew.first < static_cast<int>(pureNew.order.size())
            ? pureNew.order[static_cast<size_t>(pureNew.first)] : -1;
        shift = -widthOfSlot(pureNew, slot);
    }

    scrollFromRects_ = oldLay.rects;
    scrollShiftPx_ = shift;
    scroll_ = next;
    scroll01_ = 0.f;
    detail::animateTo01(this, scroll01_, 1.f, m);
    update();
}

void DockTitleBar::scrollBy(int delta) {
    if (!area_ || delta == 0) return;
    const int n = area_->count();
    if (n <= 0) return;
    const int next = std::clamp(scroll_ + delta, 0, n - 1);
    if (next != scroll_) startScrollTo(next);
}

void DockTitleBar::ensureTabVisible(int index) {
    if (!area_) return;
    const int n = area_->count();
    if (n <= 0) {
        scroll_ = 0;
        resetScrollAnimation();
        return;
    }
    index = std::clamp(index, 0, n - 1);
    if (index < scroll_) {
        scroll_ = index;
        resetScrollAnimation();
        update();
        return;
    }
    for (int guard = 0; guard < n; ++guard) {
        const TabLayout lay = layoutTabsForScroll(scroll_);
        if (!lay.rects[static_cast<size_t>(index)].isEmpty() || scroll_ >= n - 1) break;
        ++scroll_;
        resetScrollAnimation();
    }
    update();
}

Rect DockTitleBar::tabStripRect() const {
    int buttons = 0;
    if (area_) buttons = titleButtonsFor(area_).count() * dp(kButtonWidth);
    if (!workspaceTabStyle()) buttons += static_cast<int>(customButtons_.size()) * dp(kButtonWidth);
    return Rect(0, 0, std::max(0, width() - buttons), height());
}

Rect DockTitleBar::tabRect(int index) const {
    if (!area_ || index < 0 || index >= area_->count()) return Rect();
    const TabLayout lay = layoutTabs();
    if (index >= static_cast<int>(lay.rects.size())) return Rect();
    return lay.rects[static_cast<size_t>(index)];
}

int DockTitleBar::tabAt(const Point& p) const {
    if (!area_) return -1;
    const TabLayout lay = layoutTabs();
    // 按条上的实际顺序找（占位拖动时被拖那枚让出的空槽不算页签）
    for (int slot : lay.order) {
        if (slot < 0) continue;
        const Rect r = lay.rects[static_cast<size_t>(slot)];
        if (!r.isEmpty() && r.contains(p)) return slot;
    }
    return -1;
}

int DockTitleBar::tabInsertionIndex(const Point& p) const {
    const TabLayout layout = layoutTabs();
    for (int k = layout.first; k <= layout.last; ++k) {
        const int slot = layout.order[static_cast<size_t>(k)];
        if (slot < 0) {
            // 指针压在空槽里：沿用当前落点，免得空槽跟着指针左右抖
            const Rect gap = layout.rects[static_cast<size_t>(dragTab_)];
            if (!gap.isEmpty() && gap.contains(p)) return dragInsert_ < 0 ? dragTab_ : dragInsert_;
            continue;
        }
        const Rect tab = layout.rects[static_cast<size_t>(slot)];
        if (tab.contains(p)) return p.x < tab.x + tab.w / 2 ? slot : slot + 1;
    }
    return -1;
}

void DockTitleBar::setDragState(int dragged, int insert) {
    if (!area_ || dragged < 0 || dragged >= area_->count()) {
        clearDragState();
        return;
    }
    const int clamp = std::clamp(insert < 0 ? dragged : insert, 0, area_->count());
    if (dragTab_ == dragged && dragInsert_ == clamp) return;
    auto before = layoutTabs().rects;
    if (reflow01_ < 0.999f && reflowFrom_.size() == before.size()) {
        for (size_t i = 0; i < before.size(); ++i) {
            if (!before[i].isEmpty() && !reflowFrom_[i].isEmpty())
                before[i] = lerpRect(reflowFrom_[i], before[i], reflow01_);
        }
    }
    dragTab_ = dragged;
    dragInsert_ = clamp;
    // 其余页签从当前画面位置滑到让位后的新位置，而不是瞬移。
    reflowFrom_ = std::move(before);
    reflow01_ = 0.f;
    detail::animateTo01(this, reflow01_, 1.f, detail::dockStyleOf(*this).tab);
    update();
}

void DockTitleBar::clearDragState() {
    if (dragTab_ < 0 && dragInsert_ < 0) return;
    auto before = layoutTabs().rects;
    if (reflow01_ < 0.999f && reflowFrom_.size() == before.size()) {
        for (size_t i = 0; i < before.size(); ++i) {
            if (!before[i].isEmpty() && !reflowFrom_[i].isEmpty())
                before[i] = lerpRect(reflowFrom_[i], before[i], reflow01_);
        }
    }
    dragTab_ = -1;
    dragInsert_ = -1;
    reflowFrom_ = std::move(before);
    reflow01_ = 0.f;
    detail::animateTo01(this, reflow01_, 1.f, detail::dockStyleOf(*this).tab);
    update();
}

void DockTitleBar::beginTabSwitch(const Rect& from) {
    if (from.isEmpty()) return;
    activeFrom_ = from;
    activeAnim_ = 0.f;
    detail::animateTo01(this, activeAnim_, 1.f, detail::dockStyleOf(*this).tab);
    update();
}

void DockTitleBar::paintTabInsertion(Canvas& c, int index) const {
    const TabLayout layout = layoutTabs();
    if (layout.last < 0 || layout.order.empty()) return;

    // 可视段（按条上的实际顺序取），空槽也算在里面
    int spanLeft = 0;
    int spanRight = 0;
    bool any = false;
    for (int k = layout.first; k <= layout.last; ++k) {
        const int slot = layout.order[static_cast<size_t>(k)];
        const Rect r = slot < 0 ? layout.rects[static_cast<size_t>(dragTab_)]
                                : layout.rects[static_cast<size_t>(slot)];
        if (r.isEmpty()) continue;
        if (!any) {
            spanLeft = r.x;
            any = true;
        }
        spanRight = std::max(spanRight, r.right());
    }
    if (!any) return;

    int boundary = -1;
    if (dragTab_ >= 0) {
        // 占位拖动：落点就是那个空槽，分割线画在槽的左沿
        const Rect gap = layout.rects[static_cast<size_t>(dragTab_)];
        if (gap.isEmpty()) return;
        boundary = gap.x;
    } else {
        if (index < layout.first || index > layout.last + 1) return;
        boundary = index <= layout.last ? layout.rects[static_cast<size_t>(index)].x : spanRight;
    }

    const int line = std::max(2, dp(2));
    if (spanRight - spanLeft < line) return;
    // 空槽压在最左一格时，分割线别贴着区域边框画，往内让一格
    const int x = std::clamp(boundary - line / 2, spanLeft + 1, std::max(spanLeft + 1, spanRight - line));
    const int top = dp(3);
    c.fillRect(Rect(x, top, line, std::max(0, height() - 2 * top)), detail::dockStyleOf(*this).insertLine);
}

Rect DockTitleBar::buttonRect(DockTitleButton b) const {
    if (!area_ || b == DockTitleButton::None) return Rect();
    DockTitleButton order[4];
    const int n = titleButtonOrder(titleButtonsFor(area_), order);
    const int slot = dp(kButtonWidth);
    const int h = std::min(dp(24), height());
    const int top = std::max(0, (height() - h) / 2);
    for (int i = 0; i < n; ++i) {
        if (order[i] == b) return Rect(width() - (n - i) * slot, top, slot, h);
    }
    return Rect();
}

DockTitleButton DockTitleBar::buttonAt(const Point& p) const {
    if (!area_) return DockTitleButton::None;
    DockTitleButton order[4];
    const int n = titleButtonOrder(titleButtonsFor(area_), order);
    for (int i = 0; i < n; ++i) {
        const Rect r = buttonRect(order[i]);
        if (!r.isEmpty() && r.contains(p)) return order[i];
    }
    return DockTitleButton::None;
}

void DockTitleBar::setCustomButtons(std::vector<Widget*> buttons) {
    for (Widget* button : customButtons_) {
        button->setParent(nullptr);
        if (auto* manager = area_->manager()) manager->scheduleDelete(button);
        else delete button;
    }
    customButtons_ = std::move(buttons);
    std::erase(customButtons_, nullptr);
    for (Widget* button : customButtons_) addChild(button);
    resizeEvent(Size(width(), height()));
}

void DockTitleBar::resizeEvent(const Size& oldSize) {
    Widget::resizeEvent(oldSize);
    const int slot = dp(kButtonWidth);
    const int buttonHeight = std::min(dp(24), height());
    const bool ws = workspaceTabStyle();
    int x = width() - (titleButtonsFor(area_).count() + (ws ? 0 : static_cast<int>(customButtons_.size()))) * slot;
    for (Widget* button : customButtons_) {
        if (!button) continue;
        button->setGeometry(Rect(x, (height() - buttonHeight) / 2, slot, buttonHeight));
        button->setVisible(!ws);
        if (!ws) x += slot;
    }
    ensureTabVisible(area_ ? area_->currentIndex() : -1);
}

Size DockTitleBar::sizeHint() const { return Size(dp(240), dp(kTitleBarHeight)); }

Size DockTitleBar::minimumSizeHint() const { return Size(dp(80), dp(kTitleBarHeight)); }

void DockTitleBar::paint(Canvas& c) {
    const Theme& t = theme();
    const DockStyle& ds = detail::dockStyleOf(*this);
    const bool barOnly = area_ && area_->manager() && area_->manager()->isWorkspaceTabBarStyle();
    c.save();
    if (area_ && !area_->windowContent_ && area_->contentMargin_ >= kFrameRadius) {
        // 只裁标题带上沿的圆角，底部的分隔线横跨整条标题带。
        c.clipRoundRect(Rect(-kFrameBorder, -kFrameBorder, area_->width(), height() + dp(kFrameRadius)), kFrameRadius);
    }
    const Rect titleRect = rect();
    if (ds.titleShape) {
        VisualState vs;
        vs.enabled = isEnabled();
        vs.focused = hasFocus();
        ds.titleShape.call(c, titleRect, vs);
    } else {
        c.fillRect(titleRect, ds.titleBg);
    }

    // 页签
    if (area_) {
        const TabLayout lay = layoutTabs();
        const float scrollP = std::clamp(scroll01_, 0.f, 1.f);
        const int scrollShift = static_cast<int>(std::lround(static_cast<float>(scrollShiftPx_) * (1.f - scrollP)));
        const bool scrolling = scrollP < 0.999f;
        const auto shownRect = [&](int idx, const Rect& cur) -> Rect {
            if (reflow01_ >= 0.999f || idx < 0 || idx >= static_cast<int>(reflowFrom_.size()))
                return cur;
            const Rect& from = reflowFrom_[static_cast<size_t>(idx)];
            if (from.isEmpty() || cur.isEmpty()) return cur;
            return lerpRect(from, cur, reflow01_);
        };
        const Rect strip = tabStripRect();
        const Rect contentClip = lay.overflow
            ? Rect(strip.x + dp(kScrollArrowWidth), strip.y,
                   std::max(0, strip.w - dp(kScrollArrowWidth) * 2), strip.h)
            : strip;
        // 翻页滑动期间以及溢出状态下都把页签内容裁在左右翻页键之间：
        // 新进入的页签从右侧/左侧滑入，旧页签滑出边缘时不压到翻页键上。
        const bool clipTabs = lay.overflow && (scrolling || scrollShift != 0);
        if (clipTabs) {
            c.save();
            c.clipRect(contentClip);
        }

        const auto drawTabItem = [&](int i, const Rect& r, bool isSlot, bool drawLeftDivider) {
            if (r.isEmpty()) return;
            const bool active = !isSlot && (i == area_->currentIndex());
            const float hover = !isSlot && isEnabled() ? tabFade_.level(i + 1) : 0.f;
            if (isSlot) {
                // 占位拖动：铺一层很淡的落点填充；工作区精简样式不画边框。
                c.fillRoundRect(r, kFrameRadius, ds.dropSlotFill);
                if (!barOnly) c.strokeRoundRect(r, kFrameRadius, ds.dropSlotEdge, std::max(1, dp(1)));
            } else if (barOnly) {
                // 工作区页签：不铺点击/悬停底色，也不画边框，只保留底部色条。
                if (active || hover) {
                    Rect barR = r;
                    if (active && activeAnim_ < 0.999f && !activeFrom_.isEmpty())
                        barR = lerpRect(activeFrom_, r, activeAnim_);
                    const int ih = std::max(1, dp(2));
                    const int inset = dp(8);
                    const int bw = std::max(0, barR.w - inset * 2);
                    if (bw > 0) {
                        Color bc = ds.tabIndicator;
                        if (!active) {
                            const Color& th = ds.tabHover;
                            bc = detail::mix01(Color(th.r, th.g, th.b, 0), th, hover);
                        }
                        c.fillRoundRect(Rect(barR.x + inset, barR.y + barR.h - ih - dp(2), bw, ih), 1, bc);
                    }
                }
            } else if (active) {
                // 普通 Dock 页签保持完整状态样式：活动底板 + hover 底色。
                Rect activeRect = r;
                if (activeAnim_ < 0.999f && !activeFrom_.isEmpty())
                    activeRect = lerpRect(activeFrom_, r, activeAnim_);
                c.fillRoundRect(activeRect, kFrameRadius, ds.frameBg);
                c.fillRect(Rect(activeRect.x, activeRect.y + activeRect.h / 2, activeRect.w,
                                (activeRect.h + 1) / 2), ds.frameBg);
            } else if (hover) {
                // 普通 Dock 页签的 hover 底色与 focusGlow 共用同一几何（圆角同活动页签）。
                const SurfaceGeometry g = makeSurfaceGeometry(r, kFrameRadius, 0, false, c.scaleFactor());
                const Color& th = ds.tabHover;
                c.fillRoundRect(g.fill, g.fillRadius,
                                detail::mix01(Color(th.r, th.g, th.b, 0), th, hover));
            }
            if (drawLeftDivider && !barOnly && !isSlot)
                c.fillRect(Rect(r.x, r.y + dp(8), 1, r.h - dp(16)), ds.titleDivider);

            DockWidget* d = area_->dockAt(i);
            Rect label = r.adjusted(dp(kTabLeftPadding), 0,
                                    dp(kTabRightPadding) + (barOnly ? dp(kTabCloseSize) + dp(kTabCloseGap) : 0), 1);
            const int side = dp(kTabIconSize);
            const int iconWidth = side + dp(kTabIconGap);
            if (d && d->icon() != 0 && label.w >= iconWidth + dp(8) && label.h >= side) {
                const auto icon = static_cast<IconId>(d->icon());
                if (auto path = iconGeometry(icon, side, std::max(1.f, side / 12.f))) {
                    c.fillPath(path, Point(label.x, label.y + (label.h - side) / 2),
                               active ? ds.tabIconActive : ds.tabIcon);
                }
                label = label.adjusted(iconWidth, 0, 0, 0);
            }
            c.setFont(tabFont(t, false));
            if (!label.isEmpty() && d) {
                c.drawText(label, d->title(), active ? ds.tabTextActive : ds.tabText,
                           AlignLeft | AlignVCenter | TextEllipsis | TextClip);
            }
            // 工作区页签内关闭键：只关闭该页签本身，不提供区域级关闭/浮动入口。
            if (barOnly && !isSlot && d && reflow01_ >= 0.999f) {
                const Rect cr = tabCloseRect(i);
                if (!cr.isEmpty()) {
                    const float closeHover = isEnabled() ? closeFade_.level(i + 1) : 0.f;
                    if (closeHover) c.fillRoundRect(cr, 4, ds.buttonCloseHover.withAlpha(int(closeHover * ds.buttonCloseHover.a)));
                    const Color cc = detail::mix01(active ? ds.tabTextActive : ds.tabText, ds.buttonGlyphOnClose, closeHover);
                    detail::paintDockButtonIcon(c, IconId::Close, cr, cc);
                }
            }
        };

        // 先画滑出中的旧页签（背景到前景）：它们在新排布里已经没有目标位置，
        // 按起始快照从 0 位移出反向边缘，避免翻页瞬间直接消失。
        if (scrolling && scrollFromRects_.size() == lay.rects.size()) {
            for (int k = 0; k < static_cast<int>(lay.order.size()); ++k) {
                const int slot = lay.order[static_cast<size_t>(k)];
                if (slot < 0 || slot >= static_cast<int>(lay.rects.size())) continue;
                if (!lay.rects[static_cast<size_t>(slot)].isEmpty()) continue;
                Rect from = scrollFromRects_[static_cast<size_t>(slot)];
                if (from.isEmpty()) continue;
                from.x -= scrollShift;
                drawTabItem(slot, from, false, false);
            }
        }

        for (int k = 0; k < static_cast<int>(lay.order.size()); ++k) {
            const int slot = lay.order[static_cast<size_t>(k)];
            const bool isSlot = slot < 0;
            const int i = isSlot ? dragTab_ : slot;
            if (i < 0) continue;
            const Rect cur = isSlot ? lay.rects[static_cast<size_t>(dragTab_)]
                                    : lay.rects[static_cast<size_t>(slot)];
            Rect r = shownRect(i, cur);
            if (r.isEmpty()) continue;
            if (scrollShift != 0) r.x += scrollShift;
            drawTabItem(i, r, isSlot, !barOnly && !isSlot && k > lay.first);
        }

        if (clipTabs) c.restore();

        // 溢出时的滚动键：左「‹」右「›」，滚到头那侧变暗
        if (lay.overflow) {
            const int lw = std::max(1, dp(1));
            const int s = dp(4);
            for (int side = 0; side < 2; ++side) {
                const bool right = side == 1;
                const Rect ar = scrollRect(right);
                if (ar.isEmpty()) continue;
                const bool enabled = right ? canScrollRight() : (scroll_ > 0);
                if (const float fade = arrowFade_.level(right ? 1 : -1); isEnabled() && enabled && fade > 0) {
                    const Rect arBase(ar.x + dp(2), ar.y + dp(4), std::max(1, ar.w - dp(4)),
                                      std::max(1, ar.h - dp(8)));
                    const SurfaceGeometry g =
                        makeSurfaceGeometry(arBase, theme().radiusSmall, 0, false, c.scaleFactor());
                    c.fillRoundRect(g.fill, g.fillRadius, ds.scrollArrowHover.withAlpha(int(ds.scrollArrowHover.a * fade)));
                }
                const Color fg = enabled ? ds.scrollArrow : ds.scrollArrowDisabled;
                const Point ctr(ar.x + ar.w / 2, ar.y + ar.h / 2);
                if (right) {
                    c.drawLine(Point(ctr.x - s / 2, ctr.y - s), Point(ctr.x + s / 2, ctr.y), fg, lw);
                    c.drawLine(Point(ctr.x + s / 2, ctr.y), Point(ctr.x - s / 2, ctr.y + s), fg, lw);
                } else {
                    c.drawLine(Point(ctr.x + s / 2, ctr.y - s), Point(ctr.x - s / 2, ctr.y), fg, lw);
                    c.drawLine(Point(ctr.x - s / 2, ctr.y), Point(ctr.x + s / 2, ctr.y + s), fg, lw);
                }
            }
        }
    }

    // 右侧按键：常态不铺底色（直接透出标题带的像素，从根上保证同色），
    // 只在悬停时叠一块内缩 1px 的圆角块 —— 与 PipeUI DockTitleBarButton 一致。
    DockTitleButton order[4];
    const int n = titleButtonOrder(titleButtonsFor(area_), order);
    for (int i = 0; i < n; ++i) {
        const DockTitleButton b = order[i];
        const Rect r = buttonRect(b);
        if (r.isEmpty()) continue;
        const float hovered = isEnabled() ? buttonFade_.level(int(b)) : 0.f;
        if (hovered) {
            // 与 focusGlow 共用 SurfaceGeometry：底色 / 边框 / 光晕同一矩形与圆角。
            const SurfaceGeometry g = makeSurfaceGeometry(r, ds.frameRadius, 0, false, c.scaleFactor());
            const Color full = b == DockTitleButton::Close ? ds.buttonCloseHover : ds.buttonHover;
            c.fillRoundRect(g.fill, g.fillRadius,
                            detail::mix01(Color(full.r, full.g, full.b, 0), full, hovered));
        }
        const Color fg = b == DockTitleButton::Close ? detail::mix01(ds.buttonGlyph, ds.buttonGlyphOnClose, hovered) : ds.buttonGlyph;
        drawTitleGlyph(c, b, r, fg);
    }

    // 底边分隔线：仅普通 Dock 页签保留；工作区精简样式只保留色条。
    if (!barOnly) c.fillRect(Rect(0, height() - 1, width(), 1), ds.titleBottomLine);
    c.restore();
}

bool DockTitleBar::focusGlow(FocusGlowSpec& out) const {
    if (!isVisible() || !isEnabled()) return false;
    const Color glow = theme().focusRing;
    if (glow.a <= 0) return false;
    Rect target;
    int radius = 4;
    float strength = 0.f;
    const DockStyle& ds = detail::dockStyleOf(*this);
    if (hoverButton_ != DockTitleButton::None) {
        const Rect r = buttonRect(hoverButton_);
        if (!r.isEmpty()) {
            const SurfaceGeometry g = makeSurfaceGeometry(r, ds.frameRadius, 0, false, scaleFactor());
            target = g.outer;
            radius = g.glowRadius;
            strength = buttonFade_.level(int(hoverButton_)) * 0.45f;
        }
    }
    if (target.isEmpty() && hoverArrow_ != 0 && area_) {
        const Rect ar = scrollRect(hoverArrow_ > 0);
        if (!ar.isEmpty()) {
            const Rect arBase(ar.x + dp(2), ar.y + dp(4), std::max(1, ar.w - dp(4)),
                              std::max(1, ar.h - dp(8)));
            const SurfaceGeometry g =
                makeSurfaceGeometry(arBase, theme().radiusSmall, 0, false, scaleFactor());
            target = g.outer;
            radius = g.glowRadius;
            strength = 0.45f;
        }
    }
    if (target.isEmpty() && hoverTab_ >= 0 && area_) {
        const Rect tr = tabRect(hoverTab_);
        if (!tr.isEmpty()) {
            const bool barOnly = area_->manager() && area_->manager()->isWorkspaceTabBarStyle();
            if (barOnly) {
                const int ih = std::max(1, dp(2));
                const int inset = dp(8);
                const Rect barBase(tr.x + inset, tr.y + tr.h - ih - dp(2), std::max(1, tr.w - inset * 2), ih);
                const SurfaceGeometry g = makeSurfaceGeometry(barBase, 1, 0, false, scaleFactor());
                target = g.outer;
                radius = g.glowRadius;
            } else {
                const SurfaceGeometry g = makeSurfaceGeometry(tr, kFrameRadius, 0, false, scaleFactor());
                target = g.outer;
                radius = g.glowRadius;
            }
            strength = tabFade_.level(hoverTab_ + 1) * 0.45f;
        }
    }
    if (target.isEmpty() || strength <= 0.001f) return false;
    out.rect = target;
    out.radius = radius;
    out.color = glow;
    out.strength = std::min(strength, 0.95f);
    return true;
}

bool DockTitleBar::mousePressEvent(MouseEvent& e) {
    if (!area_ || !isEnabled()) return false;

    // 右键点页签：弹面板菜单。PipeUI 的 dock 没有这枚"≡"键，入口挂在这里，
    // 能力不丢、标题带上也不多一枚键。
    if (e.button() == MouseButton::Right) {
        const int tab = tabAt(e.pos());
        if (tab >= 0) {
            area_->setCurrentIndex(tab);
            if (DockManager* m = area_->manager()) {
                m->showDockContextMenu(area_->dockAt(tab), mapToGlobal(e.pos()));
            }
            e.accept();
            return true;
        }
        return false;
    }
    if (e.button() != MouseButton::Left) return false;
    // 工作区页签内的关闭键：优先于选中/拖动命中，只关闭对应页签。
    if (const int closeTab = tabCloseAt(e.pos()); closeTab >= 0) {
        hoverTabClose_ = -1;
        hoverTab_ = -1;
        e.accept();
        if (DockWidget* d = area_->dockAt(closeTab)) d->close();
        update();
        return true;
    }
    if (auto* manager = area_->manager(); manager && !manager->isDragging()) dragToManager_ = false;
    e.accept();

    // 溢出滚动键：在页签条两端，优先于页签命中
    if (scrollNeeded()) {
        for (int side = 0; side < 2; ++side) {
            const bool right = side == 1;
            const Rect ar = scrollRect(right);
            if (!ar.isEmpty() && ar.contains(e.pos())) {
                scrollBy(right ? 1 : -1);
                return true;
            }
        }
    }

    const DockTitleButton b = buttonAt(e.pos());
    if (b != DockTitleButton::None) {
        switch (b) {
        case DockTitleButton::Close:
            if (DockWidget* d = area_->currentDock()) d->close();
            break;
        case DockTitleButton::Float:
            if (DockManager* m = area_->manager()) {
                m->floatDockArea(area_);
            }
            break;
        case DockTitleButton::Dock:
            if (DockManager* m = area_->manager()) {
                if (m->isDockAreaAutoHidden(area_)) m->restoreAutoHideDockArea(area_);
                else m->redockDockArea(area_);
            }
            break;
        case DockTitleButton::AutoHide:
            if (DockManager* m = area_->manager()) {
                m->setDockAreaAutoHide(area_);
            }
            break;
        default:
            break;
        }
        return true;
    }

    const int tab = tabAt(e.pos());
    if (tab >= 0) {
        activeBeforePress_ = area_->currentIndex();
        area_->setCurrentIndex(tab);
        dragArea_ = false;
        dragging_ = true;
        dragStart_ = e.pos();
        setFocus();
        return true;
    }

    dragArea_ = true;
    dragging_ = true;
    dragStart_ = e.pos();
    setFocus();
    return true;
}

bool DockTitleBar::mouseMoveEvent(MouseEvent& e) {
    if (!area_) return false;

    // 禁用态整条标题带不接受悬停反馈（按钮、滚动键、页签都不亮，也不发顶层光晕）。
    if (!isEnabled()) {
        if (hoverTab_ != -1 || hoverButton_ != DockTitleButton::None || hoverArrow_ != 0) leaveEvent();
        return false;
    }

    if (dragToManager_) {
        if (auto* manager = area_->manager(); manager && manager->isDragging()) {
            manager->updateDockDrag(e.globalPos());
            return true;
        }
        dragToManager_ = false;
    }

    if (dragging_ && !(e.buttons() & LeftButton)) dragging_ = false;
    if (dragging_) {
        const int dx = e.pos().x - dragStart_.x;
        const int dy = e.pos().y - dragStart_.y;
        if (std::abs(dx) + std::abs(dy) > dp(5)) {
            dragging_ = false;
            if (DockWidget* d = area_->currentDock()) {
                if (DockManager* m = area_->manager()) {
                    dragToManager_ = dragArea_ ? m->beginAreaDrag(area_, e.globalPos())
                                               : m->beginDockTabDrag(d, e.globalPos(), activeBeforePress_);
                    if (dragToManager_) {
                        setToolTip({});
                        m->updateDockDrag(e.globalPos());
                    }
                }
            }
        }
        return true;
    }

    // 悬停反馈
    const int closeTab = tabCloseAt(e.pos());
    const auto& motion = detail::dockStyleOf(*this);
    closeFade_.move(this, closeTab + 1, motion.hover);
    const int prevCloseTab = hoverTabClose_;
    if (closeTab != hoverTabClose_) {
        hoverTabClose_ = closeTab;
        update();
    }
    const DockTitleButton b = buttonAt(e.pos());
    const int tab = b == DockTitleButton::None ? tabAt(e.pos()) : -1;
    int arrow = 0;
    if (b == DockTitleButton::None && tab < 0 && scrollNeeded()) {
        for (int side = 0; side < 2; ++side) {
            const bool right = side == 1;
            const bool can = right ? canScrollRight() : (scroll_ > 0);
            const Rect ar = scrollRect(right);
            if (can && !ar.isEmpty() && ar.contains(e.pos())) arrow = right ? 1 : -1;
        }
    }
    if (arrow != hoverArrow_) {
        hoverArrow_ = arrow;
        arrowFade_.move(this, arrow, motion.hover);
        update();
    }
    if (b != hoverButton_) {
        hoverButton_ = b;
        buttonFade_.move(this, int(b), motion.hover);
        // 工具提示与 PipeUI 一致：自动隐藏 / 浮动 / 关闭 / 停靠回主窗
        switch (b) {
        case DockTitleButton::AutoHide: setToolTip("自动隐藏"); break;
        case DockTitleButton::Float: setToolTip("浮动"); break;
        case DockTitleButton::Close: setToolTip("关闭"); break;
        case DockTitleButton::Dock: setToolTip("停靠回主窗口"); break;
        default:
            if (closeTab >= 0) {
                setToolTip("关闭");
            } else if (tab >= 0) {
                if (DockWidget* d = area_->dockAt(tab)) setToolTip(d->title());
            } else {
                setToolTip("拖动标题带可移动；拖动页签可换位置");
            }
            break;
        }
        update();
    }
    if (tab != hoverTab_) {
        hoverTab_ = tab;
        tabFade_.move(this, tab + 1, motion.tab);
        // 和 PipeUI 一样：悬停页签就把全名交给 tooltip（被省略号截断时全靠它）
        if (tab >= 0) {
            if (DockWidget* d = area_->dockAt(tab)) setToolTip(d->title());
        } else {
            setToolTip("拖动标题带可移动；拖动页签可换位置");
        }
        update();
    }
    if (closeTab != prevCloseTab) {
        if (closeTab >= 0) setToolTip("关闭");
        else if (tab >= 0) {
            if (DockWidget* d = area_->dockAt(tab)) setToolTip(d->title());
        } else {
            setToolTip("拖动标题带可移动；拖动页签可换位置");
        }
    }
    return b != DockTitleButton::None || tab >= 0 || arrow != 0 || closeTab >= 0;
}

bool DockTitleBar::mouseReleaseEvent(MouseEvent& e) {
    if (dragToManager_) {
        dragToManager_ = false;
        dragging_ = false;
        if (area_) {
            if (DockManager* m = area_->manager()) m->endDockDrag(e.globalPos());
        }
        return true;
    }
    const bool was = dragging_;
    dragging_ = false;
    return was;
}

bool DockTitleBar::mouseDoubleClickEvent(MouseEvent& e) {
    if (!area_ || !isEnabled()) return false;
    if (buttonAt(e.pos()) != DockTitleButton::None) return false;
    if (tabAt(e.pos()) >= 0) return false;
    // 工作区是不可拖出/浮动/最大化的固定区域：双击标题带空白不做任何动作。
    if (workspaceTabStyle()) return false;
    // 双击标题带空白：浮出 / 收回（与 PipeUI 的"双击整组浮动"一致）
    if (DockManager* m = area_->manager()) {
        if (auto* d = area_->currentDock(); d && m->isFloating(d)) {
            if (Window* floating = window()) floating->toggleMaximize();
        } else {
            m->floatDockArea(area_);
        }
    }
    (void)e;
    return true;
}

void DockTitleBar::leaveEvent() {
    bool dirty = false;
    const auto& motion = detail::dockStyleOf(*this);
    arrowFade_.move(this, 0, motion.hover);
    closeFade_.move(this, 0, motion.hover);
    if (hoverTab_ != -1) {
        tabFade_.move(this, 0, motion.tab);
        hoverTab_ = -1;
        dirty = true;
    }
    if (hoverButton_ != DockTitleButton::None) {
        buttonFade_.move(this, 0, motion.hover);
        hoverButton_ = DockTitleButton::None;
        dirty = true;
    }
    if (hoverArrow_ != 0) {
        hoverArrow_ = 0;
        dirty = true;
    }
    if (hoverTabClose_ != -1) {
        hoverTabClose_ = -1;
        dirty = true;
    }
    if (dirty) update();
}

bool DockTitleBar::keyPressEvent(KeyEvent& e) {
    if (!area_) return false;
    switch (e.key()) {
    case Key_Left:
        area_->setCurrentIndex(std::max(0, area_->currentIndex() - 1));
        e.accept();
        return true;
    case Key_Right:
        area_->setCurrentIndex(std::min(area_->count() - 1, area_->currentIndex() + 1));
        e.accept();
        return true;
    case Key_Down:
        if (DockWidget* d = area_->currentDock()) {
            d->setFocus();
            e.accept();
            return true;
        }
        return false;
    case 'W':
        if ((e.modifiers() & ControlModifier) != 0) {
            if (DockWidget* d = area_->currentDock()) d->close();
            e.accept();
            return true;
        }
        return false;
    default:
        return false;
    }
}

// ================================================================ DockArea

DockArea::DockArea(DockManager* manager, DockContainer* container, Widget* parent)
    : Widget(parent), manager_(manager), container_(container), pageSlide_(new detail::PageSlide) {
    titleBar_ = new DockTitleBar(this);
    addChild(titleBar_);
    setCursor(CursorShape::Arrow);
}

DockArea::~DockArea() = default;

void DockArea::addDockWidget(DockWidget* dock, int index) {
    if (!dock) return;
    // 已经在同一组里：当作"调整页序"，先摘出来再插回去（不能插成两份）
    if (const int existing = indexOf(dock); existing >= 0) {
        docks_.erase(docks_.begin() + existing);
        if (existing < current_) --current_;
        index = std::clamp(index, 0, count());
        docks_.insert(docks_.begin() + index, dock);
        current_ = index;
        setCurrentIndex(current_);
        titleBar_->update();
        update();
        refreshTitleBarAuto();
        tabsChanged.emit();
        return;
    }
    // 从别的区域直接搬过来：先让它从原区域名册里退出去
    //（否则旧区域的 docks_ 里留着一个已经不归它管的面板）
    if (DockArea* prev = dock->area(); prev && prev != this) prev->removeDockWidget(dock, false);
    if (index < 0) index = count();   // -1 = 追加到末尾（不能直接 clamp，clamp(-1,0,n) 会变 0）
    index = std::clamp(index, 0, count());
    docks_.insert(docks_.begin() + index, dock);
    dock->setParent(this);
    dock->setArea(this);
    // 插在当前页之前时当前页顺延一格；插在末尾（最常见：新开一个页签）就切到它
    if (index < current_) ++current_;
    else current_ = index;
    current_ = std::clamp(current_, 0, count() - 1);
    layoutDocks();
    setCurrentIndex(current_);
    titleBar_->update();
    update();
    refreshTitleBarAuto();
    tabsChanged.emit();
}

void DockArea::removeDockWidget(DockWidget* dock, bool destroy) {
    const int index = indexOf(dock);
    if (index < 0) return;
    if (pageSlide_ && pageSlide_->running()) pageSlide_->finish();
    docks_.erase(docks_.begin() + index);
    dock->setArea(nullptr);
    if (dock->parent() == this) dock->setParent(nullptr);

    if (docks_.empty()) {
        current_ = -1;
        if (!destroy) dock->setVisible(false);
        refreshTitleBarAuto();
        tabsChanged.emit();      // 先发数量变化：becameEmpty 的接收方可能把这个区域销毁
        becameEmpty.emit(this);
        return;
    }
    if (index < current_) --current_;
    current_ = std::clamp(current_, 0, count() - 1);
    setCurrentIndex(current_);
    layoutDocks();
    titleBar_->update();
    update();
    tabsChanged.emit();
}

void DockArea::takeDockWidgets() {
    if (pageSlide_ && pageSlide_->running()) pageSlide_->finish();
    for (DockWidget* d : docks_) {
        if (!d) continue;
        d->setArea(nullptr);
        if (d->parent() == this) d->setParent(nullptr);
        d->setVisible(false);
    }
    docks_.clear();
    current_ = -1;
    titleBar_->update();
    refreshTitleBarAuto();
    tabsChanged.emit();
}

DockWidget* DockArea::dockAt(int index) const {
    if (index < 0 || index >= count()) return nullptr;
    return docks_[static_cast<size_t>(index)];
}

int DockArea::indexOf(const DockWidget* w) const {
    for (size_t i = 0; i < docks_.size(); ++i) {
        if (docks_[i] == w) return static_cast<int>(i);
    }
    return -1;
}

DockWidget* DockArea::currentDock() const { return dockAt(current_); }

void DockArea::setCurrentIndex(int index) {
    if (docks_.empty()) return;
    index = std::clamp(index, 0, count() - 1);
    const int old = current_;
    const Rect oldTabRect =
        (old >= 0 && old != index && titleBar_) ? titleBar_->tabRect(old) : Rect();
    DockWidget* const oldPage = old >= 0 ? dockAt(old) : nullptr;
    DockWidget* const newPage = dockAt(index);
    if (pageSlide_ && pageSlide_->running()) pageSlide_->finish();
    const DockStyle& ds = detail::dockStyleOf(*this);
    const bool canSlide = old != index && oldPage && newPage && isVisible() && window() &&
                          window()->isShown() && anim::allowsMotion(this) && ds.tab.ms > 0;
    current_ = index;
    if (canSlide) {
        const Guard oldG = oldPage->guard();
        const Guard newG = newPage->guard();
        for (int i = 0; i < count(); ++i) {
            DockWidget* d = docks_[static_cast<size_t>(i)];
            if (!d || d == oldPage || d == newPage) continue;
            d->setVisible(false);
            d->setGeometry(contentRect());
        }
        const Rect content = contentRect();
        // 横向裁到内容区左右边界，纵向保留整块区域，页签条在动画中不能被裁掉。
        setChildrenClip(Rect(content.x, 0, content.w, height()));
        oldPage->setVisible(true);
        newPage->setVisible(true);
        newPage->setGeometry(content);
        const int direction = index > old ? 1 : -1;
        // 整页推入/推出（与 TabWidget 同口径）：两页不重叠，避免透明页叠画混色。
        const int distance = std::max(1, content.w);
        pageSlide_->start(this, oldPage, newPage, direction, distance, ds.tab.ms, ds.tab.ease,
                          [this, oldG, newG, direction, distance](float t) {
                              slidePageRect(t, direction, distance, oldG, newG, false);
                          },
                          [this, oldG, newG, direction, distance]() {
                              slidePageRect(1.f, direction, distance, oldG, newG, true);
                          });
    } else {
        for (int i = 0; i < count(); ++i) {
            DockWidget* d = docks_[static_cast<size_t>(i)];
            if (!d) continue;
            const bool on = (i == index);
            d->setVisible(on);
            if (on) d->setGeometry(contentRect());
        }
    }
    titleBar_->resizeEvent(Size(titleBar_->width(), titleBar_->height()));
    if (!oldTabRect.isEmpty()) titleBar_->beginTabSwitch(oldTabRect);
    titleBar_->update();
    update();
    currentChanged.emit();
}

void DockArea::slidePageRect(float t, int direction, int distance, const Guard& oldG, const Guard& newG,
                             bool done) {
    const Rect area = contentRect();
    if (done) {
        setChildrenClip(Rect());
        for (int i = 0; i < count(); ++i) {
            DockWidget* d = docks_[static_cast<size_t>(i)];
            if (!d) continue;
            const bool isOld = d->guard().sameSource(oldG);
            const bool isNew = d->guard().sameSource(newG);
            if (!isOld && !isNew) continue;
            d->setGeometry(area);
            if (isOld) d->setVisible(i == current_);
            if (isNew) d->setVisible(i == current_);
        }
        update();
        return;
    }
    const float offNew = (direction >= 0 ? 1.f : -1.f) * (1.f - t) * static_cast<float>(distance);
    const float offOld = (direction >= 0 ? -1.f : 1.f) * t * static_cast<float>(distance);
    for (int i = 0; i < count(); ++i) {
        DockWidget* d = docks_[static_cast<size_t>(i)];
        if (!d) continue;
        if (d->guard().sameSource(oldG)) {
            d->setGeometry(Rect(area.x + static_cast<int>(std::lround(offOld)), area.y, area.w, area.h));
            d->setVisible(t < 0.999f);
        } else if (d->guard().sameSource(newG)) {
            d->setGeometry(Rect(area.x + static_cast<int>(std::lround(offNew)), area.y, area.w, area.h));
            d->setVisible(true);
        }
    }
}

Rect DockArea::contentRect() const {
    const Rect inner = frameContentsRect();
    const int top = titleBar_ && titleBar_->isVisible() ? titleBar_->geometry().bottom() : inner.y;
    const int margin = windowContent_ ? 0 : dp(contentMargin_);
    return Rect(inner.x + margin, top + margin, std::max(0, inner.w - 2 * margin),
                std::max(0, inner.bottom() - top - 2 * margin));
}

void DockArea::setTitleBarVisible(bool visible) {
    if (titleBar_->isVisible() == visible) return;
    titleBar_->setVisible(visible);
    // 页签带隐藏期间区域可能改过大小（窗内切一刀、拖分割条），再露面必须按当前宽度重排，
    // 否则页签宽度还是旧的，拖拽会抓在空处（表现为"页签抓不动"）。
    layoutTitleBar();
    layoutDocks();
    update();
}

void DockArea::setTitleBarAutoHide(bool on) {
    titleBarAutoHide_ = on;
    // 每次都按当前状态落地（外部可能在我们背后改过可见性，光看标志位会漏）
    setTitleBarVisible(titleBarAutoHide_ ? count() > 1 : true);
}

// 浮窗里的规则：一页 = 普通窗体（页签带收起），多页 = 有页签带。
// 放在区域自己身上做，页数一变就重算，不用外部盯着 tabsChanged 才恢复。
void DockArea::refreshTitleBarAuto() {
    if (!titleBarAutoHide_) return;
    setTitleBarVisible(count() > 1);
}

void DockArea::setContentMargin(int margin) {
    contentMargin_ = std::max(0, margin);
    setClipRadius(!windowContent_ && contentMargin_ < kFrameRadius ? kFrameRadius : 0);
    layoutDocks();
    update();
}

void DockArea::setCloseButtonVisible(std::optional<bool> on) {
    if (closeButton_ == on) return;
    closeButton_ = on;
    // 按钮位一变，页签条可用宽度就变了，要重排
    layoutTitleBar();
    update();
}

void DockArea::setWindowContent(bool on) {
    if (windowContent_ == on) return;
    windowContent_ = on;
    setClipRadius(!windowContent_ && contentMargin_ < kFrameRadius ? kFrameRadius : 0);
    layoutTitleBar();
    layoutDocks();
    update();
}

Rect DockArea::frameContentsRect() const {
    return windowContent_ ? rect() : rect().adjusted(kFrameBorder, kFrameBorder, kFrameBorder, kFrameBorder);
}

Rect DockArea::rectInContainer() const {
    Rect r = geometry();
    Widget* p = parent();
    while (p && p != container_) {
        r.x += p->geometry().x;
        r.y += p->geometry().y;
        p = p->parent();
    }
    return r;
}

Size DockArea::sizeHint() const {
    int w = dp(220);
    int h = dp(kTitleBarHeight) + dp(120);
    if (DockWidget* d = currentDock()) {
        const Size s = d->sizeHint();
        w = std::max(w, s.w);
        h = std::max(h, s.h + dp(kTitleBarHeight));
    }
    return Size(w, h);
}

Size DockArea::minimumSizeHint() const {
    int w = dp(80);
    int h = dp(kTitleBarHeight) + dp(40);
    if (DockWidget* d = currentDock()) {
        const Size s = d->minimumSize();
        w = std::max(w, s.w);
        h = std::max(h, s.h + dp(kTitleBarHeight));
    }
    return Size(w, h);
}

void DockArea::paint(Canvas& c) {
    if (pageSlide_) pageSlide_->update();
    const DockStyle& ds = detail::dockStyleOf(*this);
    if (ds.frameShape && !windowContent_) {
        VisualState vs;
        vs.enabled = isEnabled();
        vs.focused = hasFocus();
        ds.frameShape.call(c, rect(), vs);
        return;
    }
    if (windowContent_) c.fillRect(rect(), ds.frameBg);
    else c.fillRoundRect(rect(), std::max(0, ds.frameRadius), ds.frameBg);
}

void DockArea::paintTreeCulled(Canvas& c, const Rect& cull) {
    if (!isVisible() || (!cull.isEmpty() && rect().intersected(cull).isEmpty())) return;
    Widget::paintTreeCulled(c, cull);
    const DockStyle& ds = detail::dockStyleOf(*this);
    // 内容与页签共用同一轮廓，描边最后画，避免圆角处被子控件盖住。
    if (!windowContent_) {
        c.strokeRoundRect(rect(), std::max(0, ds.frameRadius), ds.frameBorder,
                          std::max(1, ds.frameBorderWidth));
    }
    if (ds.decor) {
        VisualState vs;
        vs.enabled = isEnabled();
        ds.decor.call(c, rect(), vs);
    }
}

void DockArea::resizeEvent(const Size& oldSize) {
    Widget::resizeEvent(oldSize);
    layoutTitleBar();
    layoutDocks();
    // 区域被切分/拖完分割条后，内容区和页签条都要整块重画：
    // 只标自己的 rect 不够 —— 旧尺寸下画进去的字会残在 tile 里，和新字叠起来。
    update();
    if (titleBar_) titleBar_->update();
    for (DockWidget* d : docks_) {
        if (!d) continue;
        d->update();
        for (Widget* child : d->children()) {
            if (child) child->update();
        }
    }
}

void DockArea::layoutTitleBar() {
    if (!titleBar_) return;
    const Rect inner = frameContentsRect();
    titleBar_->setGeometry(Rect(inner.x, inner.y, std::max(0, inner.w), std::clamp(inner.h, 0, dp(kTitleBarHeight))));
    titleBar_->ensureTabVisible(current_);
}

void DockArea::layoutDocks() {
    if (pageSlide_ && pageSlide_->running()) {
        pageSlide_->update();
        return;
    }
    const Rect content = contentRect();
    for (DockWidget* d : docks_) {
        if (d && d->isVisible()) d->setGeometry(content);
    }
}

bool DockArea::keyPressEvent(KeyEvent& e) {
    if (e.key() == Key_Tab && !(e.modifiers() & ControlModifier)) {
        if (count() > 1) {
            const int step = (e.modifiers() & ShiftModifier) ? -1 : 1;
            setCurrentIndex((current_ + step + count()) % count());
            e.accept();
            return true;
        }
    }
    return false;
}

}  // namespace nui
