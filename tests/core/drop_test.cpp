// NakedUI - 拖放语义验收
//
// 平台层（IDropTarget）里能出错的地方大多是"值不对但不会崩"：
// 光标画成禁止符、松手没反应、高亮停在上一个控件、松开把用户源文件删掉。
// 这里把 Window 这一层的语义逐条钉住 —— 从 OLE 回调到控件的裸坐标和 effect
// 全靠这一层翻译，翻错了 UI 上看到的就是"拖放不工作"。
#include "nakedui/core/event.h"
#include "nakedui/core/widget.h"
#include "nakedui/core/window.h"

#include <cstdio>
#include <string>
#include <vector>

using namespace nui;

namespace {

int g_fails = 0;

void check(bool ok, const char* what, const std::string& detail = {}) {
    std::printf("%s %s%s%s\n", ok ? "PASS" : "FAIL", what, detail.empty() ? "" : "  ", detail.c_str());
    if (!ok) ++g_fails;
}

std::string num(int v) { return std::to_string(v); }

// 记录收到的每一个阶段，并按需拒绝 / 索取 Move。
class DropProbe : public Widget {
public:
    int enter = 0, over = 0, leave = 0, drop = 0;
    unsigned enterAllowed = 0;
    int enterModifiers = 0;
    Point enterPos{};
    Point overPos{};
    bool accept = true;
    bool wantMove = false;

    bool dragEnterEvent(DropEvent& e) override {
        ++enter;
        enterAllowed = e.allowedEffects();
        enterModifiers = e.modifiers();
        enterPos = e.pos();
        if (!accept) return false;
        if (wantMove) e.setDropEffect(DropEffectMove);
        return true;
    }
    bool dragOverEvent(DropEvent& e) override {
        ++over;
        overPos = e.pos();
        if (!accept) return false;
        if (wantMove) e.setDropEffect(DropEffectMove);
        return true;
    }
    void dragLeaveEvent(DropEvent&) override { ++leave; }
    bool dropEvent(DropEvent&) override {
        ++drop;
        return accept;
    }
};

const std::vector<std::string> kFiles{"C:\\a\\1.7z", "C:\\a\\2.zip"};

void testEnterOverLeave() {
    std::printf("\n[1] Enter / Over / Leave 基线\n");
    Window win("drop-test");
    win.resize(400, 300);
    auto* left = new DropProbe;
    left->setGeometry(Rect(0, 0, 200, 300));
    win.addChild(left);
    auto* right = new DropProbe;
    right->setGeometry(Rect(200, 0, 200, 300));
    win.addChild(right);

    const unsigned eff = win.dragEnter(kFiles, Point(50, 40), ShiftModifier, DropEffectCopy);
    check(eff == DropEffectCopy, "Enter 命中控件返回 Copy", num(eff));
    check(left->enter == 1, "左侧收到一次 Enter", num(left->enter));
    check(left->enterAllowed == DropEffectCopy, "allowedEffects 透传", num(left->enterAllowed));
    check(left->enterModifiers == ShiftModifier, "修饰键透传", num(left->enterModifiers));
    check(left->enterPos.x == 50 && left->enterPos.y == 40, "坐标换成控件局部",
          num(left->enterPos.x) + "," + num(left->enterPos.y));

    const unsigned overEff = win.dragOver(kFiles, Point(60, 70), 0, DropEffectCopy);
    check(overEff == DropEffectCopy, "Over 返回 Copy", num(overEff));
    check(left->over == 1, "左侧收到一次 Over", num(left->over));
    check(left->overPos.x == 60 && left->overPos.y == 70, "Over 坐标同口径",
          num(left->overPos.x) + "," + num(left->overPos.y));

    // 滑到右边的控件：旧目标必须收到 Leave，新目标重走 Enter。
    win.dragOver(kFiles, Point(250, 70), 0, DropEffectCopy);
    check(left->leave == 1, "换目标时旧目标收到 Leave", num(left->leave));
    check(right->enter == 1, "新目标收到 Enter", num(right->enter));
    check(right->enterPos.x == 50, "新目标收到的是自己的局部坐标", num(right->enterPos.x));

    win.dragLeave();
    check(right->leave == 1, "dragLeave 通知当前目标", num(right->leave));
    win.dragLeave();
    check(right->leave == 1, "连续 Leave 幂等（平台可能发两次）", num(right->leave));
}

void testEffectNegotiation() {
    std::printf("\n[2] 效果协商\n");
    Window win("drop-effect");
    win.resize(400, 300);
    auto* probe = new DropProbe;
    probe->setGeometry(Rect(0, 0, 400, 300));
    probe->wantMove = true;
    win.addChild(probe);

    // 源方只给 Copy，目标要 Move：必须收敛到 Copy（否则源方会删文件）
    const unsigned onlyCopy = win.dragEnter(kFiles, Point(10, 10), 0, DropEffectCopy);
    check(onlyCopy == DropEffectCopy, "只给 Copy 时收敛到 Copy", num(onlyCopy));

    win.dragLeave();
    // 源方给 Copy|Move，目标要 Move：这次该拿到 Move
    const unsigned both = win.dragEnter(kFiles, Point(10, 10), 0, DropEffectCopy | DropEffectMove);
    check(both == DropEffectMove, "允许时能拿到 Move", num(both));

    win.dragLeave();
    // 目标不要 Move 时默认 Copy
    probe->wantMove = false;
    const unsigned plain = win.dragEnter(kFiles, Point(10, 10), 0, DropEffectCopy | DropEffectMove);
    check(plain == DropEffectCopy, "目标不表态时默认 Copy", num(plain));

    win.dragLeave();
    // 目标拒绝：返回 None，且不留下悬停目标
    probe->accept = false;
    const unsigned rejected = win.dragEnter(kFiles, Point(10, 10), 0, DropEffectCopy);
    check(rejected == DropEffectNone, "目标拒绝返回 None", num(rejected));
    check(win.dragOver(kFiles, Point(10, 10), 0, DropEffectCopy) == DropEffectNone,
          "拒绝后 Over 也是 None");
    probe->accept = true;
}

void testDrop() {
    std::printf("\n[3] Drop 落点\n");
    Window win("drop-drop");
    win.resize(400, 300);
    auto* probe = new DropProbe;
    probe->setGeometry(Rect(0, 0, 400, 300));
    win.addChild(probe);

    check(!win.dropFiles({}, Point(10, 10)), "空列表不派发");
    check(probe->drop == 0, "空列表没有任何控件收到 Drop", num(probe->drop));

    check(win.dropFiles(kFiles, Point(10, 10)), "未走 Enter 直接 Drop 也能命中控件");
    check(probe->drop == 1, "控件收到 Drop", num(probe->drop));

    // 放下之后这一轮就结束了：平台随后补发的 Leave 不能再打到刚放下的控件
    win.dragLeave();
    check(probe->leave == 0, "Drop 后的 Leave 不再派发", num(probe->leave));
}

void testModalBlocks() {
    std::printf("\n[4] 模态期间不接拖放\n");
    Window win("drop-modal");
    win.resize(400, 300);
    auto* probe = new DropProbe;
    probe->setGeometry(Rect(0, 0, 400, 300));
    win.addChild(probe);

    auto* dialog = new DropProbe;
    dialog->setGeometry(Rect(50, 50, 200, 100));
    win.addOverlay(dialog, Window::OverlayPolicy::Modal);

    check(win.hasModalOverlay(), "模态浮层已生效");
    check(win.dragEnter(kFiles, Point(10, 10), 0, DropEffectCopy) == DropEffectNone,
          "模态期间 Enter 被拒");
    check(probe->enter == 0, "主树控件收不到 Enter", num(probe->enter));
    check(!win.dropFiles(kFiles, Point(10, 10)), "模态期间 Drop 被拒");
    check(probe->drop == 0, "主树控件收不到 Drop", num(probe->drop));
}

void testDragOut() {
    std::printf("\n[6] 拖出前置条件\n");
    Window win("drop-out");
    win.resize(200, 150);
    unsigned eff = 123;
    // 真正的拖出要用户按住鼠标拖到目标窗口，无法自动化。这里只钉住"参数不对就别
    // 进 DoDragDrop"：一旦进去就是阻塞 + 抢鼠标，空列表进去等于把界面锁死。
    check(!win.startFileDrag({}, DropEffectCopy, &eff), "空列表不发起拖出");
    check(eff == 0, "失败时 effect 归零", num(eff));
}

void testNestedTarget() {    std::printf("\n[5] 嵌套控件坐标\n");
    Window win("drop-nested");
    win.resize(400, 300);
    auto* outer = new DropProbe;
    outer->setGeometry(Rect(20, 30, 300, 200));
    win.addChild(outer);
    auto* inner = new DropProbe;
    inner->setGeometry(Rect(40, 50, 100, 60));
    outer->addChild(inner);

    // 窗口坐标 (100,110) → outer 局部位移 (80,80) → inner 局部位移 (40,30)
    const unsigned eff = win.dragEnter(kFiles, Point(100, 110), 0, DropEffectCopy);
    check(eff == DropEffectCopy, "命中内层");
    check(inner->enter == 1, "内层收到 Enter", num(inner->enter));
    check(outer->enter == 0, "外层不抢先接", num(outer->enter));
    check(inner->enterPos.x == 40 && inner->enterPos.y == 30, "内层拿到相对自身的坐标",
          num(inner->enterPos.x) + "," + num(inner->enterPos.y));
    win.dragLeave();
}

}  // namespace

int main() {
    testEnterOverLeave();
    testEffectNegotiation();
    testDrop();
    testModalBlocks();
    testDragOut();
    testNestedTarget();

    std::printf("\n%s  %d failure(s)\n", g_fails == 0 ? "ALL PASS" : "FAILED", g_fails);
    return g_fails == 0 ? 0 : 1;
}
