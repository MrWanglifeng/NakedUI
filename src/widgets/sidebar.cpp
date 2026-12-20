#include "nakedui/widgets/sidebar.h"

#include "nakedui/core/color_util.h"
#include "nakedui/core/visual.h"
#include "nakedui/anim/easing.h"
#include "nakedui/graphics/path.h"
#include "nakedui/theme/theme.h"
#include "nakedui/widgets/commandgroup.h"
#include "nakedui/core/window.h"
#include "motion_util.h"
#include "page_transition.h"

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <memory>
#include <vector>

namespace nui {

namespace {
constexpr int kStripPad = 6;      // 窄条上下留白：给首尾按钮的光晕留出间隙
constexpr int kStripSidePad = 6;  // 窄条左右留白：给按钮两侧光晕留出间隙
constexpr int kButtonGap = 4;
constexpr int kGripMinWidth = 4;  // 抓手带最窄宽度（小于它拖不动）
constexpr float kPi = 3.14159265358979323846f;

inline void setFontOf(Canvas& c, const Theme& t, int pt, bool bold) {
    FontSpec f;
    f.family = t.fontFamily;
    f.pointSize = pt;
    f.bold = bold;
    c.setFont(f);
}

// 四角不同半径的圆角矩形轮廓（屏幕坐标 y 向下，顺时针）。
void addRoundRectContour(PathData& p, float x, float y, float w, float h, float rtl, float rtr, float rbr,
                         float rbl, bool clockwise) {
    constexpr int kSteps = 8;
    struct Arc {
        float cx, cy, r, a0, a1;
    };
    const Arc arcs[4] = {
        {x + rtl, y + rtl, rtl, kPi, kPi * 1.5f},                 // 左上
        {x + w - rtr, y + rtr, rtr, kPi * 1.5f, kPi * 2.f},       // 右上
        {x + w - rbr, y + h - rbr, rbr, 0.f, kPi * 0.5f},         // 右下
        {x + rbl, y + h - rbl, rbl, kPi * 0.5f, kPi},             // 左下
    };

    std::vector<PointF> pts;
    pts.reserve(4 * (kSteps + 1));
    for (int k = 0; k < 4; ++k) {
        const Arc& a = arcs[k];
        for (int i = 0; i <= kSteps; ++i) {
            const float t = static_cast<float>(i) / kSteps;
            const float ang = a.a0 + (a.a1 - a.a0) * t;
            pts.push_back(PointF{a.cx + a.r * std::cos(ang), a.cy + a.r * std::sin(ang)});
        }
    }

    p.beginContour();
    if (clockwise) {
        for (const PointF& pt : pts) p.addPoint(pt.x, pt.y);
    } else {
        for (auto it = pts.rbegin(); it != pts.rend(); ++it) p.addPoint(it->x, it->y);
    }
}

PathRef makePath(const Rect& r, float w, float h, float rtl, float rtr, float rbr, float rbl, bool clockwise) {
    auto data = std::make_shared<PathData>();
    addRoundRectContour(*data, static_cast<float>(r.x), static_cast<float>(r.y), w, h, rtl, rtr, rbr, rbl,
                        clockwise);
    data->computeBounds();
    return data;
}
}  // namespace

Sidebar::Sidebar(Widget* parent) : Sidebar(Side::Left, parent) {}

Sidebar::Sidebar(Side side, Widget* parent) : Widget(parent), side_(side), pageSlide_(new detail::PageSlide) {
    setCursor(CursorShape::Arrow);
    // 窄条上的切页按钮就是一条竖向命令组：互斥、可滚动、点已选项要能"再点一次收起"
    strip_ = new CommandGroup(CommandGroup::Orientation::Vertical, this);
    // 告诉命令组"你在侧栏窄轨里"：Auto 档直接 Small（图标为主、不排文字），竖排。
    strip_->setHost(CommandGroup::Host::Sidebar);
    strip_->setSpacing(kButtonGap);
    strip_->setIconSize(iconSize_);
    strip_->setItemCornerRadius(6);
    strip_->setItemMinExtent(24);
    strip_->setScrollable(true);
    strip_->buttonClicked.connect([this](int index) { onStripClicked(index); });
    // 外框那一圈线要压在页面内容之上，所以走装饰层（在所有子控件之后画）
    setDecorPaint(VisualPaint(
        [](void* user, Canvas& c, const Rect& r, const VisualState& st) {
            (void)r;
            (void)st;
            static_cast<Sidebar*>(user)->paintFrameBorder(c);
        },
        this));
}

Sidebar::~Sidebar() = default;

void Sidebar::syncStrip() {
    if (!strip_) return;
    strip_->setIconSize(iconSize_);
    strip_->clearItems();
    for (const Page& page : pages_) strip_->addButton(std::string(), page.icon);
    strip_->setCurrentIndex(collapsed_ ? -1 : currentIndex_);
    strip_->setVisible(!pages_.empty());
}

void Sidebar::onStripClicked(int index) {
    if (index < 0 || index >= pageCount()) return;
    pageButtonClicked.emit(index);
    // 收起态点任意一枚 = 展开并切过去；展开态点当前那一枚 = 收起；点别的 = 切页
    if (collapsed_) {
        setCollapsed(false);
        setCurrentIndex(index);
        return;
    }
    if (index == currentIndex_) {
        setCollapsed(true);
        return;
    }
    setCurrentIndex(index);
}

// ------------------------------------------------------------------ 页面

int Sidebar::addPage(IconId icon, std::string title, Widget* content) {
    return insertPage(static_cast<int>(pages_.size()), icon, std::move(title), content);
}

int Sidebar::insertPage(int index, IconId icon, std::string title, Widget* content) {
    index = std::clamp(index, 0, static_cast<int>(pages_.size()));
    Page page;
    page.icon = icon;
    page.title = std::move(title);
    page.content = content;
    if (content) {
        // 页面永远是本控件的直接子控件：父链一建立，生命周期就跟着 Sidebar 走
        if (content->parent() != this) content->setParent(this);
        content->setVisible(false);
    }
    pages_.insert(pages_.begin() + index, page);
    if (currentIndex_ >= index) ++currentIndex_;
    if (currentIndex_ < 0) currentIndex_ = index;
    invalidatePaths();
    syncStrip();
    applyContentState();
    updateChildGeometry();
    update();
    return index;
}

Widget* Sidebar::takePage(int index) {
    if (index < 0 || index >= pageCount()) return nullptr;
    if (pageSlide_ && pageSlide_->running()) pageSlide_->finish();
    Widget* content = pages_[size_t(index)].content;
    pages_.erase(pages_.begin() + index);
    if (content && content->parent() == this) content->setParent(nullptr);
    if (currentIndex_ > index) {
        --currentIndex_;
    } else if (currentIndex_ == index) {
        currentIndex_ = pages_.empty() ? -1 : std::min(index, pageCount() - 1);
    }
    invalidatePaths();
    syncStrip();
    applyContentState();
    updateChildGeometry();
    update();
    return content;
}

void Sidebar::removePage(int index) {
    if (index < 0 || index >= pageCount()) return;
    if (pageSlide_ && pageSlide_->running()) pageSlide_->finish();
    Widget* content = pages_[size_t(index)].content;
    pages_.erase(pages_.begin() + index);
    if (content && content->parent() == this) {
        content->setParent(nullptr);
        delete content;
    }
    if (currentIndex_ > index) {
        --currentIndex_;
    } else if (currentIndex_ == index) {
        currentIndex_ = pages_.empty() ? -1 : std::min(index, pageCount() - 1);
    }
    invalidatePaths();
    syncStrip();
    applyContentState();
    updateChildGeometry();
    update();
}

void Sidebar::clearPages() {
    if (pageSlide_ && pageSlide_->running()) pageSlide_->finish();
    for (Page& p : pages_) {
        if (p.content && p.content->parent() == this) {
            p.content->setParent(nullptr);
            delete p.content;
        }
    }
    pages_.clear();
    currentIndex_ = -1;
    // 没页了 = 标题带/抓手都该消失，同 setCollapsed 一样必须作废路径缓存
    invalidatePaths();
    applyContentState();
    update();
}

void Sidebar::setCurrentIndex(int index) {
    if (index < -1 || index >= pageCount()) return;
    if (index == currentIndex_) return;
    if (pageSlide_ && pageSlide_->running()) pageSlide_->finish();
    const int oldIndex = currentIndex_;
    Widget* const oldPage = pageAt(oldIndex);
    Widget* const newPage = pageAt(index);
    currentIndex_ = index;
    invalidatePaths();
    if (strip_) strip_->setCurrentIndex(collapsed_ ? -1 : index);
    const Rect area = pageAreaRect();
    const bool canSlide = oldPage && newPage && oldPage != newPage && !collapsed_ && isVisible() &&
                          window() && window()->isShown() && anim::allowsMotion(this) && !area.isEmpty();
    if (canSlide) {
        const Guard oldG = oldPage->guard();
        const Guard newG = newPage->guard();
        for (int i = 0; i < pageCount(); ++i) {
            Widget* w = pageAt(i);
            if (!w || w == oldPage || w == newPage) continue;
            w->setVisible(false);
            w->setGeometry(area);
        }
        oldPage->setVisible(true);
        newPage->setVisible(true);
        newPage->setGeometry(area);
        // 纵向切页：内容区与左侧/右侧命令条是兄弟子树，横向滑动会压到命令条；
        // 纵向滑动保持在内容列内，裁剪用整个侧栏矩形即可，命令条完全不受影响。
        setChildrenClip(rect());
        const int dir = index > oldIndex ? 1 : -1;
        // 整页高度纵向推入/推出：旧页与新页首尾相接不重叠，避免透明页叠画混色。
        const int distance = std::max(0, area.h);
        const Motion m{180, ease::outCubic()};
        pageSlide_->start(this, oldPage, newPage, dir, distance, m.ms, m.ease,
                          [this, oldG, newG, dir, distance](float t) {
                              const Rect a = pageAreaRect();
                              const float offNew = (dir >= 0 ? 1.f : -1.f) * (1.f - t) * static_cast<float>(distance);
                              const float offOld = (dir >= 0 ? -1.f : 1.f) * t * static_cast<float>(distance);
                              for (int i = 0; i < pageCount(); ++i) {
                                  Widget* w = pageAt(i);
                                  if (!w) continue;
                                  if (w->guard().sameSource(oldG)) {
                                      w->setGeometry(Rect(a.x, a.y + static_cast<int>(std::lround(offOld)), a.w, a.h));
                                      w->setVisible(t < 0.999f);
                                  } else if (w->guard().sameSource(newG)) {
                                      w->setGeometry(Rect(a.x, a.y + static_cast<int>(std::lround(offNew)), a.w, a.h));
                                      w->setVisible(true);
                                  }
                              }
                          },
                          [this, oldG, newG]() {
                              setChildrenClip(Rect());
                              const Rect a = pageAreaRect();
                              for (int i = 0; i < pageCount(); ++i) {
                                  Widget* w = pageAt(i);
                                  if (!w) continue;
                                  const bool isOld = w->guard().sameSource(oldG);
                                  const bool isNew = w->guard().sameSource(newG);
                                  if (!isOld && !isNew) continue;
                                  w->setGeometry(a);
                                  w->setVisible(isNew && i == currentIndex_);
                              }
                              applyContentState();
                              update();
                          });
    } else {
        applyContentState();
        updateChildGeometry();
    }
    update();
    currentIndexChanged.emit(currentIndex_);
}

Widget* Sidebar::currentPage() const { return pageAt(currentIndex_); }

Widget* Sidebar::pageAt(int index) const {
    if (index < 0 || index >= pageCount()) return nullptr;
    return pages_[size_t(index)].content;
}

std::string Sidebar::pageTitle(int index) const {
    if (index < 0 || index >= pageCount()) return {};
    return pages_[size_t(index)].title;
}

void Sidebar::setPageTitle(int index, std::string title) {
    if (index < 0 || index >= pageCount()) return;
    if (pages_[size_t(index)].title == title) return;
    pages_[size_t(index)].title = std::move(title);
    update();
}

IconId Sidebar::pageIcon(int index) const {
    if (index < 0 || index >= pageCount()) return IconId::None;
    return pages_[size_t(index)].icon;
}

void Sidebar::setPageIcon(int index, IconId icon) {
    if (index < 0 || index >= pageCount()) return;
    if (pages_[size_t(index)].icon == icon) return;
    pages_[size_t(index)].icon = icon;
    update();
}

// ------------------------------------------------------------------ 收起 / 宽度

void Sidebar::setCollapsed(bool on) {
    if (on == collapsed_) return;
    if (pageSlide_ && pageSlide_->running()) pageSlide_->finish();
    collapsed_ = on;
    if (on) draggingGrip_ = false;
    // collapsed_ 决定 headerRect()/gripRect()：标题带在收起态是空的，展开必须重建路径，
    // 否则"点窄条展开"只改宽度、路径缓存还命中的是空标题带（历史 bug）
    invalidatePaths();
    const int to = totalWidthFor(on ? 0 : expandedWidth_);
    // 有真实几何就走宽度动画（宿主是 Layout 也一样：sizeHint 动画期间报当前宽度）。
    if (width() > 0) animateWidthTo(to);
    else applyWidthNow(to);
    applyContentState();
    if (strip_) strip_->setCurrentIndex(collapsed_ ? -1 : currentIndex_);
    updateChildGeometry();
    update();
    collapsedChanged.emit(collapsed_);
}

void Sidebar::setExpandedWidth(int px) {
    const int v = std::clamp(px, std::min(minExpandedWidth_, maxExpandedWidth_), maxExpandedWidth_);
    if (v == expandedWidth_) return;
    expandedWidth_ = v;
    if (!collapsed_ && !animating_) applyWidthNow(totalWidthFor(v));
    updateChildGeometry();
    // 期望宽度变了：让宿主布局（nui::Layout 的 HBox）重排，右侧邻居自动让位。
    // 宿主是手写布局时这条不起作用，但也不会有副作用（只标脏 + 重绘）。
    updateGeometry();
    update();
    expandedWidthChanged.emit(expandedWidth_);
}

void Sidebar::setWidthLimits(int minPx, int maxPx) {
    minExpandedWidth_ = std::max(dp(80), minPx);
    maxExpandedWidth_ = std::max(minExpandedWidth_, maxPx);
    setExpandedWidth(expandedWidth_);
}

// ------------------------------------------------------------------ 外观

void Sidebar::setStyle(const SidebarStyle& s) {
    style_ = s;
    hasStyle_ = true;
    styleDirty_ = false;
    invalidatePaths();
    update();
}

void Sidebar::clearStyle() {
    if (!hasStyle_) return;
    hasStyle_ = false;
    styleDirty_ = true;
    invalidatePaths();
    update();
}

void Sidebar::ensureStyle() const {
    if (!styleDirty_) return;
    style_ = hasStyle_ ? style_ : resolveSidebar(theme());
    styleDirty_ = false;
}

const SidebarStyle& Sidebar::style() const {
    ensureStyle();
    return style_;
}

int Sidebar::stripThickness() const { return stripWidthPx(); }

int Sidebar::stripWidthPx() const {
    // 和 PipeUI 同口径：一条字高再多给点余量，图标按钮放进去不挤
    FontSpec f;
    f.family = theme().fontFamily;
    f.pointSize = theme().fontNormal;
    const int textH = measureTextStandalone("Ag", f, scaleFactor()).h;
    // 窄条自身也随左右留白同步加宽（+12dp：两侧各 +4、窄条整体额外让出按钮原有宽度），
    // 保证按钮宽度不变、两侧各保留 6dp 光晕间隙。
    const int base = std::max(dp(38), textH + dp(20));
    return std::max(base, dp(iconSize_) + dp(24));
}

int Sidebar::radiusPx() const {
    const int logical = cornerRadius_ >= 0 ? cornerRadius_ : theme().radius;
    return std::max(0, dp(logical));
}

void Sidebar::setIconSize(int px) {
    const int v = std::clamp(px, 8, 48);
    if (v == iconSize_) return;
    iconSize_ = v;
    if (strip_) strip_->setIconSize(v);
    invalidatePaths();
    updateGeometry();
    updateChildGeometry();
    update();
}

void Sidebar::setSide(Side side) {
    if (side == side_) return;
    side_ = side;
    invalidatePaths();
    updateChildGeometry();
    update();
}

void Sidebar::setResizable(bool on) {
    if (on == resizable_) return;
    resizable_ = on;
    invalidatePaths();
    updateGeometry();
    updateChildGeometry();
    update();
}

void Sidebar::setPageHeaderVisible(bool on) {
    if (on == headerVisible_) return;
    headerVisible_ = on;
    updateChildGeometry();
    update();
}

int Sidebar::headerHeightPx() const {
    if (headerHeightOverride_ > 0) return dp(headerHeightOverride_);
    FontSpec f;
    f.family = theme().fontFamily;
    f.pointSize = theme().fontNormal;
    f.bold = true;
    const int textH = measureTextStandalone("Ag", f, scaleFactor()).h;
    const int want = std::max(dp(28), textH + dp(12));
    // 别比窄条还厚：收起/展开时标题带不该跳一下
    return std::min(want, std::max(dp(24), stripWidthPx() - dp(2)));
}

int Sidebar::pageHeaderHeight() const { return headerHeightPx(); }

void Sidebar::setPageHeaderHeight(int px) {
    const int v = std::max(0, px);
    if (v == headerHeightOverride_) return;
    headerHeightOverride_ = v;
    invalidatePaths();
    updateChildGeometry();
    update();
}

void Sidebar::setPageCloseVisible(bool on) {
    if (on == closeVisible_) return;
    closeVisible_ = on;
    update();
}

void Sidebar::setBorderVisible(bool on) {
    if (on == borderVisible_) return;
    borderVisible_ = on;
    update();
}

void Sidebar::setCornerRadius(int dpRadius) {
    if (dpRadius == cornerRadius_) return;
    cornerRadius_ = dpRadius;
    invalidatePaths();
    update();
}

void Sidebar::setFrameMargin(int dpMargin) {
    setFrameMargins(dpMargin, dpMargin, dpMargin, dpMargin);
}

void Sidebar::setFrameMargins(int dpLeft, int dpTop, int dpRight, int dpBottom) {
    const int l = std::max(0, dpLeft);
    const int t = std::max(0, dpTop);
    const int r = std::max(0, dpRight);
    const int b = std::max(0, dpBottom);
    if (l == frameL_ && t == frameT_ && r == frameR_ && b == frameB_) return;
    frameL_ = l;
    frameT_ = t;
    frameR_ = r;
    frameB_ = b;
    invalidatePaths();
    updateChildGeometry();
    updateGeometry();
    update();
}

void Sidebar::setGripWidth(int dpWidth) {
    const int v = std::max(kGripMinWidth, dpWidth);
    if (v == gripWidth_) return;
    gripWidth_ = v;
    invalidatePaths();
    updateGeometry();
    updateChildGeometry();
    update();
}

void Sidebar::setGripPlacement(GripPlacement placement) {
    if (placement == gripPlacement_) return;
    gripPlacement_ = placement;
    if (placement == GripPlacement::None) {
        draggingGrip_ = false;
        hoverGrip_ = false;
    }
    invalidatePaths();
    updateGeometry();
    updateChildGeometry();
    update();
}

// ------------------------------------------------------------------ 状态

std::string Sidebar::saveState() const {
    char buf[160];
    std::snprintf(buf, sizeof(buf), "index=%d;collapsed=%d;width=%d", currentIndex_, collapsed_ ? 1 : 0,
                  expandedWidth_);
    return std::string(buf);
}

bool Sidebar::restoreState(const std::string& state) {
    if (state.empty()) return false;
    int index = currentIndex_;
    int collapsed = collapsed_ ? 1 : 0;
    int width = expandedWidth_;
    size_t pos = 0;
    while (pos < state.size()) {
        const size_t eq = state.find('=', pos);
        if (eq == std::string::npos) break;
        const size_t semi = state.find(';', eq);
        const std::string key = state.substr(pos, eq - pos);
        const std::string val = state.substr(eq + 1, (semi == std::string::npos ? state.size() : semi) - eq - 1);
        if (key == "index") index = std::atoi(val.c_str());
        else if (key == "collapsed") collapsed = std::atoi(val.c_str());
        else if (key == "width") width = std::atoi(val.c_str());
        if (semi == std::string::npos) break;
        pos = semi + 1;
    }
    setExpandedWidth(width);
    if (index >= 0 && index < pageCount()) setCurrentIndex(index);
    setCollapsed(collapsed != 0 || pages_.empty());
    return true;
}

// ------------------------------------------------------------------ 尺寸

Size Sidebar::sizeHint() const {
    // 动画期间按当前帧宽度对外报，布局宿主每帧拿到的都是平滑变化的宽度；
    // 直接报目标宽度会让 HBox 一帧就把侧栏拉到底，收起/展开动画就看不见了。
    const int w = animating_ ? width()
                            : (collapsed_ ? totalWidthFor(0) : totalWidthFor(expandedWidth_));
    const int h = std::max(height(), dp(240));
    return Size(std::max(1, w), h);
}

Size Sidebar::minimumSizeHint() const { return Size(totalWidthFor(0), dp(120)); }

void Sidebar::setExpandedWidthDp(int dpValue) { setExpandedWidth(dp(dpValue)); }

void Sidebar::setIconSizeDp(int dpValue) { setIconSize(dp(dpValue)); }

void Sidebar::setExpandedTotalWidth(int totalDp) {
    // 总宽（dp）→ 内容宽（设备像素，setExpandedWidth 的坐标系）：
    // 减掉外框留白、窄条、展开态的抓手带。
    // 宿主想"和 Dock 一样宽 / 对齐 H 版 268dp"时直接给总宽，不必自己反推 chrome。
    const int chrome = totalWidthFor(expandedWidth_) - expandedWidth_;
    setExpandedWidth(std::max(0, dp(totalDp) - chrome));
}

int Sidebar::gripInsideExtent() const {
    if (!resizable_ || gripPlacement_ == GripPlacement::None) return 0;
    const int w = dp(gripWidth_);
    switch (gripPlacement_) {
    case GripPlacement::Inside: return w;
    case GripPlacement::BorderMiddle: return w / 2;
    case GripPlacement::Outside: return 0;
    case GripPlacement::None: break;
    }
    return 0;
}

int Sidebar::gripOutsideExtent() const {
    if (!resizable_ || gripPlacement_ == GripPlacement::None) return 0;
    const int w = dp(gripWidth_);
    switch (gripPlacement_) {
    case GripPlacement::Inside: return 0;
    case GripPlacement::BorderMiddle: return w - w / 2;
    case GripPlacement::Outside: return w;
    case GripPlacement::None: break;
    }
    return 0;
}

int Sidebar::totalWidthFor(int contentWidth) const {
    const int m = dp(frameL_) + dp(frameR_);
    const int strip = stripWidthPx();
    // 收起态不占抓手带：那时整条侧栏就只剩窄条本身，右边那一格留给"缝"。
    if (contentWidth <= 0) return m + strip;
    // 展开态：抓手总带宽固定，只是按绘制位置拆分到框内 / 框外两份，
    // 因此 Inside / BorderMiddle / Outside 三种模式的总宽口径一致。
    return m + strip + gripInsideExtent() + contentWidth + gripOutsideExtent();
}

int Sidebar::currentContentWidth() const {
    return std::max(0, contentRect().w);
}

// ------------------------------------------------------------------ 几何

Rect Sidebar::frameRect() const {
    const Rect r = rect();
    const int l = dp(frameL_);
    const int t = dp(frameT_);
    const int rr = dp(frameR_);
    const int b = dp(frameB_);
    // BorderMiddle / Outside 的框外半条抓手需要占住控件边缘，不占的话会画到控件外。
    const int ext = collapsed_ ? 0 : gripOutsideExtent();
    const int x = r.x + l + (side_ == Side::Right ? ext : 0);
    const int w = std::max(0, r.w - l - rr - ext);
    return Rect(x, r.y + t, w, std::max(0, r.h - t - b));
}

Rect Sidebar::stripRect() const {
    const Rect f = frameRect();
    const int w = std::min(stripWidthPx(), f.w);
    return side_ == Side::Left ? Rect(f.x, f.y, w, f.h) : Rect(f.right() - w, f.y, w, f.h);
}

Rect Sidebar::contentRect() const {
    // 内容区 = 外框 - 窄条 - 落在框内的那部分抓手。框外那部分抓手由 frameRect 让位，
    // 所以三种绘制位置下内容都不会被抓手盖住。
    const Rect f = frameRect();
    const int strip = std::min(stripWidthPx(), f.w);
    const int inside = collapsed_ ? 0 : std::min(gripInsideExtent(), std::max(0, f.w - strip));
    const int cw = std::max(0, f.w - strip - inside);
    return side_ == Side::Left ? Rect(f.x + strip, f.y, cw, f.h)
                               : Rect(f.x + inside, f.y, cw, f.h);
}

Rect Sidebar::headerRect() const {
    if (!headerVisible_ || collapsed_ || currentIndex_ < 0) return Rect();
    const Rect c = contentRect();
    const Rect f = frameRect();
    if (c.w <= 0 || f.w <= 0) return Rect();
    const int h = std::min(headerHeightPx(), c.h);
    // 标题带要一路铺到外框那条边（连抓手带一起盖住），否则右端会剩一条底板色，
    // 看起来就是"标题栏右侧没填满"。抓手的三颗点画在标题带之上，不受影响。
    const int x = side_ == Side::Left ? c.x : f.x;
    const int w = side_ == Side::Left ? std::max(0, f.right() - c.x) : std::max(0, c.right() - f.x);
    return Rect(x, c.y, w, h);
}

Rect Sidebar::pageAreaRect() const {
    const Rect c = contentRect();
    const Rect h = headerRect();
    const int top = h.isEmpty() ? 0 : h.h;
    // contentRect() 已经把窄条与抓手带都扣掉了，这里只需再让开标题带
    return Rect(c.x, c.y + top, c.w, std::max(0, c.h - top));
}

Rect Sidebar::buttonRect(int index) const {
    // 真几何以窄条命令组为准（它自己排版、自己滚动），这里只把坐标从子控件换到 Sidebar
    if (strip_ && index >= 0 && index < pageCount()) {
        const Rect b = strip_->buttonRect(index);
        if (!b.isEmpty()) return Rect(strip_->x() + b.x, strip_->y() + b.y, b.w, b.h);
    }
    const Rect s = stripRect();
    const int extent = std::max(dp(24), s.w - dp(kStripSidePad) * 2);
    const int y = s.y + dp(kStripPad) + index * (extent + dp(kButtonGap));
    const int x = s.x + (s.w - extent) / 2;
    return Rect(x, y, extent, extent);
}

Rect Sidebar::closeButtonRect() const {
    const Rect h = headerRect();
    if (h.isEmpty() || !closeVisible_) return Rect();
    const int side = std::max(dp(16), h.h - dp(6));
    const int x = side_ == Side::Left ? h.right() - dp(4) - side : h.x + dp(4);
    return Rect(x, h.y + (h.h - side) / 2, side, side);
}

Rect Sidebar::gripRect() const {
    // 承载带总宽固定为 gripWidth_，按 GripPlacement 相对外框边线摆放：
    // BorderMiddle 骑在边框上，Inside 整个落在框内，Outside 整个落在框外。
    if (!resizable_ || collapsed_ || gripPlacement_ == GripPlacement::None) return Rect();
    const Rect f = frameRect();
    if (f.h <= 0) return Rect();
    const int w = dp(gripWidth_);
    if (w <= 0) return Rect();
    int x = 0;
    if (side_ == Side::Left) {
        if (gripPlacement_ == GripPlacement::Inside) x = f.right() - w;
        else if (gripPlacement_ == GripPlacement::BorderMiddle) x = f.right() - gripInsideExtent();
        else x = f.right();
    } else {
        if (gripPlacement_ == GripPlacement::Inside) x = f.x;
        else if (gripPlacement_ == GripPlacement::BorderMiddle) x = f.x - gripOutsideExtent();
        else x = f.x - w;
    }
    return Rect(x, f.y, w, f.h);
}

Rect Sidebar::gripHitRect() const {
    if (!resizable_ || collapsed_) return Rect();
    const Rect f = frameRect();
    if (f.h <= 0) return Rect();
    const int w = dp(gripWidth_);
    if (w <= 0) return Rect();
    // None 也保留命中带：按 BorderMiddle 的位置骑在外框边线上，只是不绘制。
    const GripPlacement p = gripPlacement_ == GripPlacement::None ? GripPlacement::BorderMiddle
                                                                  : gripPlacement_;
    int inside = 0, outside = 0;
    switch (p) {
    case GripPlacement::Inside: inside = w; break;
    case GripPlacement::BorderMiddle: inside = w / 2; outside = w - w / 2; break;
    case GripPlacement::Outside: outside = w; break;
    case GripPlacement::None: break;
    }
    int x = 0;
    if (side_ == Side::Left) {
        if (p == GripPlacement::Inside) x = f.right() - inside;
        else if (p == GripPlacement::BorderMiddle) x = f.right() - inside;
        else x = f.right();
    } else {
        if (p == GripPlacement::Inside) x = f.x;
        else if (p == GripPlacement::BorderMiddle) x = f.x - outside;
        else x = f.x - outside;
    }
    return Rect(x, f.y, w, f.h);
}

int Sidebar::buttonAt(const Point& p) const {
    for (int i = 0; i < pageCount(); ++i) {
        if (buttonRect(i).contains(p)) return i;
    }
    return -1;
}

// ------------------------------------------------------------------ 状态同步

void Sidebar::applyContentState() {
    if (pageSlide_ && pageSlide_->running()) return;
    // 收起动画期间让当前页继续可见并随内容区一起被裁窄，避免面板还没缩完内容就闪没；
    // 动画结束后才彻底隐藏。
    const int collapsedW = totalWidthFor(0);
    const bool collapseAnimating = collapsed_ && animating_ && width() > collapsedW + 1;
    for (int i = 0; i < pageCount(); ++i) {
        Widget* w = pages_[size_t(i)].content;
        if (!w) continue;
        const bool visible = i == currentIndex_ && (!collapsed_ || collapseAnimating);
        if (w->isVisible() != visible) w->setVisible(visible);
    }
}

void Sidebar::updateChildGeometry() {
    // 窄条上的命令组：整块窄条扣掉上下左右留白就是它的画布
    if (strip_) {
        const Rect s = stripRect();
        const Rect area(s.x + dp(kStripSidePad), s.y + dp(kStripPad),
                        std::max(0, s.w - dp(kStripSidePad) * 2), std::max(0, s.h - dp(kStripPad) * 2));
        const Rect g = strip_->geometry();
        if (g.x != area.x || g.y != area.y || g.w != area.w || g.h != area.h) strip_->setGeometry(area);
    }
    if (pageSlide_ && pageSlide_->running()) {
        pageSlide_->update();
        return;
    }
    const Rect area = pageAreaRect();
    const int collapsedW = totalWidthFor(0);
    const bool showContent = !collapsed_ || (animating_ && width() > collapsedW + 1);
    for (int i = 0; i < pageCount(); ++i) {
        Widget* w = pages_[size_t(i)].content;
        if (!w) continue;
        if (i == currentIndex_ && showContent && !area.isEmpty()) {
            const Rect g = w->geometry();
            if (g.x != area.x || g.y != area.y || g.w != area.w || g.h != area.h) w->setGeometry(area);
        }
    }
    applyContentState();
}

void Sidebar::notifyStyleChanged() {
    styleDirty_ = true;
    Widget::notifyStyleChanged();
    invalidatePaths();
    updateChildGeometry();
    update();
}

void Sidebar::resizeEvent(const Size& oldSize) {
    Widget::resizeEvent(oldSize);
    invalidatePaths();
    updateChildGeometry();
}

// ------------------------------------------------------------------ 动画

void Sidebar::animateWidthTo(int targetTotal) {
    if (targetTotal == width()) {
        applyWidthNow(targetTotal);
        return;
    }
    animFrom_ = width();
    animTo_ = targetTotal;
    animT_ = 0.f;
    if (!animating_) {
        animating_ = true;
        setAnimated(true);
        beginAnimating();
    }
    update();
}

void Sidebar::applyWidthNow(int totalWidth) {
    if (totalWidth <= 0 || width() == totalWidth) return;
    applyingGeometry_ = true;
    setGeometry(Rect(x(), y(), totalWidth, height()));
    applyingGeometry_ = false;
    // 拖动 / 收起动画的每一帧都走这里：宽度一改就让宿主布局重新分配剩余空间
    updateGeometry();
}

bool Sidebar::animate(double dtMs) {
    if (!animating_) return false;
    const Motion m = style().collapse;
    const int duration = std::max(1, m.ms);
    animT_ += static_cast<float>(dtMs) / static_cast<float>(duration);
    const float t = std::clamp(animT_, 0.f, 1.f);
    const int w = animFrom_ + static_cast<int>(std::lround((animTo_ - animFrom_) * m.ease(t)));
    applyWidthNow(w);
    // 收起动画最后把页面藏掉，避免"宽度已经到窄条、内容还挤在 1px 里"
    applyContentState();
    updateChildGeometry();
    update();
    if (t >= 1.f) {
        animating_ = false;
        setAnimated(false);
        endAnimating();
        applyWidthNow(animTo_);
    }
    return true;
}

// ------------------------------------------------------------------ 路径缓存

void Sidebar::invalidatePaths() { ++shapeVersion_; }

void Sidebar::buildShapes() const {
    const Rect f = frameRect();
    const Rect h = headerRect();
    const int radius = radiusPx();
    // 缓存键 = 版本号 + 真正喂进路径的几何输入。只认版本号时，任何"改了影响几何的
    // 状态却忘了 invalidatePaths()"的地方都会把旧路径（尤其是空标题带）一直画下去。
    if (builtVersion_ == shapeVersion_ && builtFrame_ == f && builtHeader_ == h &&
        builtRadius_ == radius && builtSide_ == side_)
        return;
    builtVersion_ = shapeVersion_;
    builtFrame_ = f;
    builtHeader_ = h;
    builtRadius_ = radius;
    builtSide_ = side_;

    const float r = static_cast<float>(radius);    const bool innerRight = (side_ == Side::Left);
    const float rtl = innerRight ? 0.f : r;
    const float rtr = innerRight ? r : 0.f;
    const float rbr = innerRight ? r : 0.f;
    const float rbl = innerRight ? 0.f : r;

    // 内容区底板
    framePath_ = makePath(f, static_cast<float>(f.w), static_cast<float>(f.h), rtl, rtr, rbr, rbl, true);

    // 1px 外框环：外轮廓顺时针 + 内轮廓逆时针（nonzero 下正好挖空中间）
    const float bw = static_cast<float>(std::max(1, dp(1)));
    const float ir = std::max(0.f, r - bw);
    const float irtl = innerRight ? 0.f : ir;
    const float irtr = innerRight ? ir : 0.f;
    const float irbr = innerRight ? ir : 0.f;
    const float irbl = innerRight ? 0.f : ir;
    auto ring = std::make_shared<PathData>();
    addRoundRectContour(*ring, static_cast<float>(f.x), static_cast<float>(f.y), static_cast<float>(f.w),
                        static_cast<float>(f.h), rtl, rtr, rbr, rbl, true);
    addRoundRectContour(*ring, static_cast<float>(f.x) + bw, static_cast<float>(f.y) + bw,
                        std::max(0.f, static_cast<float>(f.w) - bw * 2),
                        std::max(0.f, static_cast<float>(f.h) - bw * 2), irtl, irtr, irbr, irbl, false);
    ring->computeBounds();
    ringPath_ = ring;

    // 标题带底板：只圆靠工作区那一侧的上角。h 就是上面算好的 headerRect()；
    // 空标题带时 makePath 得到空路径，collapsed_/currentIndex_ 一变，上面的几何比对
    // 会判定缓存失效并重建出真正的标题带。
    headerPath_ = makePath(h, static_cast<float>(h.w), static_cast<float>(h.h), innerRight ? 0.f : r,
                           innerRight ? r : 0.f, 0.f, 0.f, true);

    // 收起态那块"窄条面板"：外框已经缩到只够窄条，两块圆角长在靠工作区那一侧。
    // 单独一条路径（H 版就是让窄条自己画圆角），不和展开面板共用。
    const Rect sr = stripRect();
    if (!sr.isEmpty() && f.w <= stripWidthPx() + dp(1)) {
        stripPanelPath_ = makePath(sr, static_cast<float>(sr.w), static_cast<float>(sr.h),
                                   innerRight ? 0.f : r, innerRight ? r : 0.f,
                                   innerRight ? r : 0.f, innerRight ? 0.f : r, true);
    } else {
        stripPanelPath_.reset();
    }
}

// ------------------------------------------------------------------ 绘制

void Sidebar::paintFrameBorder(Canvas& c) {
    if (!borderVisible_) return;
    // 收起态**也要**描外框：那时外框正好缩到窄条那一块，描出来的就是窄条自己的
    // 一圈边框（用户口径："竖条的边框单独绘制，不要和展开面板混到一起"）。
    // 以前这里直接 return，收起后上下两道边就整条消失了。
    const Rect f = frameRect();
    if (f.isEmpty()) return;
    buildShapes();
    if (!ringPath_) return;
    const int radius = radiusPx();
    const int bw = std::max(1, dp(1));
    const bool gripReplacesInnerEdge = !collapsed_ && resizable_ &&
                                       gripPlacement_ == GripPlacement::BorderMiddle &&
                                       radius > 0 && f.h > radius * 2;
    if (!gripReplacesInnerEdge) {
        c.fillPath(ringPath_, Point(0, 0), style().frameBorder);
        return;
    }
    // BorderMiddle：内竖直直边由抓手线接管，这里把边框环拆成上/下圆角带和
    // 中间外侧直边三段，避免同一段边框与抓手线叠画两次。
    const Color col = style().frameBorder;
    auto drawClipped = [&](const Rect& clip) {
        if (clip.isEmpty()) return;
        c.save();
        c.clipRect(clip);
        c.fillPath(ringPath_, Point(0, 0), col);
        c.restore();
    };
    drawClipped(Rect(f.x, f.y, f.w, radius));
    drawClipped(Rect(f.x, f.bottom() - radius, f.w, radius));
    const int midH = f.h - radius * 2;
    if (midH > 0) {
        const Rect mid = side_ == Side::Left
                             ? Rect(f.x, f.y + radius, std::max(0, f.w - bw), midH)
                             : Rect(f.x + bw, f.y + radius, std::max(0, f.w - bw), midH);
        drawClipped(mid);
    }
}

void Sidebar::paint(Canvas& c) {
    if (pageSlide_) pageSlide_->update();
    const Theme& t = theme();
    const SidebarStyle& st = style();
    const Rect f = frameRect();
    if (f.isEmpty()) return;
    const int radius = radiusPx();
    buildShapes();

    // 底板钩子：设了就由它接管整个侧栏（异形侧栏、图片底、毛玻璃）
    if (st.shape) {
        VisualState vs;
        vs.enabled = isEnabled();
        st.shape.call(c, Rect(0, 0, width(), height()), vs);
    } else if (!collapsed_) {
        // ---- 1. 内容区底色（只圆贴工作区那两侧的角）----
        // 展开态：整块面板底。收起态走下面的"窄条面板"，不再铺这块大底 ——
        // 铺了就会在窄条边上留一块圆弧，看着像没收干净。
        if (framePath_) c.fillPath(framePath_, Point(0, 0), st.frameBg);
    }

    // ---- 2. 窄条 ----
    const Rect s = stripRect();
    const bool flush = !s.isEmpty() && f.w <= stripWidthPx() + dp(1);
    if (!s.isEmpty()) {
        // 收起态（外框已缩到只够窄条）：窄条自己就是面板，走带圆角的路径；
        // 展开态它只是面板左侧的一条，长方形铺满即可。
        if (!st.shape && flush && stripPanelPath_) c.fillPath(stripPanelPath_, Point(0, 0), st.stripBg);
        else if (!flush) c.fillRect(s, st.stripBg);
        // 窄条靠内容那一条分隔线：掺一点主色，别用纯 border（两块不同中性的底会糊成一片）
        const int lw = std::max(1, dp(st.dividerWidth));
        const int x = side_ == Side::Left ? s.right() - lw : s.x;
        const int inset = (f.w <= stripWidthPx() + dp(1) && radius > 0) ? radius : 0;
        const Rect div(x, s.y + inset, lw, std::max(0, s.h - inset * 2));
        if (!div.isEmpty()) c.fillRect(div, st.divider);
    }

    // ---- 3. 页面按钮交给窄条命令组自己画（它是本控件的子控件，压在窄条底上）----

    // ---- 4. 标题带 ----
    const Rect h = headerRect();
    if (!h.isEmpty()) {
        if (!st.shape && headerPath_) c.fillPath(headerPath_, Point(0, 0), st.headerBg);
        const int lw = std::max(1, dp(st.dividerWidth));
        c.fillRect(Rect(h.x, h.bottom() - lw, h.w, lw), st.divider);

        const Rect closeR = closeButtonRect();
        const int titleLeft = h.x + dp(st.headerPadX);
        const int titleRight = closeR.isEmpty() || side_ == Side::Left ? (closeR.isEmpty() ? h.right() - dp(st.headerPadX) : closeR.x - dp(st.closeGap))
                                                                     : closeR.right() + dp(st.closeGap);
        Rect titleRect = Rect(titleLeft, h.y, std::max(0, titleRight - titleLeft), h.h);
        if (side_ == Side::Right) titleRect = Rect(titleLeft, h.y, std::max(0, titleRight - titleLeft), h.h);

        const Page* page = (currentIndex_ >= 0 && currentIndex_ < pageCount()) ? &pages_[size_t(currentIndex_)]
                                                                             : nullptr;
        if (page && !page->title.empty() && titleRect.w > 0) {
            setFontOf(c, t, t.fontNormal, true);
            c.drawText(titleRect, page->title,
                       isEnabled() ? st.titleText : st.titleTextDisabled,
                       AlignLeft | AlignVCenter | TextEllipsis);
        }

        // 关闭键：方块按钮 + 叉号
        if (!closeR.isEmpty()) {
            if (hoverClose_) {
                const Color& cb = st.closeHoverBg;
                const SurfaceGeometry g = makeSurfaceGeometry(closeR, st.closeRadius, 0, false, c.scaleFactor());
                c.fillRoundRect(g.fill, g.fillRadius,
                                detail::mix01(Color(cb.r, cb.g, cb.b, 0), cb, close01_));
            }
            const int gpx = std::max(1, closeR.w / 2);
            const PathRef g = iconGeometry(IconId::Close, gpx, 1.6f);
            if (g) {
                const Color gc = hoverClose_ ? detail::mix01(st.closeGlyph, st.closeGlyphHover, close01_)
                                              : st.closeGlyph;
                c.fillPath(g, Point(closeR.x + (closeR.w - gpx) / 2, closeR.y + (closeR.h - gpx) / 2), gc);
            }
        }
    }

    // ---- 5. 抓手 ----
    // BorderMiddle：与侧栏边框同色同宽的竖线 + 描边胶囊 + 三颗点，竖线止于圆角切点；
    // Inside / Outside：退化为只画三颗点；None 不绘制（命中/拖动仍由 gripHitRect 提供）。
    {
        const Rect g = gripRect();
        if (!g.isEmpty()) {
            const float t01 = draggingGrip_ ? 1.f : (hoverGrip_ ? grip01_ : 0.f);
            const Color lineCol = detail::mix01(st.gripLine, st.gripLineHover, t01);
            const Color dotCol = detail::mix01(st.gripDot, st.gripDotHover, t01);
            const int lw = std::max(1, dp(1));
            const int dot = std::max(2, dp(st.gripDotSize));
            const int gap = std::max(1, dp(st.gripDotGap));
            const int radius = radiusPx();
            const int bx = side_ == Side::Left ? f.right() - lw : f.x;
            if (gripPlacement_ == GripPlacement::BorderMiddle) {
                const int lineTop = f.y + radius;
                const int lineBottom = f.bottom() - radius;
                const int capW = std::max(dot, dp(st.gripTrackWidth));
                const int capH = std::min(g.h, dot + 2 * gap + 2 * dp(st.gripTrackPadY));
                const int capY = g.y + (g.h - capH) / 2;
                const int capX = static_cast<int>(std::lround(static_cast<float>(bx) +
                                                               static_cast<float>(lw) / 2.f -
                                                               static_cast<float>(capW) / 2.f));
                const Color fillCol = draggingGrip_ ? st.gripActive
                                                    : detail::mix01(Color(st.gripTrack.r, st.gripTrack.g,
                                                                          st.gripTrack.b, 0),
                                                                    st.gripTrack, t01);
                if (fillCol.a > 0 && capH > 0) {
                    c.fillRoundRect(Rect(capX, capY, capW, capH), capW / 2, fillCol);
                }
                // 竖线从上方圆角切点画到胶囊上沿，再从胶囊下沿画到下方圆角切点；
                // 直接使用与边框环相同的像素带 [bx, bx+lw)，不再出现双线/错位。
                if (lineBottom > lineTop) {
                    const int aboveEnd = std::min(std::max(capY, lineTop), lineBottom);
                    if (aboveEnd > lineTop) c.fillRect(Rect(bx, lineTop, lw, aboveEnd - lineTop), lineCol);
                    const int belowStart = std::max(std::min(capY + capH, lineBottom), lineTop);
                    if (lineBottom > belowStart) c.fillRect(Rect(bx, belowStart, lw, lineBottom - belowStart), lineCol);
                }
                if (capH > 0) {
                    c.strokeRoundRect(Rect(capX, capY, capW, capH), std::min(capW, capH) / 2, lineCol, lw);
                }
            }
            // 三颗点：BorderMiddle 对齐边框线中心，Inside/Outside 对齐各自绘制带中心。
            const int cx = gripPlacement_ == GripPlacement::BorderMiddle
                               ? static_cast<int>(std::lround(static_cast<float>(bx) +
                                                              static_cast<float>(lw) / 2.f))
                               : g.x + g.w / 2;
            const int cy = g.y + g.h / 2;
            const int dotR = std::max(1, visualLogicalRadiusForPx(std::max(1, dot / 2), c.scaleFactor()));
            for (int k = -1; k <= 1; ++k) {
                c.fillRoundRect(Rect(cx - dot / 2, cy + k * gap - dot / 2, dot, dot), dotR, dotCol);
            }
        }
    }

    // 内容画完追加一次：阴影、角标、渐变高光都走这里
    if (st.decor) {
        VisualState vs;
        vs.enabled = isEnabled();
        st.decor.call(c, Rect(0, 0, width(), height()), vs);
    }
}

bool Sidebar::focusGlow(FocusGlowSpec& out) const {
    if (!isVisible() || !isEnabled()) return false;
    if (!hoverClose_ && close01_ <= 0.001f) return false;
    const float strength = close01_ * 0.45f;
    if (strength <= 0.001f) return false;
    const SidebarStyle& s = style();
    const Color glow = theme().focusRing;
    if (glow.a <= 0) return false;
    const Rect target = closeButtonRect();
    if (target.isEmpty()) return false;
    const SurfaceGeometry g = makeSurfaceGeometry(target, std::max(1, s.closeRadius), 0, false, scaleFactor());
    out.rect = g.outer;
    out.radius = g.glowRadius;
    out.color = glow;
    out.strength = std::min(strength, 0.95f);
    return true;
}

// ------------------------------------------------------------------ 交互

bool Sidebar::mousePressEvent(MouseEvent& e) {
    if (!isEnabled() || e.button() != MouseButton::Left) return false;

    const Rect g = gripHitRect();
    if (!g.isEmpty() && g.contains(e.pos())) {
        draggingGrip_ = true;
        dragStartX_ = e.pos().x;
        dragStartWidth_ = currentContentWidth();
        setCursor(CursorShape::SizeWE);
        update();
        e.accept();
        return true;
    }

    const Rect closeR = closeButtonRect();
    if (!closeR.isEmpty() && closeR.contains(e.pos())) {
        e.accept();
        const int index = currentIndex_;
        setCollapsed(true);
        pageCloseRequested.emit(index);
        return true;
    }

    return false;
}

bool Sidebar::mouseReleaseEvent(MouseEvent& e) {
    if (draggingGrip_) {
        draggingGrip_ = false;
        setCursor(hoverGrip_ ? CursorShape::SizeWE : CursorShape::Arrow);
        update();
        e.accept();
        return true;
    }
    return false;
}

bool Sidebar::mouseMoveEvent(MouseEvent& e) {
    if (!isEnabled()) return false;

    if (draggingGrip_) {
        const int delta = e.pos().x - dragStartX_;
        const int want = side_ == Side::Left ? dragStartWidth_ + delta : dragStartWidth_ - delta;
        const int clamped = std::clamp(want, minExpandedWidth_, maxExpandedWidth_);
        if (clamped != expandedWidth_) {
            expandedWidth_ = clamped;
            applyWidthNow(totalWidthFor(clamped));
            updateChildGeometry();
            update();
            // 拖拽过程中也要通知宿主：它右侧的邻居（工作区 / 停靠宿主）得跟着让位，
            // 不能等松手才重排。
            expandedWidthChanged.emit(clamped);
        }
        e.accept();
        return true;
    }

    const Rect closeR = closeButtonRect();
    const Rect g = gripHitRect();
    const bool onClose = !closeR.isEmpty() && closeR.contains(e.pos());
    const bool onGrip = !g.isEmpty() && g.contains(e.pos());
    if (onClose != hoverClose_ || onGrip != hoverGrip_) {
        if (onClose != hoverClose_) {
            if (onClose) detail::fadeIn01(this, close01_, style().hover);
            else detail::animate01(this, close01_, false, style().hover);
        }
        if (onGrip != hoverGrip_) {
            if (onGrip) detail::fadeIn01(this, grip01_, style().hover);
            else detail::animate01(this, grip01_, false, style().hover);
        }
        hoverClose_ = onClose;
        hoverGrip_ = onGrip;
        setCursor(onGrip ? CursorShape::SizeWE : (onClose ? CursorShape::Hand : CursorShape::Arrow));
        update();
    }
    return false;
}

void Sidebar::leaveEvent() {
    if (hoverClose_ || hoverGrip_) {
        if (hoverClose_) detail::animate01(this, close01_, false, style().hover);
        if (hoverGrip_) detail::animate01(this, grip01_, false, style().hover);
        hoverClose_ = false;
        hoverGrip_ = false;
        setCursor(CursorShape::Arrow);
        update();
    }
}

} // namespace nui

