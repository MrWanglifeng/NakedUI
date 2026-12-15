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
#include "nakedui/graphics/icon.h"

#include <string>
#include <utility>
#include <vector>

namespace nui {

class Toolbar;

class StatusBar : public Widget {
public:
    explicit StatusBar(Widget* parent = nullptr);

    // 左侧常驻槽：从左往右排，消息非空时整组隐藏
    void addWidget(Widget* w, int stretch = 0);
    // 右侧常驻槽：从右往左排，永远可见
    void addPermanentWidget(Widget* w, int stretch = 0);
    void removeWidget(Widget* w);   // 只摘不删（所有权仍归本控件）

    // ---- 状态栏图标簇（H 版 StatusBarButton 那一套）----
    // 一簇 = 一枚 28dp 见方的小方块（图标 16dp、四边留 3dp、不溢出、不换行），
    // 交给 addPermanentWidget 摆到右侧。以前宿主每簇都要写
    //   new Toolbar → IconOnly → setIconSize(16) → setItemHeight(28)
    //   → setOverflowEnabled(false) → setFixedSize(28dp²)
    // 六步，且 setIconSize/setItemHeight 收逻辑值、setFixedSize 收设备像素，
    // 单位混着传就会踩"条目被裁掉"的坑。这里一次收口。
    // 返回的 Toolbar 仍是普通工具条（addButton/addToggle/clicked 都可用），
    // 只是几何和样式已经按状态栏语义配好。
    Toolbar* addIconCluster(bool leading = false);
    // 单图标快捷版：等于 addIconCluster() + addToggle(1, ...)，返回簇本身
    Toolbar* addIconButton(IconId icon, const std::string& tip);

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

    // 宿主在自己簇里 addButton/addToggle 之后叫一次：按当前样式把方块边长、
    // 条目高、宽度（边长 × 枚数）重算一遍。样式变（setStyle / 换主题）时
    // StatusBar 内部会自己跑，不用宿主管。
    void syncClusterGeometry();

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
    // （syncClusterGeometry 的声明已移到 public 段）

    std::vector<Widget*> left_;
    std::vector<Widget*> right_;
    // 图标簇：Toolbar* + 里面几枚图标（决定宽 = 边长 × N）
    std::vector<std::pair<Toolbar*, int>> clusters_;
    std::string message_;
    int fontSize_ = 0;
    int rightStart_ = 0;
    bool sizeGrip_ = true;

    mutable StatusBarStyle style_;
    mutable bool styleDirty_ = true;
    bool hasStyle_ = false;
};

} // namespace nui
