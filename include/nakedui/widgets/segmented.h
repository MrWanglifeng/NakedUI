// NakedUI - 分段控件（SegmentedControl）
//
// 一条圆角轨道 + N 个等宽段落，选中的段落是一块滑块。典型用途：视图切换
// （单页 / 连续 / 双页）、单位切换、小的互斥开关。
//
// 取舍与 TabWidget / Toolbar 一致：**段不建子控件**，一段就是一次绘制 + 一个矩形命中；
// 没有 N 个 Button 的 hover 动画在跑，段多也不会把控件树撑大。
//
// 选择语义与 TabWidget 相同：setCurrentIndex() 只在真的变了时发 currentChanged
// （程序设置也发，宿主据此切内容）；-1 表示不选。键盘 ←/→/Home/End 可切换。
#pragma once

#include "nakedui/theme/style.h"
#include "nakedui/core/widget.h"

#include <string>
#include <vector>

namespace nui {

class SegmentedControl : public Widget {
public:
    explicit SegmentedControl(Widget* parent = nullptr);

    // ---- 段 ----
    int addItem(std::string text);
    int insertItem(int index, std::string text);
    void clearItems();
    int itemCount() const { return static_cast<int>(items_.size()); }
    std::string itemText(int index) const;
    void setItemText(int index, std::string text);

    // ---- 选择 ----
    int currentIndex() const { return current_; }
    void setCurrentIndex(int index);   // -1 = 不选；越界忽略

    void setFontSize(int pointSize);   // 0 = 跟随样式

    // ---- 几何（本地坐标）----
    Rect segmentRect(int index) const;
    int segmentAt(const Point& local) const;   // -1 = 不在任何段上

    // ---- 样式 ----
    void setStyle(const SegmentedStyle& s);
    void clearStyle();
    bool hasExplicitStyle() const { return hasStyle_; }
    const SegmentedStyle& style() const;
    void notifyStyleChanged() override;

    Size sizeHint() const override;
    Size minimumSizeHint() const override;

    bool acceptsFocus() const override { return true; }
    void paint(Canvas& c) override;

    bool mousePressEvent(MouseEvent& e) override;
    bool mouseReleaseEvent(MouseEvent& e) override;
    bool mouseMoveEvent(MouseEvent& e) override;
    void leaveEvent() override;
    bool keyPressEvent(KeyEvent& e) override;
    void focusInEvent() override { update(); }
    void focusOutEvent() override { update(); }
    bool focusGlow(FocusGlowSpec& out) const override;
    int shadowExtent() const override { return dp(10); }

    Signal<int> currentChanged;

private:
    void ensureStyle() const;
    int fontPt() const;
    int trackPadPx() const;
    int segmentGapPx() const;
    int radiusPx() const;
    int thumbRadiusPx() const;
    Rect trackRect() const;
    Rect thumbRect() const;
    int naturalWidthPx(int index) const;

    std::vector<std::string> items_;
    int current_ = -1;
    int hovered_ = -1;
    int lastHovered_ = -1;
    int pressed_ = -1;
    float hover01_ = 0.f;   // 未选中段 hover 渐入系数（SegmentedStyle.hover）
    int fontSize_ = 0;
    // 选中滑块切换动画：从旧段矩形插值到新段矩形
    Rect thumbFrom_;
    Rect thumbTo_;
    float thumbProgress_ = 1.f;

    mutable SegmentedStyle style_;
    mutable bool styleDirty_ = true;
    bool hasStyle_ = false;
};

} // namespace nui
