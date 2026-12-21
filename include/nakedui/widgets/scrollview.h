// NakedUI - 滚动视口基类
#pragma once

#include "nakedui/core/widget.h"
#include "scrollbar.h"

namespace nui {

// 滚动视口：滚动状态、滚动条、滚轮/键盘/拖条，全在这里。
// 派生类只回答两件事——内容有多大、视口里画什么。
//
// 关键约定："滚动不改几何"。内容的位置由 childOffset() 表达，
// 子控件的 geometry 一条都不动，所以滚动一帧只是改两个整数，不触发任何重排。
//
// 滚动条本体在 ScrollBar（可复用、对外暴露 range/value/拖动信号）；
// 本类只负责"两条各摆在哪、视口让多少位、两条一起显形"——那是只有容器自己知道的事。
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
    using BarPolicy = nui::BarPolicy;
    // ---- 摆放（决定"谁给谁让位"）----
    //   Overlay（默认）浮层：不占视口、压在内容上；常驻半透明细条，
    //                  光标进边缘带或拖动时播放加宽/变窄动画
    //   Reserved       预留：条子占一条边、视口扣掉它；兼容旧行为，库内默认不再使用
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
    float barReveal() const;                                  // 0..1 显形进度（0 = 完全隐藏）
    bool barHovered() const { return barHover_; }             // 光标是否压在滚动条边缘带上
    // 按当前策略"这条该不该出现"（纯判定，不含绘制/动画；测试与派生类用）
    bool verticalBarShown() const { return barNeeded(true); }
    bool horizontalBarShown() const { return barNeeded(false); }

    // 视口（扣掉滚动条后的区域），本地坐标
    Rect viewport() const;
    // 本地坐标点是否落在滚动条捕捉带里（浮层/常驻两条都算，含表头避让）。
    // 派生类自己处理鼠标时要先问一下，否则压在滚动条上的拖动会被当成内容拖拽。
    bool barZoneContains(const Point& localPos) const;

    Point childOffset() const override { return Point(-scrollX_, contentTopInset() - scrollY_); }
    Color backgroundColor() const override { return style().background; }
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

    // ---- 外观（L5）----
    void setStyle(const ScrollViewStyle& s);
    void clearStyle();
    bool hasStyle() const { return hasStyle_; }
    const ScrollViewStyle& style() const;
    // 两条滚动条单独换肤的入口（视口背景走 setStyle，条子走这里）
    void setScrollBarStyle(const ScrollBarStyle& s);
    void clearScrollBarStyle();

protected:
    // 固定表头占据的设备像素。滚动内容与子控件都从这个位置开始。
    virtual int contentTopInset() const { return 0; }
    // 竖向滚动条顶部避让的高度（Table 里让滚动条从表头下边框开始，不压表头）
    virtual int scrollBarTopInset() const { return 0; }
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

    // 两条条子本体：派生类要接拖动/联动（例如"缩略图条跟着滚"）时用这两个；
    // 只想知道"条子在哪、滑块多长"用 verticalBar()/horizontalBar()
    ScrollBar& verticalBarObject() { return v_; }
    ScrollBar& horizontalBarObject() { return h_; }
    const ScrollBar& verticalBarObject() const { return v_; }
    const ScrollBar& horizontalBarObject() const { return h_; }
    using Bar = ScrollBar;
    const Bar& verticalBar() const { return v_; }
    const Bar& horizontalBar() const { return h_; }

private:
    int barMargin() const;
    bool barNeeded(bool vertical) const;   // 按策略 + 内容是否越界判"这条要不要"
    bool barZoneSteals(const Point& localPos) const;  // 显形后边缘带是否接管命中
    void layoutBars();
    void syncBarReveal();                  // 悬停/拖动变了：两条一起推进显形动画
    bool hitBarZone(const Point& p) const;

    // ---- 滚动惯性 ----
    // 只有 Application::scrollInertia() 打开、且动效没被关掉时才走滑行；
    // 关闭时 wheelEvent 直接调 setScrollOffset，与加这套东西之前完全一致。
    void setScrollOffsetInternal(int x, int y);   // 不打断滑行的落点
    void stopGlide();                              // 停滑（不动当前位置）
    void startGlide(int targetX, int targetY);     // 从当前位置起一段 160ms 滑行
    void stepGlide();                              // 每帧把 tween 进度换算成整数偏移

    int glideFromX_ = 0;
    int glideFromY_ = 0;
    int glideToX_ = 0;
    int glideToY_ = 0;
    float glide01_ = 1.f;   // 0..1 线性进度（缓动在 stepGlide 里取）
    bool gliding_ = false;

    int scrollX_ = 0;
    int scrollY_ = 0;
    // 滚轮小数像素累积：高精度触控板/小 delta 也能连续滚动，不再被整数 notch 截断
    float wheelAccumPx_ = 0.f;
    int step_ = 60;
    BarPolicy policyV_ = BarPolicy::AsNeeded;
    BarPolicy policyH_ = BarPolicy::AsNeeded;
    BarPlacement placement_ = BarPlacement::Overlay;
    int barIdleLogical_ = 4;
    int barShownLogical_ = 9;
    int barHitLogical_ = 20;      // 捕捉带（只影响命中，不影响绘制与视口）
    bool barHover_ = false;       // 光标压在滚动条带子上（浮层条只在这是才变实）
    mutable int vpDepth_ = 0;     // viewport() 重入闸：contentSize() 反过来问视口时不再递归

    ScrollBar v_{BarOrientation::Vertical};
    ScrollBar h_{BarOrientation::Horizontal};
    ScrollViewStyle style_;
    mutable ScrollViewStyle cached_;
    bool hasStyle_ = false;
};

} // namespace nui
