#include "nakedui/widgets/expander.h"

#include "nakedui/anim/anim.h"
#include "nakedui/core/color_util.h"
#include "nakedui/graphics/icon.h"
#include "nakedui/core/layout.h"
#include "nakedui/core/visual.h"
#include "nakedui/core/window.h"
#include "nakedui/widgets/button.h"
#include "nakedui/widgets/label.h"
#include "nakedui/widgets/popover.h"

#include <algorithm>
#include <cmath>
#include <memory>
#include <utility>
#include <vector>

namespace nui {

// ------------------------------------------------------------------ Expander

Expander::Expander(Widget* parent) : GroupBox(parent) {
    setCursor(CursorShape::Arrow);
    // 折叠件默认是"一列卡片里的一段"：Card 外观下收起后整张卡就是标题带，读起来最清楚。
    setLook(GroupBoxLook::Card);
}

Expander::Expander(std::string title, Widget* parent) : GroupBox(std::move(title), parent) {
    setCursor(CursorShape::Arrow);
    setLook(GroupBoxLook::Card);
}

void Expander::setExpanded(bool on) {
    if (on == expanded_) return;
    expanded_ = on;
    animateChevronTo(on ? 1.f : 0.f);
    if (window() && window()->isShown() && isVisible() && motionEnabled() && reveal_ != (on ? 1.f : 0.f)) {
        transitionFrom_ = reveal_;
        transitionTime_ = 0.f;
        setAnimated(true);
        if (on) applyContentVisibility();
        updateAnimationClip();
        update();
        expandedChanged.emit(expanded_);
        return;
    }
    setAnimated(false);
    reveal_ = on ? 1.f : 0.f;
    setChildrenClip(Rect());
    applyContentVisibility();
    if (!on) {
        // 收起：高度要立刻降下来，父布局按新的 sizeHint 重排。
        // 没有父布局（或父容器不重排）时，自己也得当场收到标题带的高度，
        // 否则卡片折叠了还是一整块厚板子。
        if (height() > collapsedHeightPx()) {
            setGeometry(Rect(x(), y(), width(), collapsedHeightPx()));
        }
        updateGeometry();
    } else {
        // 展开：先按新边距把内容摆回去，再让父布局按新高度分配。
        relayout();
        updateGeometry();
    }
    update();
    expandedChanged.emit(expanded_);
}

bool Expander::animate(double dtMs) {
    transitionTime_ += static_cast<float>(dtMs);
    const GroupBoxStyle& st = style();
    const Motion m = expanded_ ? st.expand : st.collapse;
    const int duration = m.ms;
    const float raw = motionEnabled() && duration > 0
        ? std::min(1.f, transitionTime_ / static_cast<float>(duration)) : 1.f;
    const float target = expanded_ ? 1.f : 0.f;
    reveal_ = transitionFrom_ + (target - transitionFrom_) * std::clamp(m.ease(raw), 0.f, 1.f);
    if (raw >= 1.f) {
        reveal_ = target;
        setAnimated(false);
        applyContentVisibility();
    }
    if (auto* accordion = dynamic_cast<AccordionMenu*>(parent())) {
        accordion->reflow();
        accordion->updateGeometry();
    } else {
        setGeometry(Rect(x(), y(), width(), sizeHint().h));
    }
    updateAnimationClip();
    updateGeometry();
    update();
    return raw < 1.f;
}

void Expander::animateHoverTo(float target) {
    anim::stopTransition(this, &hover01_);
    // PipeUI MenuRow：hover 层 140ms OutCubic 淡入淡出；不在屏上 / 关了动效就直接到位。
    if (!window() || !window()->isShown() || !motionEnabled()) {
        hover01_ = target;
        return;
    }
    const Motion m = style().hover;
    if (m.ms <= 0) {
        hover01_ = target;
        return;
    }
    anim::tween(&hover01_, hover01_, target, m.ms, m.ease)->attach(this)->start();
}

void Expander::animateChevronTo(float target) {
    if (chevron01_ == target) return;
    // PipeUI：箭头 180ms OutCubic 转 90°（› → ⌄）。
    if (!window() || !window()->isShown() || !motionEnabled()) {
        chevron01_ = target;
        return;
    }
    const Motion m = style().chevron;
    if (m.ms <= 0) {
        chevron01_ = target;
        return;
    }
    anim::tween(&chevron01_, chevron01_, target, m.ms, m.ease)->attach(this)->start();
}

void Expander::setChevronVisible(bool on) {
    if (on == chevronVisible_) return;
    chevronVisible_ = on;
    update();
}

void Expander::setHeaderIcon(IconId icon) {
    if (icon == headerIcon_) return;
    headerIcon_ = icon;
    updateGeometry();
    update();
}

void Expander::setHeaderIconSize(int dpSize) {
    const int v = std::max(0, dpSize);
    if (v == headerIconSize_) return;
    headerIconSize_ = v;
    updateGeometry();
    update();
}

void Expander::setTitleFontPointSize(int pointSize) {
    const int v = std::max(0, pointSize);
    if (v == titleFontPt_) return;
    titleFontPt_ = v;
    GroupBox::setTitleFontOverride(titleFontPt_, titleBold_);
}

void Expander::setTitleBold(bool on) {
    const int v = on ? 1 : 0;
    if (v == titleBold_) return;
    titleBold_ = v;
    GroupBox::setTitleFontOverride(titleFontPt_, titleBold_);
}

void Expander::setHeaderHighlightRadius(int dpRadius) {
    const int v = std::max(-1, dpRadius);
    if (v == headerRadius_) return;
    headerRadius_ = v;
    update();
}

int Expander::headerHighlightRadiusDp() const {
    // 约定为逻辑像素：paintGroupBoxVisual / focusGlow 都会各自按画布 DPI 再换算一次。
    // 以前这里先 dp() 了一次，高 DPI 下 paint 又转一次，圆角被放大，光晕与 hover 底色对不上。
    return headerRadius_ >= 0 ? headerRadius_ : -1;
}

int Expander::iconGlyphPx() const {
    if (headerIcon_ == IconId::None || headerIconSize_ <= 0) return 0;
    return std::max(1, dp(headerIconSize_));
}

Rect Expander::iconRect() const {
    const int g = iconGlyphPx();
    if (g <= 0) return Rect();
    const GroupBoxStyle& s = style();
    const Rect r = rect();
    const int bandH = std::min(paintBandHeightPx(), r.h);
    int x = r.x + dp(titlePadX());
    // 强调条只在 Card 上真的画得出来；Flat / Frame 上让位反而会让图标错开标题
    if (look() == GroupBoxLook::Card && isAccentVisible()) x += dp(s.accentWidth) + dp(s.accentGap);
    return Rect(x, r.y + (bandH - g) / 2 + headerContentOffsetYPx(), g, g);
}

int Expander::contentLeftIndentPx() const {
    return contentIndent_ > 0 ? dp(contentIndent_) : 0;
}

bool Expander::groupMinHeightFloor() const {
    return expanded_ && reveal_ >= 0.999f;
}

void Expander::setContentIndent(int dpIndent) {
    const int v = std::max(0, dpIndent);
    if (v == contentIndent_) return;
    contentIndent_ = v;
    updateGeometry();
    update();
}

int Expander::titleLeadingRoomPx() const {
    const int g = iconGlyphPx();
    return g > 0 ? g + dp(8) : 0;
}

float Expander::headerHighlight01() const {
    if (!isEnabled()) return 0.f;
    // Flat 走 PipeUI 的动画进度 0..1（整行实色淡入）；Card / Frame 维持原来的 0.55 / 1 两档混色。
    if (look() == GroupBoxLook::Flat) return std::clamp(hover01_, 0.f, 1.f);
    if (pressed_) return 1.f;
    return 0.55f * std::clamp(hover01_, 0.f, 1.f);
}

bool Expander::headerHighlightPressed() const {
    return look() == GroupBoxLook::Flat && pressed_ && isEnabled();
}

int Expander::headerHighlightInsetPx() const {
    // PipeUI 的 fillHMargin：行反馈左右各缩 pagePad（= 段内容留白），文字 / 图标 / 箭头不缩。
    return look() == GroupBoxLook::Flat ? contentPadPx() : 0;
}

int Expander::headerHighlightSpacingAfterDp() const {
    return look() == GroupBoxLook::Flat ? headerHighlightSpacingAfterDp_ : 0;
}

int Expander::headerContentOffsetYPx() const {
    if (look() != GroupBoxLook::Flat) return 0;
    const int spacingPx = dp(headerHighlightSpacingAfterDp_);
    if (spacingPx <= 0) return 0;
    // 与 paintGroupBoxVisual 的 Flat hover 底片同一基准：
    // 底片顶 = 线宽 + 4dp，底 = 段高 + 段间距 - 4dp，中心相对段几何中心下移 (线宽 + 段间距)/2。
    const float sf = scaleFactor();
    const int lineW = std::max(1, static_cast<int>(1.f * sf));
    return (lineW + spacingPx) / 2;
}

int Expander::headerHighlightHeightPx() const { return headerHeightPx(); }

int Expander::headerHeightPx() const {
    if (isBanded()) return bandHeightPx();
    return dp(style().contentPad) + titleRowHeight();
}

int Expander::paintBandHeightPx() const {
    // 收起时整张卡都是标题带：卡片底板、标题带底色、标题文字都按整高走，标题垂直居中。
    return reveal_ > 0.f ? bandHeightPx() : std::max(bandHeightPx(), rect().h);
}

int Expander::titleTrailingRoomPx() const {
    // PipeUI MenuRow：右侧箭头盒 16dp（svg 16px）+ 与文字之间 4dp，rightLimit 让出 20dp。
    return chevronVisible_ ? dp(20) : 0;
}

int Expander::collapsedHeightPx() const {
    if (isBanded()) return bandHeightPx();
    return dp(style().contentPad) * 2 + titleRowHeight();
}

void Expander::setGeometry(const Rect& r) {
    // 收起后这张卡就是一条标题带：不允许被父布局拉高——否则底板跟着变高，
    // 强调条也会一路贯穿下去（看起来就是"竖条太高、卡片折叠了还是很厚"）。
    if (!expanded_ && !isAnimated()) {
        const int h = collapsedHeightPx();
        if (r.h > h) {
            Rect clamped = r;
            clamped.h = h;
            GroupBox::setGeometry(clamped);
            return;
        }
    }
    GroupBox::setGeometry(r);
}

Size Expander::sizeHint() const {
    Size s = GroupBox::sizeHint();
    const int header = collapsedHeightPx();
    if (reveal_ < 1.f) s.h = header + static_cast<int>(std::lround((std::max(s.h, header) - header) * reveal_));
    return s;
}

Size Expander::minimumSizeHint() const {
    Size s = GroupBox::minimumSizeHint();
    if (reveal_ < 1.f) s.h = std::min(s.h, sizeHint().h);
    return s;
}

bool Expander::focusGlow(FocusGlowSpec& out) const {
    if (!isVisible() || !isEnabled()) return false;
    const float strength = std::max(std::clamp(hover01_, 0.f, 1.f) * 0.45f, pressed_ ? 0.85f : 0.f);
    if (strength <= 0.001f) return false;
    const Color glow = theme().focusRing;
    if (glow.a <= 0) return false;
    const Rect r = rect();
    const int h = std::min(headerHighlightHeightPx(), r.h);
    Rect target;
    int radius = 0;
    if (look() == GroupBoxLook::Flat) {
        const float sc = std::max(0.01f, scaleFactor());
        // 与 paintGroupBoxVisual / visualStroke 同口径：线宽向下取整保底 1px，
        // 上下让距、左右内缩和圆角都与实际 hover 底片一一对应。
        const int lineW = std::max(1, static_cast<int>(sc));
        const int vGap = std::max(1, dp(4));
        const int spacing = dp(headerHighlightSpacingAfterDp_);
        const int inset = headerHighlightInsetPx();
        const int top = r.y + lineW + vGap;
        const int bottom = r.y + h + spacing - vGap;
        target = Rect(r.x + inset, top, std::max(0, r.w - inset * 2), std::max(0, bottom - top));
        radius = headerRadius_ >= 0 ? headerRadius_ : style().radius;
    } else if (look() == GroupBoxLook::Card) {
        // Card 的行反馈是卡片标题带内缩后的一块圆角底（见 paintGroupBoxVisual），
        // 光晕必须跟这块底同矩形、同圆角，而不是整张卡片的轮廓。
        const int cardR = dp(std::max(0, style().radius));
        const int hr = headerRadius_ >= 0 ? dp(headerRadius_) : cardR;
        const int inset = std::max(0, cardR - hr);
        target = Rect(r.x + inset, r.y + inset,
                      std::max(0, r.w - inset * 2), std::max(0, h - inset));
        radius = headerRadius_ >= 0 ? headerRadius_ : style().radius;
    } else {
        // Frame 段没有行反馈底色，也就不应该有光晕。
        return false;
    }
    if (target.isEmpty()) return false;
    out.rect = target;
    out.radius = std::max(0, radius);
    out.color = glow;
    out.strength = std::min(strength, 0.95f);
    return true;
}

bool Expander::hitHeader(const Point& p) const {
    if (p.x < 0 || p.x >= width()) return false;
    return p.y >= 0 && p.y < headerHeightPx();
}

bool Expander::mousePressEvent(MouseEvent& e) {
    if (!isEnabled()) return false;
    if (e.button() != MouseButton::Left) return false;
    if (!hitHeader(e.pos())) return false;
    pressed_ = true;
    hovered_ = true;
    animateHoverTo(1.f);
    setFocus();
    // 鼠标点出来的焦点不画环（focus-visible 语义）
    setFocusVisible(false);
    e.accept();
    return true;
}

bool Expander::mouseReleaseEvent(MouseEvent& e) {
    if (!pressed_) return false;
    pressed_ = false;
    // 按住拖到标题带外面再松开 = 取消（和按钮同一套口径）
    if (hitHeader(e.pos())) {
        toggleExpanded();
        e.accept();
        update();
        return true;
    }
    update();
    return false;
}

bool Expander::mouseMoveEvent(MouseEvent& e) {
    if (!isEnabled()) return false;
    const bool inHeader = hitHeader(e.pos());
    if (inHeader != hovered_) {
        hovered_ = inHeader;
        animateHoverTo(inHeader ? 1.f : 0.f);
        update();
    }
    setCursor(inHeader ? CursorShape::Hand : CursorShape::Arrow);
    return false;  // 只换光标，不吞事件（拖动选择要还能往外冒）
}

void Expander::leaveEvent() {
    pressed_ = false;
    if (hovered_) {
        hovered_ = false;
        animateHoverTo(0.f);
        update();
    }
    setCursor(CursorShape::Arrow);
}

bool Expander::keyPressEvent(KeyEvent& e) {
    if (!isEnabled()) return false;
    switch (e.key()) {
        case Key_Space:
        case Key_Return:
            toggleExpanded();
            e.accept();
            return true;
        case Key_Left:
            setExpanded(false);
            e.accept();
            return true;
        case Key_Right:
            setExpanded(true);
            e.accept();
            return true;
        default:
            return false;
    }
}

void Expander::focusInEvent() { update(); }

void Expander::focusOutEvent() { update(); }

void Expander::addContentWidget(Widget* widget, int stretch) {
    GroupBox::addContentWidget(widget, stretch);
    if (widget) widget->setVisible(expanded_);
}

void Expander::applyContentVisibility() {
    Layout* l = layout();
    if (!l) return;
    for (int i = 0; i < l->itemCount(); ++i) {
        if (Widget* w = l->itemWidget(i)) w->setVisible(expanded_);
    }
}

void Expander::updateAnimationClip() {
    if (!isAnimated() || reveal_ >= 0.999f || reveal_ <= 0.001f) {
        setChildrenClip(Rect());
        return;
    }
    // 展开/收起过程中内容区跟随当前卡片高度裁剪，避免收起时子控件从卡片下沿溢出、
    // 或者展开时整块内容突然出现。标题带不被裁掉，只有下面的内容随折叠动画显露/收起。
    const int top = std::min(height(), headerHeightPx());
    setChildrenClip(Rect(0, top, width(), std::max(0, height() - top)));
}

void Expander::paint(Canvas& c) {
    GroupBox::paint(c);

    const Theme& t = theme();
    const GroupBoxStyle& s = style();
    const Rect r = rect();
    const int bandH = std::min(paintBandHeightPx(), r.h);

    // 段图标：贴在标题文字左侧（PipeUI：iconColor → hover 向 iconColorPressed 混 0.9*hover）
    if (const int g = iconGlyphPx()) {
        const Rect ir = iconRect();
        if (!ir.isEmpty() && bandH > 0) {
            Color color = s.title;
            if (!isEnabled()) color = t.textDisabled;
            else if (s.titleHover.a > 0) color = mixColor(s.title, s.titleHover, std::min(1.f, 0.9f * hover01_));
            const PathRef glyph = iconPaintGeometry(headerIcon_, g, 1.6f);
            if (glyph) c.fillPath(glyph, Point(ir.x, ir.y), color);
        }
    }

    // 折叠箭头：PipeUI 的 › 旋转 90° 变成 ⌄（跟随展开动画，0..1）。
    // 盒子 16dp、中心在 width - side - 8（side = 标题左右留白）；常态即用 iconColorPressed 亮色。
    if (chevronVisible_ && bandH > 0) {
        const int box = dp(16);
        const int cx = r.right() - dp(titlePadX()) - dp(8);
        const int cy = r.y + bandH / 2 + headerContentOffsetYPx();
        const Color color = isEnabled() ? (s.titleHover.a > 0 ? s.titleHover : s.title) : t.textDisabled;
        if (const PathRef g = iconPaintGeometry(IconId::ChevronRight, box, 1.6f)) {
            c.save();
            c.translate(cx, cy);
            c.rotate(90.f * std::clamp(chevron01_, 0.f, 1.f));
            c.fillPath(g, Point(-box / 2, -box / 2), color);
            c.restore();
        }
    }

    // 键盘焦点：标题带下沿一条 2dp 强调线。画整卡外圈在展开态太大、也太像"选中"。
    if (hasFocus() && focusVisible()) {
        const int x0 = r.x + dp(titlePadX());
        const int x1 = r.right() - dp(titlePadX());
        const int h = std::max(1, dp(2));
        const Rect line(x0, r.y + bandH - h, std::max(0, x1 - x0), h);
        if (!line.isEmpty()) c.fillRect(line, t.focusRing);
    }
}

namespace {

// 顶部标题栏右侧折叠键的图标：直接搬 PipeUI 自带图标 rail-collapse / rail-expand 的路径
// （24 网格、实心）。注册一次复用；它属于 AccordionMenu，不进全局 IconId 枚举。
IconId railCollapseGlyph() {
    static const IconId id = [] {
        static const char* const paths[] = {
            "M1.2 12 L8.6 5.6 L8.6 9.9 L16.4 9.9 L16.4 14.1 L8.6 14.1 L8.6 18.4 Z",
            "M12.4 7.1 L12.4 3.1 L21.6 3.1 L21.6 20.9 L12.4 20.9 L12.4 16.9 L14.5 16.9 L14.5 18.8 L19.5 18.8 L19.5 5.2 L14.5 5.2 L14.5 7.1 Z",
        };
        return registerIcon(paths, 2, 24.f, true);
    }();
    return id;
}

IconId railExpandGlyph() {
    static const IconId id = [] {
        static const char* const paths[] = {
            "M3 4.15 L21 4.15 L21 7.65 L3 7.65 Z",
            "M3 10.25 L21 10.25 L21 13.75 L3 13.75 Z",
            "M3 16.35 L21 16.35 L21 19.85 L3 19.85 Z",
        };
        return registerIcon(paths, 3, 24.f, true);
    }();
    return id;
}

}  // namespace

// ------------------------------------------------------------------ AccordionMenu

namespace {
// 窄轨弹出面板：只负责承载「段标题 + 临时迁入的内容控件」，卡片底/描边/毛玻璃都由 Popover 画。
class RailPopupPanel final : public Widget {
public:
    RailPopupPanel(std::string title, int titlePointSize, Widget* parent = nullptr) : Widget(parent) {
        setLayout(std::unique_ptr<Layout>(
            new Layout(Layout::Vertical, Margins(dp(14), dp(12), dp(14), dp(14)), dp(8))));
        auto* label = new Label(std::move(title), this);
        label->setBold(true);
        label->setFontSize(titlePointSize);
        layout()->addWidget(label);
        // 窄轨弹出面板与透明手风琴侧栏同源：面板底色及迁入的内容控件都按所属主窗
        // 的 Acrylic 强度派生透明度，不能在弹层里退回实心卡片/实心控件。
        setDerivedSurfaceOpacity(true);
    }
};
}  // namespace

AccordionMenu::AccordionMenu(Widget* parent) : Widget(parent) { setCursor(CursorShape::Arrow); }

AccordionMenu::~AccordionMenu() { closeRailPopup(); }

void AccordionMenu::setTitle(std::string title) {
    if (title_ == title) return;
    title_ = std::move(title);
    reflow();
    updateGeometry();
    update();
}

void AccordionMenu::setTitleIcon(IconId icon) {
    if (icon == titleIcon_) return;
    titleIcon_ = icon;
    reflow();
    updateGeometry();
    update();
}

Button* AccordionMenu::addSectionAction(int index, std::string text, std::function<void()> action) {
    auto* expander = section(index);
    if (!expander) return nullptr;
    auto* button = new Button(text, expander);
    button->setVariant(ButtonVariant::Ghost);
    button->setFontSize(itemFontSize());
    button->setVisible(expander->isExpanded());
    if (action) button->clicked.connect(std::move(action));
    expander->addContentWidget(button);
    reflow();
    updateGeometry();
    return button;
}

bool AccordionMenu::hasHeader() const {
    return !title_.empty() || titleIcon_ != IconId::None;
}

int AccordionMenu::titleHeight() const {
    // PipeUI HeaderBar：有标题时固定占一档段行高（30 / 36 / 42）；都没有就不占高度（旧行为）。
    return hasHeader() ? dp(headerHeight_) : 0;
}

int AccordionMenu::titleBarHeightPx() const { return titleHeight(); }

int AccordionMenu::listPadPx() const {
    // PipeUI 段列表上下各留 pagePad；没有标题栏时不加，老的"段贴顶"用法几何不变。
    return hasHeader() ? dp(pagePad_) : 0;
}

Rect AccordionMenu::toggleRect() const {
    const int side = dp(28);   // PipeUI RailToggle：28×28
    const int head = titleHeight();
    if (head <= 0) return Rect();
    if (collapsed_) {
        // 窄轨紧凑态：折叠键在轨里水平居中
        return Rect((width() - side) / 2, (head - side) / 2, side, side);
    }
    return Rect(width() - dp(headerPad_) - side, (head - side) / 2, side, side);
}

int AccordionMenu::addSection(std::string title) {
    auto* ex = new Expander(std::move(title), this);
    ex->setLook(sectionLook_);
    ex->setHeaderIconSize(sectionIconSize_);
    ex->setHeaderHighlightRadius(itemCornerRadius_);
    const int idx = static_cast<int>(sections_.size());
    sections_.push_back(ex);

    // 首段默认展开；其余先收起（构造函数的默认是展开，这里显式收掉，避免一进来全开）
    if (idx == 0) {
        expandedSection_ = 0;
    } else {
        ex->setExpanded(false);
    }

    ex->expandedChanged.connect([this, ex](bool on) { onSectionToggled(ex, on); });
    applySectionStyle();
    applyRailState();
    reflow();
    updateGeometry();
    return idx;
}

void AccordionMenu::clearSections() {
    closeRailPopup();
    auto sections = std::exchange(sections_, {});
    for (Expander* expander : sections) delete expander;
    expandedSection_ = -1;
    railCurrent_ = -1;
    railHover_ = -1;
    railPressed_ = false;
    railPressedIndex_ = -1;
    reflow();
    updateGeometry();
}

Expander* AccordionMenu::section(int index) const {
    if (index < 0 || index >= static_cast<int>(sections_.size())) return nullptr;
    return sections_[static_cast<size_t>(index)];
}

std::string AccordionMenu::sectionTitle(int index) const {
    const Expander* ex = section(index);
    return ex ? ex->title() : std::string();
}

void AccordionMenu::setSectionTitle(int index, std::string title) {
    if (Expander* ex = section(index)) ex->setTitle(std::move(title));
}

IconId AccordionMenu::sectionIcon(int index) const {
    const Expander* ex = section(index);
    return ex ? ex->headerIcon() : IconId::None;
}

void AccordionMenu::setSectionIcon(int index, IconId icon) {
    if (Expander* ex = section(index)) ex->setHeaderIcon(icon);
}

void AccordionMenu::setSectionIconSize(int dpSize) {
    const int v = std::max(0, dpSize);
    if (v == sectionIconSize_) return;
    sectionIconSize_ = v;
    for (Expander* ex : sections_) ex->setHeaderIconSize(v);
    reflow();
    updateGeometry();
}

int AccordionMenu::sectionFontSize() const {
    return sectionFontSize_ > 0 ? sectionFontSize_ : theme().fontNormal + 2;
}

int AccordionMenu::itemFontSize() const { return std::max(1, sectionFontSize() - 2); }

void AccordionMenu::setSectionFontSize(int pointSize) {
    const int v = std::max(0, pointSize);
    if (v == sectionFontSize_) return;
    sectionFontSize_ = v;
    applySectionFonts();
    reflow();
    updateGeometry();
    update();
}

void AccordionMenu::applySectionFonts() {
    const int headerPt = sectionFontSize();
    const int itemPt = itemFontSize();
    for (Expander* ex : sections_) {
        if (!ex) continue;
        ex->setTitleFontPointSize(headerPt);
        ex->setTitleBold(true);
        if (Layout* l = ex->layout()) {
            for (int i = 0; i < l->itemCount(); ++i) {
                if (auto* button = dynamic_cast<Button*>(l->itemWidget(i))) {
                    button->setFontSize(itemPt);
                    button->updateGeometry();
                }
            }
        }
    }
}

void AccordionMenu::notifyStyleChanged() {
    Widget::notifyStyleChanged();
    applySectionFonts();
    reflow();
    updateGeometry();
    update();
}

void AccordionMenu::setSectionLook(GroupBoxLook look) {
    if (look == sectionLook_) return;
    sectionLook_ = look;
    for (Expander* ex : sections_) ex->setLook(look);
    applySectionStyle();   // 换外观要连缩进一起换（平铺行才有子项缩进）
    reflow();
    updateGeometry();
    update();
}

void AccordionMenu::setExpandedSection(int index) {
    if (index < -1 || index >= static_cast<int>(sections_.size())) return;
    if (index == expandedSection_) return;
    expandedSection_ = index;
    syncing_ = true;
    for (int i = 0; i < static_cast<int>(sections_.size()); ++i) {
        sections_[static_cast<size_t>(i)]->setExpanded(i == index);
    }
    syncing_ = false;
    reflow();
    updateGeometry();
    expandedSectionChanged.emit(expandedSection_);
}

void AccordionMenu::setAutoCollapseSections(bool on) {
    if (on == autoCollapse_) return;
    autoCollapse_ = on;
}

int AccordionMenu::indexOf(const Expander* who) const {
    for (int i = 0; i < static_cast<int>(sections_.size()); ++i) {
        if (sections_[static_cast<size_t>(i)] == who) return i;
    }
    return -1;
}

void AccordionMenu::onSectionToggled(Expander* who, bool on) {
    if (syncing_) return;
    const int idx = indexOf(who);
    if (idx < 0) return;

    if (on) {
        if (autoCollapse_) {
            syncing_ = true;
            for (int i = 0; i < static_cast<int>(sections_.size()); ++i) {
                if (i != idx) sections_[static_cast<size_t>(i)]->setExpanded(false);
            }
            syncing_ = false;
        }
        if (expandedSection_ == idx) {
            reflow();
            return;
        }
        expandedSection_ = idx;
        reflow();
        updateGeometry();
        expandedSectionChanged.emit(expandedSection_);
    } else {
        if (expandedSection_ == idx) {
            expandedSection_ = -1;
            reflow();
            updateGeometry();
            expandedSectionChanged.emit(-1);
        } else {
            reflow();
        }
    }
}

void AccordionMenu::setSectionSpacing(int dp) {
    if (dp == sectionSpacing_) return;
    sectionSpacing_ = std::max(0, dp);
    reflow();
    updateGeometry();
}

// ---- 密度 / 行底色 / 分割线 ------------------------------------------------

namespace {
struct DensityMetrics {
    int bandHeight;   // 段标题行高（dp）
    int contentPad;   // 内容区上下 / 右侧留白（dp）
    int indent;       // 子项相对段标题的额外左缩进（dp）
    int spacing;      // 段间距（dp）
    int iconSize;     // 段图标边长（dp）
};

DensityMetrics metricsOf(int densityValue) {
    // 直接照抄 PipeUI AccordionMenu 的 metricsFor 那张表，并按本轮需求整体放大段图标：
    // 标题行高 30/36/42、子项行高 26/30/34、图标 20/22/24、段间距 2/3/4、子项缩进 12/14/16。
    // 我们的段标题高度是明确给定的（不走"标题行 + 留白"自动算），这样才能和 PipeUI 逐像素对齐；
    // 内容留白取 PipeUI 的 pagePad（6/8/10）。
    switch (static_cast<AccordionMenu::Density>(densityValue)) {
        case AccordionMenu::Density::Compact:     return {30, 6, 12, 2, 20};
        case AccordionMenu::Density::Comfortable: return {42, 10, 16, 4, 24};
        case AccordionMenu::Density::Normal:
        default:                                  return {36, 8, 14, 3, 22};
    }
}
}  // namespace

void AccordionMenu::applySectionStyle() {
    // 只改段的外观参数，不动标题 / 图标本身
    const DensityMetrics m = metricsOf(static_cast<int>(density_));
    const bool flat = (sectionLook_ == GroupBoxLook::Flat);
    // 标题栏（HeaderBar）三档：高 = 段行高，左右留白比段标题再靠左一档（用户要求大标题靠左）
    headerHeight_ = m.bandHeight;
    pagePad_ = m.contentPad;
    headerPad_ = std::max(4, m.contentPad - 2);
    for (size_t i = 0; i < sections_.size(); ++i) {
        Expander* ex = sections_[i];
        ex->setBandHeight(m.bandHeight);
        ex->setHeaderHighlightSpacingAfterDp(i + 1 < sections_.size() ? sectionSpacing_ : 0);
        ex->setContentPadding(m.contentPad);
        ex->setHeaderIconSize(sectionIconSize_);
        ex->setHeaderHighlightRadius(itemCornerRadius_);
        // PipeUI 段标题行左右 padding = hpad + pagePad（hpad = pagePad + 2）：
        // Compact 14 / Normal 18 / Comfortable 22，图标与文字起点都和 PipeUI 对齐。
        // Card / Frame 不走这档，维持样式自带的 titlePadX。
        ex->setTitlePadX(flat ? m.contentPad * 2 + 2 : -1);
        // 只有平铺行需要"子项比标题往右退一格"的层级缩进；卡片/框里内容本来就自成一块
        ex->setContentIndent(flat ? m.indent : 0);
    }
    applySectionFonts();
}

void AccordionMenu::setDensity(Density d) {
    if (d == density_) return;
    density_ = d;
    sectionSpacing_ = metricsOf(static_cast<int>(d)).spacing;
    sectionIconSize_ = metricsOf(static_cast<int>(d)).iconSize;
    applySectionStyle();
    reflow();
    updateGeometry();
    update();
}

void AccordionMenu::setItemCornerRadius(int dpRadius) {
    const int v = std::max(-1, dpRadius);
    if (v == itemCornerRadius_) return;
    itemCornerRadius_ = v;
    for (Expander* ex : sections_) ex->setHeaderHighlightRadius(v);
    update();
}

void AccordionMenu::setSectionSeparatorsVisible(bool on) {
    if (on == sectionSeparators_) return;
    sectionSeparators_ = on;
    update();
}

// ---- 窄轨折叠 --------------------------------------------------------------

int AccordionMenu::railWidth() const {
    const int icon = sectionIconSize_ > 0 ? dp(sectionIconSize_) : dp(14);
    // 图标放大后窄轨同步加宽：保证图标四周有足够留白和可点击面积。
    return std::max(dp(44), icon + dp(18));
}

Rect AccordionMenu::railRowRect(int index) const {
    if (index < 0 || index >= static_cast<int>(sections_.size())) return Rect();
    int y = titleHeight() + listPadPx();
    const int gap = dp(sectionSpacing_);
    for (int i = 0; i < static_cast<int>(sections_.size()); ++i) {
        const int h = sections_[static_cast<size_t>(i)]->headerHeightPx();
        if (i == index) return Rect(0, y, width(), h);
        y += h + gap;
    }
    return Rect();
}

Rect AccordionMenu::railButtonRect(int index) const {
    const Rect row = railRowRect(index);
    if (row.isEmpty()) return Rect();
    // 与折叠键同尺寸（28×28）的圆角方形按钮，在窄轨行槽内居中；
    // 行高 36 时上下各留 4dp、44dp 宽窄轨时左右各留 8dp，给 hover 光晕留出间隙。
    const int side = std::min(dp(28), std::min(row.w, row.h));
    return Rect(row.x + (row.w - side) / 2, row.y + (row.h - side) / 2, side, side);
}

int AccordionMenu::railRowAt(const Point& p) const {
    for (int i = 0; i < static_cast<int>(sections_.size()); ++i) {
        const Rect r = railRowRect(i);
        if (p.x >= 0 && p.x < r.w && p.y >= r.y && p.y < r.bottom()) return i;
    }
    return -1;
}

void AccordionMenu::applyRailState() {
    // 窄轨里段全部藏起来，整列由 AccordionMenu 自己画成一列图标钮：
    // 让 Expander 自己缩到"只有图标、没有文字"的宽度不现实，交给这里统一画更稳。
    for (Expander* ex : sections_) ex->setVisible(!collapsed_);
}

void AccordionMenu::setCollapsed(bool on) {
    closeRailPopup();
    if (on == collapsed_) return;
    collapsed_ = on;
    toggleHover_ = false;
    togglePressed_ = false;
    const float target = on ? 1.f : 0.f;
    if (window() && window()->isShown() && motionEnabled() && target != railProgress_) {
        railFrom_ = railProgress_;
        railTime_ = 0.f;
        setAnimated(true);
    } else {
        railProgress_ = target;
        setAnimated(false);
    }
    railCurrent_ = expandedSection_;
    if (const auto* selected = section(railCurrent_); !selected || !selected->isEnabled()) {
        railCurrent_ = nextRailSection(-1, 1);
    }
    railHover_ = -1;
    railPressed_ = false;
    railPressedIndex_ = -1;
    applyRailState();
    setCursor(CursorShape::Arrow);
    reflow();
    updateGeometry();
    update();
    collapsedChanged.emit(collapsed_);
}

bool AccordionMenu::animate(double dtMs) {
    railTime_ += static_cast<float>(dtMs);
    const int duration = theme().motionLayoutMs;
    const float raw = motionEnabled() && duration > 0
        ? std::min(1.f, railTime_ / static_cast<float>(duration)) : 1.f;
    const float target = collapsed_ ? 1.f : 0.f;
    railProgress_ = railFrom_ + (target - railFrom_) * std::clamp(theme().motionEnter(raw), 0.f, 1.f);
    if (raw >= 1.f) {
        railProgress_ = target;
        setAnimated(false);
    }
    updateGeometry();
    update();
    return raw < 1.f;
}

void AccordionMenu::paintHeader(Canvas& c) {
    // 照 PipeUI AccordionMenu 的 HeaderBar：左 padding 内放身份图标（18dp）+ 8dp 间距 + 左对齐标题
    // （粗体、主文字色），右侧 28×28 折叠键（hover 圆角 6 底），下沿一条细线左右各缩 headerPad。
    // 窄轨紧凑态只留居中折叠键。
    const int head = titleHeight();
    if (head <= 0) return;
    const Theme& t = theme();
    const bool en = isEnabled();
    const Rect tr = toggleRect();

    if (!collapsed_) {
        int x = dp(headerPad_);
        if (titleIcon_ != IconId::None) {
            const int g = dp(18);
            if (const PathRef glyph = iconPaintGeometry(titleIcon_, g, 1.6f)) {
                c.fillPath(glyph, Point(x, (head - g) / 2), en ? t.textPrimary : t.textDisabled);
            }
            x += g + dp(8);
        }
        const int right = tr.x - dp(8);
        if (!title_.empty() && right > x) {
            FontSpec f;
            f.family = t.fontFamily;
            f.pointSize = t.fontNormal;
            f.bold = true;
            c.setFont(f);
            c.drawText(Rect(x, 0, right - x, head), title_, en ? t.textPrimary : t.textDisabled,
                       AlignLeft | AlignVCenter | TextEllipsis);
        }
    }

    if (en && toggleHover_ && !tr.isEmpty()) {
        c.fillRoundRect(tr, 6, togglePressed_ ? t.controlPressed : t.controlHover);
    }
    const int g = dp(18);
    const IconId glyphId = collapsed_ ? railExpandGlyph() : railCollapseGlyph();
    if (!tr.isEmpty()) {
        if (const PathRef glyph = iconPaintGeometry(glyphId, g)) {
            c.fillPath(glyph, Point(tr.x + (tr.w - g) / 2, tr.y + (tr.h - g) / 2),
                       en ? t.textPrimary : t.textDisabled);
        }
    }

    // 下沿细线：与段间分割线同左缘（通长，左起 0），避免标题下线比菜单项线短一截。
    const int lineH = std::max(1, dp(1) / 2);
    const Rect line(0, head - lineH, width(), lineH);
    if (!line.isEmpty()) c.fillRect(line, t.border.withAlpha(140));
}

void AccordionMenu::paint(Canvas& c) {
    const Theme& t = theme();
    paintHeader(c);
    if (collapsed_) {
        // 窄轨：一行一个图标钮，hover / 按下用淡底，和 CommandGroup 的按钮同调。
        // 圆角传逻辑 dp（6），与 focusGlow 的 out.radius = 6 保持同口径。
        const int radius = 6;
        for (int i = 0; i < static_cast<int>(sections_.size()); ++i) {
            const Rect row = railRowRect(i);
            if (row.isEmpty()) continue;
            const Rect btn = railButtonRect(i);
            const Expander* ex = sections_[static_cast<size_t>(i)];
            const bool enabled = ex->isEnabled();
            if (enabled && i == railHover_ && i == railPressedIndex_ && railPressed_) {
                c.fillRoundRect(btn, radius, t.controlPressed);
            } else if (enabled && i == railHover_) {
                c.fillRoundRect(btn, radius, t.controlHover);
            }
            if (enabled && hasFocus() && focusVisible() && i == railCurrent_) {
                c.strokeRoundRect(btn.adjusted(1, 1, -1, -1), radius, t.focusRing, 1.f);
            }
            const int g = sectionIconSize_ > 0 ? dp(sectionIconSize_) : dp(14);
            const Point center(btn.x + btn.w / 2, btn.y + btn.h / 2);
            const Color fg = enabled ? (i == railHover_ ? t.textPrimary : t.textSecondary)
                                     : t.textDisabled;
            if (const IconId ic = ex->headerIcon(); ic != IconId::None) {
                if (const PathRef gl = iconPaintGeometry(ic, g, 1.6f)) {
                    c.fillPath(gl, Point(center.x - g / 2, center.y - g / 2), fg);
                }
            } else {
                // 没给图标的段在窄轨里退化成一个小点，至少还能看出"这里有一段"
                const int dot = std::max(2, dp(3));
                c.fillRoundRect(Rect(center.x - dot / 2, center.y - dot / 2, dot, dot),
                                dot / 2, fg);
            }
        }
        return;
    }

    // 段间通长分割线：贴在每段标题的上沿（PipeUI 的顶级节点分割线就是这个位置，整列宽）。
    // 颜色 = borderColor alpha 0.5（PipeUI 顶级节点分割线口径，比卡片描边轻半档）。
    if (sectionSeparators_ && sections_.size() > 1) {
        const int lineW = std::max(1, dp(1));
        for (size_t i = 1; i < sections_.size(); ++i) {
            const int y = sections_[i]->y();
            const Rect line(0, y, width(), lineW);
            if (!line.isEmpty()) c.fillRect(line, t.border.withAlpha(128));
        }
    }
}

bool AccordionMenu::focusGlow(FocusGlowSpec& out) const {
    if (!isVisible() || !isEnabled()) return false;
    const Color glow = theme().focusRing;
    if (glow.a <= 0) return false;
    Rect target;
    float strength = 0.f;
    if (toggleHover_ || togglePressed_) {
        target = toggleRect();
        strength = std::max(toggleHover01_ * 0.45f, togglePressed_ ? 0.85f : 0.f);
    } else if (collapsed_ && (railHover_ >= 0 || (railPressed_ && railPressedIndex_ >= 0))) {
        const int idx = railPressed_ && railPressedIndex_ >= 0 ? railPressedIndex_ : railHover_;
        if (idx >= 0 && idx < static_cast<int>(sections_.size())) {
            const auto* ex = sections_[static_cast<size_t>(idx)];
            if (ex && ex->isEnabled()) {
                target = railButtonRect(idx);
                strength = std::max(railHover01_ * 0.45f, railPressed_ ? 0.85f : 0.f);
            }
        }
    }
    if (target.isEmpty() || strength <= 0.001f) return false;
    out.rect = target;
    out.radius = 6;
    out.color = glow;
    out.strength = std::min(strength, 0.95f);
    return true;
}

bool AccordionMenu::mousePressEvent(MouseEvent& e) {
    if (e.button() != MouseButton::Left) return false;
    // 标题栏右侧折叠键：宽轨 / 窄轨都在同一个 Rect 里，点它只切换收起状态
    if (titleHeight() > 0 && toggleRect().contains(e.pos())) {
        togglePressed_ = true;
        toggleHover_ = true;
        update();
        e.accept();
        return true;
    }
    if (!collapsed_) return false;
    const int idx = railRowAt(e.pos());
    const auto* selected = section(idx);
    if (!selected || !selected->isEnabled()) return false;
    railCurrent_ = idx;
    railPressed_ = true;
    railPressedIndex_ = idx;
    setFocus();
    setFocusVisible(false);
    update();
    e.accept();
    return true;
}

bool AccordionMenu::mouseReleaseEvent(MouseEvent& e) {
    if (togglePressed_) {
        const bool hit = toggleRect().contains(e.pos());
        togglePressed_ = false;
        update();
        if (hit) {
            const Guard life = guard();
            setCollapsed(!collapsed_);
            if (!life.alive()) return true;
            e.accept();
            return true;
        }
        return false;
    }
    if (!collapsed_ || !railPressed_) return false;
    railPressed_ = false;
    const int idx = railRowAt(e.pos());
    const bool hit = (idx >= 0 && idx == railPressedIndex_);
    railPressedIndex_ = -1;
    update();
    if (!hit || !activateRailSection(idx, false)) return false;
    e.accept();
    return true;
}

int AccordionMenu::nextRailSection(int index, int direction) const {
    for (int i = index + direction; i >= 0 && i < sectionCount(); i += direction) {
        if (sections_[static_cast<size_t>(i)]->isEnabled()) return i;
    }
    return -1;
}

bool AccordionMenu::activateRailSection(int index, bool keyboard) {
    (void)keyboard;
    auto* selected = section(index);
    if (!selected || !selected->isEnabled()) return false;
    railCurrent_ = index;
    // 折叠态点击段图标：用弹出面板展示该段内容，不再自动展开整列手风琴。
    return showRailPopup(index);
}

bool AccordionMenu::showRailPopup(int index) {
    if (!collapsed_ || !isVisible() || !window()) return false;
    Expander* expander = section(index);
    if (!expander) return false;
    const Guard life = guard();
    closeRailPopup();
    if (!life.alive()) return false;

    Layout* sourceLayout = expander->layout();
    if (!sourceLayout) return false;

    std::vector<RailPopupItem> items;
    int contentW = 0;
    int contentH = 0;
    for (int i = 0; i < sourceLayout->itemCount(); ++i) {
        Widget* child = sourceLayout->itemWidget(i);
        if (!child) continue;
        const Size preferred = child->preferredSize();
        contentW = std::max(contentW, preferred.w);
        contentH += preferred.h;
        RailPopupItem item;
        item.widget = child;
        item.guard = child->guard();
        item.stretch = sourceLayout->itemStretch(i);
        items.push_back(std::move(item));
    }

    auto* panel = new RailPopupPanel(sectionTitle(index), sectionFontSize());
    const Size titleOnly = panel->layout()->sizeHint();
    const int gap = panel->dp(8);
    const int marginsH = panel->dp(14) * 2;
    const int count = static_cast<int>(items.size());
    const int panelW = std::max(panel->dp(240), std::max(titleOnly.w, contentW + marginsH));
    const int panelH = titleOnly.h + contentH + (count > 0 ? count * gap : 0);
    panel->setFixedSize(Size(panelW, panelH));

    const Rect winRect = windowRect();
    const Rect row = railRowRect(index);
    const Rect anchor(winRect.x + row.x, winRect.y + row.y, row.w, row.h);
    Popover* pop = Popover::popupAt(this, anchor, panel, Placement::Right);
    if (!pop) return false;

    railPopup_.active = true;
    railPopup_.popover = pop;
    railPopup_.popoverGuard = pop->guard();
    railPopup_.panel = panel;
    railPopup_.panelGuard = panel->guard();
    railPopup_.sectionIndex = index;
    railPopup_.items = items;
    pop->dismissed.connect(guard(), [this, pop]() {
        if (railPopup_.active && railPopup_.popover == pop) restoreRailPopup();
    });

    // 弹出面板已成功上屏后再迁入内容控件，避免建面板失败时误删原控件。
    sourceLayout->clear();
    for (auto& item : items) {
        if (!item.guard.alive() || !item.widget) continue;
        panel->layout()->addWidget(item.widget, item.stretch);
        item.widget->setVisible(true);
    }
    panel->relayout();
    expander->updateGeometry();
    update();
    return true;
}

void AccordionMenu::restoreRailPopup() {
    if (!railPopup_.active) return;
    RailPopupState state = std::move(railPopup_);
    railPopup_ = RailPopupState{};

    if (state.panel && state.panelGuard.alive()) {
        if (Layout* panelLayout = state.panel->layout()) panelLayout->clear();
    }
    Expander* expander = section(state.sectionIndex);
    Layout* targetLayout = expander ? expander->layout() : nullptr;
    if (targetLayout) {
        for (auto& item : state.items) {
            if (!item.guard.alive() || !item.widget) continue;
            targetLayout->addWidget(item.widget, item.stretch);
            item.widget->setVisible(expander->isExpanded());
        }
        expander->relayout();
        expander->updateGeometry();
    }
    update();
}

void AccordionMenu::closeRailPopup() {
    if (!railPopup_.active) return;
    Popover* pop = railPopup_.popover;
    const Guard popGuard = railPopup_.popoverGuard;
    restoreRailPopup();
    if (pop && popGuard.alive()) pop->dismiss();
}

void AccordionMenu::focusInEvent() {
    if (railCurrent_ < 0) railCurrent_ = nextRailSection(-1, 1);
    update();
}

bool AccordionMenu::keyPressEvent(KeyEvent& e) {
    if (!collapsed_) return false;
    int next = -1;
    switch (e.key()) {
    case Key_Up: next = nextRailSection(railCurrent_, -1); break;
    case Key_Down: next = nextRailSection(railCurrent_, 1); break;
    case Key_Home: next = nextRailSection(-1, 1); break;
    case Key_End: next = nextRailSection(sectionCount(), -1); break;
    case Key_Return:
    case Key_Space:
    case Key_Right:
        return activateRailSection(railCurrent_, true);
    default:
        return false;
    }
    if (next >= 0) {
        railCurrent_ = next;
        setFocusVisible(true);
        update();
    }
    e.accept();
    return true;
}

bool AccordionMenu::mouseMoveEvent(MouseEvent& e) {
    // 标题栏折叠键的 hover（PipeUI RailToggle：hover 给圆角 6 的 main3 底）
    const bool overToggle = titleHeight() > 0 && toggleRect().contains(e.pos());
    if (overToggle != toggleHover_) {
        toggleHover_ = overToggle;
        anim::transition(this, toggleHover01_, overToggle ? 1.f : 0.f, std::max(0, theme().motionFastMs),
                         ease::outCubic());
        update();
    }
    if (!collapsed_) {
        setCursor(overToggle ? CursorShape::Hand : CursorShape::Arrow);
        return false;
    }
    const int idx = railRowAt(e.pos());
    if (idx != railHover_) {
        railHover_ = idx;
        if (idx >= 0) {
            anim::stopTransition(this, &railHover01_);
            railHover01_ = 0.f;
            anim::transition(this, railHover01_, 1.f, std::max(0, theme().motionFastMs), ease::outCubic());
        } else {
            anim::transition(this, railHover01_, 0.f, std::max(0, theme().motionFastMs), ease::outCubic());
        }
        update();
    }
    setCursor((idx >= 0 || overToggle) ? CursorShape::Hand : CursorShape::Arrow);
    return false;
}

void AccordionMenu::leaveEvent() {
    bool changed = false;
    if (toggleHover_ || togglePressed_ || toggleHover01_ > 0.001f) {
        toggleHover_ = false;
        togglePressed_ = false;
        anim::transition(this, toggleHover01_, 0.f, std::max(0, theme().motionFastMs), ease::outCubic());
        changed = true;
    }
    if (railHover_ != -1 || railPressed_ || railHover01_ > 0.001f) {
        railHover_ = -1;
        railPressed_ = false;
        railPressedIndex_ = -1;
        anim::transition(this, railHover01_, 0.f, std::max(0, theme().motionFastMs), ease::outCubic());
        changed = true;
    }
    if (changed) update();
    setCursor(CursorShape::Arrow);
}

Size AccordionMenu::sizeHint() const {
    const int gap = dp(sectionSpacing_);
    int wide = dp(200);
    for (const auto* section : sections_) wide = std::max(wide, section->sizeHint().w);
    const int preferred = wide + static_cast<int>(std::lround((railWidth() - wide) * railProgress_));
    if (collapsed_) {
        int h = titleHeight() + listPadPx() * 2;
        for (size_t i = 0; i < sections_.size(); ++i) {
            h += sections_[i]->headerHeightPx();
            if (i + 1 < sections_.size()) h += gap;
        }
        return Size(preferred, h);
    }
    int h = titleHeight() + listPadPx() * 2;
    for (size_t i = 0; i < sections_.size(); ++i) {
        const Size s = sections_[i]->sizeHint();
        h += s.h;
        if (i + 1 < sections_.size()) h += gap;
    }
    return Size(preferred, h);
}

Size AccordionMenu::minimumSizeHint() const {
    const int gap = dp(sectionSpacing_);
    if (collapsed_) return sizeHint();
    int w = 0;
    int h = titleHeight() + listPadPx() * 2;
    for (size_t i = 0; i < sections_.size(); ++i) {
        const Size s = sections_[i]->minimumSizeHint();
        w = std::max(w, s.w);
        h += s.h;
        if (i + 1 < sections_.size()) h += gap;
    }
    return Size(std::min(std::max(w, dp(160)), sizeHint().w), h);
}

void AccordionMenu::resizeEvent(const Size& oldSize) {
    Widget::resizeEvent(oldSize);
    reflow();
}

void AccordionMenu::reflow() {
    // 段各自按 sizeHint 摆，剩余空间留白：段不该被拉高（内容区忽大忽小比留白更糟）。
    // 窄轨里段全都隐藏，位置由 railRowRect() 现算，不需要排版。
    const int head = titleHeight() + listPadPx();
    if (collapsed_) {
        update();
        return;
    }
    int y = head;
    const int w = width();
    const int gap = dp(sectionSpacing_);
    for (size_t i = 0; i < sections_.size(); ++i) {
        Expander* ex = sections_[i];
        const int h = ex->sizeHint().h;
        ex->setGeometry(Rect(0, y, w, h));
        y += h + gap;
    }
    update();
}

} // namespace nui


