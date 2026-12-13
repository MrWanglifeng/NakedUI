// NakedUI - 滚动视口基类
#pragma once

#include "../widget.h"

namespace nui {

// 滚动视口：滚动状态、滚动条、滚轮/键盘/拖条，全在这里。
// 派生类只回答两件事——内容有多大、视口里画什么。
//
// 关键约定："滚动不改几何"。内容的位置由 childOffset() 表达，
// 子控件的 geometry 一条都不动，所以滚动一帧只是改两个整数，不触发任何重排。
class ScrollView : public Widget {
public:
    explicit ScrollView(Widget* parent = nullptr);

    int scrollX() const { return scrollX_; }
    int scrollY() const { return scrollY_; }
    void setScrollOffset(int x, int y);
    void scrollBy(int dx, int dy);
    void scrollTo(int x, int y) { setScrollOffset(x, y); }

    int maximumScrollY() const;
    int maximumScrollX() const;

    // 内容总尺寸，派生类给（可能大于视口）
    virtual Size contentSize() const = 0;

    // contentRect 用内容坐标
    void ensureVisible(const Rect& contentRect);

    void setScrollStep(int px) { step_ = px < 1 ? 1 : px; }
    int scrollStep() const { return step_; }

    // ---- 滚动条策略（对齐 Qt 的 Qt::ScrollBarPolicy）----
    //   AsNeeded    有可滚范围才出现（默认）
    //   AlwaysOn    一直在：内容装得下也占着那条边。窗口缩小/内容变宽时条子仍在控件内，
    //               不会被内容宽度挤到可视区外面去（这是"始终显示"的唯一正确含义）
    //   AlwaysOff   永不出现，只能滚轮/键盘滚
    enum class BarPolicy : std::uint8_t { AsNeeded, AlwaysOn, AlwaysOff };
    // ---- 摆放（决定"谁给谁让位"）----
    //   Reserved（默认）常驻预留：条子占一条边、视口扣掉它，永远压在内容外、绝不重叠
    //   Overlay        浮层：不占视口、压在内容上；平时收窄并隐藏，光标进边缘带才淡入加宽
    enum class BarPlacement : std::uint8_t { Reserved, Overlay };

    void setVerticalScrollBarPolicy(BarPolicy p);
    void setHorizontalScrollBarPolicy(BarPolicy p);
    void setScrollBarPolicy(BarPolicy p);                     // 两轴一起
    BarPolicy verticalScrollBarPolicy() const { return policyV_; }
    BarPolicy horizontalScrollBarPolicy() const { return policyH_; }

    // 兼容旧接口：bool 版就是 AlwaysOn / AlwaysOff
    void setVerticalScrollBar(bool on);
    bool verticalScrollBar() const { return policyV_ != BarPolicy::AlwaysOff; }
    void setHorizontalScrollBar(bool on);
    bool horizontalScrollBar() const { return policyH_ != BarPolicy::AlwaysOff; }

    void setBarPlacement(BarPlacement p);
    BarPlacement barPlacement() const { return placement_; }
    void setScrollBarOverlay(bool on);                        // 兼容：true = Overlay
    bool scrollBarOverlay() const { return placement_ == BarPlacement::Overlay; }

    // 滚动条粗细（逻辑像素）：静止 idle（细，默认 4dp）、显形 shown（默认 9dp）。
    // 两种摆放都按 reveal 在 idle→shown 之间插值绘制；Reserved 的"预留格子"恒为 shown，视口不抖
    void setBarThickness(int idleLogicalPx, int shownLogicalPx);
    int barIdleThickness() const;                             // 设备像素
    int barThickness() const;                                 // 当前绘制粗细（按 reveal 插值）
    int barReserveThickness() const;                          // 预留给条子的宽度（Reserved 恒 shown）
    // 捕捉带宽度（逻辑像素，默认 20dp）：画得细但抓得住。这个宽度只影响命中，
    // 不影响绘制，也不改视口 —— 4dp 的潜水条直接拿去命中基本点不中
    void setBarHitThickness(int logicalPx);
    int barHitThickness() const { return barHitLogical_; }
    float barReveal() const { return reveal_; }               // 0..1 显形进度（0 = 完全隐藏）
    bool barHovered() const { return barHover_; }              // 光标是否压在滚动条边缘带上
    // 按当前策略"这条该不该出现"（纯判定，不含绘制/动画；测试与派生类用）
    bool verticalBarShown() const { return barNeeded(true); }
    bool horizontalBarShown() const { return barNeeded(false); }

    // 视口（扣掉滚动条后的区域），本地坐标
    Rect viewport() const;

    Point childOffset() const override { return Point(-scrollX_, contentTopInset() - scrollY_); }
    bool acceptsFocus() const override { return true; }

    // 命中测试：视口外的点一律不给内容（滚动条和视口外都落空）
    Widget* childAt(const Point& localPos) const override;

    void paint(Canvas& c) override;
    void paintTree(Canvas& c) override;
    // 真正的绘制主体：父级（Window 或上层控件）驱动的就是它，cull 是本控件坐标系里的可见区
    void paintTreeCulled(Canvas& c, const Rect& cull) override;

    bool wheelEvent(MouseEvent& e) override;
    bool mousePressEvent(MouseEvent& e) override;
    bool mouseMoveEvent(MouseEvent& e) override;
    bool mouseReleaseEvent(MouseEvent& e) override;
    bool keyPressEvent(KeyEvent& e) override;
    void resizeEvent(const Size& oldSize) override;
    void enterEvent() override;
    void leaveEvent() override;
    void observePointerMove(const Point& localPos) override;

    Signal<int, int> scrolled;  // (scrollX, scrollY)

protected:
    // 固定表头占据的设备像素。滚动内容与子控件都从这个位置开始。
    virtual int contentTopInset() const { return 0; }
    // 视口内录制。canvas 已平移到内容坐标并裁剪到 view；view 是内容坐标里的可见区
    virtual void paintContent(Canvas& c, const Rect& view) = 0;
    // 命中测试（内容坐标）；返回 nullptr 表示落到视口本身
    virtual Widget* hitTestContent(const Point& contentPos) const {
        (void)contentPos;
        return nullptr;
    }
    // 滚动位置变了（滚轮 / 拖条 / 键盘 / 代码）：虚拟列表在这里重绑可见行
    virtual void onScrollChanged() {}
    // 视口尺寸变了（内容尺寸多半也跟着变）
    virtual void onViewportResized() {}
    // 滚轮一格的步长 / 键盘一行的步长
    virtual int wheelStep() const { return step_; }
    virtual int lineStep() const { return step_ / 2; }

    // 视口下的子控件按内容坐标录制（滚动视图与虚拟列表共用），顺带回填绘制个数
    void paintChildrenInView(Canvas& c, const Rect& view, int* paintedCount);

    struct Bar {
        bool visible = false;
        bool scrollable = false;   // 有可滚范围
        Rect track;
        Rect thumb;
        Rect zone;                 // 悬停判定带：边缘一条更宽的带子，细滑块才好点中
    };
    const Bar& verticalBar() const { return v_; }
    const Bar& horizontalBar() const { return h_; }

private:
    int barIdleWidth() const;
    int barWidth() const;
    int barHitWidth() const;
    int barMargin() const;
    int minThumbLength() const;
    bool barNeeded(bool vertical) const;   // 按策略 + 内容是否越界判"这条要不要"
    bool barZoneSteals(const Point& localPos) const;  // 显形后边缘带是否接管命中
    void layoutBars();
    void syncBarReveal();                  // 悬停/拖动变了：推进浮层显形动画
    bool hitBarZone(const Point& p) const;

    int scrollX_ = 0;
    int scrollY_ = 0;
    int step_ = 60;
    BarPolicy policyV_ = BarPolicy::AsNeeded;
    BarPolicy policyH_ = BarPolicy::AsNeeded;
    BarPlacement placement_ = BarPlacement::Reserved;
    int barIdleLogical_ = 4;
    int barShownLogical_ = 9;
    int barHitLogical_ = 20;      // 捕捉带（只影响命中，不影响绘制与视口）
    float reveal_ = 0.f;          // 浮层显形 0..1（Reserved 恒 1，不看这个）
    bool revealWanted_ = false;
    mutable int vpDepth_ = 0;     // viewport() 重入闸：contentSize() 反过来问视口时不再递归

    Bar v_;
    Bar h_;

    bool draggingV_ = false;
    bool draggingH_ = false;
    int dragGrab_ = 0;
    bool hovered_ = false;
    bool barHover_ = false;   // 光标压在滚动条带子上（浮层条只在这是才变实）
};

} // namespace nui
