// NakedUI - 命令按钮（CommandButton）
//
// 与 Button 的分工：
//   Button         —— 通用按钮，靠 ButtonStyle 的单档外观（对话框、表单、工具条）。
//   CommandButton  —— **命令单元**，专给 CommandGroup / Sidebar / Toolbar 用：
//                     三档几何（Large 竖排 / Medium 横排 / Small 小横排）、
//                     选中态（互斥组当前项）、可只画图标、可单独换皮。
//
// 为什么是控件而不是"画出来的一排假按钮"：
//   - 每枚按钮有自己的 hover 过渡、焦点、键盘激活，组不必代管任何动画状态；
//   - 能单独 setStyle()（L4 单项覆盖），假按钮做不到；
//   - 能被无障碍/命中测试当成真实元素，组的代码只剩"排列 + 互斥"。
//
// 尺寸从哪来：三档几何在 CommandButtonStyle 的 large/medium/small 里。组按可用空间
// 选档，再把这档的度量灌下来（setMetrics，设备像素，与 RibbonMetrics 同口径）。
// 宽度是**自由宽度**：max(图标, 文字) + 两侧内边距，下限是 minWidth —— 不把按钮
// 钉死成固定宽，字长的命令自然更宽（PipeUI 的 Large 按钮同一个行为）。
#pragma once

#include "nakedui/graphics/icon.h"
#include "nakedui/theme/style.h"
#include "nakedui/core/widget.h"

#include <string>

namespace nui {

class CommandButton : public Widget {
public:
    explicit CommandButton(std::string text = std::string(), IconId icon = IconId::None,
                           Widget* parent = nullptr);

    // ---- 内容 ----
    void setText(std::string text);
    const std::string& text() const { return text_; }
    void setIcon(IconId icon);
    IconId icon() const { return icon_; }
    // 是否画文字（Sidebar 的窄轨、Small 档挤不下时置 false，文字改走 tooltip）
    void setShowText(bool on);
    bool showText() const { return showText_; }

    // 图标 + 文字这一整块在按钮内的水平对齐：
    //   Center（默认）—— 整体居中，保持功能区/侧栏原有观感；
    //   Left          —— 从左侧内边距起排，竖向命令列表（过滤项、菜单项）常用。
    // 图标在文字上方的 Large 档始终居中，不受此项影响。
    enum class ContentAlign { Center, Left };
    void setContentAlign(ContentAlign a) {
        if (contentAlign_ == a) return;
        contentAlign_ = a;
        update();
    }
    ContentAlign contentAlign() const { return contentAlign_; }

    // ---- 档位 ----
    void setSize(CommandButtonSize sz);
    CommandButtonSize size() const { return size_; }

    // ---- 选中（互斥由 CommandGroup 管，这里只负责显示）----
    void setChecked(bool on);
    bool isChecked() const { return checked_; }

    // ---- 度量注入（设备像素）----
    // 组每次重排灌一次：密度 / 主题 / DPI 变了，按钮几何跟着变。
    void setMetrics(const CommandButtonMetrics& m);
    void clearMetrics();
    bool hasMetrics() const { return hasMetrics_; }
    // 生效度量：注入了用注入的，否则取样式里对应档
    const CommandButtonMetrics& metrics() const;

    // 组灌进来的圆角（**逻辑 dp**，与 CommandButtonStyle::radius 同一口径，不再做 dp 换算）。
    // 为什么需要它：命令组的"选中底片"是组统一画的一块药丸，圆角取组的 itemStyle().radius；
    // 按钮自己的 hover / 按下 / 焦点光晕底取自己解析出来的 radius。宿主一旦
    // setItemCornerRadius()（Sidebar 就是 6），药丸是 6、按钮 hover 还是主题的 5 ——
    // 光标划过时能直接看出"hover 的角比选中底小一档"。
    // 与 setMetrics() 一样由组在每次重排时灌一次，且只在本按钮没有显式 setStyle() 时生效
    // （显式样式优先，L4 覆盖不被组改写）。
    void setCornerRadius(int dpRadius);
    int cornerRadius() const;   // 生效圆角（逻辑 dp）

    // ---- 样式 ----
    void setStyle(const CommandButtonStyle& s);
    void clearStyle();
    bool hasExplicitStyle() const { return hasStyle_; }
    const CommandButtonStyle& style() const;

    void notifyStyleChanged() override;

    // 是否自己占一个 Tab 停留点。默认 true（独立使用时就是一个普通可聚焦按钮）。
    // 挂在 CommandGroup 里时由组置 false：整组只算**一个** Tab 停留点，
    // 组内用方向键移动 —— 否则 Tab 会把组里七枚按钮一个个走一遍，
    // 键盘用户在功能区长带上要按十几次 Tab 才能过一条命令带。
    // 由 CommandGroup 置位：选中底片改由组统一绘制（才能做滑动动画），按钮只画内容
    void setGroupPill(bool on) { pillSuppressed_ = on; }

    void setFocusable(bool on);
    bool isFocusable() const { return focusable_; }
    bool acceptsFocus() const override { return focusable_; }
    int shadowExtent() const override { return dp(10); }
    bool focusGlow(FocusGlowSpec& out) const override;

    Size sizeHint() const override;
    Size minimumSizeHint() const override;
    // 按一份**候选**度量测尺寸，不改自身状态。
    // 命令组选档时要用它把三档各试一遍（Large / Medium / Small），
    // 而不能为了试算去改按钮的 size —— 那会触发一轮假的几何通知。
    Size sizeForMetrics(const CommandButtonMetrics& m) const;
    void paint(Canvas& c) override;

    bool mousePressEvent(MouseEvent& e) override;
    bool mouseReleaseEvent(MouseEvent& e) override;
    bool mouseMoveEvent(MouseEvent& e) override;
    bool keyPressEvent(KeyEvent& e) override;
    void enterEvent() override;
    void leaveEvent() override;
    void focusInEvent() override { update(); }
    void focusOutEvent() override { update(); }

    Signal<> clicked;    // 鼠标点中
    Signal<> activated;  // 键盘激活（空格 / 回车）

    // 文字框（控件坐标）。快捷键徽标要落在文字上方，调用方不该自己去重算
    // "图标在上还是左、gap 多大、行高多少"这套几何 —— 那套口径只属于本控件。
    // 无文字时返回空矩形。
    Rect labelRect() const;

private:
    void animateHoverTo(float target);
    void animatePressTo(float target);
    void ensureStyle() const;
    void applyMetricsOverride() const;
    void applyRadiusOverride() const;
    int textWidthPx() const;
    int lineHeightPx() const;

    std::string text_;
    IconId icon_ = IconId::None;
    CommandButtonSize size_ = CommandButtonSize::Medium;
    bool showText_ = true;
    bool focusable_ = true;
    bool checked_ = false;
    bool pillSuppressed_ = false;
    bool hovered_ = false;
    bool pressed_ = false;
    ContentAlign contentAlign_ = ContentAlign::Center;

    bool hasMetrics_ = false;
    CommandButtonMetrics metrics_;
    int radiusOverride_ = -1;   // 组灌进来的圆角（逻辑 dp），-1 = 用样式解析值

    mutable CommandButtonStyle style_;
    mutable bool styleDirty_ = true;
    bool hasStyle_ = false;

    // hover / 按下过渡系数：由 anim::tween 每帧推进，paint 只做一次取色
    float hover01_ = 0.f;
    float press01_ = 0.f;
};

}   // namespace nui
