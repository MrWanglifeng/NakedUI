#pragma once

#include "nakedui/core/widget.h"

namespace nui {

class AccordionMenu;

// 独立手风琴窗体：左侧手风琴面板 + 右侧内容面板两栏容器。
//
// 外轮廓取窗口主题圆角并裁剪整棵子树：手风琴贴在窗体最外侧的上下两个角随窗口圆角，
// 面向内容面板的一侧与内容面板之间保持直角、无缝拼接；内容面板外侧两角同样随窗口圆角。
// 手风琴收成图标窄轨时，窗体会自动收窄手风琴栏，内容面板随之扩展。
class AccordionWindow : public Widget {
public:
    explicit AccordionWindow(Widget* parent = nullptr);

    void setAccordion(AccordionMenu* menu);
    AccordionMenu* accordion() const { return accordion_; }

    // 手风琴展开时的逻辑宽度（dp）；收成窄轨时自动使用 AccordionMenu::railWidth()。
    void setAccordionWidth(int dpWidth);
    int accordionWidth() const { return accordionWidthDp_; }

    void setContent(Widget* content);
    Widget* content() const { return content_; }

    // 窗口圆角（逻辑 dp）。传 < 0 恢复跟随主题窗口圆角（theme().radiusLarge）。
    void setCornerRadius(int dpRadius);
    int cornerRadius() const;

    // 手风琴侧栏额外透明：开启后仅侧栏不再铺自己的主题底色，原生 Acrylic 窗口下直接露出
    // 背后的模糊材质；右侧内容面板仍沿用 Acrylic 半透明着色（标题栏/状态栏/工作区
    // 叠在其上），不会再比默认模式更不透明。两侧内容控件表面都按窗口 Acrylic 透明度派生。
    // 非 Acrylic 窗口（没有可透出的原生材质）下仍退回主题底色，避免露出未定义背景。
    void setAccordionTransparent(bool on);
    bool isAccordionTransparent() const { return accordionTransparent_; }

    Rect accordionRect() const;
    Rect contentRect() const;

    Size sizeHint() const override;
    Size minimumSizeHint() const override;
    void setGeometry(const Rect& r) override;
    bool animate(double dtMs) override;
    void notifyStyleChanged() override;
    void paint(Canvas& c) override;

protected:
    void resizeEvent(const Size& oldSize) override;

private:
    void layoutChildren();

    AccordionMenu* accordion_ = nullptr;
    Widget* content_ = nullptr;
    int accordionWidthDp_ = 286;
    int cornerRadiusDp_ = -1;
    bool accordionTransparent_ = false;
};

} // namespace nui