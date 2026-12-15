// NakedUI - 盒式布局（对标 Qt 的 QBoxLayout 简化版）+ 网格布局
#pragma once

#include "nakedui/graphics/geometry.h"

#include <vector>

namespace nui {

class Widget;

class Layout {
public:
    enum Direction {
        Horizontal,
        Vertical,
    };

    explicit Layout(Direction dir = Vertical, const Margins& margins = Margins(0), int spacing = 8);
    virtual ~Layout() = default;

    Direction direction() const { return dir_; }
    void setDirection(Direction d) { dir_ = d; }

    const Margins& margins() const { return margins_; }
    void setMargins(const Margins& m) { margins_ = m; touchPxScale(); }

    int spacing() const { return spacing_; }
    void setSpacing(int s) { spacing_ = s; touchPxScale(); }

    void addWidget(Widget* w, int stretch = 0);
    void addSpacing(int amount);
    void addStretch(int stretch = 1);
    void clear();

    // ---- 子项访问（表格委托按列算布局、表头按列摆放要用）----
    // 只读查询，不暴露 Item 本身。越界返回 0 / nullptr。
    //
    // 遍历时的不变式（与 apply() 内部推进方式完全一致）：
    //     pos(i + 1) = pos(i) + extent(i) + itemSpacingAfter(i)
    // 其中 extent(i) 是控件尺寸，间距项则是 itemFixedSize(i)。
    int itemCount() const { return static_cast<int>(items_.size()); }
    // 间距 / 弹簧项返回 nullptr
    Widget* itemWidget(int i) const;
    // 弹簧项的伸缩因子（addStretch），普通控件项返回加入时的 stretch
    int itemStretch(int i) const;
    // 第 i 项与第 i+1 项之间的固定距离：spacing_ + 紧随其后的间距项占位。
    // 最后一项之后返回 0。
    int itemSpacingAfter(int i) const;
    bool itemIsSpacer(int i) const;
    // 间距项自身在主方向上的固定尺寸（控件项返回 0）
    int itemFixedSize(int i) const;

    // 由 setLayout 调用：布局的宿主控件
    void setOwner(Widget* owner) { owner_ = owner; }
    Widget* owner() const { return owner_; }

    // 按控件自身的矩形（含外边距）重新摆放所有子项
    virtual void apply(const Rect& widgetRect);
    // 缩放比变了：外边距、间距、以及在 addSpacing 里记下的定值占位都按比例重算。
    // 这些量存的是**设备像素**（构建时 dp() 已经换算过），换屏之后不重算就会
    // "控件都放大了、缝还是旧的那几条"。
    void rebaseForScale(float factor);
    virtual Size sizeHint() const;
    virtual Size minimumSize() const;

private:
    // 又写进了一批设备像素（外边距 / 间距）：它们是按当前缩放比算的，记一下。
    void touchPxScale();
    struct Item {
        Widget* widget = nullptr;
        int stretch = 0;
        int fixedSize = 0;  // 非 widget 项（间距 / 弹簧）占位
        bool isSpacer = false;
    };

    Direction dir_ = Vertical;
    Margins margins_;
    int spacing_ = 8;
    Widget* owner_ = nullptr;
    // 外边距 / 间距 / addSpacing() 的定值都是**设备像素**（构建时 dp() 换算过）。
    // 记下它们是按哪个缩放比算出来的：换屏后 apply() 一进门就自查一次，
    // 比例对不上先按比例重算，再摆子项。这样即使控件一次通知都没收到
    // （先换屏、后被通知到），缝也不会停在旧比例上。
    float pxScale_ = 0.f;
    std::vector<Item> items_;
};

// ---------------------------------------------------------------------------
// 网格布局：行列两条轨道，每条轨道是 Fixed | Stretch | Content。
//
// 与盒式 Layout 平行实现 —— 网格的项是二维的（行/列/跨度），形状和盒式
// 的线性 items_ 不同，硬塞进同一个 vector 只会让两个 apply() 都变复杂。
// 共用的是：宿主控件、外边距、apply() 入口，以及"尺寸都是设备像素"的口径
// （dp() 在构建 UI 时已经换算过，布局层不再乘）。
//
// 注意：本类隐藏了 Layout::addWidget(w, stretch) 与 Layout::clear()，
// 通过 Layout* 调用会落到盒式语义。请持有 GridLayout* 使用。
//
// 尺寸规则：
//   Fixed   —— 恒等于 value，内容不参与（内容超了会溢出，不撑开）
//   Content —— 取该轨道上单个格子的 preferred（sizeHint 与 minimumSize 取大），
//              再与 value 取大（value 当内容下限用，默认 0）
//   Stretch —— 基础尺寸等于 value（默认 0），剩余空间按 addWidget 的 stretch 因子分
// 跨行列的格子：所需尺寸超过跨到的轨道之和时，把缺口平摊到跨到的非 Fixed 轨道。
// 没有 Stretch 轨道时，剩余空间留在右下侧（左上对齐），不硬撑内容。
// ---------------------------------------------------------------------------
class GridLayout : public Layout {
public:
    enum TrackMode {
        Fixed,
        Stretch,
        Content,
    };

    explicit GridLayout(const Margins& margins = Margins(0), int hSpacing = 8, int vSpacing = 8);

    // 加入布局即挂到宿主控件下（与 Layout::addWidget 一致）
    void addWidget(Widget* w, int row, int col, int rowSpan = 1, int colSpan = 1, int stretch = 0);

    void setColumnMode(int col, TrackMode m, int value = 0);
    void setRowMode(int row, TrackMode m, int value = 0);
    void setColumnWidth(int col, int px) { setColumnMode(col, Fixed, px); }
    void setRowHeight(int row, int px) { setRowMode(row, Fixed, px); }

    TrackMode columnMode(int col) const;
    TrackMode rowMode(int row) const;
    int columnFixedSize(int col) const;
    int rowFixedSize(int row) const;

    // 已占用的轨道数（由格子范围与显式轨道配置共同决定）
    int rowCount() const;
    int columnCount() const;

    int horizontalSpacing() const { return hSpacing_; }
    int verticalSpacing() const { return vSpacing_; }
    void setSpacing(int h, int v) {
        hSpacing_ = h;
        vSpacing_ = v;
    }

    // 清掉所有格子（轨道配置保留）
    void clear();

    void apply(const Rect& widgetRect) override;
    Size sizeHint() const override;
    Size minimumSize() const override;

    // 最近一次 apply() 算出的格子矩形（宿主控件坐标系，已含外边距）。
    // 没有该格或还没 apply 过返回空矩形。
    Rect cellRect(int row, int col) const;
    // 最近一次 apply() 算出的轨道起点与尺寸（宿主控件坐标系），越界返回空
    int columnPos(int col) const;
    int columnWidth(int col) const;
    int rowPos(int row) const;
    int rowHeight(int row) const;

private:
    struct Track {
        TrackMode mode = Content;
        int value = 0;
    };
    struct Cell {
        Widget* widget = nullptr;
        int row = 0;
        int col = 0;
        int rowSpan = 1;
        int colSpan = 1;
        int stretch = 0;
    };

    Track trackAt(const std::vector<Track>& tracks, int i, TrackMode def) const;
    // 计算两条轨道的 base（放得下时的尺寸）与 min（压缩下限）
    void measure(std::vector<int>& colBase, std::vector<int>& colMin, std::vector<int>& rowBase,
                 std::vector<int>& rowMin) const;

    std::vector<Cell> cells_;
    std::vector<Track> colTracks_;
    std::vector<Track> rowTracks_;

    int hSpacing_ = 8;
    int vSpacing_ = 8;
    int usedRows_ = 0;
    int usedCols_ = 0;

    // apply() 的结果，供 cellRect / 测试查询
    std::vector<Rect> cellRects_;
    std::vector<int> colPos_;
    std::vector<int> colSizes_;
    std::vector<int> rowPos_;
    std::vector<int> rowSizes_;
};

} // namespace nui