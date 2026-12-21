// NakedUI - 虚拟列表（只创建看得见的那几行）
#pragma once

#include "scrollview.h"

#include <functional>
#include <vector>

namespace nui {

// 大列表的唯一正确做法：控件池 + 位置回收。
//
// 无论 1 万行还是 100 万行，常驻的子控件只有"视口能装下的行数 + overscan"，
// 内存与绘制开销跟总行数无关。滚动时只改两个整数（翻译）+ 重绑跨界的那几行。
//
// 与 ScrollArea 的分工：
//   ScrollArea  —— 内容是一整块自己持有的控件（表单、画布）
//   VirtualList —— 内容是 N 行同构数据（日志、表格、列表）
class VirtualList : public ScrollView {
public:
    using RowFactory = std::function<Widget*()>;   // 造一个空行控件（不要带 parent）
    using RowBinder = std::function<void(Widget*, int)>;  // 把第 index 行的数据灌进这个控件
    using RowHeightFn = std::function<int(int)>;   // 第 index 行有多高

    explicit VirtualList(Widget* parent = nullptr);

    void setItemCount(int count);
    virtual int itemCount() const { return itemCount_; }

    // 统一行高：定位 O(1)，100 万行也不建任何表（默认路径）
    void setRowHeight(int h);
    int rowHeight() const { return rowH_; }
    // 变高行：每次重建 O(n) 前缀和，之后定位 O(log n)。
    // 只在行高真的不同（聊天气泡、折行文本）时才用，代价见 README。
    void setRowHeightProvider(RowHeightFn fn);
    bool hasRowHeightProvider() const { return static_cast<bool>(heightFn_); }

    void setItemFactory(RowFactory f);
    void setItemBinder(RowBinder f);
    // 视口上下各多绑几行，滚动时新露头的行不至于当场重绑
    void setOverscan(int rows);
    int overscan() const { return overscan_; }

    Size contentSize() const override;

    // 以下全部用内容坐标（y 从内容顶部算）
    int totalHeight() const;
    int rowOffsetOf(int index) const;
    int rowHeightOf(int index) const;
    Rect rowRectOf(int index) const;
    int rowIndexAt(int contentY) const;

    // 当前绑定的行区间 [first, last)
    int firstVisibleRow() const { return first_; }
    int lastVisibleRow() const { return last_; }
    // 绑定区间覆盖了哪些行（含 overscan），用于统计
    int boundRowCount() const { return boundCount_; }
    int poolSize() const { return static_cast<int>(pool_.size()); }
    // 上一帧真正录制的行数
    int paintedRows() const { return paintedRows_; }

    virtual void ensureVisible(int index);
    // 默认一行一项。多列排列时交互和辅助功能都通过下面的内容坐标接口定位。
    virtual Rect itemRect(int index) const { return rowRectOf(index); }
    virtual int itemAt(Point content) const {
        const int row = rowIndexAt(content.y);
        return row >= 0 && rowRectOf(row).contains(content) ? row : -1;
    }

    // 局部刷新：只重绑并重画 [first, last] 这一段（闭区间）。
    // 缩略图栏"第 3 页渲染好了"就走这条：不要去动 itemCount，也不要整表 update ——
    // 几百行的列表整表重绑一次就是几百次 binder 调用。
    void refreshRows(int first, int last);
    void refreshRow(int index) { refreshRows(index, index); }

    // 当前行：键盘上下、点击都会改它，paint 里可以用 currentIndex() 画选中态
    virtual int currentIndex() const { return current_; }
    virtual void setCurrentIndex(int index, bool ensureScroll = true);
    void setAccessibleRows(std::function<std::string(int)> names);
    bool hasAccessibleRows() const { return static_cast<bool>(accessibleRows_); }
    std::string accessibleRowName(int row) const;
    int accessibleRowsRevision() const { return accessibleRevision_; }
    Signal<> accessibleRowsChanged;

    Signal<int> itemClicked;     // 左键点击（按下与松开落在同一行）
    Signal<int> itemActivated;   // 双击 / 回车
    Signal<int> currentChanged;

protected:
    void trimUnusedRows();
    Widget* rowWidgetOf(int index) const;
    void paintContent(Canvas& c, const Rect& view) override;
    Widget* hitTestContent(const Point& contentPos) const override;
    void onScrollChanged() override;
    void onViewportResized() override;
    int wheelStep() const override;
    int lineStep() const override;

    bool keyPressEvent(KeyEvent& e) override;
    bool mousePressEvent(MouseEvent& e) override;
    bool mouseReleaseEvent(MouseEvent& e) override;
    bool mouseDoubleClickEvent(MouseEvent& e) override;

private:
    std::function<std::string(int)> accessibleRows_;
    int accessibleRevision_ = 0;
    void rebuildMetrics();
    void clearPool();
    void updateRows();


    int itemCount_ = 0;
    int rowH_ = 28;
    RowHeightFn heightFn_;
    RowFactory factory_;
    RowBinder binder_;
    int overscan_ = 2;

    std::vector<int> offsets_;    // 变高行：offsets_[i] 是第 i 行的内容 y
    std::vector<Widget*> pool_;
    std::vector<int> bound_;      // bound_[i]：池控件 i 当前绑的行号，-1 表示空闲
    int first_ = 0;
    int last_ = 0;
    int boundCount_ = 0;
    int paintedRows_ = 0;
    int current_ = -1;
    int pressedIndex_ = -1;
    bool rowsDirty_ = true;
};

} // namespace nui
