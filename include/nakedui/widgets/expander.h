// NakedUI - 折叠段落（Expander）与手风琴（AccordionMenu）
//
// Expander 就是"能收起的 GroupBox"：标题带右侧多一个折叠箭头，点标题带 / 空格 / 回车切换，
// 收起时只剩标题带（Card 外观下整张卡都是标题带，标题垂直居中），内容整棵子树隐藏。
// 外观直接复用 GroupBox 的 Frame / Card 两套 token，不另开一套折叠头样式。
//
// AccordionMenu 是一列 Expander 段：默认一次只展开一段（点另一段会自动收起前一段），
// 关掉 autoCollapse 后可以多段同时展开，expandedSection() 返回最后展开的那段。
// 段的高度各自按 sizeHint 摆，剩余空间留白 —— 不做"段被拉高"的均分。
#pragma once

#include "nakedui/icon.h"
#include "nakedui/widgets/groupbox.h"

#include <string>
#include <vector>

namespace nui {

class Expander : public GroupBox {
public:
    explicit Expander(Widget* parent = nullptr);
    Expander(std::string title, Widget* parent = nullptr);

    bool isExpanded() const { return expanded_; }
    void setExpanded(bool on);
    void toggleExpanded() { setExpanded(!expanded_); }

    // 标题右侧的折叠箭头（默认显示）。关掉后只能靠代码 / 键盘切换。
    bool isChevronVisible() const { return chevronVisible_; }
    void setChevronVisible(bool on);

    // 标题左侧的段图标（PipeUI AccordionMenu 的 setSectionIcon）。None = 只显示文字。
    IconId headerIcon() const { return headerIcon_; }
    void setHeaderIcon(IconId icon);
    // 图标边长（逻辑像素），默认 14；传 0 等于不显示图标。
    int headerIconSize() const { return headerIconSize_; }
    void setHeaderIconSize(int dpSize);

    // 标题带（可点区域）的高度（设备像素），供宿主对齐。
    int headerHeightPx() const;

    Size sizeHint() const override;
    Size minimumSizeHint() const override;

    void setGeometry(const Rect& r) override;
    void paint(Canvas& c) override;

    bool mousePressEvent(MouseEvent& e) override;
    bool mouseReleaseEvent(MouseEvent& e) override;
    bool mouseMoveEvent(MouseEvent& e) override;
    void leaveEvent() override;
    bool keyPressEvent(KeyEvent& e) override;
    bool acceptsFocus() const override { return true; }
    void focusInEvent() override;
    void focusOutEvent() override;

    // 展开 / 收起完成（收起时内容已隐藏、尺寸提示已变）
    Signal<bool> expandedChanged;

protected:
    // 收起时整张卡都是标题带
    int paintBandHeightPx() const override;
    int titleTrailingRoomPx() const override;
    int titleLeadingRoomPx() const override;
    float headerHighlight01() const override;
    int headerHighlightHeightPx() const override;

private:
    bool hitHeader(const Point& p) const;
    void applyContentVisibility();
    int collapsedHeightPx() const;
    int iconGlyphPx() const;
    Rect iconRect() const;

    bool expanded_ = true;
    bool chevronVisible_ = true;
    bool pressed_ = false;
    bool hovered_ = false;
    IconId headerIcon_ = IconId::None;
    int headerIconSize_ = 14;
};

class AccordionMenu : public Widget {
public:
    explicit AccordionMenu(Widget* parent = nullptr);

    // 追加一段，返回索引。第一段默认展开，其余默认收起。
    int addSection(std::string title);
    void clearSections();

    int sectionCount() const { return static_cast<int>(sections_.size()); }
    Expander* section(int index) const;
    std::string sectionTitle(int index) const;
    void setSectionTitle(int index, std::string title);

    // 段标题左侧图标（PipeUI AccordionMenu::setSectionIcon）。None 表示只显示文字。
    IconId sectionIcon(int index) const;
    void setSectionIcon(int index, IconId icon);
    // 段图标边长（逻辑像素）；0 = 隐藏全部段图标。默认 14。
    int sectionIconSize() const { return sectionIconSize_; }
    void setSectionIconSize(int dpSize);

    // 段外观：默认 Card（一列卡片）；塞进表单里时常用 Frame。
    GroupBoxLook sectionLook() const { return sectionLook_; }
    void setSectionLook(GroupBoxLook look);

    // -1 = 全部收起；多段同开时返回最后展开的那段。
    int expandedSection() const { return expandedSection_; }
    void setExpandedSection(int index);

    // 真手风琴（默认 true）：展开一段就收起其他段。
    bool isAutoCollapseSections() const { return autoCollapse_; }
    void setAutoCollapseSections(bool on);

    int sectionSpacing() const { return sectionSpacing_; }
    void setSectionSpacing(int dp);

    Size sizeHint() const override;
    Size minimumSizeHint() const override;

    void resizeEvent(const Size& oldSize) override;

    // 展开段变化时发一次；-1 表示全收
    Signal<int> expandedSectionChanged;

private:
    int indexOf(const Expander* who) const;
    void onSectionToggled(Expander* who, bool on);
    void reflow();

    std::vector<Expander*> sections_;
    int expandedSection_ = -1;
    bool autoCollapse_ = true;
    bool syncing_ = false;
    int sectionSpacing_ = 8;
    int sectionIconSize_ = 14;
    GroupBoxLook sectionLook_ = GroupBoxLook::Card;
};

} // namespace nui
