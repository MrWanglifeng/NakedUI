// 清单底板验收：ContentPanel
//
// 口径（与 docs/HANDOFF.md §4.8 对齐）：
//   * 树/列表/表格的圆角底板：一块底 + 一圈描边 + 同一圆角裁子控件；
//   * 内容边距写进 layout()->margins()，contentPadding(0) 是"铺满"；
//   * 底板色/圆角/留白都能显式覆盖，主题变化不会冲掉显式覆盖。
#include "platform/win32/win32_font_catalog.h"
#include "nakedui/core/application.h"
#include "nakedui/graphics/font.h"
#include "nakedui/core/layout.h"
#include "nakedui/widgets/button.h"
#include "nakedui/widgets/contentpanel.h"
#include "raster/display_list_canvas.h"
#include "text/ttf_font_engine.h"

#include <cstdio>
#include <string>

using namespace nui;

namespace {

int g_pass = 0;
int g_fail = 0;

void check(bool ok, const std::string& name) {
    if (ok) {
        ++g_pass;
        std::printf("  [PASS] %s\n", name.c_str());
    } else {
        ++g_fail;
        std::printf("  [FAIL] %s\n", name.c_str());
    }
}

void checkInt(const std::string& name, int got, int want) {
    check(got == want, name + " = " + std::to_string(got) + "（期望 " + std::to_string(want) + "）");
}

int paintCommands(ContentPanel& p) {
    DisplayList list;
    DisplayListCanvas canvas(list, Rect(0, 0, p.width(), p.height()), 1.f);
    p.paint(canvas);
    return list.size();
}

// ---------------------------------------------------------------- 1. 默认样式

void testResolve() {
    std::printf("\n[1] 默认样式解析\n");
    const Theme& t = Application::instance().theme();
    ContentPanel p;
    check(p.style().background == t.surface, "底板 = theme.surface");
    check(p.style().border == t.border, "描边 = theme.border");
    checkInt("留白默认 4", p.contentPadding(), 4);
    checkInt("圆角 = theme.radius", p.style().radius, t.radius);
    checkInt("contentRadius = dp(radius)", p.contentRadius(), p.dp(t.radius));
    checkInt("裁剪半径跟随圆角", p.clipRadius(), p.contentRadius());
    check(p.contentLayout() == p.layout(), "contentLayout() 就是 layout()");
    check(!p.hasExplicitStyle(), "默认没有显式样式");
}

// ---------------------------------------------------------------- 2. 内容区几何

void testContentGeometry() {
    std::printf("\n[2] 内容区几何\n");
    ContentPanel p;
    p.setGeometry(Rect(0, 0, 240, 160));
    auto* b = new Button("内容");
    p.addContentWidget(b);
    p.setGeometry(Rect(0, 0, 240, 160));

    const int pad = p.dp(4);
    checkInt("子控件左边距 = padding", b->x(), pad);
    checkInt("子控件上边距 = padding", b->y(), pad);
    checkInt("子控件右边距 = padding", p.width() - (b->x() + b->width()), pad);
    checkInt("子控件下边距 = padding", p.height() - (b->y() + b->height()), pad);

    // 铺满：子控件贴边，圆角裁剪仍然在（否则直角会露到圆角外）
    p.setContentPadding(0);
    checkInt("铺满：子控件贴左", b->x(), 0);
    checkInt("铺满：子控件贴顶", b->y(), 0);
    checkInt("铺满后裁剪半径不变", p.clipRadius(), p.contentRadius());

    p.setContentPadding(-1);
    checkInt("回 -1 = 跟随样式", p.contentPadding(), 4);
    checkInt("跟随样式后子控件回到留白位", b->x(), p.dp(4));

    p.setContentRadius(0);
    checkInt("圆角 0 → 不裁剪", p.clipRadius(), 0);
    p.setContentRadius(-1);
    check(p.clipRadius() > 0, "圆角回跟随样式");
}

// ---------------------------------------------------------------- 3. 尺寸提示

void testMetrics() {
    std::printf("\n[3] 尺寸提示\n");
    ContentPanel empty;
    check(empty.sizeHint().w >= empty.dp(120), "空底板有最小宽度");
    check(empty.sizeHint().h >= empty.dp(28), "空底板有最小高度");

    ContentPanel p;
    auto* b = new Button("一段比较长的内容");
    p.addContentWidget(b);
    const int pad = p.dp(4);
    check(p.sizeHint().h >= b->sizeHint().h + pad * 2, "高度 = 内容 + 上下留白");
    check(p.sizeHint().w >= b->sizeHint().w + pad * 2, "宽度 = 内容 + 左右留白");
    check(p.minimumSizeHint().w <= p.sizeHint().w, "最小宽度不超过期望宽度");
    p.setContentPadding(0);
    check(p.sizeHint().h == b->sizeHint().h, "留白 0 时高度正好等于内容");
}

// ---------------------------------------------------------------- 4. 样式覆盖

void testStyle() {
    std::printf("\n[4] 样式覆盖\n");
    ContentPanel p;
    ContentPanelStyle s = p.style();
    s.background = Color::fromHex(0x123456);
    s.border = Color::fromHex(0x654321);
    s.radius = 3;
    s.padding = 8;
    p.setStyle(s);
    check(p.hasExplicitStyle(), "setStyle 后标记显式样式");
    check(p.style().background == Color::fromHex(0x123456), "底板色被覆盖");
    checkInt("留白跟随样式 = 8", p.contentPadding(), 8);
    checkInt("圆角跟随样式 = dp(3)", p.contentRadius(), p.dp(3));

    auto* b = new Button("内容");
    p.addContentWidget(b);
    p.setGeometry(Rect(0, 0, 200, 120));
    checkInt("子控件留白变成 8", b->x(), p.dp(8));

    // 主题变化不能冲掉显式样式
    p.notifyStyleChanged();
    check(p.style().background == Color::fromHex(0x123456), "主题变化后显式底板还在");
    checkInt("主题变化后留白仍是 8", p.contentPadding(), 8);

    p.clearStyle();
    check(!p.hasExplicitStyle(), "clearStyle 清掉显式样式");
    check(p.style().background == Application::instance().theme().surface, "回到主题底板");
    checkInt("回到主题留白 4", p.contentPadding(), 4);
}

// ---------------------------------------------------------------- 5. 绘制冒烟

void testPaint() {
    std::printf("\n[5] 绘制冒烟\n");
    ContentPanel p;
    p.setGeometry(Rect(0, 0, 200, 120));
    check(paintCommands(p) >= 2, "有底有边");

    p.setContentPadding(0);
    check(paintCommands(p) >= 2, "铺满可绘制");

    ContentPanelStyle s = p.style();
    s.border = Color(0, 0, 0, 0);
    p.setStyle(s);
    check(paintCommands(p) == 1, "透明描边只剩底板一条");

    // 自定义底板接管（外观回调必须是无捕获 lambda）
    static bool shaped = false;
    shaped = false;
    s.shape = makeVisualPaint([](Canvas& c, const Rect& r, const VisualState&) {
        shaped = true;
        c.fillRect(r, Color::fromHex(0x202830));
    });
    p.setStyle(s);
    paintCommands(p);
    check(shaped, "shape 接管底板");

    p.setEnabled(false);
    check(paintCommands(p) > 0, "禁用态可绘制");
}

} // namespace

int main() {
    setvbuf(stdout, nullptr, _IONBF, 0);
    TtfFontEngine engine(&win32::resolveFontFiles);
    setFontEngine(&engine);

    testResolve();
    testContentGeometry();
    testMetrics();
    testStyle();
    testPaint();

    std::printf("\npass=%d fail=%d\n", g_pass, g_fail);
    return g_fail == 0 ? 0 : 1;
}
