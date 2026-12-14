// NakedUI - 布局单测：Layout 子项访问器 + GridLayout 轨道分配
// 期望输出末行 fails=0。
#include "nakedui/core/layout.h"
#include "nakedui/core/widget.h"

#include <cstdio>
#include <memory>
#include <string>
#include <vector>

using namespace nui;

namespace {

int g_fails = 0;

void check(bool ok, const std::string& tag, const std::string& detail) {
    if (!ok) ++g_fails;
    std::printf("%s %-34s %s\n", ok ? "PASS" : "FAIL", tag.c_str(), detail.c_str());
}

void expectInt(const char* tag, int got, int want) {
    char buf[128];
    std::snprintf(buf, sizeof buf, "got=%d want=%d", got, want);
    check(got == want, tag, buf);
}

void expectRect(const char* tag, const Rect& got, const Rect& want) {
    char buf[192];
    std::snprintf(buf, sizeof buf, "got=(%d,%d,%d,%d) want=(%d,%d,%d,%d)", got.x, got.y, got.w, got.h, want.x,
                  want.y, want.w, want.h);
    check(got == want, tag, buf);
}

// 尺寸固定的探针控件：不碰字体度量、不依赖 Application 初始化，
// 这样布局单测在任何环境下都是确定值。
class Probe : public Widget {
public:
    Probe(Size hint, Size minSize) : hint_(hint), min_(minSize) {}

    Size sizeHint() const override { return hint_; }
    Size minimumSizeHint() const override { return min_; }

private:
    Size hint_;
    Size min_;
};

// ---- 1. Layout 子项访问器 ----
void testBoxAccessors() {
    std::printf("\n[1] Layout 子项访问器\n");
    Layout box(Layout::Horizontal, Margins(4), 8);
    Probe a(Size(10, 10), Size(10, 10));
    Probe b(Size(10, 10), Size(10, 10));
    box.addWidget(&a);
    box.addSpacing(12);
    box.addWidget(&b, 2);

    expectInt("itemCount", box.itemCount(), 3);
    check(box.itemWidget(0) == &a, "itemWidget(0)", "== A");
    check(box.itemWidget(1) == nullptr, "itemWidget(1) 间距项", "== nullptr");
    check(box.itemWidget(2) == &b, "itemWidget(2)", "== B");
    check(box.itemIsSpacer(1), "itemIsSpacer(1)", "true");
    check(!box.itemIsSpacer(0), "itemIsSpacer(0)", "false");
    expectInt("itemStretch(2)", box.itemStretch(2), 2);
    expectInt("itemFixedSize(1)", box.itemFixedSize(1), 12);
    expectInt("itemFixedSize(0)", box.itemFixedSize(0), 0);

    // 不变式：pos(i+1) = pos(i) + extent(i) + itemSpacingAfter(i)
    expectInt("itemSpacingAfter(0) = spacing+12", box.itemSpacingAfter(0), 20);
    expectInt("itemSpacingAfter(1) = spacing", box.itemSpacingAfter(1), 8);
    expectInt("itemSpacingAfter(last)", box.itemSpacingAfter(2), 0);

    // 越界一律不崩、返回空值
    check(box.itemWidget(9) == nullptr, "itemWidget 越界", "== nullptr");
    check(box.itemWidget(-1) == nullptr, "itemWidget 负下标", "== nullptr");
    expectInt("itemStretch 越界", box.itemStretch(9), 0);
    expectInt("itemSpacingAfter 越界", box.itemSpacingAfter(9), 0);
    check(!box.itemIsSpacer(9), "itemIsSpacer 越界", "false");
}

// ---- 2. 3×3 网格：Fixed / Stretch / Content 三条规则同时生效 ----
void testGrid3x3() {
    std::printf("\n[2] GridLayout 3x3（Fixed 100 / Stretch / Content 40）\n");
    GridLayout grid(Margins(0), 10, 6);
    std::vector<std::unique_ptr<Probe>> cells;
    for (int r = 0; r < 3; ++r) {
        for (int c = 0; c < 3; ++c) {
            cells.push_back(std::make_unique<Probe>(Size(40, 20), Size(10, 5)));
            grid.addWidget(cells.back().get(), r, c);
        }
    }
    grid.setColumnWidth(0, 100);
    grid.setColumnMode(1, GridLayout::Stretch);
    grid.setColumnMode(2, GridLayout::Content);
    grid.setRowHeight(0, 30);
    grid.setRowMode(1, GridLayout::Stretch);
    grid.setRowMode(2, GridLayout::Content);

    expectInt("columnCount", grid.columnCount(), 3);
    expectInt("rowCount", grid.rowCount(), 3);

    // 列：100 + 240 + 40，间距 2×10；行：30 + 238 + 20，间距 2×6
    grid.apply(Rect(0, 0, 400, 300));

    expectInt("col0 宽", grid.columnWidth(0), 100);
    expectInt("col1 宽（吸收剩余）", grid.columnWidth(1), 240);
    expectInt("col2 宽（内容 40）", grid.columnWidth(2), 40);
    expectInt("col0 x", grid.columnPos(0), 0);
    expectInt("col1 x", grid.columnPos(1), 110);
    expectInt("col2 x", grid.columnPos(2), 360);

    expectInt("row0 高", grid.rowHeight(0), 30);
    expectInt("row1 高（吸收剩余）", grid.rowHeight(1), 238);
    expectInt("row2 高（内容 20）", grid.rowHeight(2), 20);
    expectInt("row1 y", grid.rowPos(1), 36);
    expectInt("row2 y", grid.rowPos(2), 280);

    // 每个格子的实际矩形（子控件 geometry 必须和轨道表一致）
    for (int r = 0; r < 3; ++r) {
        for (int c = 0; c < 3; ++c) {
            const Rect want(grid.columnPos(c), grid.rowPos(r), grid.columnWidth(c), grid.rowHeight(r));
            const char* tag = "cell 矩形";
            expectRect(tag, cells[static_cast<size_t>(r * 3 + c)]->geometry(), want);
        }
    }
    expectRect("cellRect(2,2)", grid.cellRect(2, 2), Rect(360, 280, 40, 20));

    // sizeHint / minimumSize：Stretch 轨道不贡献内容尺寸，只算下限
    expectRect("sizeHint 折算", Rect(0, 0, grid.sizeHint().w, grid.sizeHint().h), Rect(0, 0, 160, 62));
    expectRect("minimumSize 折算", Rect(0, 0, grid.minimumSize().w, grid.minimumSize().h), Rect(0, 0, 130, 47));
}

// ---- 3. 跨列：缺口平摊给非 Fixed 轨道 ----
void testColumnSpan() {
    std::printf("\n[3] GridLayout 跨列（Content + Content + Stretch，跨格要 400）\n");
    GridLayout grid(Margins(0), 10, 6);
    Probe a(Size(40, 20), Size(10, 10));
    Probe b(Size(60, 20), Size(10, 10));
    Probe wide(Size(400, 20), Size(10, 10));
    grid.addWidget(&a, 0, 0);
    grid.addWidget(&b, 0, 1);
    grid.addWidget(&wide, 0, 1, 1, 2);  // 跨 col1..col2
    grid.setColumnMode(2, GridLayout::Stretch);

    grid.apply(Rect(0, 0, 450, 100));
    // 跨格把 col1/col2 各撑 165 → 40 / 225 / 165，总宽正好 450
    expectInt("col0 宽", grid.columnWidth(0), 40);
    expectInt("col1 宽（含跨格缺口）", grid.columnWidth(1), 225);
    expectInt("col2 宽（含跨格缺口）", grid.columnWidth(2), 165);
    expectRect("跨列格子矩形", wide.geometry(), Rect(50, 0, 400, 20));
    expectRect("单列格子未被撑开", a.geometry(), Rect(0, 0, 40, 20));
}

// ---- 4. 跨行：缺口平摊给两行 ----
void testRowSpan() {
    std::printf("\n[4] GridLayout 跨行（跨行要 100，两行原本 40+20）\n");
    GridLayout grid(Margins(0), 10, 6);
    Probe top(Size(40, 40), Size(10, 10));
    Probe bottom(Size(40, 20), Size(10, 10));
    Probe tall(Size(60, 100), Size(10, 10));
    grid.addWidget(&top, 0, 0);
    grid.addWidget(&bottom, 1, 0);
    grid.addWidget(&tall, 0, 1, 2, 1);  // 跨 row0..row1

    grid.apply(Rect(0, 0, 200, 100));
    expectInt("row0 高（40+17）", grid.rowHeight(0), 57);
    expectInt("row1 高（20+17）", grid.rowHeight(1), 37);
    expectRect("跨行格子矩形", tall.geometry(), Rect(50, 0, 60, 100));
}

// ---- 5. 空间不足：按可压缩量等比削减，压到 minimumSize 为止 ----
void testShrink() {
    std::printf("\n[5] GridLayout 空间不足（两列各 100，容器只有 120）\n");
    GridLayout grid(Margins(0), 0, 0);
    Probe a(Size(100, 20), Size(10, 10));
    Probe b(Size(100, 20), Size(10, 10));
    grid.addWidget(&a, 0, 0);
    grid.addWidget(&b, 0, 1);

    grid.apply(Rect(0, 0, 120, 20));
    expectInt("col0 宽（砍 40）", grid.columnWidth(0), 60);
    expectInt("col1 宽（砍 40）", grid.columnWidth(1), 60);
    expectRect("格子不重叠", a.geometry(), Rect(0, 0, 60, 20));
    expectRect("格子不重叠 2", b.geometry(), Rect(60, 0, 60, 20));

    // 容器只给到最小尺寸之和时，两列正好压到 minimumSize
    grid.apply(Rect(0, 0, 20, 20));
    expectInt("col0 压到 minimumSize", grid.columnWidth(0), 10);
    expectInt("col1 压到 minimumSize", grid.columnWidth(1), 10);

    // 再窄就压不动了：保底 minimumSize，溢出而不是变负
    grid.apply(Rect(0, 0, 10, 20));
    expectInt("col0 保底", grid.columnWidth(0), 10);
    expectInt("col1 保底", grid.columnWidth(1), 10);
}

// ---- 6. 空网格 / 越界查询不崩 ----
void testEmpty() {
    std::printf("\n[6] 空网格\n");
    GridLayout empty;
    expectInt("空表 rowCount", empty.rowCount(), 0);
    expectInt("空表 columnCount", empty.columnCount(), 0);
    empty.apply(Rect(0, 0, 100, 100));
    expectRect("空表 cellRect", empty.cellRect(0, 0), Rect());
    expectInt("空表 columnWidth 越界", empty.columnWidth(3), 0);
    expectInt("空表 rowHeight 越界", empty.rowHeight(-1), 0);
    // 0×0 矩形不进入分配阶段
    empty.apply(Rect(0, 0, 0, 0));
    check(true, "零尺寸 apply 不崩", "ok");
}

} // namespace

int main() {
    testBoxAccessors();
    testGrid3x3();
    testColumnSpan();
    testRowSpan();
    testShrink();
    testEmpty();
    std::printf("\nfails=%d\n", g_fails);
    return g_fails == 0 ? 0 : 1;
}