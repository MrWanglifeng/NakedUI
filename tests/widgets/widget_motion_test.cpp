#include "nakedui/core/application.h"
#include "nakedui/core/window.h"
#include "nakedui/widgets/calendar.h"
#include "nakedui/widgets/treeview.h"
#include "nakedui/widgets/propertygrid.h"
#include "nakedui/widgets/tableview.h"
#include "nakedui/anim/hover.h"
#include "raster/display_list_canvas.h"

#include <cstdio>

using namespace nui;
namespace {
int failures = 0;
#define CHECK(...) do { if (!(__VA_ARGS__)) { ++failures; std::printf("FAIL %d: %s\n", __LINE__, #__VA_ARGS__); } } while (0)

void navigation() {
    Calendar grid;
    grid.resize(grid.dp(292), grid.dp(270));
    CHECK(grid.setDate({2024, 2, 29}));
    auto alpha = [&] {
        DisplayList list;
        DisplayListCanvas canvas(list, grid.rect(), grid.scaleFactor());
        grid.paint(canvas);
        int buttons = 0, opacity = 0;
        for (const auto& cmd : list.cmds) {
            if (cmd.type == CmdType::FillPath) ++buttons;
            if (cmd.type == CmdType::FillRoundRect && cmd.rect.y == grid.dp(8))
                opacity = cmd.color.a;
        }
        CHECK(buttons == 6);
        return opacity;
    };
    const Point p(grid.dp(22), grid.dp(22));
    MouseEvent hover(MouseMove, p, {}, MouseButton::None, 0, 0, NoModifier);
    MouseEvent down(MousePress, p, {}, MouseButton::Left, LeftButton, 0, 0);
    MouseEvent up(MouseRelease, p, {}, MouseButton::Left, 0, 0, 0);
    CHECK(alpha() == 0 && grid.mouseMoveEvent(hover));
    anim::tickAll(20);
    const int rising = alpha();
    anim::finishAll();
    const int lit = alpha();
    CHECK(rising > 0 && rising < lit);
    CHECK(grid.mousePressEvent(down) && alpha() > lit && grid.cursorDate() == Date{2023, 2, 28});
    CHECK(grid.mouseReleaseEvent(up));
    anim::finishAll();
    CHECK(alpha() == lit);
    grid.leaveEvent();
    anim::tickAll(20);
    CHECK(alpha() > 0 && alpha() < lit);
    anim::finishAll();
    CHECK(alpha() == 0);
    grid.setMotionEnabled(false);
    CHECK(grid.mouseMoveEvent(hover) && alpha() == lit);
    grid.leaveEvent();
    CHECK(alpha() == 0);
}

void propertyMotion() {
    Window window;
    window.resize(720, 620);
    PropertyObject object;
    CHECK(object.add({"a", "A", "group", PropertyType::Text, "1", "1"}));
    CHECK(object.add({"b", "B", "group", PropertyType::Text, "2", "2"}));
    CHECK(object.add({"c", "C", "tail", PropertyType::Text, "3", "3"}));
    auto* grid = new PropertyGrid(&window);
    grid->setGeometry({0,0,660,570});
    grid->setObject(&object);
    window.show();
    Application::instance().processEvents();
    auto strip = [&] {
        DisplayList list;
        DisplayListCanvas canvas(list, window.rect(), window.scaleFactor());
        window.framePaint(canvas, {window.width(), window.height()});
        for (const auto& cmd : list.cmds) if (cmd.type == CmdType::Image) return cmd.rect;
        return Rect{};
    };
    CHECK(strip().isEmpty());
    CHECK(grid->setExpanded("group", false) && grid->rowForProperty("a") < 0);
    const Rect full = strip();
    anim::tickAll(32);
    const Rect half = strip();
    CHECK(full.h > half.h && half.h > 0);
    CHECK(grid->setExpanded("group", true) && grid->rowForProperty("a") == 1);
    CHECK(strip().y == half.bottom());
    anim::tickAll(32);
    CHECK(strip().y > half.bottom());
    anim::finishAll();
    CHECK(strip().isEmpty());
    CHECK(grid->setExpanded("group", false));
    anim::finishAll();
    CHECK(grid->setExpanded("group", true));
    CHECK(strip().y == full.y);
    anim::tickAll(32);
    CHECK(strip().y > full.y);
    CHECK(object.setValue("a", "new") && strip().isEmpty());
    grid->table().setMotionEnabled(false);
    CHECK(grid->setExpanded("group", false) && strip().isEmpty());
    grid->table().setMotionEnabled(true);
    CHECK(grid->setExpanded("group", true));
    grid->setObject(nullptr);
    anim::finishAll();
    CHECK(strip().isEmpty());
    window.close();
}

void itemMotion() {
    Widget owner;
    detail::ItemHover<int> hover;
    const Motion motion{120, ease::outCubic()};
    hover.move(&owner, 1, motion);
    anim::tickAll(25);
    const float a = hover.level(1);
    CHECK(a > 0 && a < 1);
    hover.move(&owner, 2, motion);
    anim::tickAll(25);
    const float b = hover.level(1);
    CHECK(b > 0 && b < a && hover.level(2) > 0);
    hover.move(&owner, 1, motion);
    CHECK(hover.level(1) == b);
    anim::finishAll();
    CHECK(hover.level(1) == 1 && hover.level(2) == 0);
    hover.move(&owner, 0, motion);
    anim::tickAll(25);
    CHECK(hover.level(1) > 0 && hover.level(1) < 1);
    hover.clear(&owner);
    CHECK(!hover.outgoing() && !hover.active());
}

void branchMotion() {
    Window window;
    window.resize(500, 400);
    auto* tree = new TreeView(&window);
    tree->setGeometry({0,0,460,350});
    const int root = tree->addNode(0, "root");
    const int first = tree->addNode(root, "child");
    tree->addNode(root, "child2");
    const int tail = tree->addNode(0, "tail");
    window.show();
    Application::instance().processEvents();
    auto tailY = [&] {
        DisplayList list;
        DisplayListCanvas canvas(list, tree->rect(), tree->scaleFactor());
        tree->paintContent(canvas, tree->rect());
        for (const auto& cmd : list.cmds)
            if (cmd.type == CmdType::Text && cmd.text == "tail") return cmd.rect.y;
        return -1;
    };
    const int expanded = tailY();
    CHECK(expanded > 0);
    tree->setExpanded(root, false);
    CHECK(tree->visibleRowCount() == 2 && tailY() == expanded);
    anim::tickAll(32);
    const int middle = tailY();
    CHECK(middle > 0 && middle < expanded);
    const auto vp = tree->viewport();
    CHECK(tree->idAt({vp.x + 8, vp.y + middle + 1}) == tail);
    tree->setExpanded(root, true);
    CHECK(tree->visibleRowCount() == 4 && tailY() == middle);
    anim::tickAll(32);
    CHECK(tailY() > middle && tailY() < expanded);
    anim::finishAll();
    CHECK(tailY() == expanded && tree->idAt({vp.x + 8, vp.y + tree->rowHeight() + 1}) == first);
    tree->setExpanded(root, false);
    anim::finishAll();
    const int folded = tailY();
    CHECK(folded >= 0 && folded < middle);
    tree->setExpanded(root, true);
    anim::tickAll(30);
    tree->setExpanded(root, false);
    tree->removeNode(first);
    anim::finishAll();
    CHECK(tailY() == folded && tree->visibleRowCount() == 2);
    tree->addNode(root, "replacement");
    tree->setMotionEnabled(false);
    tree->setExpanded(root, true);
    CHECK(tailY() == expanded);
    tree->setExpanded(root, false);
    CHECK(tailY() == folded);
    window.close();
}
// A 型回归：「只有第一次折叠没动画」。
// 1) 树还没进已显示的窗口时首次折叠也要插值（animate 不再要求 window()/isShown()）；
// 2) 起步第一帧内插进来的布局刷新 / 结构变化 / 视口变化只重锚，不能把动画吞掉。
void branchFirstFold() {
    Window window;
    window.resize(500, 400);
    auto* tree = new TreeView(&window);          // 刻意不 show：等价于「页面还没挂进布局」
    tree->setGeometry({0, 0, 460, 350});
    const int root = tree->addNode(0, "root");
    const int child = tree->addNode(root, "child");
    tree->addNode(root, "child2");
    tree->addNode(0, "tail");
    auto tailY = [&] {
        DisplayList list;
        DisplayListCanvas canvas(list, tree->rect(), tree->scaleFactor());
        tree->paintContent(canvas, tree->rect());
        for (const auto& cmd : list.cmds)
            if (cmd.type == CmdType::Text && cmd.text == "tail") return cmd.rect.y;
        return -1;
    };
    const int expanded = tailY();
    CHECK(expanded > 0);

    tree->setExpanded(root, false);
    anim::tickAll(32);
    const int middle = tailY();
    CHECK(middle > 0 && middle < expanded);

    // 布局刷新插进来（分支还没画过第一帧）
    tree->setExpanded(root, true);
    anim::finishAll();
    tree->setExpanded(root, false);
    tree->notifyStyleChanged();
    anim::tickAll(32);
    const int afterRefresh = tailY();
    CHECK(afterRefresh > 0 && afterRefresh < expanded);

    // 结构变化插进来（同一帧内）
    tree->setExpanded(root, true);
    anim::finishAll();
    tree->setExpanded(root, false);
    tree->removeNode(child);
    anim::tickAll(32);
    const int afterRemove = tailY();
    CHECK(afterRemove > 0 && afterRemove < expanded);
    anim::finishAll();
    CHECK(tree->visibleRowCount() == 2);

    // 视口变化插进来
    tree->addNode(root, "child");
    tree->setExpanded(root, true);
    anim::finishAll();
    tree->setExpanded(root, false);
    tree->setGeometry({0, 0, 460, 380});
    anim::tickAll(32);
    const int afterResize = tailY();
    CHECK(afterResize > 0 && afterResize < expanded);
    anim::finishAll();
    window.close();
}

// 勾选/箭头的首次绘制瞬跳：状态在「这一行还没被画过」时变化，也要走过渡而不是直接跳变。
void checkFirstPaint() {
    TreeView tree;
    tree.setGeometry({0, 0, 320, 200});
    tree.setCheckMode(TreeView::CheckMode::Checkbox);
    const int a = tree.addNode(0, "alpha");
    tree.addNode(0, "beta");
    const int before = anim::activeCount();
    tree.setCheckState(a, TreeView::CheckState::Checked);
    CHECK(anim::activeCount() == before);        // 播种只填初值，不该自己起动画
    auto paint = [&] {
        DisplayList list;
        DisplayListCanvas canvas(list, tree.rect(), tree.scaleFactor());
        tree.paintContent(canvas, tree.rect());
    };
    paint();                                     // 该行第一次被画到
    CHECK(anim::activeCount() == before + 1);    // 过渡被启动（原来这里直接是终态）
    anim::finishAll();
    CHECK(anim::activeCount() == before);
}
} // namespace

int main() {
    auto& app = Application::instance();
    if (!app.init()) return 2;
    app.setAnimationsEnabled(true);
    app.setReducedMotion(false);
    navigation();
    branchMotion();
    branchFirstFold();
    checkFirstPaint();
    itemMotion();
    propertyMotion();
    std::printf("motion failures=%d\n", failures);
    return failures ? 1 : 0;
}
