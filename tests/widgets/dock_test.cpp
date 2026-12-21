// NakedUI - Dock 模块单测
//   1) 区域/页签的基本增删与当前页
//   2) 按方位切分：容器贴边 / 区域旁边 / 并成页签
//   3) 落点判定：区域十字 + 容器四边 + 页签插入位置
//   4) 布局保存 / 恢复（JSON 快照 + 中央工作区钉住）
//   5) 浮出 / 停回
//   6) 自动隐藏 / 收回
//   7) 对话框（模态阻断 + Tab 焦点锁 + Esc）
//   8) Toast（不挡鼠标）
// 期望输出末行 fails=0。
#include "data/json.h"
#include "nakedui/anim/anim.h"
#include "nakedui/theme/theme.h"
#include "nakedui/widgets/button.h"
#include "nakedui/widgets/dialog.h"
#include "nakedui/widgets/dockarea.h"
#include "nakedui/widgets/dockautohide.h"
#include "nakedui/widgets/dockcontainer.h"
#include "nakedui/widgets/dockmanager.h"
#include "nakedui/widgets/dockwidget.h"
#include "nakedui/widgets/panel.h"
#include "nakedui/widgets/splitter.h"
#include "nakedui/widgets/toast.h"
#include "nakedui/core/window.h"

#include <cstdio>
#include <filesystem>
#include <fstream>
#include <chrono>
#include <vector>
#include <string>

using namespace nui;

namespace {

int g_fails = 0;

void check(bool ok, const std::string& tag, const std::string& detail) {
    if (!ok) ++g_fails;
    std::printf("%s %-52s %s\n", ok ? "PASS" : "FAIL", tag.c_str(), detail.c_str());
}

void expectInt(const char* tag, int got, int want) {
    char buf[128];
    std::snprintf(buf, sizeof buf, "got=%d want=%d", got, want);
    check(got == want, tag, buf);
}

DockWidget* makeDock(DockManager* mgr, const char* id, const char* title) {
    auto* d = new DockWidget(id, title);
    d->setContent(new Panel());
    (void)mgr;
    return d;
}

// ---------------------------------------------------------------- 1. 基本增删

void testBasic() {
    std::printf("\n[1] 区域 / 页签\n");
    Window win;
    win.resize(1200, 800);
    auto* mgr = new DockManager(&win);
    mgr->setGeometry(Rect(0, 0, 1200, 800));

    DockWidget* a = makeDock(mgr, "a", "属性");
    DockWidget* b = makeDock(mgr, "b", "图层");
    mgr->addDockWidget(DockSide::Right, a);
    mgr->addDockWidget(DockSide::Center, b);

    auto areas = mgr->container()->areas();
    expectInt("一块区域", static_cast<int>(areas.size()), 1);
    expectInt("两个页签", areas.empty() ? -1 : areas[0]->count(), 2);
    expectInt("当前页 = 后加入的", areas.empty() ? -1 : areas[0]->currentIndex(), 1);
    check(a->isVisible() == false, "旧页签被隐藏", "");
    check(b->isVisible() == true, "新页签可见", "");

    areas[0]->setCurrentIndex(0);
    check(a->isVisible() && !b->isVisible(), "切页签改可见性", "");

    b->close();
    expectInt("关掉一个只剩 1", areas[0]->count(), 1);
    check(b->isClosed(), "closed 标记", "");
}

// ---------------------------------------------------------------- 2. 切分

void testSplit() {
    std::printf("\n[2] 按方位切分\n");
    Window win;
    win.resize(1200, 800);
    auto* mgr = new DockManager(&win);
    mgr->setGeometry(Rect(0, 0, 1200, 800));

    DockWidget* center = makeDock(mgr, "c", "画布");
    mgr->addDockWidget(DockSide::Center, center);
    auto* container = mgr->container();
    DockArea* right = container->areas().front();
    check(right != nullptr, "首块区域建立", "");

    DockWidget* left = makeDock(mgr, "l", "目录");
    mgr->addDockWidget(DockSide::Left, left);

    auto areas = container->areas();
    expectInt("切成两块区域", static_cast<int>(areas.size()), 2);
    DockArea* la = left->area();
    DockArea* ra = center->area();
    check(la && ra && la != ra, "左右各一块", "");
    if (la && ra) {
        check(la->rectInContainer().x < ra->rectInContainer().x, "左区域在左", "");
        expectInt("宽度守恒", la->width() + ra->width(), 1200 - 6);
        // 区域级切分是 50/50（ADS 口径）；"占 1/3"那条规则只给容器外圈落点
        check(std::abs(la->width() - ra->width()) <= 1, "区域切分对半", "");
    }

    // 同向插入：再切一个 Right，参照 right 区域
    DockWidget* more = makeDock(mgr, "r2", "检查器");
    mgr->addDockWidget(DockSide::Right, more, ra);
    expectInt("三块区域", static_cast<int>(container->areas().size()), 3);

    // 并成页签
    DockWidget* tab = makeDock(mgr, "t", "历史");
    mgr->addDockWidget(DockSide::Center, tab, ra);
    expectInt("并进参照区域", ra->count(), 2);
}

// ---------------------------------------------------------------- 3. 落点判定

void testDropTarget() {
    std::printf("\n[3] 落点判定\n");
    Window win;
    win.resize(1200, 800);
    auto* mgr = new DockManager(&win);
    mgr->setGeometry(Rect(0, 0, 1200, 800));

    DockWidget* a = makeDock(mgr, "a", "A");
    mgr->addDockWidget(DockSide::Center, a);
    DockArea* area = a->area();
    const Rect ar = area->rectInContainer();

    DockDropTarget t;
    DockArea* hover = nullptr;
    const bool ok = mgr->container()->dropTargetAt(Point(ar.x + 2, ar.y + ar.h / 2), &t, &hover, nullptr,
                                                  DockSidesAll);
    check(ok, "左边缘有落点", "");
    check(t.side == DockSide::Left, "判成左侧切分", "");
    check(hover == area, "hover 区域回填", "");

    // 区域正中间：命中十字的中央格 → 并页签
    const bool ok2 = mgr->container()->dropTargetAt(Point(ar.x + ar.w / 2, ar.y + ar.h / 2), &t, &hover, nullptr,
                                                   DockSidesAll);
    check(ok2, "中心有落点", "");
    expectInt("中心格 = Center", t.side == DockSide::Center ? 1 : 0, 1);

    // 只允许 Center 时，贴边也不该切成左
    const bool ok3 = mgr->container()->dropTargetAt(Point(ar.x + 2, ar.y + ar.h / 2), &t, &hover, nullptr,
                                                    DockSidesCenter);
    check(!ok3 || t.side == DockSide::Center, "掩码生效", "");
}

// ---------------------------------------------------------------- 4. 保存 / 恢复

void testSaveRestore() {
    std::printf("\n[4] 布局保存 / 恢复\n");
    Window win;
    win.resize(1200, 800);
    auto* mgr = new DockManager(&win);
    mgr->setGeometry(Rect(0, 0, 1200, 800));

    mgr->addDockWidget(DockSide::Left, makeDock(mgr, "l", "目录"));
    mgr->addDockWidget(DockSide::Center, makeDock(mgr, "c", "画布"));
    mgr->addDockWidget(DockSide::Center, makeDock(mgr, "c2", "画布2"));
    mgr->addDockWidget(DockSide::Bottom, makeDock(mgr, "o", "输出"));

    const int areasBefore = static_cast<int>(mgr->container()->areas().size());
    const std::string state = mgr->saveState();
    check(!state.empty(), "saveState 非空", "");

    // 打乱：全部并进同一块区域（其余区域空掉后应被收起）
    DockArea* bucket = mgr->dockWidget("o")->area();
    for (DockWidget* d : mgr->dockWidgets()) bucket->addDockWidget(d);
    const int areasMessy = static_cast<int>(mgr->container()->areas().size());

    const bool ok = mgr->restoreState(state);
    check(ok, "restoreState 成功", "");
    expectInt("恢复后区域数一致", static_cast<int>(mgr->container()->areas().size()), areasBefore);
    check(areasMessy != areasBefore || areasBefore == 1, "打乱确实变了", "");

    DockWidget* c = mgr->dockWidget("c2");
    check(c != nullptr, "按 id 找回面板", "");
    // 左边"目录"与"画布/画布2"本来并成一组（Center 并进第一块区域），下面是输出区
    check(c && c->area() && c->area()->count() == 3, "页签分组恢复", "");
}

// ---------------------------------------------------------------- 4b. JSON 快照

void testJsonSnapshot() {
    std::printf("\n[4b] JSON 布局快照（含浮窗 / 自动隐藏 / 中央块）\n");
    Window win;
    win.resize(1200, 800);
    auto* mgr = new DockManager(&win);
    mgr->setGeometry(Rect(0, 0, 1200, 800));

    mgr->setCentralWidget(new Panel());
    DockWidget* central = mgr->dockWidget(DockManager::CentralDockId);
    check(central != nullptr, "中央工作区落地", "");
    DockArea* centralArea = central ? central->area() : nullptr;
    check(centralArea != nullptr, "中央块有自己的区域", "");

    mgr->addDockWidget(DockSide::Left, makeDock(mgr, "l", "目录"));
    DockWidget* r = makeDock(mgr, "r", "属性");
    mgr->addDockWidget(DockSide::Right, r, centralArea);
    DockWidget* r2 = makeDock(mgr, "r2", "图层");
    mgr->addDockWidget(DockSide::Center, r2, r->area());

    // 三态各来一份：停靠 / 浮出 / 自动隐藏
    mgr->setDockWidgetFloating(r, true);
    DockWidget* hidden = mgr->dockWidget("l");
    mgr->setDockWidgetAutoHidden(hidden, true);

    const std::string state = mgr->saveState();
    check(state.find("\"format\": \"nakedui.dock\"") != std::string::npos, "快照是 NakedUI JSON", "");
    check(state.find("\"version\": 4") != std::string::npos, "版本号 = 4", "");
    check(state.find("\"floating\"") != std::string::npos, "写了浮窗段", "");
    check(state.find("\"autoHide\"") != std::string::npos, "写了自动隐藏段", "");

    // 打乱：全部停回同一块区域
    for (DockWidget* d : mgr->dockWidgets()) {
        if (d == central) continue;
        if (mgr->isFloating(d)) mgr->setDockWidgetFloating(d, false);
        if (mgr->isAutoHidden(d)) mgr->setDockWidgetAutoHidden(d, false);
    }

    check(mgr->restoreState(state), "restoreState 成功", "");
    check(mgr->isFloating(mgr->dockWidget("r")), "浮出状态恢复", "");
    check(mgr->isAutoHidden(mgr->dockWidget("l")), "自动隐藏状态恢复", "");
    // 浮出的是"被拖走的那个页签"，同组另一个留在容器里（PipeUI 的单页签语义）
    check(mgr->dockWidget("r2")->area() != nullptr && !mgr->isFloating(mgr->dockWidget("r2")),
          "同组另一个仍在容器里", "");
    check(mgr->isCentralArea(mgr->dockWidget(DockManager::CentralDockId)->area()), "中央块仍在原位", "");

    // 坏输入不能崩
    check(!mgr->restoreState(""), "空串拒绝", "");
    check(!mgr->restoreState("{ not json"), "坏 JSON 拒绝", "");
    check(!mgr->restoreState("{\"format\":\"other\"}"), "别的格式拒绝", "");
}

// ---------------------------------------------------------------- 4c. 中央工作区

void testCentralWidget() {
    std::printf("\n[4c] 中央工作区（钉住）\n");
    Window win;
    win.resize(1200, 800);
    auto* mgr = new DockManager(&win);
    mgr->setGeometry(Rect(0, 0, 1200, 800));

    Widget* page = new Panel();
    mgr->setCentralWidget(page);
    DockWidget* central = mgr->dockWidget(DockManager::CentralDockId);
    check(central && central->content() == page, "内容挂上中央面板", "");
    check(!central->hasFeature(DockFeature::Movable), "不可拖", "");
    check(!central->hasFeature(DockFeature::Floatable), "不可浮出", "");
    check(!central->hasFeature(DockFeature::AutoHideable), "不可自动隐藏", "");
    check(central->hasFeature(DockFeature::Closable), "仍可关闭（和 PipeUI 一致）", "");

    // 并页签被拒
    DockWidget* other = makeDock(mgr, "x", "X");
    DockArea* centralArea = central->area();
    check(mgr->container()->addDockWidget(DockSide::Center, other, centralArea) == nullptr, "中央块不收页签", "");

    // 浮出 / 自动隐藏 / 拖拽都被挡
    mgr->setDockWidgetFloating(central, true);
    check(!mgr->isFloating(central), "浮出被拒", "");
    mgr->setDockWidgetAutoHidden(central, true);
    check(!mgr->isAutoHidden(central), "自动隐藏被拒", "");
    mgr->beginDockDrag(central, Point(10, 10));
    check(!mgr->isDragging(), "拖拽被拒", "");
    mgr->cancelDockDrag();

    // 在旁边切一刀仍然允许（布置初始布局的正常用法）
    DockArea* left = mgr->container()->addDockWidget(DockSide::Left, other, centralArea);
    check(left != nullptr, "中央块旁边可以切一刀", "");
    check(mgr->isCentralArea(central->area()), "切刀之后中央块还是它", "");

    // 摘掉中央：能力位还回去，之后再设一遍还能钉上
    mgr->setCentralWidget(nullptr);
    check(central->hasFeature(DockFeature::Movable), "取消中央后能力位复原", "");
}

// ---------------------------------------------------------------- 5. 浮出

void testFloating() {
    std::printf("\n[5] 浮出 / 停回\n");
    Window win;
    win.resize(1200, 800);
    auto* mgr = new DockManager(&win);
    mgr->setGeometry(Rect(0, 0, 1200, 800));

    DockWidget* a = makeDock(mgr, "a", "A");
    DockWidget* b = makeDock(mgr, "b", "B");
    mgr->addDockWidget(DockSide::Left, a);
    mgr->addDockWidget(DockSide::Center, b, a->area());

    mgr->setDockWidgetFloating(a, true);
    check(mgr->isFloating(a), "进入浮出", "");
    expectInt("容器里少了它那一组", static_cast<int>(mgr->container()->areas().size()), 1);
    check(a->area() != nullptr && a->area()->count() == 1, "浮出的是单独一块", "");

    mgr->setDockWidgetFloating(a, false);
    check(!mgr->isFloating(a), "停回", "");
    expectInt("区域回来", static_cast<int>(mgr->container()->areas().size()), 2);

    // 浮窗里的区域必须是可见的：detachArea 会把它藏起来防幽灵绘制，
    // 换宿主后不重新露出来，浮窗里就只剩一块背景色
    mgr->setDockWidgetFloating(a, true);
    check(a->area() && a->area()->isVisible(), "浮出的区域可见", "");
    check(a->isVisible(), "浮出的面板可见", "");
    check(a->area()->geometry().w > 0 && a->area()->geometry().h > 0, "浮出的区域有尺寸", "");
    const Rect single = a->area()->geometry();
    // 浮窗里现在装的是它自己的一棵 DockContainer（浮窗内可拆分），所以区域坐标是
    // "浮窗内容区"坐标：贴内容区三边、内容区本身贴窗宽并接在标题栏下面
    DockContainer* floatTree = a->area()->container();
    const Rect treeRect = floatTree ? floatTree->geometry() : Rect();
    const Rect floatClient = a->window()->rect();
    check(single.x == 0 && single.right() == treeRect.w && single.bottom() == treeRect.h && treeRect.x == 0 &&
              treeRect.w == floatClient.w && treeRect.bottom() == floatClient.bottom(),
          "单面板浮窗正文贴合窗口三边",
          "area=" + std::to_string(single.x) + "," + std::to_string(single.y) + "," + std::to_string(single.w) + "," +
              std::to_string(single.h) + " tree=" + std::to_string(treeRect.x) + "," + std::to_string(treeRect.y) + "," +
              std::to_string(treeRect.w) + "," + std::to_string(treeRect.h) + " win=" + std::to_string(floatClient.w) +
              "," + std::to_string(floatClient.h));
    check(a->area()->contentRect() == a->area()->rect() && a->geometry() == a->area()->rect(),
          "单面板内容铺满标题栏以下区域", "");

    // 多页签区域里浮出其中一个：停回要挨着原区域，不能插到最前
    DockWidget* c = makeDock(mgr, "c", "C");
    mgr->addDockWidget(DockSide::Center, c, b->area());
    const int tabsBefore = b->area()->count();
    mgr->setDockWidgetFloating(c, true);
    check(mgr->isFloating(c), "同组里的一个页签能单独浮出", "");
    check(tabsBefore == 2 && b->area() && b->area()->count() == 1, "同组另一个留在容器里", "");
    mgr->setDockWidgetFloating(c, false);
    check(!mgr->isFloating(c), "停回", "");
    check(c->area() && c->area() != b->area(), "停回后是独立一块", "");
    Splitter* back = dynamic_cast<Splitter*>(c->area()->parent());
    check(back != nullptr, "停回的父节点是分割器", "");
    if (back) {
        const int i = back->indexOf(c->area());
        check(i > 0, "停回位置不是最前", "index=" + std::to_string(i));
    }
}

// ---------------------------------------------------------------- 6. 自动隐藏

void testAutoHide() {
    std::printf("\n[6] 自动隐藏 / 收回\n");
    Window win;
    win.resize(1200, 800);
    auto* mgr = new DockManager(&win);
    mgr->setGeometry(Rect(0, 0, 1200, 800));

    DockWidget* a = makeDock(mgr, "a", "A");
    mgr->addDockWidget(DockSide::Left, a);
    DockArea* area = a->area();

    mgr->setDockWidgetAutoHidden(a, true);
    check(mgr->isAutoHidden(a), "进入自动隐藏", "");
    check(!a->isVisible(), "面板收起", "");
    expectInt("容器里没有它了", static_cast<int>(mgr->container()->areas().size()), 0);

    mgr->setDockWidgetAutoHidden(a, false);
    check(!mgr->isAutoHidden(a), "取消自动隐藏", "");
    expectInt("又回到容器", static_cast<int>(mgr->container()->areas().size()), 1);
    check(a->area() != nullptr, "有了新区域", "");
    (void)area;
}

// 收边条上悬停 → 弹出层。两条不变量：
//   ① 弹出层的落点在容器区（收边条右边），不盖住收边条那一条 —— 盖住就会让悬停高亮
//      在 leaveEvent 里被抹掉，看起来是"鼠标一放到标签上，竖条闪一下"；
//   ② 收边条的弹出层不走滑动入场（setEnterAnimation(false)），开着的话横穿收边条
//      的中间帧本身就是一次闪烁。
void testAutoHideFlyoutEntrance() {
    std::printf("\n[14] 自动隐藏弹出层的落位\n");
    Window win;
    win.resize(1200, 800);
    auto* mgr = new DockManager(&win);
    mgr->setGeometry(Rect(0, 0, 1200, 800));

    DockWidget* a = makeDock(mgr, "a", "图层");
    mgr->addDockWidget(DockSide::Left, a);
    mgr->setDockWidgetAutoHidden(a, true);
    mgr->openAutoHideFlyout(a);

    auto* fly = dynamic_cast<DockFlyout*>(win.topOverlay());
    check(fly != nullptr, "弹出层挂上了", "");
    if (!fly) return;

    char buf[160];
    std::snprintf(buf, sizeof buf, "x=%d w=%d h=%d", fly->x(), fly->width(), fly->height());
    check(!fly->enterAnimation(), "收边条弹出层不走滑动入场", "");
    check(fly->width() > 0 && fly->x() > 0, "落点在收边条右边、不盖条", buf);
    check(fly->x() + fly->width() <= 1200, "不越出容器右边界", buf);

    // 一帧都不该再动：落位即到位
    const Rect settled = fly->geometry();
    fly->animate(16.0);
    check(fly->geometry().x == settled.x && fly->geometry().w == settled.w, "落位后不再位移", "");

    // 展开的那一格在收边条上标成选中，收起后清掉
    DockAutoHideBar* bar = nullptr;
    for (Widget* child : mgr->children())
        if (auto* b = dynamic_cast<DockAutoHideBar*>(child)) {
            if (b->side() == DockSide::Left) bar = b;
        }
    check(bar != nullptr, "找到左边条", "");
    if (bar) check(bar->activeDock() == a, "展开的标签标为选中", "");

    mgr->closeAutoHideFlyout();
    check(win.topOverlay() == nullptr, "收起后浮层摘掉", "");
    if (bar) check(bar->activeDock() == nullptr, "收起后清掉选中", "");
}

// ---------------------------------------------------------------- 7. 对话框

void testDialog() {
    std::printf("\n[7] 模态对话框\n");
    Window win;
    win.resize(900, 600);

    auto* dlg = new Dialog(&win, "确认");
    dlg->setMessage("要删除吗？");
    bool confirmed = false;
    // 事件派发结束就可能销毁对话框，结果必须在 finished 中取得。
    std::vector<int> results;
    dlg->finished.connect([&](int value) { results.push_back(value); });
    dlg->addButton("取消", ButtonVariant::Secondary, {});
    dlg->addButton("删除", ButtonVariant::Primary, [&] { confirmed = true; });
    dlg->open();

    check(win.hasModalOverlay(), "模态已挂上", "");
    check(dlg->isVisible(), "对话框可见", "");

    // 点卡片外的空白：模态不关
    win.framePointer(PointerAction::Press, Point(5, 5), MouseButton::Left, LeftButton, 0, NoModifier);
    win.framePointer(PointerAction::Release, Point(5, 5), MouseButton::Left, 0, 0, NoModifier);
    check(win.hasModalOverlay(), "点外部不关", "");

    // Tab 焦点被锁在对话框里
    win.focusNext(true);
    Widget* f = win.focusWidget();
    bool inside = false;
    for (Widget* p = f; p; p = p->parent()) {
        if (p == dlg) {
            inside = true;
            break;
        }
    }
    check(inside, "Tab 焦点在模态内", "");

    // Esc 关闭，结果码 -1
    win.frameKeyPress(Key_Escape, 0);
    check(!win.hasModalOverlay(), "Esc 关闭", "");
    check(results == std::vector<int>{-1}, "Esc 仅返回一次 -1", "");

    // 点主按钮 → 回调 + 结果码
    auto* d2 = new Dialog(&win, "再来一次");
    d2->finished.connect([&](int value) { results.push_back(value); });
    d2->setMessage("确认？");
    d2->addButton("取消", ButtonVariant::Secondary, {});
    d2->addButton("确定", ButtonVariant::Primary, [&] { confirmed = true; });
    d2->open();
    win.frameKeyPress(Key_Return, 0);
    check(confirmed, "回车触发默认键", "");
    check(!win.hasModalOverlay(), "回车后关闭", "");
    check(results == std::vector<int>{-1, 1}, "回车仅返回一次按钮序号 1", "");
}

// ---------------------------------------------------------------- 8. Toast

void testToast() {
    std::printf("\n[8] Toast\n");
    Window win;
    win.resize(900, 600);
    // 本节验证 Toast 窗口内浮层宿主策略；默认顶层宿主在 toast_test 真机分支验证。
    win.setPopupPanelMode(Window::PopupPanelMode::Overlay);

    const size_t before = win.overlays().size();
    Toast::success(&win, "已保存");
    expectInt("多了一个浮层", static_cast<int>(win.overlays().size() - before), 1);
    // InputTransparent：鼠标穿过气泡，点得到下面的控件，也不抢焦点
    const Widget* host = win.overlays().empty() ? nullptr : win.overlays().back();
    check(host && win.overlayPolicy(host) == Window::OverlayPolicy::InputTransparent, "Toast 不吃鼠标", "");
    check(win.focusWidget() == nullptr, "Toast 不抢焦点", "");

    // 回归：Toast 可见时点下面的按钮仍然生效（InputTransparent 浮层不再吞掉主界面按下）
    {
        auto* b = new Button("点我", &win);
        b->setGeometry(Rect(24, 24, 120, 40));
        int clicks = 0;
        b->clicked.connect([&clicks] { ++clicks; });
        win.framePointer(PointerAction::Press, Point(50, 44), MouseButton::Left, LeftButton, 0, NoModifier);
        win.framePointer(PointerAction::Release, Point(50, 44), MouseButton::Left, 0, 0, NoModifier);
        expectInt("Toast 显示期间按钮可点击", clicks, 1);
    }

    // 多条堆叠：同一宿主、不限制条数（与 PipeUI 对齐）
    for (int i = 0; i < 6; ++i) Toast::success(&win, "堆叠提示 " + std::to_string(i));
    expectInt("多条 Toast 共用宿主", static_cast<int>(win.overlays().size() - before), 1);
    Toast::clear(&win);
    check(true, "clear 不崩", "");

    // 模态期间：Toast 不消失，但要抬到遮罩之上（浮层链更靠后），并且仍然不吃鼠标
    auto* dlg = new Dialog(&win, "确认");
    dlg->setMessage("开着对话框也要能提示");
    dlg->open();
    const size_t beforeModal = win.overlays().size();
    Toast::warning(&win, "对话框里的提示");
    check(win.overlays().size() == beforeModal, "模态期间复用同一个宿主", "");
    const Widget* host2 = win.overlays().empty() ? nullptr : win.overlays().back();
    check(host2 != nullptr && win.overlayPolicy(host2) == Window::OverlayPolicy::InputTransparent,
          "抬层之后仍然 InputTransparent", "");
    check(win.overlayPolicy(dlg) == Window::OverlayPolicy::Modal, "对话框仍是模态", "");
    check(win.hasModalOverlay(), "模态还在", "");
}

// ---------------------------------------------------------------- 9. 键盘轮换 / 落盘 / 原位

void testShortcutsAndFiles() {
    std::printf("\n[9] 快捷键 / 存盘 / 浮窗原位\n");
    Window win;
    win.resize(1200, 800);
    auto* mgr = new DockManager(&win);
    mgr->setGeometry(Rect(0, 0, 1200, 800));

    DockWidget* a = makeDock(mgr, "a", "属性");
    DockWidget* b = makeDock(mgr, "b", "图层");
    DockWidget* c = makeDock(mgr, "c", "历史");
    mgr->addDockWidget(DockSide::Center, a);
    mgr->addDockWidget(DockSide::Right, b);
    mgr->addDockWidget(DockSide::Bottom, c);

    // Ctrl+Tab 轮换：在所有可见面板间走一圈，一次都不能卡住
    check(mgr->focusNextDock(1), "Ctrl+Tab 能走", "");
    check(mgr->focusNextDock(-1), "Ctrl+Shift+Tab 能回", "");
    // 只有一块面板时没得轮换
    Window single;
    single.resize(400, 300);
    auto* mgr1 = new DockManager(&single);
    mgr1->setGeometry(Rect(0, 0, 400, 300));
    mgr1->addDockWidget(DockSide::Center, makeDock(mgr1, "s", "唯一"));
    check(!mgr1->focusNextDock(1), "单面板不轮换", "");

    // 落盘 / 读盘：走的是同一份 JSON
    const std::string path = "dock_test_layout.json";
    const std::string before = mgr->saveState();
    check(mgr->saveStateToFile(path), "写盘成功", path);
    mgr->clearLayout();
    // 保留中央工作区：清布局不该把视口抹掉（其余面板都要下树）
    check(mgr->container()->areas().size() <= 1, "clearLayout 之后只剩中央区", "");
    check(a->isVisible() == false, "clearLayout 之后面板隐藏", "");
    check(mgr->loadStateFromFile(path), "读盘成功", "");
    check(mgr->saveState() == before, "读回后快照与写盘前一致", "");
    std::remove(path.c_str());

    // 浮窗原位：浮出再停回，必须回到原来那一格（不是掉到根末尾）
    DockArea* right = nullptr;
    for (DockArea* area : mgr->container()->areas()) {
        if (area->count() == 1 && area->dockAt(0) == b) right = area;
    }
    check(right != nullptr, "找到右栏区域", "");
    const std::string layoutBefore = mgr->container()->saveLayout();
    mgr->setDockWidgetFloating(b, true);
    check(b->window() != &win, "浮出后换了宿主窗口", "");
    mgr->setDockWidgetFloating(b, false);
    check(mgr->container()->saveLayout() == layoutBefore, "停回后布局逐字相同", "");

    // PipeUI 的关闭与停靠是两条不同的操作。
    mgr->setDockWidgetFloating(b, true);
    Window* fw = b->window();
    if (fw) fw->close();
    check(!b->area() && b->isClosed() && !fw->isShown(), "关浮窗后面板关闭", "");
    b->toggleView(true);
    check(b->area() && b->window() == &win && !b->isClosed(), "关闭的面板能重新打开", "");
}

// ---------------------------------------------------------------- 10. 跨窗口拖拽

void testCrossWindowDrag() {
    std::printf("\n[10] 跨 HWND 拖拽\n");
    Window win;
    win.setGeometry(Rect(60, 60, 1100, 720));
    win.show();
    auto* mgr = new DockManager(&win);
    mgr->setGeometry(Rect(0, 0, 1100, 720));

    DockWidget* a = makeDock(mgr, "a", "主窗里的面板");
    DockWidget* b = makeDock(mgr, "b", "会被浮出的面板");
    mgr->addDockWidget(DockSide::Center, a);
    mgr->addDockWidget(DockSide::Right, b);

    mgr->setDockWidgetFloating(b, true);
    Window* fw = b->window();
    check(fw != nullptr && fw != &win, "浮窗起来了", "");
    if (!fw) return;
    const Rect fr = fw->frameGeometry();
    const Point inFloat(fr.x + fr.w / 2, fr.y + fr.h / 2);

    // 主窗 → 浮窗：拖到浮窗中间，应该并成浮窗的一页
    const Point fromMain = mgr->mapToGlobal(Point(40, 40));
    mgr->beginDockDrag(a, fromMain);
    mgr->updateDockDrag(inFloat);
    mgr->endDockDrag(inFloat);
    check(a->window() == fw, "主窗面板拖进浮窗后换了宿主", "");
    check(fw->isShown(), "浮窗还在", "");

    check(a->area()->titleBar()->isVisible(), "单页浮窗并入第二页后显示页签带", "");

    // 窗体标题栏仍然移动整组，停回时两页使用同一个宿主。
    win.raiseToFront();
    const Point inMain = mgr->mapToGlobal(Point(mgr->width() / 2, mgr->height() - 8));
    check(mgr->beginFloatingWindowMove(a, inFloat), "浮窗拖动起手", "");
    mgr->updateDockDrag(inMain);
    mgr->endDockDrag(inMain);
    check(a->window() == &win && b->window() == &win && a->area() == b->area(), "浮窗整组拖回主窗", "");
}

void testFloatingTabDrag() {
    std::printf("\n[11] 浮窗内重排与单页拆分\n");
    Window win;
    win.setGeometry(Rect(72, 76, 980, 640));
    win.show();
    auto* manager = new DockManager(&win);
    manager->setGeometry(win.rect());
    auto* layers = manager->addDockWidget(DockSide::Left, makeDock(manager, "layers", "图层"));
    auto* browser = manager->addDockWidget(DockSide::Center, makeDock(manager, "browser", "浏览器"), layers->area());
    Widget* browserContent = browser->content();
    manager->floatDockArea(layers->area());
    manager->addPerspective("双页浮窗");
    check(manager->restorePerspective("双页浮窗"), "从透视恢复浮窗", "");
    DockArea* group = browser->area();
    Window* floating = browser->window();
    if (!group || !floating || floating == &win) return;
    floating->setGeometry(Rect(win.frameGeometry().right() + 36, 144, 470, 330));
    const Rect originalFrame = floating->frameGeometry();
    DockTitleBar* tabs = group->titleBar();
    const Point barOrigin = tabs->mapToGlobal({0, 0}) - floating->screenOrigin();
    const Rect first = tabs->tabRect(0).translated(barOrigin);
    const Rect second = tabs->tabRect(1).translated(barOrigin);
    if (first.isEmpty() || second.isEmpty()) {
        check(false, "浮窗页签都有可用的命中区域", "");
        return;
    }
    const Point firstHalf(first.x + first.w / 4, first.y + first.h / 2);
    const Point secondCenter(second.x + second.w / 2, second.y + second.h / 2);
    const auto press = [floating](Point p) {
        floating->framePointer(PointerAction::Press, p, MouseButton::Left, LeftButton, 0, NoModifier);
    };
    const auto move = [floating](Point p) {
        floating->framePointer(PointerAction::Move, p, MouseButton::None, LeftButton, 0, NoModifier);
    };
    const auto release = [floating](Point p) {
        floating->framePointer(PointerAction::Release, p, MouseButton::Left, 0, 0, NoModifier);
    };
    press(secondCenter);
    move(firstHalf);
    release(firstHalf);
    const bool reordered = group->dockAt(0) == browser && group->dockAt(1) == layers;
    check(reordered && floating->frameGeometry() == originalFrame, "浮窗内横拖只重排页签，窗体原地不动", "");
    if (!reordered || layers->area() != group || browser->area() != group) return;

    const Rect browserTab = tabs->tabRect(0).translated(barOrigin);
    const Point from(browserTab.x + browserTab.w / 2, browserTab.y + browserTab.h / 2);
    // 离开页签带、落在浮窗正文中部：既不贴容器四边（那是"在浮窗里切一刀"），也不压页签带
    const Point outside(from.x + floating->dp(140), from.y + floating->dp(120));
    // 任何停靠容器之外的落点：只有落在这里才等于"拖出去另开窗"
    const Point empty(from.x + floating->dp(420), from.y + floating->dp(700));
    group->setCurrentIndex(1);
    press(from);
    move(outside);
    Window* detached = browser->window();
    const bool split = detached && detached != floating && detached != &win;
    check(split && layers->window() == floating && floating->frameGeometry() == originalFrame,
          "拖离页签带只拆出浏览器，原浮窗继续显示图层",
          std::string("split=") + (split ? "1" : "0") + " layerWin=" + (layers->window() == floating ? "same" : "diff") +
              " frame=" + std::to_string(floating->frameGeometry().x) + "," + std::to_string(floating->frameGeometry().y) +
              "," + std::to_string(floating->frameGeometry().w) + "," + std::to_string(floating->frameGeometry().h) +
              " orig=" + std::to_string(originalFrame.x) + "," + std::to_string(originalFrame.y) + "," +
              std::to_string(originalFrame.w) + "," + std::to_string(originalFrame.h) + " dragging=" +
              (manager->isDragging() ? "1" : "0"));
    manager->cancelDockDrag();
    check(browser->area() == group && browser->window() == floating && group->dockAt(0) == browser &&
          group->currentDock() == layers && browser->content() == browserContent,
          "取消拆分恢复页序、活动页和内容对象", "");
    if (!split || browser->area() != group) return;

    // 新语义：拖自己的页签压回本窗正文中央 = 中央并组（并回去），不再另开窗，
    // 这条同时保证浮窗里内部落点的中央格是能命中的。
    const Point bodyCenter(floating->width() / 2, floating->height() / 2);
    group->setCurrentIndex(1);
    press(from);
    move(bodyCenter);
    release(bodyCenter);
    check(browser->window() == floating && browser->area() == group && group->count() == 2 &&
          browser->content() == browserContent && !manager->isDragging(),
          "页签压回浮窗正文中央＝并回这组，不另开窗",
          std::string("win=") + (browser->window() == floating ? "same" : "diff") +
              " count=" + std::to_string(group->count()));
    if (browser->area() != group || browser->window() != floating) return;

    // 并回去之后页序会变（并组追加到末尾），重取浏览器页签的位置再拖
    const int browserIndex = group->indexOf(browser);
    const Rect browserTab2 = tabs->tabRect(browserIndex).translated(barOrigin);
    const Point from2(browserTab2.x + browserTab2.w / 2, browserTab2.y + browserTab2.h / 2);
    group->setCurrentIndex(group->indexOf(layers));
    press(from2);
    move(outside);
    // 真正松手要落在任何停靠容器之外才算"拖出去另开窗"：
    // 压在浮窗正文中部现在是中央并组（和主窗一致），不再拆窗。
    move(empty);
    release(empty);
    check(manager->isFloating(browser) && browser->window() != floating && layers->window() == floating &&
          !manager->isDragging() && browser->content() == browserContent,
          "松手后两页各在独立窗口且内容仍是同一对象", "");

    // 拆出去之后原浮窗只剩一页，页签带收起（与 PipeUI 一致）；
    // 把拆出去的那扇整窗拖回原浮窗正文中央，组里回到两页，页签带必须重新露面。
    Window* solo = browser->window();
    check(!group->titleBar()->isVisible(), "组里只剩一页时收起页签带", "");
    if (solo && solo != floating) {
        const Rect fr = floating->frameGeometry();
        const Point onFloat(fr.x + fr.w / 2, fr.y + fr.h / 2);
        const Rect sf = solo->frameGeometry();
        const Point fromSolo(sf.x + floating->dp(72), sf.y + floating->dp(16));
        check(manager->beginFloatingWindowMove(browser, fromSolo), "拆出的整窗拖动起手", "");
        manager->updateDockDrag(onFloat);
        manager->endDockDrag(onFloat);
        check(browser->area() == group && browser->window() == floating && group->count() == 2,
              "整窗拖回原浮窗正文中央＝并回这组",
              std::string("count=") + std::to_string(group->count()) +
                  " win=" + (browser->window() == floating ? "same" : "diff"));
        check(group->titleBar()->isVisible(), "并回两页后页签带重新出现",
              std::string("count=") + std::to_string(group->count()) + " bar=" +
                  (group->titleBar()->isVisible() ? "shown" : "hidden"));
    }

    const Point caption(floating->dp(72), floating->dp(16));
    const Point releasedBelow(caption.x + floating->dp(24), caption.y + floating->dp(52));
    press(caption);
    move(releasedBelow);
    check(manager->isDragging(), "窗体标题栏开始移动原来的组", "");
    floating->frameKeyPress(Key_Escape, NoModifier);
    release(releasedBelow);
    const Point maximize(floating->width() - floating->dp(69), caption.y);
    floating->framePointer(PointerAction::Move, maximize, MouseButton::None, 0, 0, NoModifier);
    check(!manager->isDragging(), "Esc 后悬停标题栏不会再次拖动窗口", "");
    press(maximize);
    release(maximize);
    check(floating->isMaximized(), "取消整窗拖动后仍可点击最大化", "");
}

struct NestedFloatFixture {
    Window win;
    DockManager* manager = new DockManager(&win);
    DockWidget* base = makeDock(manager, "main", "主面板");
    DockWidget* primary = makeDock(manager, "left", "图层");
    DockWidget* second = makeDock(manager, "tab", "属性");
    DockWidget* top = makeDock(manager, "top", "目录");
    DockWidget* bottom = makeDock(manager, "bottom", "预览");

    NestedFloatFixture() {
        win.resize(980, 680);
        manager->setGeometry(win.rect());
        manager->addDockWidget(DockSide::Center, base);
        manager->addDockWidget(DockSide::Left, primary, base->area());
        for (auto* dock : {second, top, bottom})
            manager->addDockWidget(DockSide::Center, dock, primary->area());
    }

    DockContainer* makeFloat() {
        manager->floatDockArea(primary->area());
        auto* floating = primary->window();
        if (!floating || floating == &win) return nullptr;
        floating->setGeometry(Rect(110, 120, 700, 460));
        auto* tree = primary->area()->container();
        auto* right = tree->addDockWidget(DockSide::Right, top, primary->area());
        tree->addDockWidget(DockSide::Bottom, bottom, right);
        primary->area()->setCurrentIndex(1);
        auto* outer = tree->splitterAt("");
        auto* inner = tree->splitterAt("1");
        if (!outer || !inner || outer->count() != 2 || inner->count() != 2) return nullptr;
        outer->setSizes({2, 3});
        inner->setSizes({3, 4});
        return tree;
    }

    bool restored(const std::string& savedTree) {
        auto* window = primary->window();
        if (!window || window == &win || !primary->area() || second->area() != primary->area() ||
            primary->area()->currentDock() != second || !base->area() || base->window() != &win) return false;
        for (auto* dock : {primary, second, top, bottom})
            if (dock->window() != window || !manager->isFloating(dock) || !dock->area()) return false;
        return primary->area()->container()->saveLayout() == savedTree;
    }
};

void testNestedFloatRoundTrip() {
    std::string snapshot, before;
    Guard primaryLife;
    {
        NestedFloatFixture fixture;
        primaryLife = fixture.primary->guard();
        auto* tree = fixture.makeFloat();
        check(tree && tree->areas().size() == 3, "构造横分、右侧纵分、左侧双标签的浮窗", "");
        if (!tree) return;
        before = tree->saveLayout();
        snapshot = fixture.manager->saveState();
    }
    check(primaryLife.expired(), "管理器销毁时不遗留浮窗内的面板", "");
    NestedFloatFixture restored;
    check(restored.manager->restoreState(snapshot), "新管理器接受浮窗快照", "");
    auto* area = restored.primary->area();
    const auto after = area ? area->container()->saveLayout() : "(missing)";
    check(restored.restored(before), "浮窗根节点右侧包含上下两个区域，左侧保留活动页及比例",
          "before=" + before + " after=" + after);
    if (!restored.restored(before)) return;

    auto& m = *restored.manager;
    const auto saved = m.saveState();
    Json bad = Json::parse(saved);
    bad["floating"][0]["tree"]["children"][1]["children"][0]["docks"][0]["id"] = "main";
    check(!m.restoreState(bad.dump()) && m.saveState() == saved, "浮窗与主窗重复 ID 不改当前状态", "");
    bad = Json::parse(saved);
    bad["floating"][0]["tree"]["children"][1]["sizes"] = Json::array({5});
    check(!m.restoreState(bad.dump()) && m.saveState() == saved, "浮窗比例与节点数不符时拒绝", "");
    bad = Json::parse(saved);
    bad["workspace"] = Json::parse(R"({"format":"nakedui.dock","version":999})");
    check(!m.restoreState(bad.dump()) && m.saveState() == saved, "内层工作区非法不修改外层", "");
    bad = Json::parse(saved);
    bad["floating"][0]["primary"] = "main";
    check(!m.restoreState(bad.dump()) && m.saveState() == saved, "主区域必须属于该浮窗", "");

    bad = Json::parse(saved);
    bad["floating"][0]["tree"]["children"][1]["children"][0] =
        Json::parse(R"({"type":"split","orientation":"v","sizes":[],"children":[]})");
    check(!m.restoreState(bad.dump()) && m.saveState() == saved, "损坏的嵌套空分割拒绝且布局不变", "");
    bad = Json::parse(saved);
    bad["floating"][0]["origin"] = "1//2";
    bad["floating"][0]["originIndex"] = 0;
    bad["floating"][0]["originSizes"] = Json::array({1, 1});
    check(!m.restoreState(bad.dump()) && m.saveState() == saved, "来源路径损坏时保留整个布局", "");
    bad = Json::parse(saved);
    bad["floating"][0]["grouped"] = nullptr;
    check(!m.restoreState(bad.dump()) && m.saveState() == saved, "损坏的浮窗分组标志被拒绝", "");
    check(!m.restoreState(R"({"format":"nakedui.dock","version":4,"tree":{"type":"split","orientation":"h","sizes":[],"children":[]},"autoHide":[]})") &&
          m.saveState() == saved, "v4 缺少浮窗列表时不能清空布局", "");
    int cycles = 0;
    std::string current = saved;
    for (; cycles < 20; ++cycles) {
        if (!m.restoreState(current) || !restored.restored(before)) break;
        current = m.saveState();
        if (current != saved) break;
        m.redockDockArea(restored.primary->area());
        if (restored.primary->isFloating() || restored.primary->window() != &restored.win) break;
        if (restored.top->isFloating()) m.redockDockArea(restored.top->area());
        if (restored.bottom->isFloating()) m.redockDockArea(restored.bottom->area());
        if (restored.top->window() != &restored.win || restored.bottom->window() != &restored.win) break;
    }
    expectInt("恢复、另存、停回连续二十轮布局无漂移", cycles, 20);
    Json maximum = Json::parse(saved);
    maximum["floating"][0]["maximized"] = true;
    check(m.restoreState(maximum.dump()) && restored.primary->window()->isMaximized(), "浮窗最大化恢复", "");
    const auto maximized = m.saveState();
    check(m.restoreState(maximized) && restored.primary->window()->isMaximized() &&
          restored.primary->area()->container()->areas().size() == 3, "最大化往返仍有三块区域", "");
    Json offscreen = Json::parse(saved);
    offscreen["floating"][0]["rect"] = Json::array({-800000, -800000, 700, 460});
    check(m.restoreState(offscreen.dump()) && restored.primary->window()->frameGeometry().x > -800000 &&
          restored.primary->window()->frameGeometry().y > -800000, "离线副屏的坐标恢复到可用屏幕", "");

    const std::string legacy = R"({"format":"nakedui.dock","version":3,"tree":{"type":"area","current":0,"docks":[{"id":"main"}]},"floating":[{"docks":["left","removed","tab"],"active":2,"rect":[120,120,620,360],"grouped":true}],"autoHide":[{"docks":["top","bottom"],"active":1,"side":"left","extent":260}]})";
    check(m.restoreState(legacy) && restored.primary->isFloating() && restored.primary->area()->count() == 2 &&
          restored.primary->area()->currentDock() == restored.second && m.isAutoHidden(restored.bottom) &&
          restored.bottom->area()->currentDock() == restored.bottom, "v3 跳过缺失面板并保留活动标签与收边分组", "");
    namespace fs = std::filesystem;
    const auto dir = fs::temp_directory_path() / ("nakedui-dock-" + std::to_string(
        std::chrono::steady_clock::now().time_since_epoch().count()));
    if (fs::create_directory(dir)) {
        const auto layout = dir / u8"中文 布局.json";
        auto path = layout.u8string();
        const std::string file(path.begin(), path.end());
        auto backup = layout;
        backup += ".v3.bak";
        auto unrelated = layout;
        unrelated += ".tmp";
        auto read = [](const fs::path& path) {
            std::ifstream input(path, std::ios::binary);
            return std::string(std::istreambuf_iterator<char>(input), {});
        };
        std::ofstream(layout, std::ios::binary) << legacy;
        std::ofstream(unrelated) << "another writer";
        check(m.loadStateFromFile(file) && read(layout) == legacy, "读 v3 时不迁移磁盘文件", "");
        check(m.saveStateToFile(file) && read(backup) == legacy && Json::parse(read(layout))["version"].get<int>() == 4,
              "显式保存到中文路径时原样备份 v3 并升级", "");
        check(read(unrelated) == "another writer", "同名临时文件不被覆盖", "");
        check(m.saveStateToFile(file) && read(backup) == legacy, "重复保存 v4 不覆盖历史备份", "");
        std::ofstream(layout, std::ios::binary) << legacy << " ";
        check(!m.saveStateToFile(file) && read(layout) == legacy + " " && read(backup) == legacy,
              "备份冲突时旧布局和已有备份都保留", "");
        const std::string v2 = R"({"format":"nakedui.dock","version":2,"tree":{"type":"area","current":0,"docks":[{"id":"main"}]},"floating":[],"autoHide":{}})";
        auto v2Backup = layout;
        v2Backup += ".v2.bak";
        std::ofstream(layout, std::ios::binary) << v2;
        check(m.loadStateFromFile(file) && m.saveStateToFile(file) && read(v2Backup) == v2 &&
              read(backup) == legacy, "v2 和 v3 备份互不影响", "");
        std::ofstream(layout, std::ios::binary) << "{incomplete";
        check(!m.saveStateToFile(file) && read(layout) == "{incomplete", "已有损坏文件不覆盖", "");
        std::error_code ec;
        for (const auto& created : {layout, backup, v2Backup, unrelated, dir}) fs::remove(created, ec);
    } else check(false, "创建独立布局测试目录", "");
    Json missing = Json::parse(saved);
    missing["floating"][0]["tree"]["children"][0]["docks"][1]["id"] = "unregistered";
    missing["floating"][0]["primary"] = "unregistered";
    check(m.restoreState(missing.dump()) && restored.primary->isFloating() &&
          restored.primary->area()->container()->areas().size() == 3 &&
          restored.second->isClosed(), "主标签已注销时选择有效面板，新增面板保持关闭", "");
}

void testFloatSplitTabs() {
    std::printf("\n[11b] 浮窗内切格之后的页签带\n");
    Window win;
    win.setGeometry(Rect(40, 40, 1000, 660));
    win.show();
    auto* manager = new DockManager(&win);
    manager->setGeometry(win.rect());
    auto* layers = makeDock(manager, "layers", "图层");
    auto* browser = makeDock(manager, "browser", "浏览器");
    manager->addDockWidget(DockSide::Left, layers);
    manager->addDockWidget(DockSide::Center, browser, layers->area());
    manager->floatDockArea(layers->area());
    DockArea* group = layers->area();
    Window* floating = layers->window();
    if (!group || !floating || floating == &win) return;
    floating->setGeometry(Rect(win.frameGeometry().right() + 40, 160, 460, 340));
    check(group->titleBar()->isVisible(), "两页浮窗有页签带", "");

    const auto pointer = [floating](PointerAction action, Point p, MouseButton button, int held) {
        floating->framePointer(action, p, button, held, 0, NoModifier);
    };
    DockTitleBar* tabs = group->titleBar();
    const Point barOrigin = tabs->mapToGlobal({0, 0}) - floating->screenOrigin();
    const Rect tabRect = tabs->tabRect(group->indexOf(browser)).translated(barOrigin);
    if (tabRect.isEmpty()) {
        check(false, "浮窗页签有命中区域", "");
        return;
    }
    const Point from(tabRect.x + tabRect.w / 2, tabRect.y + tabRect.h / 2);
    // 贴左边缘的 60px 带子：在窗内切一刀，不是拖出去另开窗
    const Point edge(floating->dp(24), floating->height() / 2);
    pointer(PointerAction::Press, from, MouseButton::Left, LeftButton);
    pointer(PointerAction::Move, edge, MouseButton::None, LeftButton);
    pointer(PointerAction::Release, edge, MouseButton::Left, 0);
    DockArea* leftPane = layers->area();
    DockArea* rightPane = browser->area();
    check(leftPane && rightPane && leftPane != rightPane, "窗内切一刀：两格各一页",
          std::string("left=") + (leftPane ? std::to_string(leftPane->count()) : "-") + " right=" +
              (rightPane ? std::to_string(rightPane->count()) : "-"));
    check(leftPane && leftPane->titleBar()->isVisible() && rightPane && rightPane->titleBar()->isVisible(),
          "窗内分成两格时每格都留着页签带",
          std::string("l=") + ((leftPane && leftPane->titleBar()->isVisible()) ? "1" : "0") + " r=" +
              ((rightPane && rightPane->titleBar()->isVisible()) ? "1" : "0"));

    // 窗内切一刀之后每格都留着页签带（副格单页的页签目前还不能拖：把它拖出来/并回去
    // 要走"整扇窗"或标题栏，这条留作已知限制，见 docs/OVERVIEW.md §4.2）

    // 整扇浮窗（窗内两格）拖回主窗：两格必须**一起**回来。以前只搬被按下的那一格，
    // 另一格留在原地变成一扇只剩一页的浮窗——"拖回来只回来一个标签"。
    DockArea* pane = layers->area();
    if (pane && pane->currentDock()) {
        const Rect fr = floating->frameGeometry();
        const Point fromFloat(fr.x + floating->dp(72), fr.y + floating->dp(16));
        const Point inMain = manager->mapToGlobal(Point(manager->width() / 2, manager->height() - 8));
        check(manager->beginFloatingWindowMove(pane->currentDock(), fromFloat), "整扇浮窗拖动起手", "");
        manager->updateDockDrag(inMain);
        manager->endDockDrag(inMain);
        check(!manager->isFloating(layers) && !manager->isFloating(browser), "整组拖回：两格都回主窗",
              std::string("l=") + (manager->isFloating(layers) ? "float" : "main") + " b=" +
                  (manager->isFloating(browser) ? "float" : "main"));
        check(layers->window() == &win && browser->window() == &win, "整组拖回：宿主场窗",
              std::string("lw=") + (layers->window() == &win ? "main" : "float") + " bw=" +
                  (browser->window() == &win ? "main" : "float"));
        const int pages = layers->area() ? layers->area()->count() : 0;
        check(layers->area() && layers->area() == browser->area() && pages == 2,
              "整组拖回：并成一格两页",
              std::string("count=") + std::to_string(pages) + " same=" +
                  (layers->area() == browser->area() ? "1" : "0"));
    }
}

void testFloatingCloseCallbacks() {
    Window win;
    win.setGeometry(Rect(50, 50, 900, 600));
    win.show();
    auto* manager = new DockManager(&win);
    manager->setGeometry(win.rect());
    auto* first = manager->addDockWidget(DockSide::Left, makeDock(manager, "first", "First"));
    auto* target = manager->addDockWidget(DockSide::Right, makeDock(manager, "target", "Target"));
    DockArea* group = first->area();
    auto* moving = manager->addDockWidget(DockSide::Center, makeDock(manager, "move", "Move"), group);
    auto* locked = manager->addDockWidget(DockSide::Center, makeDock(manager, "lock", "Lock"), group);
    auto* last = manager->addDockWidget(DockSide::Center, makeDock(manager, "last", "Last"), group);
    manager->floatDockArea(group);
    Window* floating = first->window();
    int firstClosed = 0, lastClosed = 0;
    first->closed.connect([&] {
        ++firstClosed;
        manager->removeDockWidget(moving, false);
        manager->addDockWidget(DockSide::Center, moving, target->area());
        locked->setClosable(false);
    });
    last->closed.connect([&] { ++lastClosed; });
    if (floating && floating != &win) floating->close();
    check(firstClosed == 1 && lastClosed == 1 && first->isClosed() && last->isClosed(),
          "关闭首个标签后，末尾标签仍恰好关闭一次", "");
    check(!moving->isClosed() && moving->area() == target->area() && moving->window() == &win,
          "关闭回调中已移到主窗的页保留", "");
    check(!locked->isClosed() && locked->window() == floating && floating && floating->isShown(),
          "关闭过程中变为不可关闭的页保留在浮窗", "");
}

void testGroupLifecycleAndSnapshots() {
    std::printf("\n[12] 整组浮动、自动隐藏与快照兼容\n");
    Window win;
    win.setGeometry(Rect(50, 50, 1050, 720));
    win.show();
    auto* manager = new DockManager(&win);
    manager->setGeometry(Rect(0, 0, 1050, 720));
    DockWidget* a = manager->addDockWidget(DockSide::Left, makeDock(manager, "a", "Layers"));
    DockWidget* b = manager->addDockWidget(DockSide::Center, makeDock(manager, "b", "Browser"), a->area());
    DockWidget* c = manager->addDockWidget(DockSide::Right, makeDock(manager, "c", "Canvas"));
    DockArea* group = a->area();
    Widget* content = a->content();
    group->setCurrentIndex(1);
    group->setContentMargin(0);
    const Rect dockedTabs = group->titleBar()->geometry();
    check(dockedTabs.x == 1 && dockedTabs.right() == group->width() - 1 && dockedTabs.y == 1 &&
          group->contentRect() == Rect(1, dockedTabs.bottom(), group->width() - 2,
                                      group->height() - 1 - dockedTabs.bottom()),
          "停靠区边框四边等宽，正文衔接页签分隔线", "");
    group->setContentMargin(9);
    const int dockedMargin = group->contentRect().x;
    const std::string initial = manager->container()->saveLayout();
    manager->floatDockArea(group);
    check(a->area() == group && b->area() == group && group->currentDock() == b,
          "整组浮出保留区域、当前页与顺序", "");
    check(a->content() == content && manager->isFloating(a) && manager->isFloating(b),
          "整组浮出保留内容对象", "");
    const Rect groupTabs = group->titleBar()->geometry();
    check(groupTabs == Rect(0, 0, group->width(), groupTabs.h) &&
          group->contentRect() == Rect(0, groupTabs.h, group->width(), group->height() - groupTabs.h),
          "整组浮窗页签带和正文共享完整客户区宽度", "");
    manager->redockDockArea(group);
    check(manager->container()->saveLayout() == initial, "整组停回恢复原分割位置与比例", "");
    check(group->contentRect().x == dockedMargin, "整组停回恢复原内容边距", "");

    manager->setDockAreaAutoHide(group, DockSide::Bottom);
    check(manager->isAutoHidden(a) && manager->isAutoHidden(b) && !a->isVisible() && !b->isVisible(),
          "组自动隐藏保留两页", "");
    manager->setAutoHideTabMode(DockAutoHideTabMode::AreaTabs);
    manager->openAutoHideFlyout(b);
    manager->resizeAutoHideFlyout(manager->dp(245));
    check(group->isVisible() && group->currentDock() == b, "弹出整组，切到对应页", "");
    manager->closeAutoHideFlyout();
    const std::string hidden = manager->saveState();
    check(hidden.find("\"extent\": 245") != std::string::npos, "快照记录弹出尺寸", "");
    manager->restoreAutoHideDockArea(group);
    check(manager->restoreState(hidden), "恢复整组隐藏的 v4 快照", "");
    check(manager->isAutoHidden(a) && a->area() == b->area() && a->area()->currentDock() == b,
          "组、页序与当前页从快照还原", "");
    check(a->content() == content, "快照恢复保留内容对象", "");

    const std::string beforeInvalid = manager->saveState();
    const std::string duplicate = R"({"format":"nakedui.dock","version":3,"tree":{"type":"area","current":0,"docks":[{"id":"a"},{"id":"a"}]},"autoHide":[]})";
    const std::string future = R"({"format":"nakedui.dock","version":5})";
    const std::string brokenTree = R"({"format":"nakedui.dock","version":3,"tree":{"type":"split","orientation":"v","sizes":[1],"children":[{"type":"other"}]},"autoHide":[]})";
    check(!manager->restoreState(duplicate) && !manager->restoreState(future) && !manager->restoreState(brokenTree),
          "重复放置、未知版本、损坏子树都拒绝", "");
    check(manager->saveState() == beforeInvalid, "拒绝快照时保留整个当前布局", "");

    const std::string legacy = R"({"format":"nakedui.dock","version":2,"tree":{"type":"area","current":0,"docks":[{"id":"c"},{"id":"removed"}]},"floating":[],"autoHide":{"left":["a","b"]}})";
    check(manager->restoreState(legacy), "旧版 v2 可读，未注册面板按 ID 跳过", "");
    check(manager->isAutoHidden(a) && manager->isAutoHidden(b) && a->area() != b->area() &&
          c->area() && c->area()->count() == 1, "旧版单面板恢复成各自独立组", "");

    manager->addPerspective("布局一");
    const auto perspectives = manager->savePerspectives();
    manager->removePerspective("布局一");
    check(manager->restorePerspectives(perspectives) && manager->restorePerspective("布局一"),
          "透视可导出、读回和应用", "");

    manager->restoreAutoHideDockArea(a->area());
    manager->restoreAutoHideDockArea(b->area());
    a->area()->addDockWidget(b);
    group = a->area();
    a->setFeatures(DockFeature::Movable | DockFeature::Floatable | DockFeature::AutoHideable);
    manager->floatDockArea(group);
    Window* floating = a->window();
    if (floating && floating != &win) floating->close();
    check(b->isClosed() && !a->isClosed() && a->window() == floating && floating->isShown(),
          "整组关闭保留不可关闭页和窗口", "");
    const Point start = group->mapToGlobal(Point(22, 15));
    check(manager->beginFloatingWindowMove(a, start), "开始移动保留的浮窗", "");
    const Rect original = floating->frameGeometry();
    manager->updateDockDrag(Point(start.x + 50, start.y + 32));
    manager->cancelDockDrag();
    check(floating->frameGeometry() == original && !manager->isDragging(), "取消拖动恢复已有浮窗位置", "");
    const auto remaining = manager->saveState();
    check(manager->restoreState(remaining) && manager->isFloating(a), "剩一页的浮窗组可恢复", "");
    DockArea* restoredGroup = a->area();
    manager->redockDockArea(restoredGroup);
    check(a->area() == restoredGroup && !manager->isFloating(a), "剩一页的组仍以整组方式停回", "");
    manager->floatDockArea(restoredGroup);
    floating = a->window();
    win.close();
    check(!floating->isShown(), "关闭主窗口时隐藏从属浮窗", "");
}

// ---------------------------------------------------------------- 13. 工作区
// 工作区 = 中央那块面板里再放一套 DockManager：内部能并页签/劈分/调页序，
// 和外层树枝完全隔离；工作区自身永远钉在中央、不可关；透视连带存内层树。
void testWorkspace() {
    std::printf("\n[13] 工作区 = 内层停靠世界\n");
    Window win;
    win.setGeometry(Rect(64, 64, 1180, 760));
    win.show();
    auto* manager = new DockManager(&win);
    manager->setGeometry(win.rect());
    auto* props = manager->addDockWidget(DockSide::Right, makeDock(manager, "props", "属性"));

    auto* workspace = new DockManager();
    manager->setWorkspaceManager(workspace);
    DockWidget* central = manager->dockWidget(DockManager::CentralDockId);
    check(manager->workspaceManager() == workspace && manager->centralWidget() == workspace,
          "工作区内容就是内层管理器", "");
    check(central && !central->closable(), "工作区那枚面板自身不可关闭", "");
    check(central && !central->hasFeature(DockFeature::Movable) &&
              !central->hasFeature(DockFeature::Floatable) &&
              !central->hasFeature(DockFeature::AutoHideable),
          "工作区永远钉在中央（不可拖/浮/收边）", "");

    auto* docA = makeDock(workspace, "doc1", "P-003 管段 ISO 图");
    auto* docB = makeDock(workspace, "doc2", "弯头 R=1.5D 详图");
    auto* docC = makeDock(workspace, "doc3", "等级库 600# 校核");
    workspace->addDockWidget(DockSide::Center, docA);
    workspace->addDockWidget(DockSide::Center, docB, docA->area());
    workspace->addDockWidget(DockSide::Center, docC, docA->area());
    DockArea* docs = docA->area();
    DockContainer* inner = workspace->container();
    check(docs && docs->count() == 3 && docs->dockAt(2) == docC, "工作区内部三篇文档并成一组", "");
    check(manager->dockWidget("doc1") == nullptr && manager->container()->areas().size() == 2,
          "文档只在内层树里，外层看不到（双向隔离）", "");
    check(docA->closable(), "工作区文档页签默认带关闭键", "");

    const Point origin = win.screenOrigin();
    auto toWin = [&](const Point& g) { return Point(g.x - origin.x, g.y - origin.y); };
    DockTitleBar* bar = docs->titleBar();
    auto tabGlobal = [&](int index) {
        const Rect r = bar->tabRect(index);
        return bar->mapToGlobal(Point(r.x + r.w / 2, r.y + r.h / 2));
    };
    const auto press = [&win](Point p) {
        win.framePointer(PointerAction::Press, p, MouseButton::Left, LeftButton, 0, NoModifier);
    };
    const auto move = [&win](Point p) {
        win.framePointer(PointerAction::Move, p, MouseButton::None, LeftButton, 0, NoModifier);
    };
    const auto release = [&win](Point p) {
        win.framePointer(PointerAction::Release, p, MouseButton::Left, 0, 0, NoModifier);
    };

    // 占位拖动：拖第 3 篇到第 1 枚之前 → 条上让出空槽、其余页签回流
    const Rect firstTab = bar->tabRect(0);
    const Point dropLocal(firstTab.x + bar->dp(2), firstTab.y + firstTab.h / 2);
    press(toWin(tabGlobal(2)));
    move(toWin(bar->mapToGlobal(dropLocal)));
    const bool placeholder = bar->hasDragState();
    const int gapX = bar->tabRect(2).x;
    const int shiftedX = bar->tabRect(0).x;
    check(placeholder, "拖起页签：条上出现占位空槽", std::string("drag=") + (placeholder ? "1" : "0"));
    check(placeholder && gapX < shiftedX, "空槽落在落点处、其余页签回流",
          std::string("gap=") + std::to_string(gapX) + " next=" + std::to_string(shiftedX));
    release(toWin(bar->mapToGlobal(dropLocal)));
    check(docs->dockAt(0) == docC && !bar->hasDragState(), "松手后页序改变且空槽收起",
          std::string("first=") + (docs->dockAt(0) ? docs->dockAt(0)->id() : "-"));

    // 内部劈分：把当前页拖到工作区自己的左边缘带 → 工作区内左右切开
    const Point edge = inner->mapToGlobal(Point(inner->dp(8), inner->height() / 2));
    press(toWin(tabGlobal(docs->indexOf(docC))));
    move(toWin(edge));
    release(toWin(edge));
    check(inner->areas().size() == 2, "工作区内部可以左右劈分",
          std::string("areas=") + std::to_string(inner->areas().size()));
    check(manager->container()->areas().size() == 2, "劈分只发生在工作区内部，外层树没变",
          std::string("outer=") + std::to_string(manager->container()->areas().size()));

    // 反方向隔离：外层工具面板拖到工作区里也不会停进去
    DockArea* propsArea = props->area();
    DockTitleBar* propsBar = propsArea->titleBar();
    const Rect pt = propsBar->tabRect(0);
    const Point inWorkspace = inner->mapToGlobal(Point(inner->width() / 2, inner->height() / 2));
    press(toWin(propsBar->mapToGlobal(Point(pt.x + pt.w / 2, pt.y + pt.h / 2))));
    move(toWin(inWorkspace));
    release(toWin(inWorkspace));
    check(workspace->dockWidget("props") == nullptr && workspace->dockWidgets().size() == 3,
          "外层工具面板拖不进工作区（隔离）",
          std::string("inner=") + std::to_string(workspace->dockWidgets().size()));

    // 工作区限制：标题带不出现任何按钮（关闭入口在页签上），不能浮动/自动隐藏/拖出
    const int areaCountBefore = static_cast<int>(inner->areas().size());
    docs->setCurrentIndex(docs->indexOf(docA));
    docs->setCloseButtonVisible(true);
    check(bar->buttonRect(DockTitleButton::Close).isEmpty() &&
              bar->buttonRect(DockTitleButton::Float).isEmpty() &&
              bar->buttonRect(DockTitleButton::AutoHide).isEmpty(),
          "工作区标题栏不显示任何按钮", "");
    check(!workspace->canFloatArea(docs) && !workspace->canAutoHideArea(docs),
          "工作区区域不可浮出/自动隐藏", "");
    workspace->floatDockArea(docs);
    docA->setFloating(true);
    docA->setAutoHidden(true);
    check(!workspace->isDockAreaFloating(docs) && !docA->isFloating() && !workspace->isAutoHidden(docA) &&
              static_cast<int>(inner->areas().size()) == areaCountBefore,
          "工作区文档不能被浮出或收边", "");
    docs->setCloseButtonVisible(std::nullopt);

    // 关闭键在页签右侧：点击只关闭该页签，工作区仍在
    const int closeIdx = docs->indexOf(docB);
    const int countBeforeClose = docs->count();
    const Rect tabB = bar->tabRect(closeIdx);
    const int closeSize = bar->dp(16);
    const int closeMargin = bar->dp(5);
    const Point closePoint = bar->mapToGlobal(Point(tabB.right() - closeMargin - closeSize / 2, tabB.y + tabB.h / 2));
    press(toWin(closePoint));
    release(toWin(closePoint));
    check(docB->isClosed() && docs->count() == countBeforeClose - 1,
          "工作区页签关闭键只关闭该页签", std::string("count=") + std::to_string(docs->count()));

    // 钉住之后改能力位不能被 applyCentralState 抹回去
    central->setClosable(false);
    manager->setCentralDockWidget(central);
    check(!central->closable(), "钉住后改过的能力位不会被 re-apply 抹回", "");

    // 关掉工作区里的每一篇：工作区本身留着（空着）
    for (DockWidget* doc : {docA, docB, docC}) workspace->removeDockWidget(doc);
    check(inner->areas().empty(), "关掉所有文档后工作区留空",
          std::string("areas=") + std::to_string(inner->areas().size()));
    check(manager->centralWidget() == workspace && manager->dockWidget(DockManager::CentralDockId) != nullptr,
          "空工作区仍然钉在中央", "");

    // 透视/快照要连带工作区内部那棵树
    for (DockWidget* doc : {docA, docB, docC}) workspace->restoreDockWidget(doc);
    check(inner->areas().size() == 1 && inner->areas().front()->count() == 3, "文档重新打开回到一块区域",
          std::string("areas=") + std::to_string(inner->areas().size()));
    manager->addPerspective("文档布局");
    auto* docD = makeDock(workspace, "doc4", "新文档");
    workspace->addDockWidget(DockSide::Bottom, docD);
    check(inner->areas().size() == 2, "改内部布局：多切一刀",
          std::string("areas=") + std::to_string(inner->areas().size()));
    check(manager->restorePerspective("文档布局") && inner->areas().size() == 1,
          "透视恢复工作区内部那棵树",
          std::string("areas=") + std::to_string(inner->areas().size()));

    const std::string snap = manager->saveState();
    check(snap.find("\"workspace\"") != std::string::npos, "快照里带上工作区内层树", "");
    check(manager->restoreState(snap) && manager->workspaceManager() == workspace &&
              inner->areas().size() == 1 && docA->area() && docA->area()->count() == 3,
          "整份快照往返后工作区树不变",
          std::string("areas=") + std::to_string(inner->areas().size()));
    win.close();
}

// ---------------------------------------------------------------- 19. 页签翻页动画

void testScrollPaginationAnimation() {
    std::printf("\n[19] 页签溢出翻页动画\n");
    Window win;
    win.resize(360, 420);
    auto* mgr = new DockManager(&win);
    mgr->setGeometry(Rect(0, 0, 360, 420));
    for (int i = 0; i < 7; ++i) {
        std::string id = "p" + std::to_string(i);
        std::string title = "页签标题 " + std::to_string(i + 1);
        auto* d = makeDock(mgr, id.c_str(), title.c_str());
        mgr->addDockWidget(DockSide::Center, d);
    }
    auto areas = mgr->container()->areas();
    DockTitleBar* tb = areas.empty() ? nullptr : areas[0]->titleBar();
    check(tb != nullptr && tb->scrollNeeded(), "窄区域页签溢出出翻页键", "");
    if (tb) {
        tb->ensureTabVisible(0);
        check(!tb->scrollAnimating(), "初始静止", "");
        tb->scrollBy(1);
        check(tb->scrollAnimating(), "点击右翻页后进入滑动动画", "");
        anim::finishAll();
        check(!tb->scrollAnimating(), "动画结束后落位静止", "");
        const int atCenter = tb->tabAt(Point(tb->tabStripRect().x + tb->dp(60), tb->height() / 2));
        check(atCenter >= 0, "翻页后页签仍可正常命中", std::to_string(atCenter));
    }
    win.close();
}

}  // namespace

int main() {
    setvbuf(stdout, nullptr, _IONBF, 0);
    testBasic();
    testSplit();
    testDropTarget();
    testSaveRestore();
    testJsonSnapshot();
    testCentralWidget();
    testFloating();
    testAutoHide();
    testAutoHideFlyoutEntrance();
    testDialog();
    testToast();
    testShortcutsAndFiles();
    testCrossWindowDrag();
    testFloatingTabDrag();
    testFloatSplitTabs();
    testNestedFloatRoundTrip();
    testGroupLifecycleAndSnapshots();
    testFloatingCloseCallbacks();
    testWorkspace();
    testScrollPaginationAnimation();
    std::printf("\nfails=%d\n", g_fails);
    return g_fails == 0 ? 0 : 1;
}
