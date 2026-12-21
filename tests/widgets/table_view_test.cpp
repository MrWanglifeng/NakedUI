// NakedUI - TableView 单测：可见区间 O(1)、虚拟化指令数、选择、键盘、换模型
// 期望输出末行 fails=0。
#include "nakedui/anim/anim.h"
#include "nakedui/core/window.h"
#include "nakedui/graphics/display_list.h"
#include "nakedui/model/filter_table_model.h"
#include "nakedui/graphics/font.h"
#include "nakedui/model/vector_table_model.h"
#include "nakedui/widgets/button.h"
#include "nakedui/widgets/checkbox.h"
#include "nakedui/widgets/filterpanel.h"
#include "nakedui/widgets/lineedit.h"
#include "nakedui/widgets/tableview.h"
#include "raster/display_list_canvas.h"

#include <algorithm>
#include <cstdio>
#include <string>
#include <vector>

using namespace nui;

namespace {

int g_fails = 0;

// 测试用的假字体引擎：每个字固定 10px，行高 16px。
// 有了它，换行断点、自动列宽这些"要量文字宽度"的逻辑才测得了
// （真引擎在单测里没有：那要起平台层）。
class StubFontEngine : public FontEngine {
public:
    FontId createFont(const FontSpec&, float) override { return 1; }
    int lineHeight(FontId) override { return 16; }
    int ascent(FontId) override { return 12; }
    GlyphId glyph(FontId, uint32_t codepoint) override { return codepoint ? codepoint : 1; }
    int advance(FontId, GlyphId) override { return 10; }
    bool outline(FontId, GlyphId, GlyphOutline&) override { return false; }
};

StubFontEngine g_stubFont;

void check(bool ok, const std::string& tag, const std::string& detail) {
    if (!ok) ++g_fails;
    std::printf("%s %-40s %s\n", ok ? "PASS" : "FAIL", tag.c_str(), detail.c_str());
}

void expectInt(const char* tag, int got, int want) {
    char buf[128];
    std::snprintf(buf, sizeof buf, "got=%d want=%d", got, want);
    check(got == want, tag, buf);
}

// 键盘/鼠标是 protected，测试里开个口子
class TestTable : public TableView {
public:
    TestTable() {
        // 默认回归"预留滚动条"的旧语义：这里大量几何断言按
        // viewport = 窗口 - 滚动条 算，浮层滚动条另有专门用例覆盖。
        setScrollBarOverlay(false);
    }
    using TableView::keyPressEvent;
    using TableView::mousePressEvent;
    using TableView::mouseReleaseEvent;
    using TableView::mouseMoveEvent;
    using TableView::mouseDoubleClickEvent;
    using TableView::advanceRangeScroll;
    using TableView::hitTestContent;
    using TableView::childAt;
    using ScrollView::horizontalBar;
    using ScrollView::verticalBar;
    using ScrollView::setScrollBarOverlay;
};

std::vector<int> sixColumns(int w) { return std::vector<int>(6, w); }

// 造一张 5 万行 × 6 列的表，返回视图（模型由调用方持有）
void setupBig(TestTable& v, VectorTableModel& m, int rows = 50000) {
    m.setColumnCount(6);
    m.setRowCount(rows);
    v.setModel(&m);
    v.setRowHeight(26);
    v.setColumnWidths(sixColumns(120));
    v.setStretchLastColumn(false);   // 宽度断言按设计值算，先把默认铺满关掉
    v.setGeometry(Rect(0, 0, 900, 600));
}

// ---- 1. 空表：所有查询都安全，一帧只有底色 ----
void testEmpty() {
    std::printf("\n[1] 空表\n");
    TestTable v;
    v.setGeometry(Rect(0, 0, 400, 300));

    expectInt("columnCount", v.columnCount(), 0);
    expectInt("firstVisibleRow", v.firstVisibleRow(), -1);
    expectInt("lastVisibleRow", v.lastVisibleRow(), -1);
    expectInt("firstVisibleColumn", v.firstVisibleColumn(), -1);
    expectInt("contentSize.h", v.contentSize().h, 0);
    check(v.rowRect(0).isEmpty(), "rowRect(0) 空", "empty");
    check(v.cellRect(0, 0).isEmpty(), "cellRect(0,0) 空", "empty");
    expectInt("rowIndexAt(10)", v.rowIndexAt(10), -1);

    DisplayList cmds;
    DisplayListCanvas c(cmds, Rect(0, 0, 400, 300), 1.0f);
    v.paintTree(c);
    check(cmds.size() <= 4, "空表指令数 <= 4", "cmds=" + std::to_string(cmds.size()));
    expectInt("空表常驻控件", v.liveChildren(), 0);
}

// ---- 2. 度量：行高/列宽/内容尺寸/可见区间 ----
void testMetrics() {
    std::printf("\n[2] 度量与可见区间（5 万行 × 6 列）\n");
    VectorTableModel m;
    TestTable v;
    setupBig(v, m);

    const int r = v.rowHeight();
    check(r >= 26, "行高按 DPI 换算不小于 26", "rowH=" + std::to_string(r));
    check(v.columnWidth(0) >= 120, "列宽按 DPI 换算不小于 120",
          "w=" + std::to_string(v.columnWidth(0)));
    expectInt("totalColumnWidth", v.totalColumnWidth(), 6 * v.columnWidth(0));
    expectInt("contentSize.h", v.contentSize().h, 50000 * r);

    // 视口 = 控件宽 -(7+3)dpx 的滚动条预留，高不变
    const Rect vp = v.viewport();
    check(vp.h == 600, "视口高 600", "vp.h=" + std::to_string(vp.h));

    expectInt("firstVisibleRow@top", v.firstVisibleRow(), 0);
    expectInt("lastVisibleRow@top", v.lastVisibleRow(), (600 - 1) / r);
    expectInt("maximumScrollY", v.maximumScrollY(), 50000 * r - 600);
    check(v.contentSize().w >= vp.w, "内容宽度不小于视口", "w=" + std::to_string(v.contentSize().w));

    // 单格矩形：第 3 行第 1 列
    const Rect c31 = v.cellRect(3, 1);
    expectInt("cellRect(3,1).x", c31.x, v.columnWidth(0));
    expectInt("cellRect(3,1).y", c31.y, 3 * r);
    expectInt("cellRect(3,1).w", c31.w, v.columnWidth(1));
    expectInt("cellRect(3,1).h", c31.h, r);
}

// ---- 3. 滚到中间：定位仍是 O(1)，画的行数只跟视口有关 ----
void testScrollMid() {
    std::printf("\n[3] 滚到中间（50 万行 × 6 列）\n");
    VectorTableModel m;
    TestTable v;
    setupBig(v, m, 500000);

    const int r = v.rowHeight();
    v.setScrollOffset(0, 4000000);
    const int first = v.firstVisibleRow();
    const int last = v.lastVisibleRow();
    expectInt("firstVisibleRow", first, 4000000 / r);
    expectInt("lastVisibleRow", last, std::min(500000 - 1, (4000000 + 599) / r));
    check(last - first + 1 <= 30, "可见行数 <= 30", "n=" + std::to_string(last - first + 1));

    DisplayList cmds;
    DisplayListCanvas c(cmds, Rect(0, 0, 900, 600), 1.0f);
    v.paintTree(c);
    expectInt("paintedRows", v.paintedRows(), last - first + 1);
    check(cmds.size() < 1200, "指令数与总行数无关", "cmds=" + std::to_string(cmds.size()));
    expectInt("常驻控件", v.liveChildren(), 0);
}

// ---- 4. 选择：夹紧、重复不重复发、selectRow 不滚 ----
void testSelection() {
    std::printf("\n[4] 单行选择\n");
    VectorTableModel m;
    TestTable v;
    setupBig(v, m, 1000);

    int selected = 0;
    int count = 0;
    v.rowSelected.connect([&](int row) {
        selected = row;
        ++count;
    });

    v.selectRow(10);
    expectInt("selectRow(10)", v.selectedRow(), 10);
    expectInt("信号值", selected, 10);
    expectInt("信号次数", count, 1);
    expectInt("selectRow 不滚动", v.scrollY(), 0);

    v.selectRow(10);
    expectInt("重复选同一行不发信号", count, 1);

    v.selectRow(999999);
    expectInt("越界夹到末行", v.selectedRow(), 999);
    v.selectRow(-5);
    expectInt("负数清空选择", v.selectedRow(), -1);

    v.setSelectionMode(TableView::SelectionMode::None);
    v.selectRow(3);
    expectInt("None 模式下 selectRow 仍可编程设置", v.selectedRow(), 3);
}

// ---- 4b. 选中行指示条：最左可视列左缘 2dp 主题色竖条 ----
void testSelectedIndicator() {
    std::printf("\n[4b] 选中行指示条\n");
    VectorTableModel m;
    TestTable v;
    setupBig(v, m, 1000);

    const auto findBar = [&](const DisplayList& list, int y, int x, int w) {
        for (const auto& cmd : list.cmds) {
            if (cmd.type != CmdType::FillRect) continue;
            if (cmd.rect.x != x || cmd.rect.y != y || cmd.rect.w != w) continue;
            if (cmd.color.r == v.theme().accent.r && cmd.color.g == v.theme().accent.g &&
                cmd.color.b == v.theme().accent.b)
                return true;
        }
        return false;
    };

    // 没选中的时候不该有竖条
    DisplayList none;
    {
        DisplayListCanvas c(none, v.rect(), 1.0f);
        v.paintTree(c);
    }
    const Rect row10 = v.rowRect(10);
    check(!findBar(none, row10.y + 1, v.scrollX(), v.dp(2)), "未选中时没有指示条", "");

    v.selectRow(10);
    DisplayList sel;
    {
        DisplayListCanvas c(sel, v.rect(), 1.0f);
        v.paintTree(c);
    }
    check(findBar(sel, row10.y + 1, v.scrollX(), v.dp(2)), "选中行左缘有 2dp 竖条",
          "x=" + std::to_string(v.scrollX()) + " w=" + std::to_string(v.dp(2)));
    // 竖条高度 = 行高 - 2（上下各内收 1px），不顶到网格线上
    bool heightOk = false;
    for (const auto& cmd : sel.cmds) {
        if (cmd.type != CmdType::FillRect || cmd.rect.x != v.scrollX() || cmd.rect.y != row10.y + 1) continue;
        if (cmd.color.r == v.theme().accent.r && cmd.rect.h == row10.h - 2) heightOk = true;
    }
    check(heightOk, "竖条上下各内收 1px", "h=" + std::to_string(row10.h - 2));

    // 横向滚动后仍贴在最左可视列左缘（= 视口左边界 scrollX）
    v.setScrollOffset(300, v.scrollY());
    DisplayList scrolled;
    {
        DisplayListCanvas c(scrolled, v.rect(), 1.0f);
        v.paintTree(c);
    }
    check(findBar(scrolled, row10.y + 1, v.scrollX(), v.dp(2)), "横向滚动后仍贴左缘",
          "x=" + std::to_string(v.scrollX()));
    v.setScrollOffset(0, v.scrollY());

    // 取消选择后消失
    v.selectRow(-1);
    DisplayList cleared;
    {
        DisplayListCanvas c(cleared, v.rect(), 1.0f);
        v.paintTree(c);
    }
    check(!findBar(cleared, row10.y + 1, v.scrollX(), v.dp(2)), "取消选中后指示条消失", "");
}

// ---- 5. 键盘：从无选择开始，End 滚到底 ----
void testKeyboard() {
    std::printf("\n[5] 键盘\n");
    VectorTableModel m;
    TestTable v;
    setupBig(v, m, 50000);

    KeyEvent down(Key_Down, NoModifier, "");
    v.keyPressEvent(down);
    expectInt("Key_Down 从顶部选第一行", v.selectedRow(), v.firstVisibleRow());
    check(down.isAccepted(), "Key_Down 被接受", "accepted");

    KeyEvent end(Key_End, NoModifier, "");
    v.keyPressEvent(end);
    expectInt("Key_End 选末行", v.selectedRow(), 49999);
    expectInt("Key_End 滚到底", v.scrollY(), v.maximumScrollY());

    KeyEvent home(Key_Home, NoModifier, "");
    v.keyPressEvent(home);
    expectInt("Key_Home 选首行", v.selectedRow(), 0);
    expectInt("Key_Home 滚回顶", v.scrollY(), 0);

    KeyEvent up(Key_Up, NoModifier, "");
    v.keyPressEvent(up);
    expectInt("首行再按上不越界", v.selectedRow(), 0);

    KeyEvent pgdn(Key_PageDown, NoModifier, "");
    v.keyPressEvent(pgdn);
    check(v.selectedRow() > 0, "PageDown 翻一屏", "row=" + std::to_string(v.selectedRow()));
}

// ---- 6. 鼠标：点哪行选哪行，按下松开同行才算 click ----
void testMouse() {
    std::printf("\n[6] 鼠标\n");
    VectorTableModel m;
    TestTable v;
    setupBig(v, m, 1000);

    const int r = v.rowHeight();
    int clicks = 0;
    v.rowClicked.connect([&](int) { ++clicks; });

    MouseEvent press(MouseAction::MousePress, Point(40, 2 * r + r / 2), Point(0, 0), MouseButton::Left,
                     LeftButton, 0, NoModifier);
    check(v.mousePressEvent(press), "行内按下被接受", "true");
    expectInt("点第 3 行", v.selectedRow(), 2);

    MouseEvent release(MouseAction::MouseRelease, Point(40, 2 * r + r / 2), Point(0, 0), MouseButton::Left,
                       LeftButton, 0, NoModifier);
    v.mouseReleaseEvent(release);
    expectInt("同行松开算 click", clicks, 1);

    // 滚动 10 行后点视口第一行：要落到内容第 10 行（坐标换算含滚动量）
    v.setScrollOffset(0, 10 * r);
    MouseEvent scrolled(MouseAction::MousePress, Point(40, r / 2), Point(0, 0), MouseButton::Left,
                        LeftButton, 0, NoModifier);
    v.mousePressEvent(scrolled);
    expectInt("滚动后点视口第一行", v.selectedRow(), 10);
}

// ---- 7. 换模型：旧模型的信号必须断干净 ----
void testModelSwitch() {
    std::printf("\n[7] 换模型\n");
    VectorTableModel a;
    VectorTableModel b;
    TestTable v;
    a.setColumnCount(3);
    a.setRowCount(100);
    b.setColumnCount(2);
    b.setRowCount(7);
    v.setModel(&a);
    v.setGeometry(Rect(0, 0, 600, 400));
    v.selectRow(5);
    const int resets0 = v.modelResets();

    v.setModel(&b);
    expectInt("换模型后选择清空", v.selectedRow(), -1);
    expectInt("列数跟新模型", v.columnCount(), 2);
    expectInt("内容高跟新模型", v.contentSize().h, 7 * v.rowHeight());

    a.setCell(0, 0, "旧模型不该再通知");
    expectInt("旧模型 changed 已断开", v.modelResets(), resets0);
    expectInt("旧模型 cellChanged 已断开", v.repaintedCells(), 0);

    b.setCell(1, 1, "新值");
    expectInt("新模型 cellChanged 有通知", v.repaintedCells(), 1);

    v.setModel(nullptr);
    expectInt("setModel(nullptr) 后列数", v.columnCount(), 0);
    expectInt("setModel(nullptr) 后内容高", v.contentSize().h, 0);
}

// ---- 8. 单格失效：值没变不发通知，也不脏 ----
void testCellChanged() {
    std::printf("\n[8] 单格失效\n");
    VectorTableModel m;
    TestTable v;
    setupBig(v, m, 1000);

    m.setCell(1, 1, "x");
    expectInt("一次真变化", v.repaintedCells(), 1);
    m.setCell(1, 1, "x");
    expectInt("同值不脏", v.repaintedCells(), 1);

    m.setRow(2, {"a", "b", "c", "d", "e", "f"});
    expectInt("setRow 六格", v.repaintedCells(), 7);

    m.setCell(5000, 0, "越界被丢弃");
    expectInt("越界不多发", v.repaintedCells(), 7);
}

// ---- 9. 表头：钉在顶上、不占行号、点它不选行 ----
void testHeader() {
    std::printf("\n[9] 表头\n");
    VectorTableModel m;
    m.setHeaders({"编号", "名称", "数量"});
    m.setRowCount(100);
    TestTable v;
    v.setModel(&m);
    v.setRowHeight(26);
    v.setColumnWidths({100, 100, 100});
    v.setGeometry(Rect(0, 0, 600, 400));

    check(v.headerVisible(), "有表头文字就自动显示", "visible");
    const int hh = v.headerHeight();
    const int r = v.rowHeight();
    check(hh == v.dp(30), "表头高 = dp(30)", "hh=" + std::to_string(hh));
    expectInt("contentSize.h 含表头", v.contentSize().h, 100 * r + hh);
    expectInt("第 0 行 y 让开表头", v.cellRect(0, 0).y, hh);
    expectInt("lastVisibleRow 按表体算", v.lastVisibleRow(), (400 - 1 - hh) / r);
    expectInt("滚动 0 时第一行仍是 0", v.firstVisibleRow(), 0);

    int clicked = -1;
    v.headerClicked.connect([&](int c) { clicked = c; });
    MouseEvent press(MouseAction::MousePress, Point(v.columnWidth(0) + 40, hh / 2), Point(0, 0),
                     MouseButton::Left, LeftButton, 0, NoModifier);
    check(v.mousePressEvent(press), "点表头被接受", "true");
    expectInt("命中第 1 列", clicked, 1);
    expectInt("点表头不选行", v.selectedRow(), -1);

    v.setHeaderVisible(false);
    expectInt("关表头后高度归零", v.headerHeight(), 0);
    expectInt("关表头后内容高", v.contentSize().h, 100 * r);
    v.setHeaderVisible(true);
    expectInt("再打开", v.headerHeight(), hh);
}

// ---- 10. 列宽拖拽（Qt QHeaderView 语义）：只改被拖的那一列，右边的列整体平移 ----
void testColumnResize() {
    std::printf("\n[10] 列宽拖拽（Qt 语义）\n");
    VectorTableModel m;
    m.setHeaders({"A", "B", "C"});
    m.setRowCount(50);
    TestTable v;
    v.setModel(&m);
    v.setColumnWidths({100, 100, 100});
    v.setGeometry(Rect(0, 0, 600, 400));
    v.setStretchLastColumn(false);   // 这条测拖拽本身，不要铺满改宽度

    const int hh = v.headerHeight();
    const int w0 = v.columnWidth(0);
    const int c1 = v.columnWidth(1);
    const int c2 = v.columnWidth(2);
    const int total0 = v.totalColumnWidth();
    const int midY = hh / 2;

    MouseEvent down(MouseAction::MousePress, Point(w0, midY), Point(0, 0), MouseButton::Left, LeftButton, 0,
                    NoModifier);
    check(v.mousePressEvent(down), "按在列边界上被接受", "true");

    MouseEvent mv1(MouseAction::MouseMove, Point(w0 + 40, midY), Point(0, 0), MouseButton::Left, LeftButton, 0,
                   NoModifier);
    v.mouseMoveEvent(mv1);
    expectInt("拖 +40", v.columnWidth(0), w0 + 40);
    expectInt("右邻宽度不变（Qt：不做左加右减）", v.columnWidth(1), c1);
    expectInt("后面的列宽度也不变", v.columnWidth(2), c2);
    expectInt("整表总宽跟着 +40", v.totalColumnWidth(), total0 + 40);

    MouseEvent mv2(MouseAction::MouseMove, Point(w0 + 20, midY), Point(0, 0), MouseButton::Left, LeftButton, 0,
                   NoModifier);
    v.mouseMoveEvent(mv2);
    expectInt("回拖到 +20 不累计", v.columnWidth(0), w0 + 20);

    MouseEvent mv3(MouseAction::MouseMove, Point(-5000, midY), Point(0, 0), MouseButton::Left, LeftButton, 0,
                   NoModifier);
    v.mouseMoveEvent(mv3);
    check(v.columnWidth(0) == v.dp(24), "撞到下限 = dp(24)", "w=" + std::to_string(v.columnWidth(0)));
    expectInt("撞下限时右邻不动", v.columnWidth(1), c1);

    int rcol = -1;
    int rw = 0;
    v.columnResized.connect([&](int c, int w) {
        rcol = c;
        rw = w;
    });
    MouseEvent up(MouseAction::MouseRelease, Point(0, midY), Point(0, 0), MouseButton::Left, LeftButton, 0,
                  NoModifier);
    check(v.mouseReleaseEvent(up), "松手被接受", "true");
    expectInt("发信号的列号", rcol, 0);
    expectInt("发信号的宽度", rw, v.columnWidth(0));

    // 拖得很宽之后，横向滚动条该自己亮起来；收窄回来又该收掉
    v.setColumnWidth(0, 700);
    check(v.totalColumnWidth() > v.viewport().w, "列变宽后内容超视口", "total=" + std::to_string(v.totalColumnWidth()));
    check(v.horizontalBarShown(), "横向滚动条自动出现", "on");
    v.setColumnWidth(0, 100);
    check(!v.horizontalBarShown(), "收窄后自动收起", "off");
}

void headerMouse(TestTable& v, MouseAction action, int x, int buttons = LeftButton) {
    MouseEvent e(action, Point(x, v.headerHeight() / 2), Point(),
                 action == MouseMove ? MouseButton::None : MouseButton::Left,
                 action == MouseRelease ? 0 : buttons, 0, NoModifier);
    v.sendEvent(e);
}

void testHeaderResizeDrag() {
    VectorTableModel m;
    m.setHeaders({"A", "B", "C"});
    TestTable v;
    v.setGeometry(Rect(0, 0, 240, 200));
    v.setModel(&m);
    v.setColumnWidths({120, 120, 120});
    v.setScrollOffset(v.maximumScrollX(), 0);
    const int edge = 240 - v.scrollX();
    headerMouse(v, MousePress, edge);
    headerMouse(v, MouseMove, edge - 20);
    expectInt("最右端缩窄后滚动范围收缩", v.scrollX(), 100);
    headerMouse(v, MouseMove, edge - 20);
    expectInt("鼠标没动，不能因滚动量变化继续缩窄", v.columnWidth(1), 100);
    headerMouse(v, MouseRelease, edge - 15);
    expectInt("松手使用最终位置", v.columnWidth(1), 105);

    v.setScrollOffset(0, 0);
    v.setColumnWidths({100, 32, 100});
    v.setFilterEnabled(true);
    int filters = 0;
    v.filterClicked.connect([&](int) { ++filters; });
    headerMouse(v, MousePress, 100);
    headerMouse(v, MouseMove, 110);
    headerMouse(v, MouseRelease, 110);
    expectInt("窄列漏斗不抢前列分隔线", filters, 0);
    expectInt("开启筛选仍能拖动前列", v.columnWidth(0), 110);
    headerMouse(v, MousePress, 110);
    headerMouse(v, MouseMove, 130, 0);
    expectInt("丢失左键后移动不再调整列宽", v.columnWidth(0), 110);

    struct ScaledTable : TestTable {
        float scaleFactor() const override { return 1.5f; }
    } scaled;
    scaled.setGeometry(Rect(0, 0, 600, 300));
    scaled.setModel(&m);
    scaled.setColumnWidths({100, 100, 100});
    headerMouse(scaled, MousePress, 150);
    headerMouse(scaled, MouseMove, 151);
    expectInt("150% 缩放下拖动 1 个设备像素", scaled.columnWidth(0), 151);
    headerMouse(scaled, MouseRelease, 151);
    scaled.resizeSections();
    expectInt("重新布局后保留拖动精度", scaled.columnWidth(0), 151);
}

void testColumnMove() {
    struct TrackingModel : VectorTableModel {
        std::vector<int> painted;
        void cellPaint(int row, int col, Canvas&, const Rect&, const CellState&) override {
            if (row == 0) painted.push_back(col);
        }
    } m;
    m.setHeaders({"A", "B", "C"});
    m.setRowCount(2);
    m.setRow(0, {"2", "b", "x"});
    m.setRow(1, {"1", "a", "y"});
    TestTable v;
    v.setGeometry(Rect(0, 0, 400, 200));
    v.setModel(&m);
    v.setColumnWidths({100, 80, 120});
    int moves = 0, moved = -1, from = -1, to = -1, clicks = 0, resized = -1, filter = -1;
    v.columnMoved.connect([&](int col, int oldIndex, int newIndex) {
        ++moves;
        moved = col;
        from = oldIndex;
        to = newIndex;
    });
    v.headerClicked.connect([&](int) { ++clicks; });
    v.columnResized.connect([&](int col, int) { resized = col; });
    v.filterClicked.connect([&](int col) { filter = col; });
    auto drag = [&](int x, int end) {
        headerMouse(v, MousePress, x);
        headerMouse(v, MouseMove, end);
        headerMouse(v, MouseRelease, end);
    };
    check(!v.columnsMovable(), "默认禁止换序", "off");
    v.setColumnsMovable(true);
    headerMouse(v, MousePress, 20);
    headerMouse(v, MouseMove, 235);
    expectInt("拖动途中不排序", clicks, 0);
    expectInt("松手前不改变顺序", v.logicalColumnIndex(0), 0);
    DisplayList cmds;
    DisplayListCanvas canvas(cmds, v.rect(), 1.0f);
    v.paintTree(canvas);
    headerMouse(v, MouseRelease, 235);
    expectInt("换序不触发点击", clicks, 0);
    expectInt("换序不触发排序", v.sortColumn(), -1);
    check(moves == 1 && moved == 0 && from == 0 && to == 2, "换序只发一次正确的列号和位置", "0 -> 2");
    check(v.logicalColumnIndex(0) == 1 && v.logicalColumnIndex(1) == 2 && v.visualColumnIndex(0) == 2,
          "显示顺序 B C A", "1 2 0");
    expectInt("重排后 A 的位置", v.cellRect(0, 0).x, 200);
    expectInt("重排后 C 的命中", v.columnIndexAt(80), 2);
    expectInt("重排后 A 的命中", v.columnIndexAt(200), 0);
    check(m.cellText(0, 0) == "2", "模型数据未交换", "A");
    m.painted.clear();
    v.paintTree(canvas);
    check(m.painted == std::vector<int>{1, 2, 0}, "表体按显示顺序绘制", "B C A");

    drag(220, 222);
    expectInt("轻微抖动仍是单击", clicks, 1);
    expectInt("点击末列按模型 A 排序", v.sortColumn(), 0);
    expectInt("排序不重置顺序", v.logicalColumnIndex(2), 0);
    v.setFilterEnabled(true);
    drag(80 - 33, 80 - 33);
    expectInt("漏斗命中模型 B", filter, 1);
    drag(80, 90);
    expectInt("移动后的分隔线调整 B", resized, 1);
    expectInt("B 的新宽度", v.columnWidth(1), 90);
    expectInt("拖宽不换序", moves, 1);
    expectInt("拖宽不排序", clicks, 1);

    v.setSelectionMode(TableView::SelectionMode::Range);
    v.selectRange({0, 1, 0, 1});
    KeyEvent right(Key_Right, ShiftModifier, "");
    v.keyPressEvent(right);
    check(v.isCellSelected(0, 2) && v.isCellSelected(0, 0) && !v.isCellSelected(0, 1),
          "向右扩选相邻的显示列", "C A");
    v.setGeometry(Rect(0, 0, 150, 200));
    v.setScrollOffset(140, 0);
    expectInt("横滚后首列", v.firstVisibleColumn(), 2);
    expectInt("横滚后末列", v.lastVisibleColumn(), 0);
    m.painted.clear();
    v.paintTree(canvas);
    check(m.painted == std::vector<int>{2, 0}, "横滚后只画可见列", "C A");
    drag(90, 10);
    check(moves == 2 && moved == 0 && from == 2 && to == 1, "横滚后从右向左换序", "B A C");

    v.setGeometry(Rect(0, 0, 400, 200));
    v.setStretchLastSection(true);
    v.setEditable(true);
    check(v.beginEdit(0, 1), "换序前开始编辑 B", "ok");
    drag(15, 260);
    expectInt("铺满跟随显示末列 B", v.columnWidth(1), v.viewport().w - 220);
    expectInt("原末列 C 恢复设计宽度", v.columnWidth(2), 120);
    check(v.editColumn() == 1 && v.hitTestContent(Point(230, v.headerHeight() + 5)),
          "编辑框跟随 B 到新位置", "ok");
    v.cancelEdit();
    headerMouse(v, MousePress, 15);
    headerMouse(v, MouseMove, 260);
    KeyEvent esc(Key_Escape, NoModifier, "");
    v.keyPressEvent(esc);
    headerMouse(v, MouseRelease, 260);
    expectInt("Esc 取消换序", moves, 3);
    v.setColumnsMovable(false);
    v.setClickSortEnabled(false);
    drag(15, 260);
    expectInt("禁用后不再拖动换序", moves, 3);
    expectInt("禁用后保留顺序", v.logicalColumnIndex(2), 1);
    m.setColumnCount(2);
    expectInt("列数变化后恢复模型顺序", v.logicalColumnIndex(1), 1);
    expectInt("非法显示序号", v.logicalColumnIndex(2), -1);
    expectInt("非法模型列号", v.visualColumnIndex(-1), -1);

    v.setColumnsMovable(true);
    v.setFilterEnabled(false);
    v.setStretchLastSection(false);
    m.setRowCount(20);
    v.beginEdit(0, 0);
    v.setScrollOffset(0, v.headerHeight());
    check(!v.childAt(Point(20, 10)), "滚到表头下方的编辑框不拦截拖动", "ok");
    drag(20, 150);
    expectInt("换模型前拖动 A", v.logicalColumnIndex(0), 1);
    headerMouse(v, MousePress, 20);
    headerMouse(v, MouseMove, 150);
    v.setColumnsMovable(false);
    headerMouse(v, MouseRelease, 150);
    expectInt("拖动中禁用取消本次操作", v.logicalColumnIndex(0), 1);
    VectorTableModel replacement;
    replacement.setHeaders({"X", "Y"});
    v.setModel(&replacement);
    expectInt("相同列数的新模型也使用初始顺序", v.logicalColumnIndex(0), 0);
    v.setModel(nullptr);
}

// ---- 10b. 列宽模式：对齐 QHeaderView::ResizeMode ----
void testResizeModes() {
    std::printf("\n[10b] 列宽模式（Qt ResizeMode）\n");
    VectorTableModel m;
    m.setHeaders({"A", "B", "C"});
    m.setRowCount(5);
    TestTable v;
    v.setModel(&m);
    v.setColumnWidths({100, 100, 100});
    v.setGeometry(Rect(0, 0, 600, 300));
    const int vp = v.viewport().w;

    // 1) 默认 Interactive：就是设计宽度，右边留空（Qt 默认不铺满）
    expectInt("默认模式 = Interactive", static_cast<int>(v.defaultResizeMode()),
              static_cast<int>(TableView::ResizeMode::Interactive));
    expectInt("Interactive 保持设计宽度", v.totalColumnWidth(), 300);

    // 2) stretchLastSection：末列吃掉剩下的全部，前面两列不动
    v.setStretchLastSection(true);
    expectInt("末列铺满总宽=视口宽", v.totalColumnWidth(), vp);
    expectInt("末列模式不动前面的列", v.columnWidth(0), 100);
    check(v.columnWidth(2) == vp - 200, "差量全给末列", std::to_string(v.columnWidth(2)));
    v.setStretchLastSection(false);

    // 3) 单列 Stretch：这一列吃掉剩余；两列 Stretch 就平分
    v.setColumnResizeMode(1, TableView::ResizeMode::Stretch);
    expectInt("Stretch 段吃掉剩余空间", v.columnWidth(1), vp - 200);
    v.setColumnResizeMode(2, TableView::ResizeMode::Stretch);
    {
        const int rest = vp - 100;             // 留给两个 Stretch 段
        const int a = v.columnWidth(1);
        const int b = v.columnWidth(2);
        check(a == rest / 2 || a == rest - rest / 2, "两个 Stretch 段平分",
              std::to_string(a) + "/" + std::to_string(b));
        expectInt("两个 Stretch 段合计填满", a + b, rest);
    }
    // 代码改不了 Stretch 段的宽度（Qt 同口径）
    v.setColumnWidth(1, 50);
    check(v.columnWidth(1) >= 200, "Stretch 段忽略 setColumnWidth", std::to_string(v.columnWidth(1)));

    // 4) Fixed：用户拖不动（按边界会被当成点表头）
    v.setResizeMode(TableView::ResizeMode::Interactive);
    v.setColumnResizeMode(0, TableView::ResizeMode::Fixed);
    {
        int clicked = 0;
        v.headerClicked.connect([&](int) { ++clicked; });
        const int w0 = v.columnWidth(0);
        const int midY = v.headerHeight() / 2;
        MouseEvent down(MouseAction::MousePress, Point(w0, midY), Point(0, 0), MouseButton::Left, LeftButton, 0,
                        NoModifier);
        v.mousePressEvent(down);
        expectInt("Fixed 列边界不给拖拽（退化成点表头）", clicked, 1);
        MouseEvent up(MouseAction::MouseRelease, Point(w0, midY), Point(0, 0), MouseButton::Left, LeftButton, 0,
                      NoModifier);
        v.mouseReleaseEvent(up);
    }

    // 5) 上限：setMaximumSectionSize 对所有模式生效（Stretch 除外）
    v.setMaximumSectionSize(150);
    v.setColumnWidth(0, 400);
    expectInt("上限夹住列宽", v.columnWidth(0), v.dp(150));
    v.setMaximumSectionSize(-1);
    v.setColumnWidth(0, 400);
    expectInt("取消上限后放开", v.columnWidth(0), v.dp(400));

    // 6) ResizeToContents：跟着内容走（长文本列更宽）
    {
        VectorTableModel t;
        t.setHeaders({"x", "y"});
        t.setRowCount(3);
        t.setColumnCount(2);
        t.setCell(0, 0, "短");
        t.setCell(0, 1, "很长很长很长很长很长很长");
        TestTable w;
        w.setModel(&t);
        w.setGeometry(Rect(0, 0, 600, 300));
        w.setResizeMode(TableView::ResizeMode::ResizeToContents);
        check(w.columnWidth(1) > w.columnWidth(0), "ResizeToContents 让长文本列更宽",
              std::to_string(w.columnWidth(0)) + "/" + std::to_string(w.columnWidth(1)));
    }
}

// ---- 11. 横向滚动：夹紧、可见列跟着滚 ----
void testHorizontalScroll() {
    std::printf("\n[11] 横向滚动\n");
    VectorTableModel m;
    m.setColumnCount(10);
    m.setRowCount(20);
    TestTable v;
    v.setModel(&m);
    v.setColumnWidths(std::vector<int>(10, 100));   // 10 列 ×100dp，600 宽放不下
    v.setGeometry(Rect(0, 0, 600, 400));

    check(v.horizontalBarShown(), "内容宽于视口 → 横条存在", "on");
    const int maxX = v.maximumScrollX();
    expectInt("maximumScrollX", maxX, v.totalColumnWidth() - v.viewport().w);

    v.setScrollOffset(999999, 0);
    expectInt("滚到尽头夹紧", v.scrollX(), maxX);
    check(v.lastVisibleColumn() == v.columnCount() - 1, "末列可见", "col=" + std::to_string(v.lastVisibleColumn()));
    v.scrollBy(-999999, 0);
    expectInt("往回也是夹紧到 0", v.scrollX(), 0);
    expectInt("回到起点第一列可见", v.firstVisibleColumn(), 0);

    v.setScrollOffset(maxX, 0);
    check(v.firstVisibleColumn() > 0, "滚到右端首列已不可见", "first=" + std::to_string(v.firstVisibleColumn()));
}

// ---- 12. 框选：按下拖出矩形、Shift+方向键扩、无 Shift 折叠 ----
void testRangeSelection() {
    std::printf("\n[12] 框选\n");
    VectorTableModel m;
    m.setRowCount(200);
    m.setColumnCount(5);
    TestTable v;
    v.setSelectionMode(TableView::SelectionMode::Range);
    v.setModel(&m);
    v.setRowHeight(26);
    v.setColumnWidths(std::vector<int>(5, 100));
    v.setGeometry(Rect(0, 0, 600, 400));

    int emitted = 0;
    v.rangeChanged.connect([&](int, int, int, int) { ++emitted; });

    const int r = v.rowHeight();
    const int y0 = 2 * r + r / 2;
    MouseEvent down(MouseAction::MousePress, Point(40, y0), Point(0, 0), MouseButton::Left, LeftButton, 0,
                    NoModifier);
    v.mousePressEvent(down);
    TableView::CellRange s = v.selection();
    check(s.valid() && s.top == 2 && s.bottom == 2 && s.left == 0 && s.right == 0, "按下得到单格",
          "r=" + std::to_string(s.top) + "," + std::to_string(s.left));

    MouseEvent mv(MouseAction::MouseMove, Point(250, 4 * r + r / 2), Point(0, 0), MouseButton::Left, LeftButton, 0,
                  NoModifier);
    v.mouseMoveEvent(mv);
    s = v.selection();
    check(s.top == 2 && s.bottom == 4 && s.left == 0 && s.right == 2, "拖出 3×3 矩形",
          "rows " + std::to_string(s.top) + "-" + std::to_string(s.bottom) + " cols " +
              std::to_string(s.left) + "-" + std::to_string(s.right));
    check(v.isCellSelected(3, 1) && v.isCellSelected(2, 0) && !v.isCellSelected(1, 1) && !v.isCellSelected(3, 3),
          "isCellSelected 与矩形一致", "ok");
    MouseEvent up(MouseAction::MouseRelease, Point(250, 4 * r + r / 2), Point(0, 0), MouseButton::Left,
                  LeftButton, 0, NoModifier);
    v.mouseReleaseEvent(up);
    expectInt("rangeChanged 有通知", emitted > 0 ? 1 : 0, 1);

    // Shift+Down 从现在的锚点 (2,0) 往下拉
    KeyEvent shiftDown(Key_Down, ShiftModifier, "");
    v.keyPressEvent(shiftDown);
    s = v.selection();
    check(s.top == 2 && s.bottom == 5 && s.left == 0, "Shift+Down 扩展到底部",
          "bottom=" + std::to_string(s.bottom));

    KeyEvent plainLeft(Key_Left, NoModifier, "");
    v.keyPressEvent(plainLeft);
    s = v.selection();
    check(s.top == s.bottom && s.left == s.right, "无 Shift 折叠成单格",
          "r=" + std::to_string(s.top) + "," + std::to_string(s.left));

    // 编程接口：选中范围可以直接塞
    v.selectRange(TableView::CellRange{10, 1, 12, 3});
    check(v.isCellSelected(11, 2) && !v.isCellSelected(9, 2), "selectRange 生效", "ok");
}

// ---- 13. 单元格编辑：编辑态才建控件，提交写回 Model，取消不写 ----
void testRangeAutoScroll() {
    std::puts("[12b] range auto scroll: 8 directions, frozen and variable heights");
    VectorTableModel model;
    model.setHeaders(std::vector<std::string>(12, "header"));
    model.setRowCount(100);
    for (int r = 0; r < 100; r += 4) model.setCell(r, 2, std::string(60, 'X'));
    const auto pointer = [](TestTable& t, MouseAction action, Point p, int buttons = LeftButton) {
        MouseEvent e(action, p, Point(), action == MouseMove ? MouseButton::None : MouseButton::Left,
                     action == MouseRelease ? 0 : buttons, 0, NoModifier);
        t.sendEvent(e);
    };
    const auto same = [](const TableView::CellRange& a, const TableView::CellRange& b) {
        return a.top == b.top && a.bottom == b.bottom && a.left == b.left && a.right == b.right;
    };
    for (int x : {-1, 0, 1}) for (int y : {-1, 0, 1}) {
        if (!x && !y) continue;
        Window host("Auto scroll");
        host.resize(600, 350);
        auto& t = *new TestTable();
        host.addChild(&t);
        t.setGeometry(Rect(0, 0, 355, 220));
        t.setSelectionMode(TableView::SelectionMode::Range);
        t.setModel(&model);
        t.setColumnWidths(std::vector<int>(12, 82));
        t.setCellWrap(true);
        t.setAutoRowHeight(true);
        t.setFrozenColumnCount(1);
        t.setScrollOffset(300, 800);
        const Point start(170, 110);
        const Point outside(x < 0 ? -50 : x ? t.viewport().w + 50 : start.x,
                            y < 0 ? -50 : y ? t.viewport().h + 50 : start.y);
        pointer(t, MousePress, start);
        host.setMouseGrab(&t);
        const auto anchor = t.selection();
        pointer(t, MouseMove, outside);
        const Point before(t.scrollX(), t.scrollY());
        t.advanceRangeScroll();
        const Point step(t.scrollX(), t.scrollY());
        for (int i = 0; i < 6; ++i) t.advanceRangeScroll();
        const auto current = t.selection();
        const int hitRow = t.rowIndexAt(std::clamp(outside.y, t.headerHeight(), t.viewport().h - 1) + t.scrollY());
        const int hitCol = t.visualColumnIndex(t.columnIndexAt(
            std::clamp(outside.x, 0, t.viewport().w - 1) + t.scrollX()));
        check((x ? x * (step.x - before.x) > 0 && x * (t.scrollX() - step.x) > 0 : t.scrollX() == before.x) &&
              (y ? y * (step.y - before.y) > 0 && y * (t.scrollY() - step.y) > 0 : t.scrollY() == before.y),
              "静止越界持续滚动", std::to_string(x) + "," + std::to_string(y));
        check(current.valid() && current.left == std::min(anchor.left, hitCol) &&
              current.right == std::max(anchor.right, hitCol) && current.top == std::min(anchor.top, hitRow) &&
              current.bottom == std::max(anchor.bottom, hitRow), "拖动终点等于边界格", "frozen + wrap");
        if (y < 0) host.setMouseGrab(nullptr);
        else if (y > 0) pointer(t, MouseRelease, outside);
        else if (x < 0) pointer(t, MouseMove, outside, 0);
        else t.setModel(nullptr);
        const Point stopped(t.scrollX(), t.scrollY());
        const auto finalSelection = t.selection();
        for (int i = 0; i < 10; ++i) t.advanceRangeScroll();
        check(t.scrollX() == stopped.x && t.scrollY() == stopped.y && same(finalSelection, t.selection()),
              "停止后再推进十次", "selection + offset");
    }
    TestTable ends;
    ends.setGeometry(Rect(0, 0, 270, 160));
    ends.setModel(&model);
    ends.setSelectionMode(TableView::SelectionMode::Range);
    pointer(ends, MousePress, Point(150, 65));
    pointer(ends, MouseMove, Point(800, 800));
    for (int i = 0; i < 120; ++i) ends.advanceRangeScroll();
    check(ends.selection().bottom == 99 && ends.selection().right == 11 &&
          ends.scrollY() == ends.maximumScrollY(), "拖至最后一格", "99,11");
    pointer(ends, MouseMove, Point(-500, -500));
    for (int i = 0; i < 120; ++i) ends.advanceRangeScroll();
    check(ends.selection().top == 0 && ends.selection().left == 0 && !ends.scrollY() && !ends.scrollX(),
          "拖回首格", "0,0");
    pointer(ends, MouseMove, Point(600, 600)); // 让析构处理尚未触发的定时器
}

void testEdit() {
    std::printf("\n[13] 单元格编辑\n");
    VectorTableModel m;
    m.setColumnCount(3);
    m.setRowCount(50);
    m.setCell(0, 0, "DN-100000");
    TestTable v;
    v.setModel(&m);
    v.setRowHeight(26);
    v.setColumnWidths({120, 120, 120});
    v.setGeometry(Rect(0, 0, 500, 400));

    check(!v.beginEdit(0, 0), "默认只读：拒绝进入编辑", "false");
    v.setEditable(true);

    int started = 0;
    v.editStarted.connect([&](int, int) { ++started; });
    check(v.beginEdit(0, 0), "进入编辑", "true");
    expectInt("editStarted 通知", started, 1);
    check(v.isEditing(), "isEditing", "true");
    expectInt("编辑态常驻子控件", v.liveChildren(), 1);
    expectInt("editRow", v.editRow(), 0);

    std::string committed;
    v.editCommitted.connect([&](int, int, const std::string& s) { committed = s; });

    // 找到那个编辑框，改内容
    LineEdit* ed = nullptr;
    for (Widget* c : v.children()) ed = dynamic_cast<LineEdit*>(c);
    check(ed != nullptr, "编辑框是 LineEdit", ed ? "ok" : "null");
    if (ed) ed->setText("DN-999999");
    v.commitEdit();
    check(!v.isEditing(), "提交后退出编辑", "true");
    expectInt("提交后常驻子控件", v.liveChildren(), 0);
    check(std::string(m.cell(0, 0)) == "DN-999999", "值写回 Model", std::string(m.cell(0, 0)));
    check(committed == "DN-999999", "editCommitted 带新文本", committed);

    // 取消：不写回
    v.beginEdit(0, 0);
    for (Widget* c : v.children()) ed = dynamic_cast<LineEdit*>(c);
    if (ed) ed->setText("XXX");
    v.cancelEdit();
    check(std::string(m.cell(0, 0)) == "DN-999999", "取消不改数据", std::string(m.cell(0, 0)));
    expectInt("取消后常驻子控件", v.liveChildren(), 0);

    // 点别处提交
    v.beginEdit(1, 1);
    for (Widget* c : v.children()) ed = dynamic_cast<LineEdit*>(c);
    if (ed) ed->setText("点别处");
    MouseEvent click(MouseAction::MousePress, Point(10, 3 * 26 + 5), Point(0, 0), MouseButton::Left, LeftButton, 0,
                     NoModifier);
    v.mousePressEvent(click);
    check(!v.isEditing(), "点别的格子自动提交", "true");
    check(std::string(m.cell(1, 1)) == "点别处", "点别处也写回", std::string(m.cell(1, 1)));

    // 只读 Model 拒绝写入
    check(!m.setCellText(99, 99, "x"), "越界写入返回 false 且不崩", "false");

    // 命中测试：编辑框是 ScrollView 里唯一的真子控件，点它必须落到它身上。
    // 不覆写 hitTestContent 的话点击会落到 TableView 上 → 编辑框失焦 → 光标不闪、
    // 选区停在"全高亮"（这就是用户报的那个"点一下光标就没了"）
    check(v.hitTestContent(Point(5, 5)) == nullptr, "非编辑态：命不中任何子控件", "null");
    check(v.beginEdit(2, 1), "再次进入编辑", "true");
    Widget* ed2 = nullptr;
    for (Widget* c : v.children()) ed2 = dynamic_cast<LineEdit*>(c);
    const Rect cell = v.cellRect(2, 1);
    check(v.hitTestContent(Point(cell.x + cell.w / 2, cell.y + cell.h / 2)) == ed2,
          "编辑态：格子中心命中的是编辑框", ed2 ? "ok" : "null");
    check(v.hitTestContent(Point(cell.x + cell.w + 40, cell.y)) == nullptr,
          "编辑态：格子右边仍是表格自己", "null");
    v.cancelEdit();
    check(v.hitTestContent(Point(cell.x + cell.w / 2, cell.y + cell.h / 2)) == nullptr,
          "退出编辑后命中回到表格", "null");

    // 焦点在编辑框上时按键不冒泡到 TableView（Window 只发给焦点控件），
    // 所以 Esc 取消 / 回车提交必须由编辑框自己接住
    v.beginEdit(3, 1);
    LineEdit* ed3 = nullptr;
    for (Widget* c : v.children()) ed3 = dynamic_cast<LineEdit*>(c);
    if (ed3) ed3->setText("取消我");
    KeyEvent esc(Key_Escape, 0, std::string());
    check(ed3 && ed3->keyPressEvent(esc), "编辑框接住 Esc", "true");
    check(!v.isEditing(), "Esc 退出编辑", "true");
    check(std::string(m.cell(3, 1)).empty(), "Esc 不写回", std::string(m.cell(3, 1)));
    expectInt("Esc 后常驻子控件", v.liveChildren(), 0);

    v.beginEdit(4, 1);
    LineEdit* ed4 = nullptr;
    for (Widget* c : v.children()) ed4 = dynamic_cast<LineEdit*>(c);
    if (ed4) ed4->setText("回车提交");
    KeyEvent ret(Key_Return, 0, std::string());
    check(ed4 && ed4->keyPressEvent(ret), "编辑框接住回车", "true");
    check(!v.isEditing(), "回车退出编辑", "true");
    check(std::string(m.cell(4, 1)) == "回车提交", "回车写回", std::string(m.cell(4, 1)));
}

// ---- 14. 编辑框跟单元格对齐：列宽联动 / 换行 / 双击列边界自动列宽 ----
void testEditFollowsCell() {
    std::printf("\n[14] 编辑框与单元格对齐\n");
    VectorTableModel m;
    m.setColumnCount(3);
    m.setRowCount(20);
    m.setHeaders({"备注", "B", "C"});
    m.setCell(0, 0, "库位 D-3 号货架 批次 2026-4-4 检验员 王工 需避光存放 先进先出");
    TestTable v;
    v.setModel(&m);
    v.setRowHeight(46);
    v.setColumnWidths({120, 120, 120});
    v.setGeometry(Rect(0, 0, 700, 500));
    v.setEditable(true);
    v.setCellWrap(true);

    auto editor = [&]() -> LineEdit* {
        for (Widget* c : v.children()) {
            if (auto* e = dynamic_cast<LineEdit*>(c)) return e;
        }
        return nullptr;
    };

    v.beginEdit(0, 0);
    LineEdit* ed = editor();
    check(ed != nullptr, "编辑框存在", ed ? "ok" : "null");
    if (!ed) return;
    check(ed->wrap(), "编辑框跟随单元格换行", ed->wrap() ? "true" : "false");
    check(ed->lineCount() > 1, "两行以上", "lines=" + std::to_string(ed->lineCount()));
    // 编辑框严格盖住格子（不留 inset，否则格线边会露出一条缝，看着像没居中）
    expectInt("编辑框宽度=列宽", ed->geometry().w, v.columnWidth(0));

    // 列宽一改，编辑框当场跟着变（用户报的"最后一列编辑框不随列宽变化"）
    v.setColumnWidth(0, 220);
    expectInt("改列宽后编辑框宽度", ed->geometry().w, v.columnWidth(0));
    expectInt("改列宽后编辑框 x", ed->geometry().x, v.cellRect(0, 0).x);

    v.setCellWrap(false);
    check(!ed->wrap(), "关换行后编辑框回到单行", ed->wrap() ? "true" : "false");
    v.setCellWrap(true);
    v.cancelEdit();

    // 表头列边界双击 = 自动适配列宽
    const int before = v.columnWidth(0);
    const int edgeX = v.cellRect(0, 0).right();
    MouseEvent dbl(MouseAction::MouseDoubleClick, Point(edgeX, 4), Point(0, 0), MouseButton::Left, LeftButton, 0,
                   NoModifier);
    check(v.mouseDoubleClickEvent(dbl), "表头边界双击被接住", "true");
    const int after = v.columnWidth(0);
    check(after != before, "列宽被重新算过",
          "before=" + std::to_string(before) + " after=" + std::to_string(after));
    check(after >= v.dp(24) && after <= v.dp(480), "自动列宽夹在下限与上限之间",
          "after=" + std::to_string(after));
    check(!v.isEditing(), "双击表头不进编辑", v.isEditing() ? "editing" : "none");

    // 表体里的双击仍然是进编辑
    MouseEvent dbl2(MouseAction::MouseDoubleClick, Point(20, v.headerHeight() + 10), Point(0, 0),
                    MouseButton::Left, LeftButton, 0, NoModifier);
    check(v.mouseDoubleClickEvent(dbl2), "表体双击进编辑", "true");
    check(v.isEditing(), "确实在编辑", "true");
    v.cancelEdit();
}

// ---- 15. 筛选代理：行号映射、级联值、单格变更翻译 ----
void testFilterProxy() {
    std::printf("\n[15] 筛选代理\n");
    VectorTableModel m;
    m.setHeaders({"编号", "状态"});
    m.setRowCount(10);
    const char* states[] = {"已入库", "待检验"};
    for (int r = 0; r < 10; ++r) {
        m.setRow(r, {"DN-" + std::to_string(r), states[r % 2]});
    }

    FilterTableModel f;
    f.setSource(&m);
    expectInt("没筛选时行数 = 源", f.rowCount(), 10);
    expectInt("恒等映射", f.sourceRow(7), 7);

    TableFilter flt;
    flt.setColumn(1, {"待检验"});
    f.setFilter(flt);
    expectInt("筛完 5 行", f.rowCount(), 5);
    expectInt("显示 0 -> 源 1", f.sourceRow(0), 1);
    expectInt("显示 4 -> 源 9", f.sourceRow(4), 9);
    expectInt("源 0 不在结果里", f.displayRowOf(0), -1);
    check(std::string(f.cellText(0, 0)) == "DN-1", "cellText 走源行", std::string(f.cellText(0, 0)));
    expectInt("扫描行数", f.scannedRows(), 10);

    auto vals = f.uniqueValues(0, true);
    expectInt("级联候选值个数", static_cast<int>(vals.size()), 5);
    // 本列自己筛了也要列出所有项（否则选不回来）；全量值走常驻索引，不随筛选缩水
    expectInt("本列筛后仍列全量", static_cast<int>(f.uniqueValues(0, false).size()), 10);
    // 索引建好后跨筛选/取消一直有效，不再重建
    check(f.hasValueIndex(0), "值索引常驻", std::to_string(f.valueIndexSize(0)));
    f.setFilter(TableFilter{});
    check(f.hasValueIndex(0) && f.valueIndexSize(0) == 10, "清筛选后索引仍在", std::to_string(f.valueIndexSize(0)));
    f.setFilter(flt);
    check(f.hasValueIndex(0) && f.valueIndexSize(0) == 10, "改筛选后索引仍在", std::to_string(f.valueIndexSize(0)));

    // 源里把显示 0 的源行改成"已入库" → 它应该掉出结果，行数减一
    int resets = 0;
    f.changed.connect([&] { ++resets; });
    m.setCell(1, 1, "已入库");
    expectInt("掉出一行后剩 4", f.rowCount(), 4);
    expectInt("掉行发的是 changed", resets, 1);

    // 单格改动（不改筛选列）只翻译行号发 cellChanged
    int changedRow = -1;
    f.cellChanged.connect([&](int r, int) { changedRow = r; });
    m.setCell(3, 0, "DN-3-X");   // 源 3 = 显示 0（源 1 已被改掉出结果）
    expectInt("cellChanged 行号已翻译", changedRow, 0);

    f.clearFilters();
    expectInt("清筛选后回全量", f.rowCount(), 10);

    f.setSource(nullptr);
    expectInt("断开源后 0 行", f.rowCount(), 0);

    // ---- 值索引：cellText 返回复用缓冲的 Model 也要去重正确 ----
    // 以前用 unordered_set<string_view> 去重，下一次取格就把上一个 key 覆盖掉，
    // 新值被判成"已存在"丢掉，面板只剩一两个值、勾选状态也跟着丢。
    struct TransientModel : TableModel {
        mutable std::string buf;
        int rowCount() const override { return 9; }
        int columnCount() const override { return 1; }
        std::string_view cellText(int row, int) const override {
            buf.assign(1, static_cast<char>('A' + row % 3));
            return buf;
        }
    } transient;
    FilterTableModel ft;
    ft.setSource(&transient);
    auto tv = ft.uniqueValues(0, false);
    expectInt("复用缓冲下仍去重出 3 个值", static_cast<int>(tv.size()), 3);
    // 本列筛一个值后，候选仍是全量 3 个（否则用户选不回来）
    TableFilter one;
    one.setColumn(0, {"B"});
    ft.setFilter(one);
    expectInt("本列筛后仍列 3 个", static_cast<int>(ft.uniqueValues(0, true).size()), 3);
    expectInt("筛出 3 行", ft.rowCount(), 3);
}

// ---- 15. 查找 / 替换 ----
void testFindReplace() {
    std::printf("\n[16] 查找 / 替换\n");
    VectorTableModel m;
    m.setColumnCount(2);
    m.setRowCount(6);
    m.setRow(0, {"Alpha", "已入库"});
    m.setRow(1, {"beta", "待检验"});
    m.setRow(2, {"alpha dog", "已入库"});
    m.setRow(3, {"gamma", "冻结"});
    m.setRow(4, {"deal", "已入库"});
    m.setRow(5, {"alpha", "待检验"});

    TestTable v;
    v.setModel(&m);
    v.setRowHeight(26);
    v.setColumnWidths({150, 150});
    v.setGeometry(Rect(0, 0, 500, 400));

    TableView::FindSpec spec;
    spec.text = "alpha";
    expectInt("大小写不敏感：从 0 起", v.findNext(spec, 0), 0);
    check(v.selection().top == 0 && v.selection().left == 0, "命中后选中该格", "ok");
    expectInt("向下找第二个", v.findNext(spec, 1), 2);
    expectInt("再向下到 5", v.findNext(spec, 3), 5);
    spec.backwards = true;
    spec.text = "dog";
    expectInt("向上找不到就绕到表尾（命中第 2 行）", v.findNext(spec, 0), 2);
    spec.backwards = false;
    spec.text = "alpha";

    spec.matchCase = true;
    expectInt("区分大小写时跳过 Alpha", v.findNext(spec, 0), 2);

    spec.text = "al";
    spec.wholeWord = true;
    spec.matchCase = false;
    expectInt("整词：al 不匹配任何格", v.findNext(spec, 0), -1);

    spec.text = "已入库";
    spec.wholeWord = false;
    spec.column = 1;
    expectInt("限定列 1", v.findNext(spec, 0), 0);

    spec.backwards = true;
    expectInt("向上找命中第 2 行", v.findNext(spec, 3), 2);
    spec.backwards = false;

    // 替换
    expectInt("replaceAt 命中", v.replaceAt(1, 0, "beta", "BETA", false) ? 1 : 0, 1);
    check(std::string(m.cell(1, 0)) == "BETA", "单格替换写回", std::string(m.cell(1, 0)));
    expectInt("没命中就返回 false", v.replaceAt(1, 0, "zzz", "x", false) ? 1 : 0, 0);

    expectInt("replaceAll 只换列 1", v.replaceAll("已入库", "入库", false, 1), 3);
    check(std::string(m.cell(4, 1)) == "入库", "替换结果", std::string(m.cell(4, 1)));

    // 上限
    expectInt("limit=1 只换一格", v.replaceAll("入库", "已入库", false, 1, 1), 1);
}

void testFindReplaceCost() {
    struct CountingModel : TableModel {
        mutable int reads = 0;
        int rowCount() const override { return 100000; }
        int columnCount() const override { return 8; }
        std::string_view cellText(int row, int col) const override {
            ++reads;
            return row == 0 && col == 2 ? "target" : "other";
        }
    } m;
    TestTable v;
    v.setGeometry(Rect(0, 0, 180, 120));
    v.setModel(&m);
    TableView::FindSpec spec;
    spec.text = "TARGET";
    expectInt("十万行表查到即停", v.findNext(spec, 0), 0);
    expectInt("第三格命中只读三格", m.reads, 3);
    check(v.scrollX() > 0, "滚动到视口外的命中列", "ok");
    m.reads = 0;
    spec.column = 5;
    expectInt("限定列无命中", v.findNext(spec, 0), -1);
    expectInt("指定列一次绕回每行只读一格", m.reads, m.rowCount());

    VectorTableModel source;
    source.setColumnCount(2);
    source.setRowCount(10000);
    for (int row = 0; row < source.rowCount(); ++row) source.setRow(row, {row % 2 ? "B" : "A", "A-A"});
    FilterTableModel proxy;
    proxy.setSource(&source);
    proxy.setColumnFilter(0, {"A"});
    proxy.buildValueIndex(0);
    v.setModel(&proxy);
    int ranges = 0, cells = 0;
    source.dataChanged.connect([&](int, int, int, int) { ++ranges; });
    source.cellChanged.connect([&](int, int) { ++cells; });
    const int resets = v.modelResets();
    expectInt("全部替换覆盖筛选结果的每格", v.replaceAll("A", "C", true), 10000);
    expectInt("源数据只发一次区间通知", ranges, 1);
    expectInt("批量写入不逐格刷新", cells, 0);
    expectInt("筛选结果只重建一次", v.modelResets() - resets, 1);
    expectInt("替换后没有剩余匹配行", proxy.rowCount(), 0);
    check(!proxy.hasValueIndex(0), "刷新筛选候选值", "ok");
    bool ok = true;
    for (int row = 0; row < source.rowCount(); ++row) {
        if (row % 2) ok &= source.cell(row, 0) == "B" && source.cell(row, 1) == "A-A";
        else ok &= source.cell(row, 0) == "C" && source.cell(row, 1) == "C-C";
    }
    check(ok, "筛选列变化不漏改同一行后面的格子，隐藏行不变", "ok");
    v.setModel(nullptr);
}

void testFindReplaceWindow() {
    VectorTableModel m;
    m.setHeaders({"A", "B", "C"});
    m.setRowCount(3);
    m.setRow(0, {"alpha", "ALPHA", "alpha dog"});
    m.setRow(1, {"dog", "alpha", "alpha alpha"});
    m.setRow(2, {"z", "x", "y"});
    Window owner;
    auto* v = new TableView(&owner);
    v->setGeometry(Rect(0, 0, owner.dp(440), owner.dp(180)));
    v->setModel(&m);
    v->setColumnWidths({100, 100, 100});
    v->setFocus();
    owner.frameKeyPress('F', ControlModifier);
    owner.frameKeyPress(Key_F3, NoModifier);
    v->openFindReplace();
    check(!v->findReplaceEnabled() && !v->findReplaceWindow(), "默认关闭，快捷键和直接打开均无效", "ok");
    v->setFindReplaceEnabled(true);
    auto click = [](Window& window, Point p) {
        window.framePointer(PointerAction::Press, p, MouseButton::Left, LeftButton, 0, 0);
        window.framePointer(PointerAction::Release, p, MouseButton::Left, 0, 0, 0);
    };
    click(owner, Point(owner.dp(120), v->headerHeight() + 5));
    owner.frameKeyPress('F', ControlModifier);
    Window* w = v->findReplaceWindow();
    check(w && v->findReplaceOpen() && !owner.isBlockedByModalWindow(), "Ctrl+F 打开非模态窗口", "ok");
    if (!w) return;
    std::vector<LineEdit*> edits;
    std::vector<CheckBox*> options;
    std::vector<Button*> buttons;
    for (Widget* c : w->children()) {
        if (auto* e = dynamic_cast<LineEdit*>(c)) edits.push_back(e);
        if (auto* b = dynamic_cast<CheckBox*>(c)) options.push_back(b);
        if (auto* b = dynamic_cast<Button*>(c)) buttons.push_back(b);
    }
    const bool complete = edits.size() == 2 && options.size() == 2 && buttons.size() == 5;
    check(complete, "两行输入、两个匹配选项、五个操作按钮", "ok");
    if (!complete) return;
    check(edits[0]->hasFocus() && edits[0]->selectedText() == "ALPHA", "预填并全选点击格内容", "ok");
    check(edits[0]->x() == edits[1]->x() && buttons[1]->isPrimary() &&
              buttons[3]->geometry().right() < buttons[4]->x(), "输入框对齐、下一个为主按钮、关闭靠右", "ok");
    auto press = [&](Button* button) {
        const Rect r = button->geometry();
        click(*w, Point(r.x + r.w / 2, r.y + r.h / 2));
    };
    w->frameKeyPress(Key_Return, NoModifier);
    check(v->selection().top == 0 && v->selection().left == 2, "回车找到同行下一格", "ok");
    w->frameKeyPress(Key_F3, NoModifier);
    check(v->selection().top == 1 && v->selection().left == 1, "F3 跨行", "ok");
    w->frameKeyPress(Key_F3, ShiftModifier);
    check(v->selection().top == 0 && v->selection().left == 2, "Shift+F3 反向查找", "ok");
    owner.frameKeyPress(Key_F3, NoModifier);
    check(v->selection().top == 1 && v->selection().left == 1, "从表格按 F3 继续定位", "ok");
    press(buttons[0]);
    check(v->selection().top == 0 && v->selection().left == 2, "上一个逆向跨行", "ok");
    options[0]->setChecked(true);
    options[1]->setChecked(true);
    press(buttons[1]);
    check(v->selection().top == 0 && v->selection().left == 1, "区分大小写并循环回到首个匹配项", "ok");
    edits[1]->setText("X");
    press(buttons[2]);
    check(m.cell(0, 1) == "X", "替换当前单元格", "ok");
    options[0]->setChecked(false);
    press(buttons[3]);
    check(m.cell(0, 0) == "X" && m.cell(1, 1) == "X" && m.cell(0, 2) == "alpha dog" &&
              m.cell(1, 2) == "alpha alpha", "全部替换也遵循整格匹配", "ok");
    options[1]->setChecked(false);
    edits[1]->setText("");
    press(buttons[3]);
    check(m.cell(0, 2) == " dog" && m.cell(1, 2) == " ", "空替换串删除全部命中片段", "ok");
    w->setFocusWidget(nullptr);
    w->frameKeyPress(Key_Escape, NoModifier);
    check(!v->findReplaceOpen(), "Esc 关闭", "ok");
    owner.frameKeyPress(Key_F3, NoModifier);
    check(v->findReplaceOpen() && v->findReplaceWindow() == w && edits[0]->text() == "ALPHA",
          "F3 重新打开保留关键字", "ok");
    press(buttons[4]);
    check(!v->findReplaceOpen(), "关闭按钮", "ok");
    v->setEditable(true);
    v->beginEdit(0, 0);
    owner.frameKeyPress('F', ControlModifier);
    check(!v->isEditing() && v->findReplaceOpen(), "编辑框内 Ctrl+F 提交并打开", "ok");
    FilterTableModel proxy;
    proxy.setSource(&m);
    proxy.setColumnFilter(1, {"X"});
    v->setModel(&proxy);
    check(!v->findReplaceOpen(), "切换模型收起旧窗口", "ok");
    v->openFindReplace();
    edits[0]->setText("X");
    edits[1]->setText("Y");
    w->frameKeyPress(Key_Return, NoModifier);
    w->frameKeyPress(Key_Return, NoModifier);
    press(buttons[2]);
    check(proxy.rowCount() == 1 && proxy.sourceRow(0) == 1 &&
              v->selection().top == 0 && v->selection().left == 1,
          "单次替换后原行退出筛选，继续命中下一行", "ok");
    v->setFindReplaceEnabled(false);
    check(!v->findReplaceOpen(), "禁用立即收起", "ok");
    v->setModel(nullptr);
}

// ---- 16. 自动换行：flags 里带 TextWordWrap，单行时是 TextEllipsis ----
void testWrap() {
    std::printf("\n[17] 自动换行\n");
    VectorTableModel m;
    m.setColumnCount(1);
    m.setRowCount(3);
    m.setRow(0, {"库位 A-0 号货架 · 批次 2026-01-01 · 检验员 王工"});
    TestTable v;
    v.setModel(&m);
    v.setRowHeight(44);
    v.setColumnWidths({140});
    v.setGeometry(Rect(0, 0, 400, 300));

    auto textFlags = [&]() {
        DisplayList cmds;
        DisplayListCanvas c(cmds, Rect(0, 0, 400, 300), 1.0f);
        v.paintTree(c);
        int flags = -1;
        for (const DrawCmd& d : cmds.cmds)
            if (d.type == CmdType::Text && d.rect.h >= v.rowHeight() - 2) flags = d.textFlags;
        return flags;
    };

    check(!v.cellWrap(), "默认不换行", "false");
    const int flagsNoWrap = textFlags();
    check((flagsNoWrap & TextEllipsis) != 0, "默认带 TextEllipsis", std::to_string(flagsNoWrap));

    v.setCellWrap(true);
    check(v.cellWrap(), "setCellWrap(true)", "true");
    const int flagsWrap = textFlags();
    check((flagsWrap & TextWordWrap) != 0, "换行时带 TextWordWrap", std::to_string(flagsWrap));
    check((flagsWrap & TextEllipsis) == 0, "换行时不再用省略号", std::to_string(flagsWrap));
}

// ---- 格内部件：命中、激活、与"整行点击"的优先级 ----
//
// 这一组守的是虚拟化最关键的一条：命中和绘制必须用同一棵几何树，
// 所以树里的矩形只依赖 (行, 列, 当前列宽)，点在哪一格就算哪一格，不做反查。
class PartModel : public VectorTableModel {
public:
    int activations = 0;
    int lastId = 0;
    bool consume = true;

    void cellLayout(int, int col, const CellMetrics& m, CellLayout& out) const override {
        if (col != 0) return;
        using F = CellPartFlags;
        const auto on = static_cast<std::uint8_t>(F::CellClip | F::CellEnabled | F::CellHoverable);
        const int box = out.add(-1, Rect(0, 0, m.w, m.h), CellKind::Container, 0,
                                static_cast<std::uint8_t>(F::CellClip));
        if (box < 0) return;
        out.add(box, Rect(0, (m.h - 16) / 2, 16, 16), CellKind::Check, 7, on);
        out.add(box, Rect(20, (m.h - 16) / 2, 40, 16), CellKind::Button, 8, on, "补");
    }

    bool cellPartActivated(int, int, std::uint16_t id) override {
        ++activations;
        lastId = id;
        return consume;
    }
};

void testCellParts() {
    PartModel m;
    m.setHeaders({"部件", "备注"});   // 有表头文字表头才显示，坐标才对得上
    m.setRowCount(5);
    m.setColumnCount(2);
    m.setCell(0, 0, "x");

    TestTable v;
    v.setModel(&m);
    v.setRowHeight(26);
    v.setColumnWidths(std::vector<int>{120, 120});
    v.setGeometry(Rect(0, 0, 400, 300));
    const int hh = v.headerHeight();

    int clicked = 0;
    int clickedId = 0;
    v.cellPartClicked.connect([&](int, int, std::uint16_t id) {
        ++clicked;
        clickedId = id;
    });

    // 勾选框中心：格内 (8, 13)
    const Point at(8, hh + 13);
    MouseEvent down(MouseAction::MousePress, at, Point(0, 0), MouseButton::Left, LeftButton, 0, 0);
    MouseEvent up(MouseAction::MouseRelease, at, Point(0, 0), MouseButton::Left, LeftButton, 0, 0);
    check(v.mousePressEvent(down), "按在格内部件上被接受", "true");
    v.mouseReleaseEvent(up);
    expectInt("Model 收到 cellPartActivated", m.activations, 1);
    expectInt("激活的是勾选框 id=7", m.lastId, 7);
    expectInt("Model 吃掉了就不再发 cellPartClicked", clicked, 0);

    m.consume = false;   // Model 不吃 → 走信号
    v.mousePressEvent(down);
    v.mouseReleaseEvent(up);
    expectInt("不吃时发 cellPartClicked", clicked, 1);
    expectInt("信号带上部件 id", clickedId, 7);

    // 按下和松开不在同一部件上（拖出去松手）不算点击
    const Point away(100, hh + 13);
    MouseEvent up2(MouseAction::MouseRelease, away, Point(0, 0), MouseButton::Left, LeftButton, 0, 0);
    v.mousePressEvent(down);
    v.mouseReleaseEvent(up2);
    expectInt("拖出去松手不算点击", clicked, 1);

    // 按钮：格内 x 20..60
    const Point btn(40, hh + 13);
    MouseEvent bdown(MouseAction::MousePress, btn, Point(0, 0), MouseButton::Left, LeftButton, 0, 0);
    MouseEvent bup(MouseAction::MouseRelease, btn, Point(0, 0), MouseButton::Left, LeftButton, 0, 0);
    v.mousePressEvent(bdown);
    v.mouseReleaseEvent(bup);
    expectInt("按钮命中 id=8", clickedId, 8);

    // 一格没有部件的地方：仍然按老路选行
    // 换一行点：部件那一下已经把第 0 行选上了，同一行不会再发 rowSelected
    const Point plain(100, hh + 2 * 26 + 13);
    MouseEvent pdown(MouseAction::MousePress, plain, Point(0, 0), MouseButton::Left, LeftButton, 0, 0);
    MouseEvent pup(MouseAction::MouseRelease, plain, Point(0, 0), MouseButton::Left, LeftButton, 0, 0);
    v.mousePressEvent(pdown);
    v.mouseReleaseEvent(pup);
    expectInt("没命中部件时按行选中", v.selectedRow(), 2);
}

// ---- 表头漏斗：开关、命中优先级（漏斗 > 列边界 > 点列排序） ----
void testFilterIcon() {
    VectorTableModel m;
    m.setHeaders({"编号", "名称"});
    m.setRowCount(5);
    m.setColumnCount(2);

    TestTable v;
    v.setModel(&m);
    v.setRowHeight(26);
    v.setColumnWidths(std::vector<int>{120, 120});
    v.setGeometry(Rect(0, 0, 400, 300));
    v.setStretchLastColumn(false);   // 这条按 120 的固定几何点漏斗
    const int hh = v.headerHeight();

    int funnels = 0;
    int funnelsAt = -1;
    int headers = 0;
    v.filterClicked.connect([&](int c) {
        ++funnels;
        funnelsAt = c;
    });
    v.headerClicked.connect([&](int) { ++headers; });

    // 漏斗中心：右内边距外，先让出最右的排序箭头(18) + 间隙(6)，漏斗 22 宽的中点
    const int fx = 120 - 5 - 16 - 3 - 9;
    MouseEvent p1(MouseAction::MousePress, Point(fx, hh / 2), Point(0, 0), MouseButton::Left, LeftButton, 0,
                  0);
    v.mousePressEvent(p1);
    expectInt("关着时同一位置算点表头", headers, 1);
    expectInt("关着时不发 filterClicked", funnels, 0);

    v.setFilterEnabled(true);
    check(v.filterEnabled(), "setFilterEnabled(true)", "true");
    MouseEvent p2(MouseAction::MousePress, Point(fx, hh / 2), Point(0, 0), MouseButton::Left, LeftButton, 0,
                  0);
    check(v.mousePressEvent(p2), "点漏斗被接受", "true");
    expectInt("漏斗命中发 filterClicked", funnels, 1);
    expectInt("漏斗属于第 0 列", funnelsAt, 0);
    expectInt("点漏斗不再当排序", headers, 1);

    // 列筛选态：只影响表头像素，不影响命中
    v.setColumnFiltered(0, true);
    check(v.columnFiltered(0), "setColumnFiltered(0,true)", "true");
    check(!v.columnFiltered(1), "别的列没被染色", "false");

    // 双击漏斗只当一次点击，不进"双击列边界自动列宽"
    const std::vector<int> before = {v.columnWidth(0), v.columnWidth(1)};
    MouseEvent dbl(MouseAction::MouseDoubleClick, Point(fx, hh / 2), Point(0, 0), MouseButton::Left,
                   LeftButton, 0, 0);
    v.mouseDoubleClickEvent(dbl);
    expectInt("双击漏斗也发 filterClicked", funnels, 2);
    expectInt("双击漏斗不改列宽", v.columnWidth(0), before[0]);
}

// ---- 窄列表头：宁可不要图标，也不能把表头文字挤成"…" ----
void testHeaderSlots() {
    std::printf("\n[n] 表头图标永不隐藏\n");
    VectorTableModel m;
    m.setHeaders({"数量", "备注"});
    m.setRowCount(5);
    m.setColumnCount(2);

    TestTable v;
    v.setModel(&m);
    v.setRowHeight(26);
    v.setColumnWidths(std::vector<int>{80, 200});
    v.setGeometry(Rect(0, 0, 400, 300));
    v.setStretchLastColumn(false);   // 这条按 80/200 的固定几何点图标
    const int hh = v.headerHeight();
    v.setFilterEnabled(true);

    int funnels = 0;
    v.filterClicked.connect([&](int) { ++funnels; });

    // 80dp 的窄列：漏斗照样常驻在右端，点得到（放不下就压字，不许把按钮藏了）
    const int narrowFunnelX = 80 - 5 - 16 - 3 - 9;
    MouseEvent pn(MouseAction::MousePress, Point(narrowFunnelX, hh / 2), Point(0, 0), MouseButton::Left,
                  LeftButton, 0, 0);
    check(v.mousePressEvent(pn), "窄列右端被接受", "true");
    expectInt("窄列右端是漏斗", funnels, 1);

    // 同一条窄列：左边是文字区，点它仍是"点表头排序"，漏斗不吞整列
    MouseEvent pt(MouseAction::MousePress, Point(10, hh / 2), Point(0, 0), MouseButton::Left,
                  LeftButton, 0, 0);
    check(v.mousePressEvent(pt), "窄列文字区被表头接住", "true");
    expectInt("窄列文字区不发 filterClicked", funnels, 1);

    // 200dp 的列：漏斗在，点得到
    const int wideFunnelX = 80 + 200 - 5 - 16 - 3 - 9;
    MouseEvent pw(MouseAction::MousePress, Point(wideFunnelX, hh / 2), Point(0, 0), MouseButton::Left,
                  LeftButton, 0, 0);
    check(v.mousePressEvent(pw), "宽列点漏斗被接受", "true");
    expectInt("宽列有漏斗", funnels, 2);

    // 关掉筛选：右端不再是漏斗，点它是排序
    v.setFilterEnabled(false);
    MouseEvent pOff(MouseAction::MousePress, Point(narrowFunnelX, hh / 2), Point(0, 0), MouseButton::Left,
                    LeftButton, 0, 0);
    check(v.mousePressEvent(pOff), "关筛选后右端仍是表头", "true");
    expectInt("关筛选后不再发 filterClicked", funnels, 2);
    v.setFilterEnabled(true);

    // 100dp 的列排上序：箭头 + 漏斗都在，箭头挂在漏斗左边（间距 kIconGap）
    VectorTableModel m2;
    m2.setHeaders({"单价"});
    m2.setRowCount(5);
    m2.setColumnCount(1);
    TestTable v2;
    v2.setModel(&m2);
    v2.setRowHeight(26);
    v2.setColumnWidths(std::vector<int>{100});
    v2.setGeometry(Rect(0, 0, 400, 300));
    v2.setStretchLastColumn(false);   // 这条按 100 的固定几何点图标
    v2.setFilterEnabled(true);
    v2.setSortIndicator(0, true);

    int funnels2 = 0;
    v2.filterClicked.connect([&](int) { ++funnels2; });
    const int funnelX = 100 - 5 - 16 - 3 - 9;
    const int hh2 = v2.headerHeight();

    // 表头左边是文字区：点它仍然是"点表头排序"，漏斗不许把整列都吃掉
    MouseEvent pText(MouseAction::MousePress, Point(20, hh2 / 2), Point(0, 0), MouseButton::Left,
                     LeftButton, 0, 0);
    check(v2.mousePressEvent(pText), "文字区仍被表头接住", "true");
    expectInt("文字区不发 filterClicked", funnels2, 0);

    // 右端漏斗位：排序中也在（图标不许藏）
    MouseEvent pFunnel(MouseAction::MousePress, Point(funnelX, hh2 / 2), Point(0, 0), MouseButton::Left,
                       LeftButton, 0, 0);
    check(v2.mousePressEvent(pFunnel), "排序后漏斗位仍被接受", "true");
    expectInt("排序后漏斗仍可点", funnels2, 1);
}

// ---- 横向占满的兼容层：三档老写法映射到 Qt 模式 ----
void testStretchLast() {
    std::printf("\n[o] 横向占满（兼容映射）\n");
    VectorTableModel m;
    m.setRowCount(5);
    m.setColumnCount(3);

    TestTable v;
    v.setModel(&m);
    v.setRowHeight(26);
    v.setColumnWidths(std::vector<int>{100, 100, 100});
    v.setGeometry(Rect(0, 0, 600, 300));
    const int vp = v.viewport().w;

    check(v.columnStretch() == TableView::ColumnStretch::None, "默认不铺满（Qt：Interactive）", "none");
    expectInt("默认就是设计宽度", v.totalColumnWidth(), 300);

    v.setColumnStretch(TableView::ColumnStretch::Proportional);
    check(v.columnStretch() == TableView::ColumnStretch::Proportional, "切到按比例铺满", "proportional");
    expectInt("铺满后总宽=视口宽", v.totalColumnWidth(), vp);
    check(v.columnWidth(0) == v.columnWidth(1) && v.columnWidth(1) == v.columnWidth(2),
          "Stretch 段等分（Qt 语义，不是按原宽占比）",
          std::to_string(v.columnWidth(0)) + "/" + std::to_string(v.columnWidth(1)) + "/" +
              std::to_string(v.columnWidth(2)));

    v.setColumnStretch(TableView::ColumnStretch::None);
    expectInt("关掉后回到设计宽度", v.totalColumnWidth(), 300);

    v.setColumnStretch(TableView::ColumnStretch::LastColumn);
    expectInt("末列铺满总宽=视口宽", v.totalColumnWidth(), vp);
    check(v.columnWidth(0) == 100, "末列模式不动前面的列", std::to_string(v.columnWidth(0)));
    check(v.columnWidth(2) > v.columnWidth(0) + 200, "差量全给末列", std::to_string(v.columnWidth(2)));

    // 列宽本来就超过视口：不抢宽度，横条照旧
    v.setColumnWidth(0, 900);
    check(v.totalColumnWidth() > v.viewport().w, "超宽时不铺满", std::to_string(v.totalColumnWidth()));
}

// ---- 有格内部件的格子不进编辑 ----
void testPartsNotEditable() {
    std::printf("\n[p] 部件格不进入编辑\n");
    PartModel m;
    m.setHeaders({"部件", "备注"});
    m.setRowCount(5);
    m.setColumnCount(2);
    m.setCell(0, 1, "可编辑");

    TestTable v;
    v.setModel(&m);
    v.setRowHeight(26);
    v.setColumnWidths(std::vector<int>{120, 120});
    v.setGeometry(Rect(0, 0, 400, 300));
    v.setEditable(true);

    // 参数求值顺序不定：先算结果再断言，别把 isEditing() 塞进 check 的参数里
    const bool blocked = v.beginEdit(0, 0);
    check(!blocked, "部件格 beginEdit 被拒", v.isEditing() ? "editing" : "idle");
    const bool ok = v.beginEdit(0, 1);
    check(ok, "普通格可以编辑", v.isEditing() ? "editing" : "idle");
    v.cancelEdit();
}

// ---- 窄列逐字符换行：一个"词"比整行宽时也必须断在字与字之间 ----
void testCharWrap() {
    std::printf("\n[q] 逐字符换行兜底\n");
    const FontSpec spec{"stub", 10, false, false};
    // 桩引擎每字 10px、行高 16px：9 个字符 = 90px，塞进 40px 必然要断
    const Size all = measureTextStandalone("DN150X100", spec, 1.f, -1, 0);
    const Size wrapped = measureTextStandalone("DN150X100", spec, 1.f, 40, TextWordWrap);
    expectInt("不换行只有一行高", all.h, 16);
    check(wrapped.h > 16, "窄宽度下断成多行", "h=" + std::to_string(wrapped.h));
    check(wrapped.w <= 40, "每行不超过给定宽度", "w=" + std::to_string(wrapped.w));
}

// ---- 自动列宽要把格内绘制部件的外接矩形量进去 ----
void testAutoFitParts() {
    std::printf("\n[r] 自动列宽含部件外接矩形\n");
    PartModel m;
    m.setHeaders({"部件", "备注"});
    m.setRowCount(5);
    m.setColumnCount(2);
    m.setCell(0, 0, "x");   // 文本很窄，宽度不够就是没算部件

    TestTable v;
    v.setModel(&m);
    v.setRowHeight(26);
    v.setColumnWidths(std::vector<int>{120, 120});
    v.setGeometry(Rect(0, 0, 400, 300));

    // 部件最右 60（按钮 20..60），表头"部件"3 字 = 30；两者都远大于 "x"
    const int partsW = v.autoFitWidth(0);
    check(partsW >= 60, "列宽容纳最右部件", std::to_string(partsW));

    VectorTableModel plain;
    plain.setHeaders({"部件"});
    plain.setRowCount(5);
    plain.setColumnCount(1);
    plain.setCell(0, 0, "x");
    TestTable pv;
    pv.setModel(&plain);
    pv.setRowHeight(26);
    pv.setColumnWidths(std::vector<int>{120});
    pv.setGeometry(Rect(0, 0, 400, 300));
    const int textW = pv.autoFitWidth(0);
    check(partsW > textW, "同一格带部件比纯文本更宽",
          std::to_string(partsW) + " > " + std::to_string(textW));
}

// ---- 列级对齐覆盖：设过就用设置值，清掉回落到 Model ----
void testColumnAlignment() {
    std::printf("\n[s] 列级对齐覆盖\n");
    VectorTableModel m;
    m.setHeaders({"名称", "单价"});
    m.setRowCount(3);
    m.setColumnCount(2);
    m.setCell(0, 0, "闸阀");
    m.setCell(0, 1, "100");

    TestTable v;
    v.setModel(&m);
    v.setRowHeight(26);
    v.setColumnWidths(std::vector<int>{120, 120});
    v.setGeometry(Rect(0, 0, 400, 300));

    expectInt("没设过返回 -1", v.columnAlignment(0), -1);

    const int flags = TextFlag::AlignHCenter | TextFlag::AlignVCenter;
    v.setColumnAlignment(0, flags);
    expectInt("设置后读回", v.columnAlignment(0), flags);
    expectInt("别的列不受影响", v.columnAlignment(1), -1);

    v.setColumnAlignment(1, TextFlag::TextJustify | TextFlag::AlignVCenter);
    expectInt("分散对齐可设", v.columnAlignment(1),
              TextFlag::TextJustify | TextFlag::AlignVCenter);

    v.clearColumnAlignments();
    expectInt("清空后回落 -1", v.columnAlignment(0), -1);
    expectInt("清空后第二列也回落", v.columnAlignment(1), -1);
}

// ---- 自动行高：折行后行高按内容算，列宽变化实时重算 ----
void testAutoRowHeight() {
    std::printf("\n[t] 自动行高\n");
    VectorTableModel m;
    m.setHeaders({"备注"});
    m.setRowCount(3);
    m.setColumnCount(1);
    m.setCell(0, 0, "DN150X100 同心异径管 20# GB/T 12459");
    m.setCell(1, 0, "短");

    TestTable v;
    v.setModel(&m);
    v.setRowHeight(26);
    v.setColumnWidths(std::vector<int>{60});
    v.setStretchLastColumn(false);   // 折行行高按 60 的设计宽度算
    v.setGeometry(Rect(0, 0, 400, 300));
    v.setCellWrap(true);
    v.setAutoRowHeight(true);

    // 自动行高 + 表头：滚到最顶（scrollY 落在表头之上）也必须是第 0 行，不能整屏空白
    expectInt("自动行高 + 表头，顶部第一行是 0", v.firstVisibleRow(), 0);

    const int h0 = v.rowHeightAt(0);
    check(h0 > 26, "长文本折行后行高变大", std::to_string(h0));
    expectInt("短文本仍是基准行高", v.rowHeightAt(1), 26);

    v.setColumnWidth(0, 200);
    const int h1 = v.rowHeightAt(0);
    check(h1 < h0, "列宽变大后行高回落",
          std::to_string(h0) + " -> " + std::to_string(h1));

    // 真拖表头列边界：鼠标移动过程中行高就要跟着变（不是等松开）
    v.setColumnWidth(0, 60);
    const int hDrag0 = v.rowHeightAt(0);
    const int hh = v.headerHeight();
    MouseEvent down(MouseAction::MousePress, Point(v.columnWidth(0), hh / 2), Point(0, 0), MouseButton::Left,
                    LeftButton, 0, NoModifier);
    v.mousePressEvent(down);
    MouseEvent move(MouseAction::MouseMove, Point(220, hh / 2), Point(0, 0), MouseButton::Left, LeftButton, 0,
                    NoModifier);
    v.mouseMoveEvent(move);
    check(v.columnWidth(0) >= 200, "拖动到 220", std::to_string(v.columnWidth(0)));
    check(v.rowHeightAt(0) < hDrag0, "拖动过程中行高实时回落",
          std::to_string(hDrag0) + " -> " + std::to_string(v.rowHeightAt(0)));
    MouseEvent up(MouseAction::MouseRelease, Point(220, hh / 2), Point(0, 0), MouseButton::Left, LeftButton, 0,
                  NoModifier);
    v.mouseReleaseEvent(up);

    v.setAutoRowHeight(false);
    expectInt("关掉自动行高回到固定值", v.rowHeightAt(0), 26);

    // 行数超过 autoRowHeightLimit：走懒量，只量视口附近，但视口里的行高必须是对的
    VectorTableModel big;
    big.setHeaders({"备注"});
    big.setColumnCount(1);
    big.setRowCount(6000);
    for (int r = 0; r < 6000; ++r)
        big.setCell(r, 0, "DN150X100 同心异径管 20# GB/T 12459 · 批次 2026-01 · 检验员 王工 · 复检合格");
    TestTable vb;
    vb.setModel(&big);
    vb.setRowHeight(26);
    vb.setAutoRowHeightLimit(5000);   // 6000 > 5000 → 懒量
    vb.setColumnWidths(std::vector<int>{60});
    vb.setStretchLastColumn(false);   // 同上：按设计宽度算折行
    vb.setGeometry(Rect(0, 0, 400, 300));
    vb.setCellWrap(true);
    vb.setAutoRowHeight(true);
    const int hLazy0 = vb.rowHeightAt(0);
    check(hLazy0 > 26, "大表懒量：视口内行高按折行算", std::to_string(hLazy0));
    vb.setColumnWidth(0, 220);
    check(vb.rowHeightAt(0) < hLazy0, "大表懒量：列宽变大行高回落",
          std::to_string(hLazy0) + " -> " + std::to_string(vb.rowHeightAt(0)));

    // 滚到中段再拖列宽：当前视口必须当场重算，不能等再滚一下补量
    vb.setScrollOffset(0, 3000 * 26);
    const int vis = vb.firstVisibleRow();
    check(vis > 1000, "滚到中段", std::to_string(vis));
    const int hMid = vb.rowHeightAt(vis);
    vb.setColumnWidth(0, 60);
    check(vb.rowHeightAt(vis) > hMid && vb.rowHeightAt(vis) > 26,
          "拖列宽后视口内行高立即更新", std::to_string(hMid) + " -> " + std::to_string(vb.rowHeightAt(vis)));
}

// ---- 列宽下限可配置 ----
void testMinColumnWidth() {
    std::printf("\n[u] 列宽下限\n");
    VectorTableModel m;
    m.setHeaders({"A"});
    m.setRowCount(2);
    m.setColumnCount(1);

    TestTable v;
    v.setModel(&m);
    v.setColumnWidths(std::vector<int>{120});
    v.setStretchLastColumn(false);
    v.setGeometry(Rect(0, 0, 400, 300));

    expectInt("默认下限 24", v.minimumColumnWidth(), 24);
    v.setMinimumColumnWidth(60);
    expectInt("设置后读回", v.minimumColumnWidth(), 60);
    v.setColumnWidth(0, 30);
    expectInt("设宽度不会低于下限", v.columnWidth(0), 60);
}

// ---- 浮层滚动条：不占视口、需要滚才出现、平时收窄隐藏，光标进边缘带才显形加宽 ----
void testOverlayScrollBars() {
    std::printf("\n[t2] 浮层滚动条\n");
    VectorTableModel m;
    m.setColumnCount(3);
    m.setRowCount(5);   // 5 行装得下，两轴都不该有可滚范围

    TestTable v;   // 夹具默认关浮层，这里手动开
    v.setModel(&m);
    v.setColumnWidths(std::vector<int>(3, 100));   // 3×100 正好等于窗口宽
    v.setStretchLastColumn(false);
    v.setGeometry(Rect(0, 0, 300, 300));

    check(!v.scrollBarOverlay(), "夹具默认还是预留滚动条", "off");
    v.setScrollBarOverlay(true);
    check(v.scrollBarOverlay(), "开浮层", "on");
    expectInt("浮层不扣视口宽度", v.viewport().w, 300);
    expectInt("浮层不扣视口高度", v.viewport().h, 300);
    check(!v.horizontalBarShown(), "装得下就没有横条（不再常亮）", "off");
    check(!v.verticalBarShown(), "装得下就没有竖条", "off");

    // 静止态真画一帧：一条都不画
    {
        DisplayList cmds;
        DisplayListCanvas c(cmds, Rect(0, 0, 300, 300), 1.0f);
        v.paintTree(c);
        check(!v.horizontalBar().visible && !v.verticalBar().visible, "静止态不画条子", "hidden");
        expectInt("静止态显形进度 0", v.barReveal() > 0.5f ? 1 : 0, 0);
    }

    // 拖宽一列 → 真的超宽 → 横条按需出现（不是"浮层就常亮"）
    v.setColumnWidth(0, 400);
    check(v.horizontalBarShown(), "超宽后横条按需出现", "on");
    expectInt("视口宽度不被滚动条吃掉", v.viewport().w, 300);
    expectInt("最大横向滚动量 = 超出的宽度", v.maximumScrollX(), v.totalColumnWidth() - 300);
    expectInt("静止态粗细 = 4dp", v.barThickness(), v.dp(4));

    // 光标压到右下角边缘带：命中 + 每帧推进 → 显形、加宽
    MouseEvent onBar(MouseAction::MouseMove, Point(150, 297), Point(0, 0), MouseButton::None, 0, 0, NoModifier);
    v.mouseMoveEvent(onBar);
    check(v.barHovered(), "边缘带命中（4dp 的细条也能压中）", "on");
    anim::tickAll(200.0);
    check(v.barReveal() > 0.9f, "悬停后显形进度拉满", std::to_string(v.barReveal()));
    expectInt("悬停后加宽到 9dp", v.barThickness(), v.dp(9));

    {
        DisplayList cmds;
        DisplayListCanvas c(cmds, Rect(0, 0, 300, 300), 1.0f);
        v.paintTree(c);
        const Rect hb = v.horizontalBar().thumb;
        check(v.horizontalBar().visible, "显形后横条在画", "visible");
        check(hb.y + hb.h <= 300, "横条不越出下边界", std::to_string(hb.y + hb.h));
        check(hb.w < v.horizontalBar().track.w, "超宽后滑块短于滑轨",
              std::to_string(hb.w) + "/" + std::to_string(v.horizontalBar().track.w));
    }

    // 光标离开边缘带：退回隐藏态
    MouseEvent offBar(MouseAction::MouseMove, Point(150, 100), Point(0, 0), MouseButton::None, 0, 0, NoModifier);
    v.mouseMoveEvent(offBar);
    check(!v.barHovered(), "离开边缘带不再命中", "off");
    anim::tickAll(200.0);
    expectInt("退回静止粗细", v.barThickness(), v.dp(4));

    // 始终显示（AlwaysOn）：内容装得下也占着那条边，且永远在窗口内
    v.setColumnWidth(0, 100);   // 先回到装得下的宽度
    v.setHorizontalScrollBarPolicy(ScrollView::BarPolicy::AlwaysOn);
    check(v.horizontalBarShown(), "AlwaysOn：没有可滚范围也在", "on");
    {
        DisplayList cmds;
        DisplayListCanvas c(cmds, Rect(0, 0, 300, 300), 1.0f);
        v.paintTree(c);
        const Rect hb = v.horizontalBar().thumb;
        check(v.horizontalBar().visible, "AlwaysOn 会被画出来", "visible");
        check(hb.y + hb.h <= 300 && hb.x >= 0, "AlwaysOn 条子仍在窗口内",
              std::to_string(hb.x) + ".." + std::to_string(hb.y + hb.h));
        expectInt("AlwaysOn 时滑块撑满滑轨（没可滚范围）", hb.w, v.horizontalBar().track.w);
    }
    v.setHorizontalScrollBarPolicy(ScrollView::BarPolicy::AsNeeded);
    check(!v.horizontalBarShown(), "切回 AsNeeded 且弹回 100 宽", "off");

    // 旁听通道：格内容会先把移动事件吃掉，条子照样得显形（窗口沿祖先链回调）
    v.setVerticalScrollBarPolicy(ScrollView::BarPolicy::AlwaysOn);
    v.observePointerMove(Point(297, 150));
    check(v.barHovered(), "旁听也能压中边缘带", "on");
    anim::tickAll(200.0);
    check(v.barReveal() > 0.9f, "旁听后同样显形", std::to_string(v.barReveal()));
    // 显形后边缘带接管命中（等于 Qt 里滚动条是独立子控件）：按下能拖条
    m.setRowCount(200);   // 先让竖向真有可滚范围
    v.setScrollOffset(0, 0);
    MouseEvent pressBar(MousePress, Point(297, 150), Point(0, 0), MouseButton::Left, 1, 0, NoModifier);
    check(v.mousePressEvent(pressBar), "显形后按在边缘带上 = 拖条", "accepted");
    MouseEvent dragBar(MouseMove, Point(297, 200), Point(0, 0), MouseButton::Left, 1, 0, NoModifier);
    v.mouseMoveEvent(dragBar);
    check(v.scrollY() > 0, "拖条真的滚了", std::to_string(v.scrollY()));
    MouseEvent releaseBar(MouseRelease, Point(297, 200), Point(0, 0), MouseButton::Left, 0, 0, NoModifier);
    v.mouseReleaseEvent(releaseBar);

    // 表头那一段仍归"拖列宽"：列边界上不被条子抢走
    v.setHeaderVisible(true);
    const int hh = v.headerHeight();
    check(hh > 0, "表头高度非 0", std::to_string(hh));
    const int edgeX = v.columnWidth(0);
    const int w0 = v.columnWidth(0);
    v.setScrollOffset(0, 0);   // 表头不受纵向滚动影响，横向要归零才能用列坐标
    MouseEvent pressEdge(MousePress, Point(edgeX, hh / 2), Point(0, 0), MouseButton::Left, 1, 0, NoModifier);
    v.mousePressEvent(pressEdge);
    MouseEvent dragEdge(MouseMove, Point(edgeX + 30, hh / 2), Point(0, 0), MouseButton::Left, 1, 0, NoModifier);
    v.mouseMoveEvent(dragEdge);
    expectInt("表头列边界照样能拖列宽", v.columnWidth(0), w0 + 30);
    MouseEvent releaseEdge(MouseRelease, Point(edgeX + 30, hh / 2), Point(0, 0), MouseButton::Left, 0, 0, NoModifier);
    v.mouseReleaseEvent(releaseEdge);

    v.setVerticalScrollBarPolicy(ScrollView::BarPolicy::AsNeeded);
    v.observePointerMove(Point(150, 150));
    anim::tickAll(200.0);
}

// ---- 筛选面板：拖滚动条（含越界/极值坐标）+ 每步重绘，不许崩 ----
void testFilterDragFuzz() {
    std::printf("\n[v] 筛选面板拖滚动条\n");
    FilterPanel p;
    std::vector<std::string> vals;
    for (int i = 0; i < 400; ++i) vals.push_back("值" + std::to_string(i));
    p.open(0, "规格", vals, {});
    p.setGeometry(Rect(0, 0, 300, 420));

    DisplayList list;
    DisplayListCanvas c(list, Rect(0, 0, 300, 420), 1.f);
    p.paint(c);

    const int barX = 300 - 10 - 8 / 2 - 2;   // 贴右侧那条
    MouseEvent down(MousePress, Point(barX, 300), Point(0, 0), MouseButton::Left, 1, 0, 0);
    p.mousePressEvent(down);

    const int ys[] = {300, 120, 400, 10, -100000, 500000, 78, 371, 250000, -250000};
    for (int round = 0; round < 60; ++round) {
        for (int y : ys) {
            MouseEvent mv(MouseMove, Point(barX, y), Point(0, 0), MouseButton::Left, 1, 0, 0);
            p.mouseMoveEvent(mv);
            DisplayList l2;
            DisplayListCanvas c2(l2, Rect(0, 0, 300, 420), 1.f);
            p.paint(c2);
        }
    }
    MouseEvent up(MouseRelease, Point(barX, 400), Point(0, 0), MouseButton::Left, 0, 0, 0);
    p.mouseReleaseEvent(up);
    check(true, "60 轮越界拖动未崩溃", std::to_string(p.visibleCount()));
}

// ---- 筛选面板：搜索后点确定，按命中结果写回，而不是全选 ----
void testEmptyFilterResult() {
    VectorTableModel rows;
    rows.setHeaders({"类别", "状态"});
    rows.setRowCount(3);
    rows.setRow(0, {"A", "在用"});
    rows.setRow(1, {"B", "在用"});
    rows.setRow(2, {"B", "停用"});
    FilterTableModel proxy;
    proxy.setSource(&rows);
    proxy.setColumnFilter(1, {"在用"});
    proxy.setColumnFilter(0, {"A"});
    Window owner;
    owner.resize(520, 360);
    owner.setPopupPanelMode(Window::PopupPanelMode::Overlay);
    TableView view(&owner);
    view.setGeometry(owner.rect());
    view.setModel(&proxy);
    view.setFilterEnabled(true);
    auto open = [&]() -> FilterPanel* {
        view.openFilterPanel(0);
        auto* panel = owner.overlays().empty() ? nullptr : dynamic_cast<FilterPanel*>(owner.overlays().back());
        check(panel && panel->visibleCount() == 2, "级联候选 A、B", "");
        return panel;
    };
    auto key = [](FilterPanel& p, int k) {
        KeyEvent event(k, NoModifier, "");
        p.keyPressEvent(event);
    };
    auto clickTools = [](FilterPanel& p, bool clear) {
        const Point at(clear ? p.width() - p.dp(15) : p.dp(15), p.dp(55));
        MouseEvent down(MouseAction::MousePress, at, at, MouseButton::Left, LeftButton, 0, NoModifier);
        MouseEvent up(MouseAction::MouseRelease, at, at, MouseButton::Left, NoButton, 0, NoModifier);
        p.mousePressEvent(down);
        p.mouseReleaseEvent(up);
    };

    auto* p = open();
    if (!p) return;
    p->setSearchText("Z");
    key(*p, Key_Escape);
    check(proxy.rowCount() == 1 && proxy.cellText(0, 0) == "A", "无命中取消保持原条件", "");
    if (!(p = open())) return;
    p->setSearchText("Z");
    key(*p, Key_Return);
    check(proxy.rowCount() == 0 && proxy.filter().columnBlocked(0) && view.columnFiltered(0),
          "搜索零命中确定应显示零行并点亮漏斗", std::to_string(proxy.rowCount()));
    if (!(p = open())) return;
    expectInt("零命中重开无勾选", p->checkedCount(), 0);
    clickTools(*p, false);
    key(*p, Key_Escape);
    check(proxy.filter().columnBlocked(0), "重开后取消仍保留全不选", "");
    if (!(p = open())) return;
    clickTools(*p, true);
    check(proxy.rowCount() == 2 && !view.columnFiltered(0) && !view.filterPanelOpen(),
          "清除筛选只移除当前列", std::to_string(proxy.rowCount()));
    if (!(p = open())) return;
    clickTools(*p, false);
    key(*p, Key_Return);
    expectInt("全不选得到零行", proxy.rowCount(), 0);
    if (!(p = open())) return;
    expectInt("全不选重开无勾选", p->checkedCount(), 0);
    clickTools(*p, false);
    key(*p, Key_Return);
    check(proxy.rowCount() == 2 && !proxy.filter().columnBlocked(0) &&
          proxy.columnFilter(1) == std::vector<std::string>{"在用"}, "全选恢复另一列匹配记录", "");
}

void testFilterSearchApply() {
    std::printf("\n[z] 筛选面板搜索后确定\n");
    FilterPanel p;
    std::vector<std::string> vals;
    for (int i = 0; i < 200; ++i) vals.push_back("规格" + std::to_string(i));
    p.open(2, "规格", vals, {});
    p.setGeometry(Rect(0, 0, 320, 420));

    std::vector<std::string> applied;
    bool appliedNone = false;
    p.onApply = [&](int, std::vector<std::string> v) { applied = std::move(v); };
    p.onApplyNone = [&](int) { appliedNone = true; };
    p.onDismiss = [] {};

    p.setSearchText("规格1");
    expectInt("搜索命中 111 个", p.visibleCount(), 111);
    KeyEvent ret(Key_Return, NoModifier, "");
    p.keyPressEvent(ret);
    check(!appliedNone && applied.size() == 111, "确定按搜索结果写回",
          std::to_string(applied.size()));
    check(!applied.empty() && applied.front() == "规格1", "写回的是命中的值", applied.front());
}

// ---- 筛选面板：值很多时拖到底部（滚动量算溢出会算出负偏移）----
void testFilterBarHugeList() {
    std::printf("\n[w] 筛选面板大列表拖到底\n");
    FilterPanel p;
    std::vector<std::string> vals;
    vals.reserve(1040000);
    for (int i = 0; i < 1040000; ++i) vals.push_back("值" + std::to_string(i));
    p.open(0, "规格", vals, {});
    p.setGeometry(Rect(0, 0, 300, 420));

    const int barX = 300 - 10 - 4;
    MouseEvent down(MousePress, Point(barX, 300), Point(0, 0), MouseButton::Left, 1, 0, 0);
    p.mousePressEvent(down);
    for (int round = 0; round < 5; ++round) {
        MouseEvent mv(MouseMove, Point(barX, 419), Point(0, 0), MouseButton::Left, 1, 0, 0);
        p.mouseMoveEvent(mv);
        DisplayList l2;
        DisplayListCanvas c2(l2, Rect(0, 0, 300, 420), 1.f);
        p.paint(c2);
    }
    MouseEvent up(MouseRelease, Point(barX, 419), Point(0, 0), MouseButton::Left, 0, 0, 0);
    p.mouseReleaseEvent(up);
    check(true, "大列表拖到底未崩溃", std::to_string(p.visibleCount()));
}

// ---- 排序：内置模型按列类型选序、降序、自定义比较器、三种算法结果一致 ----
void testSortModel() {
    std::printf("\n[x] 模型排序\n");
    VectorTableModel m;
    m.setHeaders({"数量", "名称"});
    m.setRowCount(4);
    m.setColumnCount(2);
    const char* nums[4] = {"10", "2", "1", "30"};
    const char* names[4] = {"b", "A", "c", "a"};
    for (int r = 0; r < 4; ++r) {
        m.setCell(r, 0, nums[r]);
        m.setCell(r, 1, names[r]);
    }

    check(m.sortByColumn(0, SortOrder::Ascending), "数值列升序", "true");
    expectInt("1 最小", std::atoi(std::string(m.cellText(0, 0)).c_str()), 1);
    expectInt("2 第二", std::atoi(std::string(m.cellText(1, 0)).c_str()), 2);
    expectInt("10 第三（按数值不是按文本）", std::atoi(std::string(m.cellText(2, 0)).c_str()), 10);
    expectInt("30 最大", std::atoi(std::string(m.cellText(3, 0)).c_str()), 30);

    check(m.sortByColumn(0, SortOrder::Descending), "数值列降序", "true");
    expectInt("降序最大在前", std::atoi(std::string(m.cellText(0, 0)).c_str()), 30);

    check(m.sortByColumn(1, SortOrder::Ascending), "文本列升序", "true");
    const std::string t0(m.cellText(0, 1));
    const std::string t1(m.cellText(1, 1));
    check((t0 == "A" || t0 == "a") && (t1 == "A" || t1 == "a"), "不区分大小写",
          t0 + "/" + t1);
    check(m.cellText(2, 1) == "b" && m.cellText(3, 1) == "c", "b 在 c 前", std::string(m.cellText(2, 1)));

    // 自定义比较器：按字符串长度排（演示"用户传入比较器"这条口子）
    struct LenComparator : CellComparator {
        int compare(std::string_view a, std::string_view b) const override {
            return a.size() < b.size() ? -1 : (a.size() > b.size() ? 1 : 0);
        }
    } len;
    m.setCell(0, 1, "xxxx");
    m.setCell(1, 1, "z");
    m.setCell(2, 1, "yy");
    check(m.sortByColumn(1, SortOrder::Ascending, &len), "自定义比较器排序", "true");
    expectInt("最短在前", static_cast<int>(m.cellText(0, 1).size()), 1);
    expectInt("最长在后", static_cast<int>(m.cellText(3, 1).size()), 4);

    // 所有算法结果必须一致（相等行按行号兜底）；插入排序的结果当基准
    const TextComparator text;
    std::vector<int> ref{0, 1, 2, 3};
    sortRowsByColumn(ref, m, 1, text, SortOrder::Ascending, SortAlgorithm::Insertion);
    for (SortAlgorithm algo : {SortAlgorithm::Stable, SortAlgorithm::Merge, SortAlgorithm::Quick,
                               SortAlgorithm::Heap, SortAlgorithm::Shell, SortAlgorithm::Insertion,
                               SortAlgorithm::Selection, SortAlgorithm::Bubble}) {
        std::vector<int> rows{0, 1, 2, 3};
        check(sortRowsByColumn(rows, m, 1, text, SortOrder::Ascending, algo),
              std::string("算法可用 ") + sortAlgorithmName(algo), "true");
        check(rows == ref, std::string("结果一致 ") + sortAlgorithmName(algo), "same");
    }
}

// ---- 排序：点表头 → 切换方向 → 模型换序、指示器跟着走 ----
void testHeaderClickSort() {
    std::printf("\n[y] 点表头排序\n");
    VectorTableModel m;
    m.setHeaders({"数量"});
    m.setRowCount(3);
    m.setColumnCount(1);
    m.setCell(0, 0, "10");
    m.setCell(1, 0, "2");
    m.setCell(2, 0, "1");

    TestTable v;
    v.setModel(&m);
    v.setColumnWidths(std::vector<int>{160});
    v.setGeometry(Rect(0, 0, 400, 300));

    const int hh = v.headerHeight();
    check(hh > 0, "有表头才点得到", std::to_string(hh));
    int sortCol = -1;
    SortOrder order = SortOrder::None;
    v.sortChanged.connect([&](int c, SortOrder o) { sortCol = c; order = o; });

    auto clickHeader = [&](int x) {
        MouseEvent down(MouseAction::MousePress, Point(x, hh / 2), Point(0, 0), MouseButton::Left, LeftButton, 0,
                        NoModifier);
        v.mousePressEvent(down);
        MouseEvent up(MouseAction::MouseRelease, Point(x, hh / 2), Point(0, 0), MouseButton::Left, 0, 0, NoModifier);
        v.mouseReleaseEvent(up);
    };
    clickHeader(20);
    expectInt("第一次点发第 0 列", sortCol, 0);
    check(order == SortOrder::Ascending, "第一次升序", std::to_string(static_cast<int>(order)));
    expectInt("升序后首行 1", std::atoi(std::string(m.cellText(0, 0)).c_str()), 1);
    expectInt("指示器列号", v.sortColumn(), 0);
    check(v.sortAscending(), "指示器向上", "true");

    clickHeader(20);
    check(order == SortOrder::Descending, "第二次降序", std::to_string(static_cast<int>(order)));
    expectInt("降序后首行 10", std::atoi(std::string(m.cellText(0, 0)).c_str()), 10);

    clickHeader(20);
    check(order == SortOrder::None, "第三次取消排序", std::to_string(static_cast<int>(order)));
    expectInt("取消后回到原始顺序", std::atoi(std::string(m.cellText(0, 0)).c_str()), 10);
    expectInt("取消后指示器清空", v.sortColumn(), -1);

    v.setClickSortEnabled(false);
    clickHeader(20);
    check(order == SortOrder::None, "关掉点击排序后不再变化", std::to_string(static_cast<int>(order)));
}

// ---- 34. 整行多选：Ctrl 点选 / Shift 连选 / 拖选 / Ctrl+A / 键盘 / 模型缩水 ----
void testMultiRowSelection() {
    std::printf("\n[34] 整行多选\n");
    VectorTableModel m;
    m.setRowCount(200);
    m.setColumnCount(4);
    TestTable v;
    v.setModel(&m);
    v.setSelectionMode(TableView::SelectionMode::MultiRow);
    v.setGeometry(Rect(0, 0, 500, 400));

    const int r = v.rowHeight();
    auto yOf = [r](int row) { return row * r + r / 2; };
    auto press = [&](int row, int mods) {
        MouseEvent e(MouseAction::MousePress, Point(40, yOf(row)), Point(0, 0), MouseButton::Left, LeftButton, 0,
                     mods);
        v.mousePressEvent(e);
    };
    auto release = [&](int row, int mods) {
        MouseEvent e(MouseAction::MouseRelease, Point(40, yOf(row)), Point(0, 0), MouseButton::Left, LeftButton, 0,
                     mods);
        v.mouseReleaseEvent(e);
    };

    int clicks = 0;
    v.rowClicked.connect([&](int) { ++clicks; });
    int selChanges = 0;
    v.selectionChanged.connect([&] { ++selChanges; });

    press(2, NoModifier);
    release(2, NoModifier);
    expectInt("裸点只选一行", v.selectedRowCount(), 1);
    check(v.isRowSelected(2), "选中的是第 3 行", "ok");
    expectInt("rowClicked 照常发", clicks, 1);

    press(5, ControlModifier);
    release(5, ControlModifier);
    expectInt("Ctrl 点选累加", v.selectedRowCount(), 2);
    check(v.isRowSelected(2) && v.isRowSelected(5), "两行都在", "ok");
    expectInt("Ctrl 点选不算一次点击", clicks, 1);
    expectInt("当前行跟到最后点的", v.selectedRow(), 5);

    press(5, ControlModifier);
    release(5, ControlModifier);
    expectInt("Ctrl 再点取消", v.selectedRowCount(), 1);
    check(!v.isRowSelected(5), "第 6 行已取消", "ok");
    check(v.isRowSelected(v.selectedRow()), "当前行永远落在选集里", "row=" + std::to_string(v.selectedRow()));

    press(9, ShiftModifier);
    release(9, ShiftModifier);
    expectInt("Shift 连选 5..9", v.selectedRowCount(), 5);
    check(v.isRowSelected(5) && v.isRowSelected(9), "两端都在", "ok");

    // 按住第 2 行拖到第 5 行：拉出一段
    press(1, NoModifier);
    MouseEvent mv(MouseAction::MouseMove, Point(40, yOf(4)), Point(0, 0), MouseButton::Left, LeftButton, 0,
                  NoModifier);
    v.mouseMoveEvent(mv);
    expectInt("拖出 1..4 共 4 行", v.selectedRowCount(), 4);
    release(4, NoModifier);

    v.clearSelection();
    expectInt("clearSelection 清空选集", v.selectedRowCount(), 0);
    expectInt("clearSelection 清当前行", v.selectedRow(), -1);

    KeyEvent ctrlA(0x41, ControlModifier, "");
    v.keyPressEvent(ctrlA);
    expectInt("Ctrl+A 全选", v.selectedRowCount(), 200);
    check(v.isRowSelected(0) && v.isRowSelected(199), "首末行都选中", "ok");
    expectInt("全选仍是虚拟化", v.liveChildren(), 0);

    v.selectRows({7});
    KeyEvent down(Key_Down, NoModifier, "");
    v.keyPressEvent(down);
    expectInt("裸 Down 塌成一行", v.selectedRowCount(), 1);
    expectInt("裸 Down 落到下一行", v.selectedRow(), 8);

    KeyEvent shiftDown(Key_Down, ShiftModifier, "");
    v.keyPressEvent(shiftDown);
    expectInt("Shift+Down 扩成两行", v.selectedRowCount(), 2);
    check(v.isRowSelected(8) && v.isRowSelected(9), "8/9 都在", "ok");

    KeyEvent space(Key_Space, NoModifier, "");
    v.keyPressEvent(space);
    expectInt("空格取消当前行", v.selectedRowCount(), 1);

    check(selChanges >= 10, "selectionChanged 有通知", "n=" + std::to_string(selChanges));

    // 行数缩水：越界行号必须自己消失，不留给上层一堆假行
    v.selectRows({0, 5, 150});
    m.setRowCount(100);
    expectInt("模型缩水后越界项被丢", v.selectedRowCount(), 2);
    check(!v.isRowSelected(150), "第 151 行已不在选集里", "ok");

    // 回到单选：多选集必须清干净
    v.setSelectionMode(TableView::SelectionMode::SingleRow);
    expectInt("换回单选清多选集", v.selectedRowCount(), 0);
}

} // namespace

int main() {
    setFontEngine(&g_stubFont);   // 量文字的逻辑要有字体引擎才跑得起来
    std::printf("NakedUI TableView test\n");
    testEmpty();
    testMetrics();
    testScrollMid();
    testSelection();
    testSelectedIndicator();
    testKeyboard();
    testMouse();
    testModelSwitch();
    testCellChanged();
    testHeader();
    testColumnResize();
    testHeaderResizeDrag();
    testColumnMove();
    testResizeModes();
    testHorizontalScroll();
    testRangeSelection();
    testRangeAutoScroll();
    testEdit();
    testEditFollowsCell();
    testFilterProxy();
    testFindReplace();
    testFindReplaceCost();
    testFindReplaceWindow();
    testWrap();
    testCellParts();
    testFilterIcon();
    testHeaderSlots();
    testStretchLast();
    testPartsNotEditable();
    testCharWrap();
    testAutoFitParts();
    testColumnAlignment();
    testAutoRowHeight();
    testMinColumnWidth();
    testOverlayScrollBars();
    testFilterDragFuzz();
    testFilterBarHugeList();
    testFilterSearchApply();
    testEmptyFilterResult();
    testSortModel();
    testHeaderClickSort();
    testMultiRowSelection();
    std::printf("\nfails=%d\n", g_fails);
    return g_fails == 0 ? 0 : 1;
}

