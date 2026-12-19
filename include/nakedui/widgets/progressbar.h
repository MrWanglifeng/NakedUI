// NakedUI - 进度条
//
// 与 Slider 的分工：Slider 是**输入**（有旋钮、可拖、要焦点），ProgressBar 是**输出**
// （无旋钮、不吃鼠标、不参与焦点链）。所以两者不共用基类，只共用"一条轨道"的看法。
//
// 三种形态：
//   - 确定态：填充段宽度 = 轨道宽 × progress()
//   - 不确定态：滚动斜条纹，进度值被忽略（后台在跑、但不知道何时结束）
//   - 带文字：文字排在条的右侧，条自己让出宽度（不叠在条上——细条上的字必然看不清）
//
// 取值与 Qt 一致：value() 落在 [minimum, maximum]，range 为 0..0 时按 0 处理，不除零。
#pragma once

#include "nakedui/theme/style.h"
#include "nakedui/core/widget.h"

#include <string>

namespace nui {

class ProgressBar : public Widget {
public:
    explicit ProgressBar(Widget* parent = nullptr);

    void setRange(int minimum, int maximum);
    int minimum() const { return min_; }
    int maximum() const { return max_; }

    // 程序设置不发 valueChanged（回填进度不该触发业务回调），与 CheckBox::setChecked 同一条规矩
    void setValue(int value);
    int value() const { return value_; }
    float progress() const;  // 0..1

    // 不确定态：连续动画，进度值被忽略。退出时自动停掉动画帧
    void setIndeterminate(bool on);
    bool isIndeterminate() const { return indeterminate_; }

    void setTextVisible(bool on);
    bool isTextVisible() const { return textVisible_; }
    // 显式文案覆盖（默认是 "NN%"）；设空串回到百分比
    void setText(const std::string& text);
    const std::string& text() const { return textOverride_; }
    void setFontSize(int pointSize);

    // ---- 样式 ----
    void setStyle(const ProgressStyle& s);
    void clearStyle();
    bool hasExplicitStyle() const { return hasStyle_; }
    const ProgressStyle& style() const;
    void notifyStyleChanged() override;

    // 输出型控件不进焦点链
    bool acceptsFocus() const override { return false; }

    Size sizeHint() const override;
    Size minimumSizeHint() const override;
    void paint(Canvas& c) override;
    bool animate(double dtMs) override;

    // 没有 valueChanged：进度条是**输出**控件，值只由调用方推，没有任何路径是它自己改的。
    // 加一个永远不发的信号只会让人以为"拖一下会通知"。

    // ---- 几何（本地坐标；测试与外部命中都用它，不另开一套口子）----
    Rect barRect() const;      // 轨道矩形（带文字时已让出右侧文字区）
    Rect textRect() const;     // 文字区；不显示文字时为空
    std::string displayText() const;  // 实际显示的文案（覆盖串或 "NN%"）

private:
    void ensureStyle() const;

    int min_ = 0;
    int max_ = 100;
    int value_ = 0;
    bool indeterminate_ = false;
    bool textVisible_ = false;
    int fontSize_ = 0;
    std::string textOverride_;
    float phase_ = 0.f;      // 不确定态条纹相位 0..1
    float shown01_ = 0.f;    // 确定态进度条填充的动画显示值（ProgressStyle.value）

    mutable ProgressStyle style_;
    mutable bool styleDirty_ = true;
    bool hasStyle_ = false;
};

}  // namespace nui