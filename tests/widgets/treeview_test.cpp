// NakedUI - TreeView 单测：结构 / 展开 / 三态勾选 / 选择与键盘 / 绘制 / 命中
// 期望输出末行 fails=0。
#include "nakedui/graphics/font.h"
#include "nakedui/theme/theme.h"
#include "nakedui/anim/anim.h"
#include "nakedui/widgets/button.h"
#include "nakedui/widgets/lineedit.h"
#include "nakedui/widgets/menu.h"
#include "nakedui/widgets/treeview.h"
#include "nakedui/core/window.h"
#include "raster/display_list_canvas.h"

#include <cstdio>
#include <chrono>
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
    tv.setExpanded(pageB, false);
    const int childB = tv.addNode(pageB, "稍后插入");
    expectInt("先折叠空节点后插入，仍保持原有折叠", tv.rowOfId(childB), -1);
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
    int paths = 0;
    for (const DrawCmd& cmd : list.cmds) {
        if (cmd.type == CmdType::Text) ++texts;
        if (cmd.type == CmdType::Line) ++lines;
        if (cmd.type == CmdType::StrokeRoundRect) ++boxes;
        if (cmd.type == CmdType::FillPath) ++paths;
    }
    check(texts >= 3, "三行文字都画了", std::to_string(texts));
    check(boxes >= 3, "三个未勾的框都在", std::to_string(boxes));
    // 箭头有两条实现路径：老版是折线（Line），现在与 ComboBox 统一成填充字形（FillPath），
    // 两种都算"画了"，只看其中一种会把统一字形的那次改动误判成回归。
    check(lines + paths >= 1, "展开箭头画了", std::to_string(lines) + "/" + std::to_string(paths));

    // 勾一个再画：勾选框从描边变填色
    // 勾选现在是过渡动画（首帧画到旧值、180ms 淡入），要断言"终态外观"就得先把它推完。
    tv.setCheckState(p, TreeView::CheckState::Checked);
    anim::finishAll();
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
    expectInt("点勾选框不改变焦点行", tv.currentId(), 0);

    MouseEvent e2 = press(Point(chevronX, row0Y));
    tv.mousePressEvent(e2);
    check(!tv.isExpanded(p), "点箭头收起", "false");

    MouseEvent e3 = press(Point(tv.dp(120), rh + rh / 2));
    tv.mousePressEvent(e3);
    expectInt("折叠后点空白不选中行", tv.currentId(), 0);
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

MouseEvent pointer(MouseAction action, Point local, MouseButton button = MouseButton::Left,
                   int modifiers = NoModifier) {
    const int buttons = action == MouseRelease ? NoButton : (button == MouseButton::Right ? RightButton : LeftButton);
    return MouseEvent(action, local, Point(local.x + 100, local.y + 200), button, buttons, 0, modifiers);
}

void click(TreeView& tree, int id, int modifiers = NoModifier) {
    const Rect r = tree.rowRect(id).translated(tree.childOffset());
    auto event = pointer(MousePress, Point(tree.dp(85), r.y + r.h / 2), MouseButton::Left, modifiers);
    tree.mousePressEvent(event);
}

void testCellVisuals() {
    std::printf("\n[7] 单元格样式 / 装饰片 / 引导线 / 斑马纹 / 网格\n");
    TreeView tree;
    tree.setGeometry(Rect(0, 0, 300, 160));
    auto* model = tree.defaultModel();
    model->setColumnCount(3);
    tree.setColumnWidth(1, 76);
    tree.setColumnWidth(2, 54);
    const int root = tree.addNode(0, "父");
    const int child = tree.addNode(root, "子");
    tree.setText(root, "已完成", 1);
    VectorTreeModel::CellStyle style;
    style.icon = IconId::Plus;
    style.foreground = Color::rgb(237, 191, 123);
    style.background = Color::rgb(48, 22, 95);
    style.font = FontSpec{};
    style.font->pointSize = 14;
    model->setCellStyle(root, 1, style);
    std::vector<int> decorated;
    tree.setCellDecorator(2, [&](Canvas& canvas, const Rect& rect, int id) {
        decorated.push_back(id);
        canvas.fillRect(rect, Color::rgb(1, 8, 6));
    });
    tree.setAlternatingRowColors(true);
    tree.setRootDecorationLines(true);
    tree.setGridLines(true, true);

    DisplayList dl;
    DisplayListCanvas canvas(dl, tree.rect(), 1.f);
    tree.paintTree(canvas);
    bool customText = false, icon = false, background = false, zebra = false, guide = false;
    bool horizontal = false, vertical = false;
    for (const DrawCmd& cmd : dl.cmds) {
        customText |= cmd.type == CmdType::Text && cmd.text == "已完成" && cmd.pointSize == 14 &&
                      cmd.color == *style.foreground;
        icon |= cmd.type == CmdType::FillPath && cmd.color == *style.foreground;
        background |= cmd.type == CmdType::FillRect && cmd.color == *style.background;
        zebra |= cmd.type == CmdType::FillRect &&
                 cmd.color == Color::lerp(tree.theme().surface, tree.theme().controlHover, 0.35f);
        guide |= cmd.type == CmdType::FillRect && cmd.rect.w == 1 && cmd.rect.h <= tree.dp(2) &&
                 cmd.color == tree.theme().borderStrong;
        horizontal |= cmd.type == CmdType::FillRect && cmd.rect.h == 1 && cmd.rect.w > tree.dp(50) &&
                      cmd.color == tree.theme().border;
        vertical |= cmd.type == CmdType::FillRect && cmd.rect.w == 1 && cmd.rect.h == tree.rowHeight() &&
                    cmd.color == tree.theme().border;
    }
    check(customText && icon && background, "A4 相邻列的字体、颜色和图标独立生效", "");
    check(zebra && guide, "C3 有交替底色和虚线引导", "");
    check(horizontal && vertical, "C4 横网格与竖分隔都绘制", "");
    check(decorated == std::vector<int>{root, child} && tree.children().empty(), "C6 装饰片只绘制可见格", "");
    int clicked = 0;
    tree.cellClicked.connect([&](int id, int col) { if (col == 2) clicked = id; });
    const Rect cell = tree.cellRect(child, 2);
    auto event = pointer(MousePress, Point(cell.x + 15, cell.y + 8));
    tree.mousePressEvent(event);
    expectInt("C6 装饰片仍走单元格点击", clicked, child);
}

void testColumnsAndMenus() {
    std::printf("\n[8] 列宽 / 表头 / 排序 / 菜单 / 截断提示\n");
    Window window;
    window.resize(520, 320);
    window.setPopupPanelMode(Window::PopupPanelMode::Overlay);
    auto* tree = new TreeView(&window);
    tree->setGeometry(Rect(10, 10, 370, 160));
    tree->defaultModel()->setColumnCount(2);
    tree->setColumnWidth(0, 110);
    const int z = tree->addNode(0, "Zulu");
    const int a = tree->addNode(0, "Alpha");
    const int branch = tree->addNode(z, "abcdef");
    const std::string longText = "ABCDEFGHIJKLMNOPQRSTUVWXYZABCDEFGHIJKLMNOPQRSTUVWXYZ";
    tree->setText(a, longText, 1);

    const int x = tree->columnWidth(0);
    auto down = pointer(MousePress, Point(x, tree->dp(8)));
    auto move = pointer(MouseMove, Point(x + tree->dp(20), tree->dp(8)));
    auto up = pointer(MouseRelease, move.pos());
    check(tree->mousePressEvent(down), "B3 无表头也可命中列线", "");
    tree->mouseMoveEvent(move);
    tree->mouseReleaseEvent(up);
    expectInt("B3 拖边界调整列宽", tree->columnWidth(0), tree->dp(130));

    tree->setHeaderVisible(true);
    tree->setColumnTitle(0, "名称");
    tree->setColumnTitle(1, "备注");
    expectInt("B2 表头进入视口度量", tree->viewport().y, tree->headerHeight());
    auto headerDown = pointer(MousePress, Point(tree->dp(40), tree->dp(8)));
    auto headerUp = pointer(MouseRelease, headerDown.pos());
    tree->mousePressEvent(headerDown);
    tree->mouseReleaseEvent(headerUp);
    check(tree->idAtRow(0) == a && tree->idAtRow(1) == z && tree->idAtRow(2) == branch,
          "B2 表头排序只重排同级", "");
    tree->mousePressEvent(headerDown);
    tree->mouseReleaseEvent(headerUp);
    expectInt("B2 再点表头反向排序", tree->idAtRow(0), z);

    auto menuDown = pointer(MousePress, Point(tree->dp(40), tree->dp(8)), MouseButton::Right);
    tree->mousePressEvent(menuDown);
    auto* menu = dynamic_cast<Menu*>(window.topOverlay());
    check(menu && menu->items().size() == 2 && menu->items()[1].checked, "B2 表头列菜单含可见状态", "");
    if (menu) {
        window.frameKeyPress(Key_Down, 0);
        window.frameKeyPress(Key_Down, 0);
        window.frameKeyPress(Key_Return, 0);
        if (window.topOverlay()) window.dismissAllOverlays();
    }
    check(tree->isColumnHidden(0) || tree->isColumnHidden(1), "B2 列菜单键盘执行隐藏", "");
    tree->setColumnHidden(0, false);
    tree->setColumnHidden(1, false);
    tree->setColumnWidth(1, 84);

    const Rect note = tree->cellRect(a, 1).translated(tree->childOffset());
    const Point hover(note.x + tree->dp(12), note.y + note.h / 2);
    tree->observePointerMove(hover);
    check(tree->toolTip() == longText, "B8 提示当前截断单元格全文", "");
    tree->observePointerMove(Point(tree->dp(40), tree->dp(8)));
    check(tree->toolTip().empty(), "B8 离开单元格恢复提示", "");

    int contextId = 0, contextColumn = -1;
    Point screen;
    tree->contextMenuRequested.connect([&](int id, int col, Point point) {
        contextId = id;
        contextColumn = col;
        screen = point;
    });
    auto context = pointer(MousePress, hover, MouseButton::Right);
    tree->mousePressEvent(context);
    check(contextId == a && contextColumn == 1 && screen == context.globalPos(), "B5 右键带行、列和屏幕点", "");
    tree->setDefaultContextMenuEnabled(true);
    tree->mousePressEvent(context);
    menu = dynamic_cast<Menu*>(window.topOverlay());
    check(menu && menu->items().size() == 3, "B5 可启用内建菜单", "");
    if (menu) window.dismissAllOverlays();

    const int edge = tree->cellRect(a, 1).right();
    auto doubleClick = pointer(MouseDoubleClick, Point(edge, tree->dp(8)));
    check(tree->mouseDoubleClickEvent(doubleClick), "B3 双击列线按内容量宽", "");
    check(tree->columnWidth(1) > tree->dp(84), "B3 自适应使用字体度量", "");

    tree->setColumnWidth(1, 0);
    tree->setColumnWidth(0, 0);
    // 默认滚动条为浮层不占宽；这里显式切回预留模式，验证“竖条占宽后仍可横滚到最后一列”。
    tree->setScrollBarOverlay(false);
    tree->setGeometry(Rect(10, 10, tree->dp(200), tree->dp(90)));
    tree->setColumnWidth(0, 100);
    tree->setColumnWidth(1, 100);
    check(tree->verticalBarShown() && tree->horizontalBarShown() && tree->maximumScrollX() > 0,
          "B2 竖条占宽后仍可横滚到最后一列", "");
}

void testSelectionAndKeys() {
    std::printf("\n[9] 多选 / 前缀 / 快捷键 / 空白双击\n");
    TreeView tree;
    tree.setGeometry(Rect(0, 0, 320, 250));
    const int a = tree.addNode(0, "Alpha");
    const int b = tree.addNode(0, "Beta");
    const int c = tree.addNode(0, "Bravo");
    const int child = tree.addNode(c, "child");
    const int d = tree.addNode(0, "片段");
    tree.setSelectionMode(TreeView::SelectionMode::Extended);
    int changes = 0;
    tree.selectionChanged.connect([&] { ++changes; });
    click(tree, a);
    click(tree, c, ControlModifier);
    check(tree.currentId() == c && tree.selectedIds() == std::vector<int>{a, c}, "B1 Ctrl 点选保留原选择", "");
    tree.setCurrentId(b);
    check(tree.currentId() == b && !tree.isSelected(b), "B1 焦点行与选中集合分开", "");
    KeyEvent shifted(Key_Down, ShiftModifier, "");
    tree.keyPressEvent(shifted);
    check(tree.currentId() == c && tree.selectedIds() == std::vector<int>{c}, "B6 Shift 扩选使用上次锚点", "");
    click(tree, a);
    click(tree, child, ShiftModifier);
    check(tree.selectedIds() == std::vector<int>{a, b, c, child}, "B1 Shift 点选连续范围", "");
    KeyEvent ctrlA('A', ControlModifier, "");
    tree.keyPressEvent(ctrlA);
    check(tree.selectedIds().size() == 5 && changes >= 4, "B1 Ctrl+A 全选并通知", "");

    tree.setRubberBandSelectionEnabled(true);
    auto start = pointer(MousePress, Point(tree.dp(70), tree.rowRect(b).y + 2), MouseButton::Left, AltModifier);
    auto end = pointer(MouseRelease, Point(tree.dp(110), tree.rowRect(c).y + 2));
    tree.mousePressEvent(start);
    tree.mouseReleaseEvent(end);
    check(tree.selectedIds() == std::vector<int>{b, c}, "B1 橡皮筋选择覆盖到的行", "");
    tree.setSelectionMode(TreeView::SelectionMode::Multi);
    click(tree, b);
    check(!tree.isSelected(b) && tree.isSelected(c), "B1 Multi 单击逐项切换", "");

    tree.setCurrentId(a);
    KeyEvent prefix(0, NoModifier, "b");
    tree.charInputEvent(prefix);
    expectInt("B6 前缀不区分 ASCII 大小写", tree.currentId(), b);
    tree.charInputEvent(prefix);
    expectInt("B6 重复前缀循环定位", tree.currentId(), c);
    KeyEvent minus(0, NoModifier, "-");
    tree.charInputEvent(minus);
    check(!tree.isExpanded(c), "B6 减号折叠", "");
    KeyEvent plus(0, NoModifier, "+");
    tree.charInputEvent(plus);
    check(tree.isExpanded(c), "B6 加号展开", "");
    const int childA = tree.addNode(a, "child A");
    tree.setExpanded(a, false);
    tree.setExpanded(c, false);
    KeyEvent star(0, NoModifier, "*");
    tree.charInputEvent(star);
    check(tree.rowOfId(childA) >= 0 && tree.rowOfId(child) >= 0, "B6 星号展开同级", "");
    auto blank = pointer(MouseDoubleClick, Point(tree.dp(85), tree.dp(220)));
    tree.mouseDoubleClickEvent(blank);
    check(!tree.isExpanded(a) && !tree.isExpanded(c) && tree.rowOfId(d) >= 0, "B9 双击空白折叠全树", "");
}

class LazyTreeModel : public VectorTreeModel {
public:
    bool isLazy(int id) const override { return id == lazy && pending; }
    void fetchChildren(int id) override {
        if (id == lazy) ++requests;
    }

    int lazy = 0;
    bool pending = true;
    int requests = 0;
};

void testLazyAndProxies() {
    std::printf("\n[10] 惰性子树 / 过滤祖先 / 排序代理\n");
    LazyTreeModel lazy;
    lazy.lazy = lazy.addNode(0, "延迟目录");
    TreeView tree;
    tree.setGeometry(Rect(0, 0, 350, 180));
    tree.setModel(&lazy);
    check(tree.viewModel().hasChildren(lazy.lazy) && !tree.isExpanded(lazy.lazy) && lazy.requests == 0,
          "A1 首屏绘制前不拉取惰性子树", "");
    tree.setExpanded(lazy.lazy, true);
    tree.setExpanded(lazy.lazy, true);
    expectInt("A1 一次展开仅请求一次", lazy.requests, 1);
    lazy.pending = false;
    const int came = lazy.addNode(lazy.lazy, "已加载");
    check(tree.isExpanded(lazy.lazy) && tree.rowOfId(came) == 1, "A1 异步通知后显示子项", "");

    VectorTreeModel source;
    const int group = source.addNode(0, "Folder");
    const int zz = source.addNode(group, "Zulu");
    const int aa = source.addNode(group, "Alpha");
    const int outside = source.addNode(0, "Hidden");
    FilterTreeModel filter(&source);
    SortTreeModel sort(&filter);
    sort.sortByColumn(0);
    tree.setModel(&sort);
    tree.setExpanded(group, false);
    filter.setPredicate([&](const TreeModel&, int id) { return id == zz || id == aa; });
    check(tree.visibleRowCount() == 3 && tree.idAtRow(0) == group && tree.idAtRow(1) == aa &&
          tree.idAtRow(2) == zz && !tree.contains(outside), "A2 代理保留并展开祖先，排序透传原 id", "");
    source.setText(zz, "Aardvark");
    expectInt("A2 单元格变化更新排序", tree.idAtRow(1), zz);
    sort.setComparator([](const TreeModel&, int lhs, int rhs) { return lhs > rhs; });
    expectInt("A2 同级自定义比较器", tree.idAtRow(1), aa);
    filter.setPredicate({});
    check(!tree.isExpanded(group) && tree.contains(outside), "A2 关闭过滤恢复原有折叠", "");
    auto ephemeral = std::make_unique<VectorTreeModel>();
    ephemeral->addNode(0, "临时");
    tree.setModel(ephemeral.get());
    ephemeral.reset();
    expectInt("A2 源模型销毁后树自动脱离", tree.visibleRowCount(), 0);
}

class CountingTreeModel : public VectorTreeModel {
public:
    int childAt(int parent, int index) const override {
        ++reads;
        return VectorTreeModel::childAt(parent, index);
    }
    mutable int reads = 0;
};

void testIncrementalAndVariableRows() {
    std::printf("\n[11] 十万节点增量 / 滚动保位 / 可变行高\n");
    CountingTreeModel model;
    const int root = model.addNode(0, "Root");
    for (int i = 0; i < 100000; ++i) model.addNode(root, "node");
    TreeView tree;
    tree.setGeometry(Rect(0, 0, 360, 96));
    const auto t0 = std::chrono::steady_clock::now();
    tree.setModel(&model);
    const auto t1 = std::chrono::steady_clock::now();
    expectInt("C1 十万节点展开摊平", tree.visibleRowCount(), 100001);
    const int anchor = tree.idAtRow(50000);
    tree.setScrollOffset(0, tree.rowRect(anchor).y + 5);
    model.reads = 0;
    int insertedAt = -1;
    int removedAt = -1;
    model.nodeInserted.connect([&](int parent, int index) { if (parent == root) insertedAt = index; });
    model.nodeRemoved.connect([&](int parent, int index) { if (parent == root) removedAt = index; });
    const auto t2 = std::chrono::steady_clock::now();
    const int appended = model.addNode(root, "tail");
    const auto t3 = std::chrono::steady_clock::now();
    check(insertedAt == 100000 && tree.idAtRow(100001) == appended && model.reads < 10,
          "A3/C1 末尾插入仅查询相邻节点", std::to_string(model.reads));
    const int inserted = model.insertNode(root, 10, "middle");
    check(tree.idAtRow(11) == inserted && tree.idAt(Point(40, 0)) == anchor &&
          tree.scrollY() - tree.rowRect(anchor).y == 5, "C5 前方插入保持首行 id 和行内偏移", "");
    model.reads = 0;
    const auto t4 = std::chrono::steady_clock::now();
    model.removeNode(inserted);
    const auto t5 = std::chrono::steady_clock::now();
    check(removedAt == 10 && model.reads < 10 && tree.idAt(Point(40, 0)) == anchor,
          "A3/C1/C5 局部移除与滚动保位", std::to_string(model.reads));
    const auto ms = [](auto from, auto to) { return std::chrono::duration<double, std::milli>(to - from).count(); };
    std::printf("100k model attach %.3f ms, append %.3f ms, middle removal %.3f ms\n",
                ms(t0, t1), ms(t2, t3), ms(t4, t5));
    tree.setExpanded(root, false);
    model.addNode(root, "collapsed append");
    expectInt("A3 收起父节点的增删不增加可见行", tree.visibleRowCount(), 1);

    tree.setModel(nullptr);
    tree.setHeaderVisible(true);
    const int tall = tree.addNode(0, "tall");
    const int shortRow = tree.addNode(0, "short");
    const int regular = tree.addNode(0, "regular");
    tree.setRowHeightProvider([&](int id) { return id == tall ? 48 : id == shortRow ? 18 : 0; });
    const int top = tree.headerHeight();
    check(tree.rowRect(regular).y == tree.dp(48) + tree.dp(18) &&
          tree.idAt(Point(40, top + tree.dp(48))) == shortRow &&
          tree.idAt(Point(40, top - 1)) == 0, "C2 前缀和、行边界和表头使用同一坐标", "");
    tree.scrollToId(regular);
    check(!tree.rowRect(regular).translated(tree.childOffset()).intersected(tree.viewport()).isEmpty(),
          "C2 滚动定位使用实际行高", "");
    tree.setRowHeightProvider({});
    expectInt("C2 移除 provider 恢复除法行几何", tree.rowRect(regular).y, tree.rowHeight() * 2);
}

class CellButton : public Button {
public:
    explicit CellButton(int nodeId) : Button("cell"), id(nodeId) {}
    void paint(Canvas& c) override { c.fillRect(rect(), Color::rgb(1, 48, 155)); }
    int id;
};

void testEditorsAndWidgets() {
    std::printf("\n[12] 编辑协议 / 浮层焦点 / 真控件裁剪与复用\n");
    Window window;
    window.resize(520, 330);
    window.Widget::setVisible(true);    // 启用焦点链，保留 headless 窗口
    auto* tree = new TreeView(&window);
    tree->setGeometry(Rect(0, 0, 340, 140));
    tree->setHeaderVisible(true);
    tree->setColumnTitle(0, "名称");
    auto* next = new Button("外部", &window);
    next->setGeometry(Rect(350, 8, 100, 26));
    const int first = tree->addNode(0, "one");
    const int second = tree->addNode(0, "two");
    tree->setEditable(true);
    tree->setCurrentId(first);
    tree->setFocus();
    int commits = 0;
    tree->editCommitted.connect([&](int id, int col, const std::string&) {
        if (id == first && col == 0) ++commits;
    });
    window.frameKeyPress(Key_F2, 0);
    check(dynamic_cast<LineEdit*>(window.focusWidget()) != nullptr, "B4 F2 把焦点交给编辑器", "");
    window.frameCharInput("提交");
    window.frameKeyPress(Key_Return, 0);
    check(tree->text(first) == "提交" && commits == 1, "B4 Enter 写回当前格并发一次提交", "");
    tree->editItem(first);
    window.frameCharInput("丢弃");
    window.frameKeyPress(Key_Escape, 0);
    check(tree->text(first) == "提交" && commits == 1, "B4 Esc 取消编辑", "");
    tree->editItem(first);
    window.frameCharInput("失焦");
    next->setFocus();
    check(tree->text(first) == "失焦" && commits == 2 && window.focusWidget() == next, "B4 失焦提交保留新焦点", "");
    tree->setEditable(false);

    for (int i = 0; i < 10000; ++i) tree->addNode(0, "row");
    int created = 0;
    int clicked = 0;
    tree->setCellWidgetFactory([&](int id, int) {
        auto* button = new CellButton(id);
        ++created;
        button->clicked.connect([&, button] { clicked = button->id; });
        return button;
    }, [](Widget& widget, int id, int) {
        static_cast<CellButton&>(widget).id = id;
        return true;
    });

    Widget* mounted = tree->cellWidget(second, 0);
    check(mounted != nullptr, "B10 可见单元格实际挂载", "");
    if (!mounted) return;
    const Rect cell = mounted->windowRect();
    const Point p(cell.x + 8, cell.y + 8);
    window.framePointer(PointerAction::Press, p, MouseButton::Left, LeftButton, 0, 0);
    window.framePointer(PointerAction::Release, p, MouseButton::Left, NoButton, 0, 0);
    check(clicked == second && tree->currentId() == first, "B10 真控件吃点击，树保持原焦点行", "");
    tree->setFocus();
    window.frameKeyPress(Key_Tab, 0);
    check(dynamic_cast<CellButton*>(window.focusWidget()) != nullptr, "B10 Tab 进入可见控件", "");
    window.frameKeyPress(Key_Escape, 0);
    check(window.focusWidget() == tree, "B10 Esc 把焦点退回树", "");

    tree->scrollBy(0, 5);
    DisplayList list;
    DisplayListCanvas canvas(list, tree->rect(), 1.f);
    tree->paintTree(canvas);
    const bool clipped = std::any_of(list.cmds.begin(), list.cmds.end(), [&](const DrawCmd& cmd) {
        return cmd.color == Color::rgb(1, 48, 155) && cmd.rect.y == tree->headerHeight() &&
               cmd.clip.y == tree->headerHeight() && cmd.rect.h < tree->rowHeight();
    });
    check(clipped && !tree->childAt(Point(50, tree->headerHeight() - 1)),
          "B10 半行控件被表头裁剪，且表头不命中控件", "");
    size_t peak = 0;
    for (int row = 0; row < 10000; ++row) {
        tree->setScrollOffset(0, row * tree->rowHeight() + 5);
        peak = std::max(peak, tree->children().size());
    }
    const int visibleBound = tree->viewport().h / tree->rowHeight() + 2;
    check(created <= visibleBound && peak <= static_cast<size_t>(visibleBound + 1) &&
          tree->cellWidget(first, 0) == nullptr, "B10 滚一万行，工厂实例只占一屏",
          "created=" + std::to_string(created) + " mounted=" + std::to_string(peak));

    tree->setScrollOffset(0, 0);
    auto explicitButton = std::make_unique<CellButton>(second);
    auto* explicitPtr = explicitButton.get();
    tree->setCellWidget(second, 0, std::move(explicitButton));
    check(tree->cellWidget(second, 0) == explicitPtr, "B10 显式控件优先于工厂", "");
    tree->setScrollOffset(0, tree->maximumScrollY());
    check(explicitPtr->parent() == nullptr && !tree->cellWidget(second, 0), "B10 显式控件离屏脱离宿主", "");
    tree->setScrollOffset(0, 0);
    tree->removeCellWidget(second, 0);
    check(tree->cellWidget(second, 0) == nullptr, "B10 移除后该格不由工厂立即补回", "");
    tree->removeNode(first);
    check(tree->cellWidget(first, 0) == nullptr, "B10 模型删节点后回收控件", "");
}

void testDragAndState() {
    std::printf("\n[13] 拖拽换序 / 改父 / 状态 JSON\n");
    TreeView tree;
    tree.setGeometry(Rect(0, 0, 350, 135));
    tree.defaultModel()->setColumnCount(2);
    const int a = tree.addNode(0, "A");
    const int child = tree.addNode(a, "Child");
    const int b = tree.addNode(0, "B");
    const int c = tree.addNode(0, "C");
    tree.setDragDropEnabled(true);
    int moved = 0, movedParent = -1, movedAt = -1;
    tree.nodeMoved.connect([&](int id, int parent, int index) { moved = id; movedParent = parent; movedAt = index; });
    const auto drag = [&](int id, int target, bool into) {
        const Rect src = tree.rowRect(id).translated(tree.childOffset());
        const Rect dst = tree.rowRect(target).translated(tree.childOffset());
        auto press = pointer(MousePress, Point(95, src.y + src.h / 2));
        auto move = pointer(MouseMove, Point(95, dst.y + (into ? dst.h / 2 : 1)));
        auto release = pointer(MouseRelease, move.pos());
        tree.mousePressEvent(press);
        tree.mouseMoveEvent(move);
        tree.mouseReleaseEvent(release);
    };
    drag(a, child, true);
    check(moved == 0 && tree.parentOf(a) == 0, "B7 禁止放进自己的后代", "");
    drag(c, a, false);
    check(tree.childIdAt(0, 0) == c && moved == c && movedParent == 0 && movedAt == 0,
          "B7 行间拖拽改变同级顺序", "");
    drag(a, b, true);
    check(tree.parentOf(a) == b && tree.parentOf(child) == a && moved == a && movedParent == b,
          "B7 行上拖拽移动整棵子树", "");
    tree.setDropValidator([&](int, int parent, int) { return parent != b; });
    check(!tree.moveNode(c, b, 0), "B7 允许调用方拒绝目标父节点", "");

    for (int i = 0; i < 15; ++i) tree.addNode(0, "extra");
    tree.setSelectionMode(TreeView::SelectionMode::Extended);
    tree.setColumnWidth(0, 150);
    tree.setColumnHidden(1, true);
    tree.setExpanded(b, false);
    tree.setCurrentId(c);
    tree.setSelectedIds({c, a});
    tree.setScrollOffset(0, tree.rowHeight() * 3 + 4);
    const auto json = tree.saveState().toJson().dump();
    const auto decoded = TreeView::State::fromJson(JsonValue::parse(json));
    check(decoded.has_value(), "D1 JSON 往返结构有效", "");
    TreeView restored;
    restored.setGeometry(tree.geometry());
    restored.setModel(tree.defaultModel());
    restored.setSelectionMode(TreeView::SelectionMode::Extended);
    if (decoded) restored.restoreState(*decoded);
    check(decoded && restored.saveState().toJson().dump() == json && !restored.isExpanded(b) &&
          restored.currentId() == c && restored.isSelected(a), "D1 恢复折叠、列、滚动和多选", "");
    check(!TreeView::State::fromJson(JsonValue::parse("{\"version\":2}")), "D1 拒绝未知状态版本", "");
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
    testCellVisuals();
    testColumnsAndMenus();
    testSelectionAndKeys();
    testLazyAndProxies();
    testIncrementalAndVariableRows();
    testEditorsAndWidgets();
    testDragAndState();
    std::printf("\nfails=%d\n", g_fails);
    return g_fails == 0 ? 0 : 1;
}
