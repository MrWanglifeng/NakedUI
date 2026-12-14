#include "nakedui/widgets/expander.h"

#include "nakedui/icon.h"
#include "nakedui/layout.h"
#include "nakedui/visual.h"

#include <algorithm>
#include <utility>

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
    int x = r.x + dp(s.titlePadX);
    if (isAccentVisible()) x += dp(s.accentWidth) + dp(s.accentGap);
    return Rect(x, r.y + (bandH - g) / 2, g, g);
}

int Expander::titleLeadingRoomPx() const {
    const int g = iconGlyphPx();
    return g > 0 ? g + dp(8) : 0;
}

float Expander::headerHighlight01() const {
    if (!isEnabled()) return 0.f;
    if (pressed_) return 1.f;
    return hovered_ ? 0.55f : 0.f;
}

int Expander::headerHighlightHeightPx() const { return headerHeightPx(); }

int Expander::headerHeightPx() const {
    if (look() == GroupBoxLook::Card) return bandHeightPx();
    return dp(style().contentPad) + titleRowHeight();
}

int Expander::paintBandHeightPx() const {
    // 收起时整张卡都是标题带：卡片底板、标题带底色、标题文字都按整高走，标题垂直居中。
    return expanded_ ? bandHeightPx() : std::max(bandHeightPx(), rect().h);
}

int Expander::titleTrailingRoomPx() const {
    // 箭头（12dp）+ 与标题之间的一格
    return chevronVisible_ ? dp(12) + dp(8) : 0;
}

int Expander::collapsedHeightPx() const {
    if (look() == GroupBoxLook::Card) return bandHeightPx();
    return dp(style().contentPad) * 2 + titleRowHeight();
}

void Expander::setGeometry(const Rect& r) {
    // 收起后这张卡就是一条标题带：不允许被父布局拉高——否则底板跟着变高，
    // 强调条也会一路贯穿下去（看起来就是"竖条太高、卡片折叠了还是很厚"）。
    if (!expanded_) {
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
    if (!expanded_) s.h = collapsedHeightPx();
    return s;
}

Size Expander::minimumSizeHint() const {
    Size s = GroupBox::minimumSizeHint();
    if (!expanded_) s.h = collapsedHeightPx();
    return s;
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
        update();
    }
    setCursor(inHeader ? CursorShape::Hand : CursorShape::Arrow);
    return false;  // 只换光标，不吞事件（拖动选择要还能往外冒）
}

void Expander::leaveEvent() {
    pressed_ = false;
    if (hovered_) {
        hovered_ = false;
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

void Expander::applyContentVisibility() {
    Layout* l = layout();
    if (!l) return;
    for (int i = 0; i < l->itemCount(); ++i) {
        if (Widget* w = l->itemWidget(i)) w->setVisible(expanded_);
    }
}

void Expander::paint(Canvas& c) {
    GroupBox::paint(c);

    const Theme& t = theme();
    const GroupBoxStyle& s = style();
    const Rect r = rect();
    const int bandH = std::min(paintBandHeightPx(), r.h);

    // 段图标：贴在标题文字左侧，颜色跟标题一致（PipeUI 的段图标也是跟着行文字走）
    if (const int g = iconGlyphPx()) {
        const Rect ir = iconRect();
        if (!ir.isEmpty() && bandH > 0) {
            const PathRef glyph = iconGeometry(headerIcon_, g, 1.6f);
            if (glyph) c.fillPath(glyph, Point(ir.x, ir.y), isEnabled() ? s.title : t.textDisabled);
        }
    }

    // 折叠箭头：贴标题带右侧，展开朝上、收起朝下
    if (chevronVisible_ && bandH > 0) {
        const int px = dp(12);
        const int x = r.right() - dp(s.titlePadX) - px;
        const int y = r.y + (bandH - px) / 2;
        const PathRef g = iconGeometry(expanded_ ? IconId::ChevronUp : IconId::ChevronDown, px, 1.8f);
        if (g) c.fillPath(g, Point(x, y), isEnabled() ? s.title : t.textDisabled);
    }

    // 键盘焦点：标题带下沿一条 2dp 强调线。画整卡外圈在展开态太大、也太像"选中"。
    if (hasFocus() && focusVisible()) {
        const int x0 = r.x + dp(s.titlePadX);
        const int x1 = r.right() - dp(s.titlePadX);
        const int h = std::max(1, dp(2));
        const Rect line(x0, r.y + bandH - h, std::max(0, x1 - x0), h);
        if (!line.isEmpty()) c.fillRect(line, t.focusRing);
    }
}

// ------------------------------------------------------------------ AccordionMenu

AccordionMenu::AccordionMenu(Widget* parent) : Widget(parent) { setCursor(CursorShape::Arrow); }

int AccordionMenu::addSection(std::string title) {
    auto* ex = new Expander(std::move(title), this);
    ex->setLook(sectionLook_);
    ex->setHeaderIconSize(sectionIconSize_);
    const int idx = static_cast<int>(sections_.size());
    sections_.push_back(ex);

    // 首段默认展开；其余先收起（构造函数的默认是展开，这里显式收掉，避免一进来全开）
    if (idx == 0) {
        expandedSection_ = 0;
    } else {
        ex->setExpanded(false);
    }

    ex->expandedChanged.connect([this, ex](bool on) { onSectionToggled(ex, on); });
    reflow();
    updateGeometry();
    return idx;
}

void AccordionMenu::clearSections() {
    sections_.clear();
    expandedSection_ = -1;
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

void AccordionMenu::setSectionLook(GroupBoxLook look) {
    if (look == sectionLook_) return;
    sectionLook_ = look;
    for (Expander* ex : sections_) ex->setLook(look);
    reflow();
    updateGeometry();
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

Size AccordionMenu::sizeHint() const {
    int w = 0;
    int h = 0;
    const int gap = dp(sectionSpacing_);
    for (size_t i = 0; i < sections_.size(); ++i) {
        const Size s = sections_[i]->sizeHint();
        w = std::max(w, s.w);
        h += s.h;
        if (i + 1 < sections_.size()) h += gap;
    }
    return Size(std::max(w, dp(200)), h);
}

Size AccordionMenu::minimumSizeHint() const {
    int w = 0;
    int h = 0;
    const int gap = dp(sectionSpacing_);
    for (size_t i = 0; i < sections_.size(); ++i) {
        const Size s = sections_[i]->minimumSizeHint();
        w = std::max(w, s.w);
        h += s.h;
        if (i + 1 < sections_.size()) h += gap;
    }
    return Size(std::max(w, dp(160)), h);
}

void AccordionMenu::resizeEvent(const Size& oldSize) {
    Widget::resizeEvent(oldSize);
    reflow();
}

void AccordionMenu::reflow() {
    // 段各自按 sizeHint 摆，剩余空间留白：段不该被拉高（内容区忽大忽小比留白更糟）。
    int y = 0;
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

