// NakedUI - TreeView 单测：结构 / 展开 / 三态勾选 / 选择与键盘 / 绘制 / 命中
// 期望输出末行 fails=0。
#include "nakedui/font.h"
#include "nakedui/theme.h"
#include "nakedui/widgets/treeview.h"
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
    char buf[96];
    std::snprintf(buf, sizeof buf, "got=%d want=%d", got, want);
    check(got == want, tag, buf);
}

MouseEvent press(const Point& p) {
    return MouseEvent(MouseAction::MousePress, p, p, MouseButton::Left, LeftButton, 0, NoModifier);
}

KeyEvent key(int k) { return KeyEvent(k, NoModifier, std::string()); }

// ---- 1. 结构与展开 ----
void testStructure() {
    std::printf("\n[1] 结构 / 展开折叠\n");
    TreeView tv;
    tv.setGeometry(Rect(0, 0, 320, 220));
    const int pageA = tv.addNode(0, "页 A");
    const int groupA1 = tv.addNode(pageA, "组 A1");
    const int groupA2 = tv.addNode(pageA, "组 A2");
    const int pageB = tv.addNode(0, "页 B");
    const int item = tv.addNode(groupA1, "项 a1-1");

    expectInt("节点总数", tv.nodeCount(), 5);
    expectInt("根节点数", tv.childCount(0), 2);
    expectInt("A 的子节点", tv.childCount(pageA), 2);
    expectInt("A1 的父", tv.parentOf(groupA1), pageA);
    expectInt("A 的父是根", tv.parentOf(pageA), 0);
    expectInt("项的深度", tv.depthOf(item), 2);
    expectInt("childAt 取第二个", tv.childIdAt(pageA, 1), groupA2);
    expectInt("默认全展开的可见行", tv.visibleRowCount(), 5);

    tv.setExpanded(pageA, false);
    expectInt("折叠 A 后可见行", tv.visibleRowCount(), 2);
    expectInt("折叠后子项不可见", tv.rowOfId(groupA1), -1);
    expectInt("可见行号", tv.rowOfId(pageB), 1);

    bool expanded = false;
    tv.expandedChanged.connect([&](int, bool on) { expanded = on; });
    tv.setExpanded(pageA, true);
    check(expanded, "展开信号", "true");
    expectInt("再展开恢复", tv.visibleRowCount(), 5);

    tv.setDim(item, true);
    check(tv.isDim(item), "dim 记下", "true");
    tv.setText(item, "改过的项");
    check(tv.text(item) == "改过的项", "改文字", tv.text(item));

    check(tv.removeNode(pageA), "删页 A", "true");
    expectInt("子树一起删掉", tv.nodeCount(), 1);
    check(!tv.contains(groupA1), "子节点不在了", "false");
    expectInt("根只剩 B", tv.childCount(0), 1);
}

// ---- 2. 三态勾选 ----
void testChecks() {
    std::printf("\n[2] 勾选：向下级联 / 向上汇总\n");
    TreeView tv;
    tv.setGeometry(Rect(0, 0, 320, 220));
    tv.setCheckMode(TreeView::CheckMode::TriState);
    const int p = tv.addNode(0, "页");
    const int g1 = tv.addNode(p, "组 1");
    const int g2 = tv.addNode(p, "组 2");
    const int i1 = tv.addNode(g1, "项 1");
    const int i2 = tv.addNode(g1, "项 2");

    int changes = 0;
    tv.checkChanged.connect([&](int, bool) { ++changes; });

    tv.setCheckState(i1, TreeView::CheckState::Checked);
    check(tv.checkState(g1) == TreeView::CheckState::Partial, "一半勾选 → 组半选", "partial");
    check(tv.checkState(p) == TreeView::CheckState::Partial, "页也是半选", "partial");
    check(changes > 0, "勾选发信号", std::to_string(changes));

    tv.setCheckState(i2, TreeView::CheckState::Checked);
    check(tv.checkState(g1) == TreeView::CheckState::Checked, "全勾 → 组全选", "checked");

    tv.setCheckState(g2, TreeView::CheckState::Checked);
    check(tv.checkState(p) == TreeView::CheckState::Checked, "两组都勾 → 页全选", "checked");

    tv.setCheckState(p, TreeView::CheckState::Unchecked);
    check(tv.checkState(i1) == TreeView::CheckState::Unchecked, "取消父 → 子跟着取消", "unchecked");
    check(tv.checkState(i2) == TreeView::CheckState::Unchecked, "第二个子也取消", "unchecked");
    check(tv.checkState(g1) == TreeView::CheckState::Unchecked, "组回到未选", "unchecked");
}

// ---- 3. 选择与键盘 ----
void testKeyboard() {
    std::printf("\n[3] 选择 / 键盘\n");
    TreeView tv;
    tv.setGeometry(Rect(0, 0, 320, 220));
    tv.setCheckMode(TreeView::CheckMode::Checkbox);
    const int p = tv.addNode(0, "页");
    const int c1 = tv.addNode(p, "子 1");
    const int c2 = tv.addNode(p, "子 2");
    tv.addNode(c1, "孙 1");

    int cur = 0;
    tv.currentChanged.connect([&](int id) { cur = id; });

    KeyEvent down = key(Key_Down);
    tv.keyPressEvent(down);
    expectInt("第一次下移选中首行", cur, p);
    KeyEvent down2 = key(Key_Down);
    tv.keyPressEvent(down2);
    expectInt("再下移到子 1", cur, c1);

    KeyEvent left = key(Key_Left);
    tv.keyPressEvent(left);
    expectInt("左键先收起子 1", tv.visibleRowCount(), 3);
    tv.keyPressEvent(left);
    expectInt("再左键回父节点", cur, p);

    KeyEvent right = key(Key_Right);
    tv.keyPressEvent(right);
    expectInt("展开后右键进第一个子", cur, c1);

    KeyEvent left2 = key(Key_Left);
    tv.setCurrentId(p);
    tv.keyPressEvent(left2);
    expectInt("左键收起", tv.visibleRowCount(), 1);

    tv.setCurrentId(c2);
    KeyEvent space = key(Key_Space);
    tv.keyPressEvent(space);
    check(tv.checkState(c2) == TreeView::CheckState::Checked, "空格勾选", "checked");

    KeyEvent ret = key(Key_Return);
    int activated = 0;
    tv.activated.connect([&](int id) { activated = id; });
    tv.keyPressEvent(ret);
    expectInt("回车激活当前", activated, c2);
}

// ---- 4. 绘制 ----
void testPaint() {
    std::printf("\n[4] 绘制\n");
    TreeView tv;
    tv.setGeometry(Rect(0, 0, 320, 160));
    tv.setCheckMode(TreeView::CheckMode::TriState);
    const int p = tv.addNode(0, "页 A");
    tv.addNode(p, "组 A1");
    tv.addNode(p, "组 A2");

    DisplayList list;
    DisplayListCanvas c(list, Rect(0, 0, 320, 160), 1.f);
    tv.paintContent(c, Rect(0, 0, 320, 160));

    int texts = 0;
    int lines = 0;
    int boxes = 0;
    for (const DrawCmd& cmd : list.cmds) {
        if (cmd.type == CmdType::Text) ++texts;
        if (cmd.type == CmdType::Line) ++lines;
        if (cmd.type == CmdType::StrokeRoundRect) ++boxes;
    }
    check(texts >= 3, "三行文字都画了", std::to_string(texts));
    check(boxes >= 3, "三个未勾的框都在", std::to_string(boxes));
    check(lines >= 2, "展开箭头画了", std::to_string(lines));

    // 勾一个再画：勾选框从描边变填色
    tv.setCheckState(p, TreeView::CheckState::Checked);
    DisplayList list2;
    DisplayListCanvas c2(list2, Rect(0, 0, 320, 160), 1.f);
    tv.paintContent(c2, Rect(0, 0, 320, 160));
    int filled = 0;
    for (const DrawCmd& cmd : list2.cmds) {
        if (cmd.type == CmdType::FillRoundRect) ++filled;
    }
    check(filled >= 1, "勾上后画填充框", std::to_string(filled));
}

// ---- 5. 命中 ----
void testHit() {
    std::printf("\n[5] 命中：箭头 / 勾选框 / 整行\n");
    TreeView tv;
    tv.setGeometry(Rect(0, 0, 320, 160));
    tv.setCheckMode(TreeView::CheckMode::Checkbox);
    const int p = tv.addNode(0, "页 A");
    tv.addNode(p, "子 1");

    const int rh = tv.rowHeight();
    const int chevronX = tv.dp(6) + tv.dp(7);
    const int checkX = tv.dp(6) + tv.dp(16) + tv.dp(13) / 2 + tv.dp(2);
    const int row0Y = rh / 2;

    MouseEvent e1 = press(Point(checkX, row0Y));
    tv.mousePressEvent(e1);
    check(tv.checkState(p) == TreeView::CheckState::Checked, "点勾选框勾上", "checked");

    MouseEvent e2 = press(Point(chevronX, row0Y));
    tv.mousePressEvent(e2);
    check(!tv.isExpanded(p), "点箭头收起", "false");

    MouseEvent e3 = press(Point(tv.dp(120), rh + rh / 2));
    tv.mousePressEvent(e3);
    check(tv.currentId() == p, "折叠后点第二行落在下一页（此处无第二页，保持选中）",
          std::to_string(tv.currentId()));
}

// ---- 6. Checkbox 档：父子各管各的 ----
void testCheckboxIndependence() {
    std::printf("\n[6] Checkbox 档：父子互不牵连\n");
    TreeView tv;
    tv.setGeometry(Rect(0, 0, 320, 200));
    tv.setCheckMode(TreeView::CheckMode::Checkbox);
    const int p = tv.addNode(0, "页 A");
    const int c1 = tv.addNode(p, "子 1");
    const int c2 = tv.addNode(p, "子 2");
    tv.setCheckState(p, TreeView::CheckState::Checked);
    tv.setCheckState(c1, TreeView::CheckState::Checked);
    tv.setCheckState(c2, TreeView::CheckState::Checked);
    check(tv.checkState(p) == TreeView::CheckState::Checked, "父仍全选", "checked");

    tv.setCheckState(c1, TreeView::CheckState::Unchecked);
    check(tv.checkState(c1) == TreeView::CheckState::Unchecked, "子 1 自己取消", "unchecked");
    check(tv.checkState(p) == TreeView::CheckState::Checked, "父不被子节点拖成半选", "checked");
    check(tv.checkState(c2) == TreeView::CheckState::Checked, "兄弟不受影响", "checked");

    tv.setCheckState(p, TreeView::CheckState::Unchecked);
    check(tv.checkState(p) == TreeView::CheckState::Unchecked, "父取消", "unchecked");
    check(tv.checkState(c2) == TreeView::CheckState::Checked, "取消父不向下级联", "checked");
}

}   // namespace

int main() {
    setFontEngine(&g_stubFont);
    std::printf("NakedUI TreeView test\n");
    testStructure();
    testChecks();
    testKeyboard();
    testPaint();
    testHit();
    testCheckboxIndependence();
    std::printf("\nfails=%d\n", g_fails);
    return g_fails == 0 ? 0 : 1;
}