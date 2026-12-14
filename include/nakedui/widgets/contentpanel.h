// NakedUI - 清单底板（ContentPanel）
//
// 树 / 列表 / 表格这类"一格格内容"的统一底板：一块圆角底 + 一圈描边，
// 并用同一条圆角路径裁子控件 —— 不清裁的话，子控件的直角会从底板圆角里探出来。
//
// 与 GroupBox 的分工：GroupBox 是"有标题的内容容器"，ContentPanel 没有标题，
// 只是把清单控件装进一个圆角井里；内容边距写进 layout()->margins()，
// 子控件照常 addContentWidget 加。
#pragma once

#include "nakedui/core/layout.h"
#include "nakedui/theme/style.h"
#include "nakedui/core/widget.h"

namespace nui {

class ContentPanel : public Widget {
public:
    explicit ContentPanel(Widget* parent = nullptr);

    // 内容区布局：把清单控件加到这里（也可以直接 addContentWidget）
    Layout* contentLayout() const { return layout(); }
    void addContentWidget(Widget* w, int stretch = 1);

    // 内容区留白（默认 4dp）：留白让底板圆角不被子控件的直角盖住
    int contentPadding() const;
    void setContentPadding(int dp);   // -1 = 跟随样式

    // 当前圆角（设备像素），供需要与底板对齐的子控件取用
    int contentRadius() const;
    void setContentRadius(int dp);    // -1 = 跟随样式

    // ---- 样式 ----
    void setStyle(const ContentPanelStyle& s);
    void clearStyle();
    bool hasExplicitStyle() const { return hasStyle_; }
    const ContentPanelStyle& style() const;
    void notifyStyleChanged() override;

    Size sizeHint() const override;
    Size minimumSizeHint() const override;

    void paint(Canvas& c) override;

private:
    void ensureStyle() const;
    int effectivePadding() const;
    int effectiveRadius() const;
    void applyShape();   // 边距 + 裁剪半径，二者都只跟样式有关

    mutable ContentPanelStyle style_;
    mutable bool styleDirty_ = true;
    bool hasStyle_ = false;
    int padding_ = -1;
    int radius_ = -1;
};

} // namespace nui
