// NakedUI - 交互表面尺寸口径专项测试
// 目标：验证多 DPI（1.0 / 1.25 / 1.5 / 1.75 / 2.0）下：
//   1) SurfaceGeometry 全逻辑 dp 契约：fillRadius 与边框同心、glowRadius 与底色同圆角；
//   2) 顶层焦点光晕（Window::paintFocusGlows）传给 Canvas 的 Shadow 命令与控件底色同矩形、同圆角；
//   3) 各控件的 FocusGlowSpec 与其 paint 的实际底色（hover/pressed/checked）矩形和圆角完全一致。
// 期望输出末行 fails=0。
#include "nakedui/anim/anim.h"
#include "nakedui/core/application.h"
#include "nakedui/core/visual.h"
#include "nakedui/core/window.h"
#include "nakedui/graphics/display_list.h"
#include "nakedui/graphics/font.h"
#include "nakedui/theme/theme.h"
#include "nakedui/widgets/expander.h"
#include "nakedui/widgets/ribbon.h"
#include "nakedui/widgets/segmented.h"
#include "nakedui/widgets/tabwidget.h"
#include "nakedui/widgets/toolbar.h"
#include "raster/display_list_canvas.h"

#include <cmath>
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

void check(bool ok, const char* tag, const std::string& detail) {
    if (!ok) ++g_fails;
    std::printf("%s %-56s %s\n", ok ? "PASS" : "FAIL", tag, detail.c_str());
}

int px(int logical, float scale) {
    const float v = static_cast<float>(logical) * scale;
    return static_cast<int>(v < 0 ? v - 0.5f : v + 0.5f);
}

std::string rectStr(const Rect& r) {
    char buf[96];
    std::snprintf(buf, sizeof buf, "(%d,%d,%d,%d)", r.x, r.y, r.w, r.h);
    return buf;
}

std::string fStr(float v) {
    char buf[64];
    std::snprintf(buf, sizeof buf, "%.2f", static_cast<double>(v));
    return buf;
}

MouseEvent evMove(const Point& p) {
    return MouseEvent(MouseAction::MouseMove, p, p, MouseButton::None, NoButton, 0, NoModifier);
}
MouseEvent evPress(const Point& p) {
    return MouseEvent(MouseAction::MousePress, p, p, MouseButton::Left, LeftButton, 0, NoModifier);
}
MouseEvent evRelease(const Point& p) {
    return MouseEvent(MouseAction::MouseRelease, p, p, MouseButton::Left, NoButton, 0, NoModifier);
}

// 在显示列表里找最后一颗与目标矩形重合的圆角填充命令。
const DrawCmd* findRoundFill(const DisplayList& list, const Rect& rect) {
    const DrawCmd* hit = nullptr;
    for (const DrawCmd& c : list.cmds) {
        if (c.type == CmdType::FillRoundRect && c.rect == rect) hit = &c;
    }
    return hit;
}

const DrawCmd* findShadow(const DisplayList& list, const Rect& rect) {
    const DrawCmd* hit = nullptr;
    for (const DrawCmd& c : list.cmds) {
        if (c.type == CmdType::Shadow && c.rect == rect) hit = &c;
    }
    return hit;
}

// 对比 FocusGlowSpec 与 paint 出来的底色填充：矩形必须相同、圆角命令值相同、均按逻辑 dp 换算一次。
void expectGlowMatchesFill(const char* tag, Widget& w, const Widget::FocusGlowSpec& spec, float scale,
                           bool paintWidget = true) {
    DisplayList list;
    DisplayListCanvas canvas(list, Rect(0, 0, std::max(1, w.width()), std::max(1, w.height())), scale);
    w.paint(canvas);
    const DrawCmd* fill = findRoundFill(list, spec.rect);
    const float wantRadius = static_cast<float>(px(spec.radius, scale));
    if (!fill) {
        check(false, tag, "未找到与光晕同矩形的 FillRoundRect " + rectStr(spec.rect));
        return;
    }
    const std::string detail = "rect=" + rectStr(spec.rect) + " glowR=" + std::to_string(spec.radius) +
                               " fillR=" + fStr(fill->radius) + " wantR=" + fStr(wantRadius);
    check(std::fabs(fill->radius - wantRadius) < 0.01f &&
              fill->color.a > 0,
          tag, detail);
    (void)paintWidget;
}

class GlowProbe : public Widget {
public:
    Rect glowRect;
    int glowRadius = 6;
    float glowStrength = 0.8f;

    bool focusGlow(FocusGlowSpec& out) const override {
        if (!isVisible() || !isEnabled()) return false;
        out.rect = glowRect;
        out.radius = glowRadius;
        out.color = theme().focusRing;
        out.strength = glowStrength;
        return true;
    }
};

class TestToolbar : public Toolbar {
public:
    using Toolbar::mouseMoveEvent;
    using Toolbar::mousePressEvent;
    using Toolbar::mouseReleaseEvent;
};

class TestTabs : public TabWidget {
public:
    using TabWidget::mouseMoveEvent;
    using TabWidget::mousePressEvent;
    using TabWidget::mouseReleaseEvent;
};

// 创建一个已设 DPI 的窗口（子控件按 Window 所有，析构自动释放）。
std::vector<float> g_scales = {1.0f, 1.25f, 1.5f, 1.75f, 2.0f};

// ---- 1. SurfaceGeometry 口径 ----
void testSurfaceGeometry() {
    std::printf("\n[1] SurfaceGeometry 全逻辑 dp 口径\n");
    for (float sc : g_scales) {
        for (int logical : {0, 1, 2, 3, 4, 6, 10, 14}) {
            const SurfaceGeometry g = makeSurfaceGeometry(Rect(0, 0, px(100, sc), px(40, sc)), logical, 0, false, sc);
            const int wantOuter = px(logical, sc);
            const int outerPx = g.outer.w;
            (void)wantOuter;
            const bool radiusLogical = (g.radius == logical && g.glowRadius == logical);
            const int fillPx = px(g.fillRadius, sc);
            const bool fillInside = g.borderWidth > 0 ? (outerPx - fillPx * 2 >= 0) : true;
            // 无边框：fillRadius 与 radius 相等；有边框：fillRadius 使内圆角与外圆角同心，
            // 即 px(fillRadius) + borderPx == px(radius)。
            const bool concentric =
                g.borderWidth == 0 ? (g.fillRadius == logical) : (px(g.fillRadius, sc) + g.borderWidth == px(logical, sc));
            const bool fillRectOk = g.fill.w > 0 && g.fill.h > 0;
            char tag[96];
            std::snprintf(tag, sizeof tag, "SurfaceGeometry scale=%.2f r=%d", static_cast<double>(sc), logical);
            check(radiusLogical && fillRectOk && fillInside && concentric, tag,
                  "radius=" + std::to_string(g.radius) + " fillR=" + std::to_string(g.fillRadius) +
                      " glowR=" + std::to_string(g.glowRadius) + " fill=" + rectStr(g.fill));
        }
    }

    // 有边框：fill 四边各内收 borderPx，fillRadius 换算后的物理圆角应贴近 outerPx - borderPx（误差 <=1px）。
    for (float sc : g_scales) {
        for (int logical : {2, 3, 4, 6, 10}) {
            for (int bw : {1, 2}) {
                const Rect bounds(0, 0, px(100, sc), px(40, sc));
                const SurfaceGeometry g = makeSurfaceGeometry(bounds, logical, bw, true, sc);
                const int bpx = std::max(1, static_cast<int>(static_cast<float>(bw) * sc));
                const int wantFillR = std::max(0, px(logical, sc) - bpx);
                const bool fillRectOk = g.fill == bounds.adjusted(bpx, bpx, bpx, bpx);
                const bool radiusOk = g.radius == logical && g.glowRadius == logical &&
                                      std::abs(px(g.fillRadius, sc) - wantFillR) <= 1;
                char tag[96];
                std::snprintf(tag, sizeof tag, "SurfaceGeometry border scale=%.2f r=%d bw=%d",
                              static_cast<double>(sc), logical, bw);
                check(fillRectOk && radiusOk, tag,
                      "fill=" + rectStr(g.fill) + " fillR=" + std::to_string(g.fillRadius) +
                          " px=" + std::to_string(px(g.fillRadius, sc)) + " wantPx=" + std::to_string(wantFillR));
            }
        }
    }
}

// ---- 2. Window 顶层光晕与底色同口径 ----
void testWindowFocusGlow() {
    std::printf("\n[2] Window 顶层光晕（Shadow）不二次 dp\n");
    for (float sc : g_scales) {
        Window win("surface_glow_probe");
        win.frameDpiChanged(sc);
        win.show();
        win.frameResize(Size(px(240, sc), px(120, sc)));
        auto* probe = new GlowProbe();
        win.addChild(probe);
        const Rect target(px(20, sc), px(16, sc), px(140, sc), px(40, sc));
        probe->glowRect = target;
        probe->glowRadius = 6;
        probe->setGeometry(Rect(0, 0, px(240, sc), px(120, sc)));
        DisplayList list;
        DisplayListCanvas canvas(list, Rect(0, 0, px(240, sc), px(120, sc)), sc);
        win.framePaint(canvas, Size(px(240, sc), px(120, sc)));
        const DrawCmd* shadow = findShadow(list, target);
        const float want = static_cast<float>(px(6, sc));
        char tag[96];
        std::snprintf(tag, sizeof tag, "Window glow scale=%.2f", static_cast<double>(sc));
        if (!shadow) {
            int shadows = 0;
            for (const DrawCmd& c : list.cmds) if (c.type == CmdType::Shadow) ++shadows;
            char extra[160];
            std::snprintf(extra, sizeof extra, "cmds=%zu shadows=%d children=%zu", list.cmds.size(), shadows,
                          win.children().size());
            check(false, tag, extra);
            continue;
        }
        check(std::fabs(shadow->radius - want) < 0.01f, tag,
              "shadowRect=" + rectStr(shadow->rect) + " shadowR=" + fStr(shadow->radius) + " wantR=" + fStr(want));
    }
}

// ---- 3. Toolbar hover / pressed / checked ----
void testToolbar() {
    std::printf("\n[3] Toolbar hover / pressed / checked 同口径\n");
    for (float sc : g_scales) {
        Window win("surface_toolbar_probe");
        win.frameDpiChanged(sc);
        auto* tb = new TestToolbar();
        win.addChild(tb);
        tb->addButton(1, "保存", IconId::Save);
        tb->addButton(2, "打开", IconId::Open);
        tb->setGeometry(Rect(0, 0, px(360, sc), px(44, sc)));
        const Rect ir = tb->itemRect(0);
        const Point center(ir.x + ir.w / 2, ir.y + ir.h / 2);

        // hover
        MouseEvent mv = evMove(center);
        tb->mouseMoveEvent(mv);
        anim::finishAll();
        Widget::FocusGlowSpec hoverSpec;
        const bool hoverOk = tb->focusGlow(hoverSpec);
        char tag[128];
        std::snprintf(tag, sizeof tag, "Toolbar hover scale=%.2f", static_cast<double>(sc));
        check(hoverOk, tag, hoverOk ? ("glowRect=" + rectStr(hoverSpec.rect) + " r=" + std::to_string(hoverSpec.radius)) : "无光晕");
        if (hoverOk) expectGlowMatchesFill(tag, *tb, hoverSpec, sc);

        // pressed：底色和光晕仍按 hover 的矩形/圆角
        MouseEvent pr = evPress(center);
        tb->mousePressEvent(pr);
        anim::finishAll();
        Widget::FocusGlowSpec pressSpec;
        const bool pressOk = tb->focusGlow(pressSpec);
        std::snprintf(tag, sizeof tag, "Toolbar pressed scale=%.2f", static_cast<double>(sc));
        check(pressOk && pressSpec.rect == hoverSpec.rect && pressSpec.radius == hoverSpec.radius, tag,
              pressOk ? ("pressedRect=" + rectStr(pressSpec.rect) + " r=" + std::to_string(pressSpec.radius)) : "无光晕");
        if (pressOk) expectGlowMatchesFill(tag, *tb, pressSpec, sc);
        MouseEvent up = evRelease(center);
        tb->mouseReleaseEvent(up);
        anim::finishAll();

        // checked：与 hover 底色同矩形、同圆角（仍然悬停）
        tb->setItemChecked(0, true);
        MouseEvent mv2 = evMove(center);
        tb->mouseMoveEvent(mv2);
        anim::finishAll();
        DisplayList list;
        DisplayListCanvas canvas(list, Rect(0, 0, tb->width(), tb->height()), sc);
        tb->paint(canvas);
        const DrawCmd* fill = findRoundFill(list, hoverSpec.rect);
        const float want = static_cast<float>(px(hoverSpec.radius, sc));
        std::snprintf(tag, sizeof tag, "Toolbar checked scale=%.2f", static_cast<double>(sc));
        check(fill && std::fabs(fill->radius - want) < 0.01f, tag,
              fill ? ("fillR=" + fStr(fill->radius) + " wantR=" + fStr(want)) : "未找到 checked 底色");
    }
}

// ---- 4. Ribbon 大按钮 hover ----
void testRibbonPage() {
    std::printf("\n[4] Ribbon 大按钮 hover 底色与光晕同口径\n");
    for (float sc : g_scales) {
        Window win("surface_ribbon_probe");
        win.frameDpiChanged(sc);
        auto* bar = new RibbonBar();
        win.addChild(bar);
        RibbonPage* page = bar->addPage("开始");
        const RibbonMetrics m = bar->metrics();
        const int W = px(900, sc);
        const int H = m.tabBarHeight + m.pageHeight;
        bar->setGeometry(Rect(0, 0, W, H));
        page->setGeometry(bar->pageRect());
        const int g = page->addGroup("文件");
        page->addLargeButton(g, 1, "新建", IconId::Plus);
        page->addLargeButton(g, 2, "保存", IconId::Save);
        const Rect ir = page->itemRect(0);
        const Point center(ir.x + ir.w / 2, ir.y + ir.h / 2);
        MouseEvent mv = evMove(center);
        page->mouseMoveEvent(mv);
        anim::finishAll();
        Widget::FocusGlowSpec spec;
        const bool ok = page->focusGlow(spec);
        char tag[128];
        std::snprintf(tag, sizeof tag, "RibbonPage Large hover scale=%.2f", static_cast<double>(sc));
        check(ok, tag, ok ? ("glowRect=" + rectStr(spec.rect) + " r=" + std::to_string(spec.radius) + " item=" + rectStr(ir))
                          : "无光晕");
        if (ok) expectGlowMatchesFill(tag, *page, spec, sc);
    }
}

// ---- 5. TabWidget hover 下划线（色条） ----
void testTabWidget() {
    std::printf("\n[5] TabWidget hover 色条与光晕同口径\n");
    for (float sc : g_scales) {
        Window win("surface_tab_probe");
        win.frameDpiChanged(sc);
        auto* tabs = new TestTabs();
        win.addChild(tabs);
        tabs->addTab("常规", new Widget());
        tabs->addTab("显示", new Widget());
        tabs->setGeometry(Rect(0, 0, px(360, sc), px(40, sc)));
        tabs->setCurrentIndex(0);
        const Rect tr = tabs->tabRect(1);
        const Point center(tr.x + tr.w / 2, tr.y + tr.h / 2);
        MouseEvent mv = evMove(center);
        tabs->mouseMoveEvent(mv);
        anim::finishAll();
        Widget::FocusGlowSpec spec;
        const bool ok = tabs->focusGlow(spec);
        char tag[128];
        std::snprintf(tag, sizeof tag, "TabWidget hover scale=%.2f", static_cast<double>(sc));
        check(ok, tag, ok ? ("glowRect=" + rectStr(spec.rect) + " r=" + std::to_string(spec.radius)) : "无光晕");
        if (ok) expectGlowMatchesFill(tag, *tabs, spec, sc);
    }
}

// ---- 6. Accordion 折叠按钮 hover ----
void testAccordion() {
    std::printf("\n[6] Accordion 折叠键 hover 与光晕同口径\n");
    for (float sc : g_scales) {
        Window win("surface_accordion_probe");
        win.frameDpiChanged(sc);
        auto* acc = new AccordionMenu();
        acc->setTitle("导航");
        win.addChild(acc);
        acc->addSection("文件");
        acc->setGeometry(Rect(0, 0, px(280, sc), px(520, sc)));
        // toggleRect() 是私有实现细节，测试按真实命中扫描标题栏右半区找到折叠键。
        Widget::FocusGlowSpec spec;
        bool ok = false;
        const int hy = px(18, sc);
        for (int x = acc->width() - 1; x >= acc->width() / 2 && !ok; --x) {
            MouseEvent mv = evMove(Point(x, hy));
            acc->mouseMoveEvent(mv);
            anim::finishAll();
            ok = acc->focusGlow(spec);
        }
        char tag[128];
        std::snprintf(tag, sizeof tag, "Accordion toggle hover scale=%.2f", static_cast<double>(sc));
        check(ok, tag, ok ? ("glowRect=" + rectStr(spec.rect) + " r=" + std::to_string(spec.radius)) : "无光晕");
        if (ok) expectGlowMatchesFill(tag, *acc, spec, sc);
    }
}

// ---- 7. SegmentedControl 悬停段 ----
void testSegmented() {
    std::printf("\n[7] Segmented 悬停段与光晕同口径\n");
    for (float sc : g_scales) {
        Window win("surface_segmented_probe");
        win.frameDpiChanged(sc);
        auto* seg = new SegmentedControl();
        win.addChild(seg);
        seg->addItem("左");
        seg->addItem("中");
        seg->setCurrentIndex(0);
        seg->setGeometry(Rect(0, 0, px(360, sc), px(44, sc)));
        const Rect sr = seg->segmentRect(1);
        const Point center(sr.x + sr.w / 2, sr.y + sr.h / 2);
        MouseEvent mv = evMove(center);
        seg->mouseMoveEvent(mv);
        anim::finishAll();
        Widget::FocusGlowSpec spec;
        const bool ok = seg->focusGlow(spec);
        char tag[128];
        std::snprintf(tag, sizeof tag, "Segmented hover scale=%.2f", static_cast<double>(sc));
        check(ok, tag, ok ? ("glowRect=" + rectStr(spec.rect) + " r=" + std::to_string(spec.radius)) : "无光晕");
        if (ok) expectGlowMatchesFill(tag, *seg, spec, sc);
    }
}

} // namespace

int main() {
    setFontEngine(&g_stubFont);
    Application::instance().init();
    Application::instance().setGlowEnabled(true);
    std::printf("NakedUI SurfaceGeometry test\n");
    testSurfaceGeometry();
    testWindowFocusGlow();
    testToolbar();
    testRibbonPage();
    testTabWidget();
    testAccordion();
    testSegmented();
    std::printf("\nfails=%d\n", g_fails);
    return g_fails == 0 ? 0 : 1;
}