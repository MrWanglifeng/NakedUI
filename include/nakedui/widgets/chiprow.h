// NakedUI - 一行"标签 + 控件"的小组合（标题栏的自动保存、状态栏的页码、组里的编号…）
//
// 为什么要有它：这种版式 Qt 那边一行 QHBoxLayout(8,0,4,0) + spacing 6 就够了，
// 这里以前得宿主自己 new Widget + new Layout + 摆 Label + 摆控件 + setFixedSize，
// 每个语义相同的格子重写一遍（AutoSaveChip 就是这么长出来的）。
//
// 口径：
//   · 高度 = 孩子的最大 sizeHint().h（不写死；宿主想压就 setFixedHeight）
//   · 宽度 = 左内边距 + 标签 + 间距 + 控件 + 右内边距
//   · 标签在左、控件在右；addWidget 可多次（横排）
//   · 不引入 Layout：一行就几个孩子，手动摆放比走布局更快也更好预测
#pragma once

#include "nakedui/core/widget.h"

#include <string>
#include <vector>

namespace nui {

class Label;

class ChipRow : public Widget {
public:
    explicit ChipRow(int padLeftDp = 8, int gapDp = 6, int padRightDp = 4,
                     Widget* parent = nullptr);

    // 标签：muted = 用次要色（标题栏里的"自动保存"就是这种）
    Label* addLabel(const std::string& text, bool muted = true);
    // 任意控件（Switch / SpinBox / ComboBox / 小按钮）
    void addWidget(Widget* w);

    void setGap(int dp);
    void setPadLeft(int dp);
    void setPadRight(int dp);

    Size sizeHint() const override;
    Size minimumSizeHint() const override;

    void resizeEvent(const Size& oldSize) override;

private:
    void layoutChildren();

    int padLeftDp_ = 8;
    int gapDp_ = 6;
    int padRightDp_ = 4;
    Label* label_ = nullptr;
    std::vector<Widget*> extras_;
};

} // namespace nui