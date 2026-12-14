// NakedUI - 容器面板（背景 + 圆角 + 可选边框）
#pragma once

#include "nakedui/theme/style.h"
#include "nakedui/core/widget.h"

namespace nui {

class Panel : public Widget {
public:
    explicit Panel(Widget* parent = nullptr);

    // 传透明色表示不绘制背景（不调用则完全跟随主题的 PanelStyle）
    void setBackground(const Color& c);
    void setBorderColor(const Color& c);
    void setRadius(int radius);
    void setAccentBar(bool on);
    void setAccentColor(const Color& c);

    // 显式样式覆盖（优先级高于主题解析）
    void setStyle(const PanelStyle& s);
    const PanelStyle& style() const;
    void notifyStyleChanged() override;

    void paint(Canvas& c) override;

private:
    Color background_ = Color(0, 0, 0, 0);
    Color border_ = Color(0, 0, 0, 0);
    Color accent_ = Color(0, 0, 0, 0);
    int radius_ = -1;  // -1 表示跟随主题
    bool accentBar_ = false;
    // setXxx 是否被显式调用过。不能用 "alpha > 0" 当判据：
    // 那会让 setBackground(全透明) 被当成"没设置"，回退到主题的 Panel 背景 + 圆角 ——
    // 于是本该透明的容器画出一块带圆角的底色，看起来像"标题栏下方多了一圈圆角"。
    bool bgSet_ = false;
    bool borderSet_ = false;
    bool radiusSet_ = false;

    mutable PanelStyle style_;
    mutable bool styleDirty_ = true;
    bool hasStyle_ = false;
};

} // namespace nui