// NakedUI - 表头漏斗弹出的「值集合筛选」面板
//
// 和 ComboBox 的列表是同一个套路：不是独立窗口，而是宿主窗口里的 overlay 子控件，
// 圆角/阴影直接画在已经画好的内容之上（见 Window::addOverlay）。
// 与下拉列表的区别只有三条：
//   1. 多选（勾选一行不关闭面板）而不是单选；
//   2. 值可能上万个，行必须虚拟化 —— 只画视口里那几行；
//   3. 顶部要一个真输入框做搜索，这是面板里唯一的常驻子控件。
//
// 语义对齐 PipeUI 的 FilterTableWidget 弹层：搜索 / 全选·清空 / 反选 / 清除筛选 /
// 行内「仅筛选此项」/ 确定 / 取消。普通勾选只改面板自己的状态，**点确定才写回筛选**；
// 两条例外是「仅筛选此项」和「清除筛选」—— 它们本身就是一次明确的动作，点下去立即生效。
// 取消 / Esc / 点外部一律丢弃本次勾选（模型从头到尾没被动过，不需要回滚）。
#pragma once

#include "nakedui/model/table_model.h"
#include "nakedui/core/widget.h"
#include "nakedui/theme/style.h"

#include <functional>
#include <string>
#include <vector>

namespace nui {

class LineEdit;

class FilterPanel : public Widget {
public:
    explicit FilterPanel(Widget* parent = nullptr);
    ~FilterPanel() override;

    FilterPanel(const FilterPanel&) = delete;
    FilterPanel& operator=(const FilterPanel&) = delete;

    // 打开一次所需的全部输入。selected 为空 = 全选（与 PipeUI 一致：空值等价于没筛）
    void open(int column, std::string title, std::vector<std::string> values,
              std::vector<std::string> selected);

    int column() const { return column_; }
    const std::vector<std::string>& values() const { return values_; }
    // 面板搜索框（等价于用户手输）。测试和"带着关键字打开"都用这条。
    void setSearchText(std::string text);
    const std::string& searchText() const { return searchText_; }
    bool isChecked(int index) const;
    int checkedCount() const;
    int visibleCount() const { return static_cast<int>(shown_.size()); }
    int hoverRow() const { return hoverRow_; }

    // 想要的尺寸：minWidth 一般给表头宽度，maxHeight 夹在窗口里剩余的空间
    Size wantedSize(int minWidth, int maxHeight) const;
    Size sizeHint() const override { return wantedSize(0, 0); }
    Size minimumSizeHint() const override;
    bool acceptsFocus() const override { return true; }
    int shadowExtent() const override;   // 底部硬阴影
    bool focusGlow(FocusGlowSpec& out) const override;

    void paint(Canvas& c) override;

    // ---- 外观（外观与对象分离）----
    void setStyle(const FilterPanelStyle& s);
    void clearStyle();
    bool hasExplicitStyle() const { return hasStyle_; }
    const FilterPanelStyle& style() const;

    bool mousePressEvent(MouseEvent& e) override;
    bool mouseReleaseEvent(MouseEvent& e) override;
    bool mouseMoveEvent(MouseEvent& e) override;
    bool wheelEvent(MouseEvent& e) override;
    bool keyPressEvent(KeyEvent& e) override;
    void leaveEvent() override;
    void focusInEvent() override;
    void resizeEvent(const Size& oldSize) override;
    void notifyStyleChanged() override;

    // 浮层被窗口关掉（Esc / 点外部）之前：把焦点还回去
    void overlayClosing() override;

    // 勾选状态变了（不再即时生效，只在「确定」时由 closeSelf 统一写回）。
    // 下面三条回调都由 closeSelf 触发。
    std::function<void(int col, std::vector<std::string> values)> onApply;
    // 勾选全空 = 这一列一个值都不允许（0 行）。不接这条回调就退化成"清除筛选"
    std::function<void(int col)> onApplyNone;
    // 「仅筛选此项」：点下去就只勾这一项、立刻写回并关面板（不需要再点确定）
    std::function<void(int col, std::string value)> onOnlyThis;
    // 兼容保留：取消不再回滚（模型没被改过），这两个回调不会再被调用
    std::function<void(int col, std::vector<std::string> values)> onCancel;
    std::function<void(int col)> onCancelNone;
    // 面板该关了（确定 / 取消 / 点外部），调用方负责 window()->closeOverlay(this)
    std::function<void()> onDismiss;
    // 浮层被窗口关掉之后的收尾（复位调用方的指针）
    std::function<void()> onClosed;

    // ---- 布局常量（逻辑像素）：dev 换算在实现里做 ----
    static constexpr int kPad = 10;          // 面板内边距
    static constexpr int kRowH = 28;         // 值列表行高
    static constexpr int kSearchH = 30;      // 搜索框
    static constexpr int kToolsH = 24;       // 工具行
    static constexpr int kFooterH = 28;      // 底部按钮行
    static constexpr int kBoxSize = 17;      // 勾选框边长
    static constexpr int kBarW = 8;          // 右侧滚动条宽
    static constexpr int kBarGutter = 14;    // 列表右侧给滚动条留的整条宽度
    static constexpr int kMaxRows = 12;      // 一次最多露这么多行
    static constexpr int kMinWidth = 240;    // 面板最窄
    static constexpr int kMaxWidth = 380;

private:
    // 搜索命中的行（下标指向 values_）
    void rebuildShown();
    void setChecked(int index, bool on);
    void applyNow();
    int rowAt(const Point& p) const;           // 命中的行（values_ 下标），-1 = 没有
    Rect listRect() const;
    Rect rowRect(int shownIndex) const;        // 视口内第几行
    Rect scrollBarRect() const;                // 右侧滚动条滑块轨道
    Rect scrollBarThumbRect() const;
    void scrollToBarY(int y);                  // 按拖动位置改 offsetY_
    Rect onlyButtonRect(const Rect& row, const std::string& text) const;
    Rect toolsButtonRect(int index) const;     // 工具行三枚按钮
    Rect footerButtonRect(int index) const;    // 0=确定 1=取消
    const char* toolsLabel(int index) const;
    void ensureVisible(int shownIndex);
    int maxListScroll() const;
    int rowOfPoint(const Point& p, bool* onOnlyButton) const;
    void closeSelf(bool cancelled, bool alreadyApplied = false);
    void dismissSelf();   // 丢弃本次勾选直接收面板（模型未改，不需要回滚）

    int column_ = -1;
    std::string title_;
    std::vector<std::string> values_;
    std::vector<char> checked_;      // 与 values_ 同长
    std::vector<int> shown_;         // 搜索命中的下标，顺序即显示顺序
    std::vector<char> snapshot_;     // 打开时的勾选快照（取消用）
    std::string searchText_;

    int hoverRow_ = -1;              // shown_ 下标
    float hover01_ = 0.f;            // 当前行 hover 渐入系数（FilterPanelStyle.hover）
    bool hoverOnly_ = false;         // 悬停落在「仅筛选此项」上
    bool pressedOnly_ = false;
    int pressedRow_ = -1;            // values_ 下标
    int pressedTool_ = -1;           // 0..2
    int pressedFooter_ = -1;         // 0=确定 1=取消
    int hoverTool_ = -1;             // 悬停的工具按钮（0..2），与按下态分开记
    int hoverFooter_ = -1;           // 悬停的底部按钮（0=确定 1=取消）
    int offsetY_ = 0;                // 列表滚动量（设备像素）
    bool draggingBar_ = false;       // 正在拖右侧滚动条
    int dragGrab_ = 0;               // 按下点相对滑块顶部的偏移

    LineEdit* search_ = nullptr;
    int searchConn_ = 0;

    // 外观缓存
    mutable FilterPanelStyle style_;
    mutable bool styleDirty_ = true;
    bool hasStyle_ = false;
    void ensureStyle() const;
};

} // namespace nui