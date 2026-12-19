// NakedUI - 标题栏里的按钮（图标 + 可选文字）
//
// 平时透明、悬停落一层浅底 —— 就是系统标题栏 / Office 标题栏里那种按钮。
// 不继承 Button（那边是正文控件：有边框、有整块底色、有最小高度），
// 也不用 Toolbar 承载（工具条天生带溢出菜单，语义错位且宿主得多写五行配置）。
//
// 典型用法：
//     auto* b = titleBar->addTextButton(IconId::Info, "关于", "关于本程序");
//     b->clicked.connect([]{ ... });
//
// 尺寸：全部按逻辑像素（dp）收，默认 26dp 高 / 18dp 图标 / 左右 8dp —— 与 Ribbon
// 的快速访问栏同一档，标题栏里几件东西才对得齐（要改就 setHeight/setIconSize）。
#pragma once

#include "nakedui/core/widget.h"
#include "nakedui/graphics/icon.h"

#include <string>

namespace nui {

class TitleBarButton : public Widget {
public:
    explicit TitleBarButton(IconId icon = IconId::None, std::string text = std::string(),
                            std::string tip = std::string(), Widget* parent = nullptr);

    void setIcon(IconId id);
    IconId icon() const { return icon_; }
    void setText(std::string text);
    const std::string& text() const { return text_; }
    // 只要图标（方按钮）：文字留着但不画，宽度随之收窄
    void setTextVisible(bool on);
    bool isTextVisible() const { return textVisible_; }

    // 以下都是**逻辑像素**（dp），内部乘 DPI
    void setIconSize(int dp);   // 默认 18
    void setHeight(int dp);     // 默认 26
    void setPadX(int dp);       // 默认 8

    int iconExtent() const;     // 图标边长（设备像素），宿主对齐全用这个
    Size sizeHint() const override;
    Size minimumSizeHint() const override;

    void paint(Canvas& c) override;
    bool mousePressEvent(MouseEvent& e) override;
    bool mouseMoveEvent(MouseEvent& e) override;
    bool mouseReleaseEvent(MouseEvent& e) override;
    void enterEvent() override;
    void leaveEvent() override;
    bool focusGlow(FocusGlowSpec& out) const override;
    int shadowExtent() const override { return dp(10); }

    Signal<> clicked;   // 点完才发（与 QAbstractButton::clicked 一致）

private:
    IconId icon_ = IconId::None;
    std::string text_;
    bool textVisible_ = true;
    int iconDp_ = 18;
    int heightDp_ = 26;
    int padXDp_ = 8;
    int gapDp_ = 6;
    bool hover_ = false;
    bool pressed_ = false;
    float hover01_ = 0.f;
    float press01_ = 0.f;
};

} // namespace nui