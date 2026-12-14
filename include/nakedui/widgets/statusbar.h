// NakedUI - 状态条（StatusBar）
//
// 窗口底部一条薄底板：左边一个"临时消息"槽，右侧一串常驻槽位（缩放、坐标、行列号…）。
//
// 三条取舍：
//   1. **槽位是真控件** —— 加进来的是 Label / Button / 任何 Widget，不是"按矩形画的文字"，
//      所以槽位自己要响应点击、要 tooltip、要换主题，都能照常工作。
//   2. **消息盖住左侧常驻槽** —— 与 Qt 同一套语义：showMessage() 期间左侧常驻控件临时隐藏，
//      clearMessage() 后原样回来；右侧常驻槽永远可见。
//   3. **手动摆放，不用 Layout** —— 右侧从右往左按 sizeHint 摆、左侧从左往右摆，
//      中间剩下的全是消息区。用水平 Layout 的话，没有 stretch 的槽位在宽窗口里会被拉开。
#pragma once

#include "nakedui/theme/style.h"
#include "nakedui/core/widget.h"

#include <string>
#include <vector>

namespace nui {

class StatusBar : public Widget {
public:
    explicit StatusBar(Widget* parent = nullptr);

    // 左侧常驻槽：从左往右排，消息非空时整组隐藏
    void addWidget(Widget* w, int stretch = 0);
    // 右侧常驻槽：从右往左排，永远可见
    void addPermanentWidget(Widget* w, int stretch = 0);
    void removeWidget(Widget* w);   // 只摘不删（所有权仍归本控件）

    void showMessage(std::string text);
    void clearMessage();
    const std::string& message() const { return message_; }

    int leftSlotCount() const { return static_cast<int>(left_.size()); }
    int rightSlotCount() const { return static_cast<int>(right_.size()); }
    Widget* leftSlot(int index) const;
    Widget* rightSlot(int index) const;

    // 消息区（本地坐标）：右侧槽位左边的整块空白
    Rect messageRect() const;
    int rightAreaX() const { return rightStart_; }

    // 右下角缩放柄（那三条斜点）。只是"指示" + 顺手把光标换成 \ 箭头：
    // 真正拖窗口大小还是靠窗口自己报的 HTBOTTOMRIGHT，这里不接受拖动。
    void setSizeGripEnabled(bool on);
    bool isSizeGripEnabled() const { return sizeGrip_; }
    Rect sizeGripRect() const;

    void setFontSize(int pointSize);   // 0 = 跟随样式

    // ---- 样式 ----
    void setStyle(const StatusBarStyle& s);
    void clearStyle();
    bool hasExplicitStyle() const { return hasStyle_; }
    const StatusBarStyle& style() const;
    void notifyStyleChanged() override;

    Size sizeHint() const override;
    Size minimumSizeHint() const override;

    void paint(Canvas& c) override;
    void resizeEvent(const Size& oldSize) override;
    bool mouseMoveEvent(MouseEvent& e) override;
    void leaveEvent() override;

private:
    void ensureStyle() const;
    int fontPt() const;
    int gripExtent() const;
    void relayoutSlots();

    std::vector<Widget*> left_;
    std::vector<Widget*> right_;
    std::string message_;
    int fontSize_ = 0;
    int rightStart_ = 0;
    bool sizeGrip_ = true;

    mutable StatusBarStyle style_;
    mutable bool styleDirty_ = true;
    bool hasStyle_ = false;
};

} // namespace nui
