// NakedUI - Splitter 单测：均分 / 拖分隔条 / 最小尺寸约束 / 换向 / 窗口缩放比例保持 / 握把底色开关
// 期望输出末行 fails=0。
#include "nakedui/graphics/display_list.h"
#include "nakedui/graphics/font.h"
#include "nakedui/theme/theme.h"
#include "nakedui/widgets/panel.h"
#include "nakedui/widgets/splitter.h"
#include "raster/display_list_canvas.h"

#include <cstdio>
#include <string>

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
    std::printf("%s %-46s %s\n", ok ? "PASS" : "FAIL", tag.c_str(), detail.c_str());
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

Panel* makePane(Splitter* sp, int minW, int minH) {
    auto* p = new Panel(sp);
    p->setMinimumSize(Size(minW, minH));
    sp->addWidget(p);
    return p;
}

void mouse(Splitter& sp, MouseAction a, int x, int y) {
    MouseEvent e(a, Point(x, y), Point(0, 0), MouseButton::Left, 0, 0, NoModifier);
    switch (a) {
    case MouseAction::MousePress:
        sp.mousePressEvent(e);
        break;
    case MouseAction::MouseMove:
        sp.mouseMoveEvent(e);
        break;
    case MouseAction::MouseRelease:
        sp.mouseReleaseEvent(e);
        break;
    default:
        break;
    }
}

// ---- 1. 默认均分 ----
void testEqualSplit() {
    std::printf("\n[1] 默认均分\n");
    Splitter sp;
    expectInt("默认横向", sp.orientation() == Splitter::Orientation::Horizontal ? 1 : 0, 1);
    expectInt("默认分隔条 6dp", sp.handleWidth(), 6);

    Panel* a = makePane(&sp, 40, 0);
    Panel* b = makePane(&sp, 40, 0);
    sp.setGeometry(Rect(0, 0, 300, 200));

    expectInt("两格宽度和 = 300-6", a->width() + b->width(), 294);
    expectInt("两格各占一半", a->width(), 147);
    expectInt("分隔条在中间", sp.handleRect(0).x, 147);
    expectRect("分隔条尺寸", sp.handleRect(0), Rect(147, 0, 6, 200));
    expectInt("命中分隔条", sp.handleAt(Point(150, 100)), 0);
    expectInt("内容区不命中", sp.handleAt(Point(40, 100)), -1);

    // 加第三格：按新数量重新均分
    Panel* c = makePane(&sp, 0, 0);
    expectInt("变成三格", sp.count(), 3);
    expectInt("三格宽度和 = 300-12", a->width() + b->width() + c->width(), 288);
    expectInt("三格大致均分", a->width(), 96);
}

// ---- 2. 拖分隔条 ----
void testDrag() {
    std::printf("\n[2] 拖分隔条\n");
    Splitter sp;
    Panel* a = makePane(&sp, 20, 0);
    Panel* b = makePane(&sp, 20, 0);
    sp.setGeometry(Rect(0, 0, 300, 200));

    int moved = -1;
    sp.splitterMoved.connect([&](int i) { moved = i; });

    mouse(sp, MouseAction::MousePress, 150, 100);
    mouse(sp, MouseAction::MouseMove, 180, 100);
    expectInt("拖动后左格变宽", a->width(), 177);
    expectInt("右格等量变窄", b->width(), 117);
    expectInt("总长守恒", a->width() + b->width(), 294);
    expectInt("拖动中先不发信号", moved, -1);

    mouse(sp, MouseAction::MouseRelease, 180, 100);
    expectInt("松手发 splitterMoved", moved, 0);

    // 反方向拉回去
    mouse(sp, MouseAction::MousePress, a->width() + 3, 100);
    mouse(sp, MouseAction::MouseMove, 100, 100);
    expectInt("往回拖", a->width(), 97);
    expectInt("右格还原", b->width(), 197);
    mouse(sp, MouseAction::MouseRelease, 100, 100);

    // 点在内容区不该开始拖动
    mouse(sp, MouseAction::MousePress, 30, 100);
    mouse(sp, MouseAction::MouseMove, 200, 100);
    expectInt("内容区拖动无效", a->width(), 97);
}

// ---- 3. 最小尺寸约束 ----
void testMinimums() {
    std::printf("\n[3] 最小尺寸\n");
    Splitter sp;
    Panel* a = makePane(&sp, 120, 0);
    Panel* b = makePane(&sp, 120, 0);
    sp.setGeometry(Rect(0, 0, 300, 200));  // 可用 294，两格最小 120+120=240

    mouse(sp, MouseAction::MousePress, 150, 100);
    mouse(sp, MouseAction::MouseMove, 290, 100);  // 往死里拉
    expectInt("被右格最小宽挡住", a->width(), 294 - 120);
    expectInt("右格不小于最小宽", b->width(), 120);
    mouse(sp, MouseAction::MouseRelease, 290, 100);

    mouse(sp, MouseAction::MousePress, a->width() + 3, 100);
    mouse(sp, MouseAction::MouseMove, 0, 100);
    expectInt("反过来被左格最小宽挡住", a->width(), 120);
}

// ---- 4. 竖向 ----
void testVertical() {
    std::printf("\n[4] 竖向\n");
    Splitter sp(Splitter::Orientation::Vertical);
    Panel* a = makePane(&sp, 0, 30);
    Panel* b = makePane(&sp, 0, 30);
    sp.setGeometry(Rect(0, 0, 200, 206));

    expectInt("上下均分", a->height(), 100);
    expectInt("分隔条横向铺满", sp.handleRect(0).w, 200);
    expectInt("分隔条在 y=100", sp.handleRect(0).y, 100);

    mouse(sp, MouseAction::MousePress, 100, 103);
    mouse(sp, MouseAction::MouseMove, 100, 133);
    expectInt("竖向拖动", a->height(), 130);
    expectInt("下格跟随", b->height(), 70);
    mouse(sp, MouseAction::MouseRelease, 100, 133);
}

// ---- 5. 窗口缩放保持比例 ----
void testResize() {
    std::printf("\n[5] 窗口缩放\n");
    Splitter sp;
    Panel* a = makePane(&sp, 20, 0);
    Panel* b = makePane(&sp, 20, 0);
    sp.setGeometry(Rect(0, 0, 300, 200));
    sp.setSizes({200, 94});
    expectInt("setSizes 生效左格", a->width(), 200);
    expectInt("setSizes 生效右格", b->width(), 94);

    sp.setGeometry(Rect(0, 0, 600, 200));  // 可用 594
    expectInt("放大后按比例（左）", a->width(), 404);   // 594×200/294≈404
    expectInt("放大后按比例（右）", b->width(), 190);
    expectInt("缩放后总长仍守恒", a->width() + b->width(), 594);

    sp.setGeometry(Rect(0, 0, 300, 200));
    expectInt("缩小回原尺寸", a->width(), 200);
    expectInt("缩小回原尺寸（右）", b->width(), 94);
}

// ---- 6. 握把底色开关（setHandleBackgroundVisible）----
// 关掉底色只该少一块 fillRect：三颗握把点还在，位置的 Rect 一点不变
void testHandleBackground() {
    std::printf("\n[6] 握把底色开关\n");
    Splitter sp;
    makePane(&sp, 20, 0);
    makePane(&sp, 20, 0);
    sp.setGeometry(Rect(0, 0, 300, 200));

    const Rect hr = sp.handleRect(0);
    expectInt("默认显示底色", sp.handleBackgroundVisible() ? 1 : 0, 1);

    // 把一次 paint 拆成：握把矩形的 fillRect 数 / 握把内的圆点数
    auto countOnHandle = [&](int& fills, int& dots) {
        DisplayList list;
        DisplayListCanvas c(list, Rect(0, 0, 300, 200), 1.f);
        sp.paint(c);
        fills = 0;
        dots = 0;
        for (const DrawCmd& cmd : list.cmds) {
            // 底色可能按左右两侧面板底色各铺一半，所以按覆盖面积统计总填充面积。
            if (cmd.type == CmdType::FillRect && hr.contains(cmd.rect)) fills += cmd.rect.w * cmd.rect.h;
            // 握把点画在握把矩形里面（半径 3dp，不会溢出）
            if (cmd.type == CmdType::FillRoundRect && hr.contains(Point(cmd.rect.x + cmd.rect.w / 2,
                                                                       cmd.rect.y + cmd.rect.h / 2))) {
                ++dots;
            }
        }
    };

    int fills = 0;
    int dots = 0;
    const int handleArea = hr.w * hr.h;
    countOnHandle(fills, dots);
    expectInt("默认画一块底色", fills, handleArea);
    expectInt("三颗握把点", dots, 3);

    sp.setHandleBackgroundVisible(false);
    expectInt("关掉后状态为 false", sp.handleBackgroundVisible() ? 1 : 0, 0);
    countOnHandle(fills, dots);
    expectInt("关掉后不再画底色", fills, 0);
    expectInt("握把点仍画三颗", dots, 3);
    expectRect("握把位置不受影响", sp.handleRect(0), hr);

    sp.setHandleBackgroundVisible(true);
    countOnHandle(fills, dots);
    expectInt("再打开恢复底色", fills, handleArea);
}

void testGripCapsule() {
    std::printf("\n[7] 自定义握把胶囊\n");
    Splitter sp;
    makePane(&sp, 20, 0);
    makePane(&sp, 20, 0);
    sp.setGeometry(Rect(0, 0, 300, 200));
    SplitterStyle style = sp.style();
    style.gripIdle = Color::rgb(21, 34, 55);
    style.gripCapFill = Color::rgb(233, 244, 255);
    style.gripCapBorder = Color::rgb(65, 83, 105);
    style.gripCapPadX = 1;
    style.gripCapPadY = 3;
    sp.setStyle(style);

    DisplayList list;
    DisplayListCanvas canvas(list, sp.rect(), 1.f);
    sp.paint(canvas);
    int dots = 0, fills = 0, borders = 0;
    for (const DrawCmd& cmd : list.cmds) {
        if (cmd.type != CmdType::FillRoundRect) continue;
        if (cmd.color == style.gripIdle) ++dots;
        if (cmd.color == style.gripCapFill) ++fills;
        if (cmd.color == style.gripCapBorder) ++borders;
    }
    expectInt("开启胶囊后保留三个点", dots, 3);
    expectInt("显式胶囊底色只画一次", fills, 1);
    expectInt("显式胶囊边框只画一次", borders, 1);
}

}  // namespace

int main() {
    setFontEngine(&g_stubFont);
    std::printf("NakedUI Splitter test\n");
    testEqualSplit();
    testDrag();
    testMinimums();
    testVertical();
    testResize();
    testHandleBackground();
    testGripCapsule();
    std::printf("\nfails=%d\n", g_fails);
    return g_fails == 0 ? 0 : 1;
}
