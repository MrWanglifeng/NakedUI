// NakedUI - 模型区间通知单测（F 项）
// 覆盖：dataChanged 一条信号一次脏、可见交集裁剪、空区间不触发、
//       行增删触发重排、折行+自动行高下区间变化要重算行高、VirtualList::refreshRows。
// 期望输出末行 fails=0。
#include "nakedui/graphics/display_list.h"
#include "nakedui/graphics/font.h"
#include "nakedui/model/vector_table_model.h"
#include "nakedui/widgets/tableview.h"
#include "nakedui/widgets/virtuallist.h"
#include "raster/display_list_canvas.h"

#include <cstdio>
#include <string>
#include <vector>

using namespace nui;

namespace {

int g_fails = 0;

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
    std::printf("%s %-44s %s\n", ok ? "PASS" : "FAIL", tag.c_str(), detail.c_str());
}

void expectInt(const char* tag, int got, int want) {
    char buf[160];
    std::snprintf(buf, sizeof buf, "got=%d want=%d", got, want);
    check(got == want, tag, buf);
}

class TestTable : public TableView {
public:
    TestTable() { setScrollBarOverlay(false); }
};

void setup(TestTable& v, VectorTableModel& m, int rows, int cols) {
    m.setColumnCount(cols);
    m.setRowCount(rows);
    for (int r = 0; r < rows; ++r) {
        std::vector<std::string> t;
        for (int c = 0; c < cols; ++c) t.push_back("r" + std::to_string(r) + "c" + std::to_string(c));
        m.setRow(r, t);
    }
    v.setModel(&m);
    v.setRowHeight(26);
    v.setColumnWidths(std::vector<int>(static_cast<size_t>(cols), 120));
    v.setStretchLastColumn(false);
    v.setGeometry(Rect(0, 0, 900, 600));
}

// ---- 1. 一条信号一次脏：视口内区间 ----
void testOneSignalOneDirty() {
    std::printf("\n[1] 视口内区间：一条信号只脏一次\n");
    VectorTableModel m;
    TestTable v;
    setup(v, m, 100, 4);
    expectInt("初始 repaintedRanges", v.repaintedRanges(), 0);
    expectInt("firstVisibleRow", v.firstVisibleRow(), 0);

    m.notifyDataChanged(2, 5, 0, 2);
    expectInt("区间(2..5,0..2) 一次", v.repaintedRanges(), 1);
    expectInt("区间不碰单格计数", v.repaintedCells(), 0);

    // 同一段再发一次：还是一条信号一次
    m.notifyDataChanged(2, 5, 0, 2);
    expectInt("同区间再发一次", v.repaintedRanges(), 2);

    // 整表
    m.notifyAllChanged();
    expectInt("notifyAllChanged", v.repaintedRanges(), 3);
}

// ---- 2. 空区间 / 越界区间不触发 ----
void testEmptyRange() {
    std::printf("\n[2] 空区间与越界\n");
    VectorTableModel m;
    TestTable v;
    setup(v, m, 100, 4);

    m.notifyDataChanged(5, 4, 0, 3);   // first > last
    expectInt("空区间不发信号", v.repaintedRanges(), 0);
    m.notifyDataChanged(3, 3, 2, 1);   // 列也是空区间
    expectInt("空列区间不发信号", v.repaintedRanges(), 0);
    m.notifyDataChanged(-5, -1, 0, 3); // 负数区间
    expectInt("负区间不发信号", v.repaintedRanges(), 0);
    m.notifyRowsChanged(0, -1);        // 整行接口也守同一规矩
    expectInt("notifyRowsChanged 空区间", v.repaintedRanges(), 0);

    // 视口外：信号照发（模型不知道视口），但脏区计算会直接返回
    m.notifyDataChanged(80, 90, 0, 3);
    expectInt("视口外仍算一次区间", v.repaintedRanges(), 1);
}

// ---- 3. 区间与视口求交：只脏交集，不整表 ----
void testClampToViewport() {
    std::printf("\n[3] 交集裁剪\n");
    VectorTableModel m;
    TestTable v;
    setup(v, m, 100, 4);
    const int lastRow = v.lastVisibleRow();
    const int lastCol = v.lastVisibleColumn();
    check(lastRow < 99, "视口装不下 100 行", "last=" + std::to_string(lastRow));
    check(lastCol < 3 || v.totalColumnWidth() <= v.viewport().w,
          "列要么装得下要么裁得到", "lastCol=" + std::to_string(lastCol));

    // 跨视口下方的长区间：交集是 [0..lastRow]，不该整表重绘
    m.notifyDataChanged(0, 99, 0, 3);
    expectInt("跨视口区间一次", v.repaintedRanges(), 1);
    // 完全在视口下方（滚到顶时）
    m.notifyDataChanged(lastRow + 3, 99, 0, 3);
    expectInt("视口下方区间一次", v.repaintedRanges(), 2);
}

// ---- 4. 行增删：必须重排（内容高度跟着变） ----
void testRowStructure() {
    std::printf("\n[4] 行增删触发重排\n");
    VectorTableModel m;
    TestTable v;
    setup(v, m, 100, 4);
    const int hBefore = v.contentSize().h;

    m.setRowCount(140);
    m.rowsInserted.emit(100, 139);
    expectInt("contentSize.h 跟着变", v.contentSize().h, 140 * v.rowHeight());
    check(v.contentSize().h > hBefore, "内容变高", "h=" + std::to_string(v.contentSize().h));

    m.setRowCount(100);
    m.rowsRemoved.emit(100, 139);
    expectInt("删回 100 行", v.contentSize().h, 100 * v.rowHeight());
    expectInt("maximumScrollY 跟着回退", v.maximumScrollY(), 100 * v.rowHeight() - 600);
}

// ---- 5. 折行 + 自动行高：区间变化要重算行高 ----
void testAutoRowHeightRange() {
    std::printf("\n[5] 折行+自动行高：区间变化重算行高\n");
    VectorTableModel m;
    TestTable v;
    setup(v, m, 20, 2);
    v.setCellWrap(true);
    v.setColumnWidths(std::vector<int>{120, 120});
    v.setAutoRowHeight(true);

    const int base1 = v.rowRect(4).h;          // 单行基准（含内边距 / 最小行高夹紧）
    // 第 3 行塞一段长文本：折行后行高必须正好是"整数个 16px 行 + 6px 内边距"
    // （TableView 的自动行高口径：sz.h + dp(6)，并夹到不小于固定行高）
    m.setCell(3, 0, "0123456789 0123456789 0123456789 0123456789");
    const int h3 = v.rowRect(3).h;
    check((h3 - 6) % 16 == 0, "行高 = n×行高 + 内边距",
          "h=" + std::to_string(h3) + " n=" + std::to_string((h3 - 6) / 16));
    check(h3 - 6 >= 4 * 16, "39 字在 120px 列里至少 4 行", "h=" + std::to_string(h3));
    check(h3 > base1, "行高变大", "h=" + std::to_string(h3) + " base=" + std::to_string(base1));
    // 第 4 行没动，行高应还原成单行
    expectInt("未动的行保持一行", v.rowRect(4).h, base1);
}

// ---- 6. VirtualList::refreshRows ----
class Row : public Widget {};

void testVirtualListRefresh() {
    std::printf("\n[6] VirtualList::refreshRows\n");
    VirtualList list;
    list.setItemCount(1000);
    list.setRowHeight(20);
    int binds = 0;
    std::vector<int> boundRows;
    list.setItemFactory([]() { return static_cast<Widget*>(new Row()); });
    list.setItemBinder([&](Widget*, int idx) {
        ++binds;
        boundRows.push_back(idx);
    });
    list.setGeometry(Rect(0, 0, 300, 200));

    DisplayList cmds;
    DisplayListCanvas c(cmds, Rect(0, 0, 300, 200), 1.0f);
    list.paintTree(c);   // 首帧：建池 + 绑定首屏
    const int firstBinds = binds;
    check(firstBinds > 0, "首帧有绑定", "binds=" + std::to_string(firstBinds));

    // 视口内的行：就地重绑
    boundRows.clear();
    list.refreshRows(2, 5);
    expectInt("视口内 4 行重绑", binds - firstBinds, 4);
    check(boundRows.size() == 4 && boundRows[0] == 2 && boundRows[3] == 5, "绑定的是第 2..5 行",
          "rows=" + std::to_string(boundRows.empty() ? -1 : boundRows.front()));

    // 视口外：不重绑
    const int beforeOut = binds;
    list.refreshRows(500, 510);
    expectInt("视口外不重绑", binds, beforeOut);

    // 越界夹紧
    const int beforeClamp = binds;
    list.refreshRows(-10, 1);
    expectInt("越界夹到 0..1", binds - beforeClamp, 2);

    // 空区间 / 空列表
    const int beforeNull = binds;
    list.refreshRows(5, 4);
    expectInt("空区间不重绑", binds, beforeNull);
    VirtualList empty;
    empty.setRowHeight(20);
    empty.refreshRows(0, 10);   // 不崩即可
    check(true, "空列表 refreshRows 不崩", "ok");
}

} // namespace

int main() {
    setFontEngine(&g_stubFont);
    testOneSignalOneDirty();
    testEmptyRange();
    testClampToViewport();
    testRowStructure();
    testAutoRowHeightRange();
    testVirtualListRefresh();

    std::printf("\n=== table_range_test: fails=%d ===\n", g_fails);
    return g_fails == 0 ? 0 : 1;
}
