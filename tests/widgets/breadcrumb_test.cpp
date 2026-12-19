// 面包屑验收：BreadcrumbBar
//
// 口径（与 docs/HANDOFF.md §4.8 对齐）：
//   * 绝对路径拆段，每段可点，发 pathActivated(累计路径)；根条目发空串；
//   * 双击任意处 / 点空白 = editRequested()（宿主切成可编辑地址栏）；
//   * 宽度不够时从左边折进「…」，菜单里能跳回被折掉的段。
#include "platform/win32/win32_font_catalog.h"
#include "nakedui/core/application.h"
#include "nakedui/graphics/font.h"
#include "nakedui/widgets/breadcrumb.h"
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

void clickAt(BreadcrumbBar& b, const Point& p) {
    MouseEvent down(MousePress, p, p, MouseButton::Left, LeftButton, 0, NoModifier);
    b.mousePressEvent(down);
    MouseEvent up(MouseRelease, p, p, MouseButton::Left, NoButton, 0, NoModifier);
    b.mouseReleaseEvent(up);
}

int paintCommands(BreadcrumbBar& b) {
    DisplayList list;
    DisplayListCanvas canvas(list, Rect(0, 0, b.width(), b.height()), 1.f);
    b.paint(canvas);
    return list.size();
}

// ---------------------------------------------------------------- 1. 拆段

void testSegments() {
    BreadcrumbBar network;
    network.setPath(R"(\\NAS\项目\图纸)");
    check(network.crumbPath(network.crumbCount()-1)=="//NAS/项目/图纸", "共享路径保留双斜杠");
    std::printf("\n[1] 路径拆段\n");
    BreadcrumbBar b;
    checkInt("初始只有根条目", b.crumbCount(), 1);
    check(b.crumbText(0) == "此电脑", "根条目文案");
    check(b.crumbPath(0).empty(), "根条目路径是空串");
    check(b.isRootCrumb(0), "根条目标记");

    b.setPath("C:/Users/Administrator/Documents");
    checkInt("五段（含根）", b.crumbCount(), 5);
    check(b.crumbText(1) == "C:", "盘符段");
    check(b.crumbPath(1) == "C:", "盘符累计路径");
    check(b.crumbText(2) == "Users", "第二段文字");
    check(b.crumbPath(2) == "C:/Users", "第二段累计路径");
    check(b.crumbPath(4) == "C:/Users/Administrator/Documents", "末段是完整路径");
    check(b.path() == "C:/Users/Administrator/Documents", "path() 原样保存");

    // 反斜杠与多余分隔符
    b.setPath("C:\\Users\\\\Administrator\\");
    checkInt("反斜杠归一后仍是四段", b.crumbCount(), 4);
    check(b.crumbPath(2) == "C:/Users", "反斜杠归一的累计路径");

    // POSIX 绝对路径保留前导斜杠
    b.setPath("/usr/local");
    checkInt("POSIX 三段（含根）", b.crumbCount(), 3);
    check(b.crumbPath(1) == "/usr", "POSIX 首段带前导斜杠");
    check(b.crumbPath(2) == "/usr/local", "POSIX 末段");

    // 空路径
    b.setPath("");
    checkInt("空路径只剩根条目", b.crumbCount(), 1);

    // 根条目开关与文案
    b.setRootEntryVisible(false);
    b.setPath("D:/Work");
    checkInt("关掉根条目后两段", b.crumbCount(), 2);
    check(b.crumbText(0) == "D:", "首段变成盘符");
    b.setRootEntryVisible(true);
    b.setRootEntryText("本机");
    check(b.crumbText(0) == "本机", "根条目文案可换");
    check(b.rootEntryText() == "本机", "rootEntryText()");
}

// ---------------------------------------------------------------- 2. 命中与点击

void testHitAndClick() {
    std::printf("\n[2] 命中与点击\n");
    BreadcrumbBar b;
    b.setPath("C:/Users/Admin/Docs");
    b.setGeometry(Rect(0, 0, 600, 26));
    checkInt("宽窗口不折叠", b.firstVisibleCrumb(), 0);
    check(!b.isOverflowVisible(), "没有「…」");
    checkInt("五段都可见", b.crumbCount(), 5);

    const Rect r2 = b.crumbRect(2);
    check(!r2.isEmpty(), "第二段有矩形");
    checkInt("命中第二段", b.crumbAt(Point(r2.x + r2.w / 2, 13)), 2);
    checkInt("段间箭头处不命中", b.crumbAt(Point(r2.right() + 1, 13)), -1);

    std::string activated;
    int activations = 0;
    b.pathActivated.connect([&](std::string p) {
        activated = std::move(p);
        ++activations;
    });

    clickAt(b, Point(r2.x + r2.w / 2, 13));
    checkInt("点击发一次", activations, 1);
    check(activated == "C:/Users", "点击第二段发它的累计路径");

    // 根条目发空串
    const Rect r0 = b.crumbRect(0);
    clickAt(b, Point(r0.x + r0.w / 2, 13));
    check(activated.empty(), "根条目发空串");

    // 按下在一段、松开在另一段 = 不激活
    const int before = activations;
    const Rect r1 = b.crumbRect(1);
    MouseEvent press(MousePress, Point(r1.x + 2, 13), Point(r1.x + 2, 13), MouseButton::Left, LeftButton, 0,
                     NoModifier);
    b.mousePressEvent(press);
    MouseEvent release(MouseRelease, Point(r2.x + 2, 13), Point(r2.x + 2, 13), MouseButton::Left, NoButton, 0,
                       NoModifier);
    b.mouseReleaseEvent(release);
    checkInt("跨段松手不激活", activations, before);

    // 点空白 → editRequested
    int edits = 0;
    b.editRequested.connect([&]() { ++edits; });
    clickAt(b, Point(595, 13));
    checkInt("点空白请求编辑", edits, 1);

    // 双击任意处 → editRequested
    MouseEvent dbl(MouseDoubleClick, Point(r2.x + 2, 13), Point(r2.x + 2, 13), MouseButton::Left, LeftButton,
                   0, NoModifier);
    b.mouseDoubleClickEvent(dbl);
    checkInt("双击请求编辑", edits, 2);

    // 右键不处理
    MouseEvent right(MousePress, Point(r2.x + 2, 13), Point(r2.x + 2, 13), MouseButton::Right, RightButton, 0,
                     NoModifier);
    check(!b.mousePressEvent(right), "右键不处理");

    b.setEnabled(false);
    clickAt(b, Point(r2.x + 2, 13));
    checkInt("禁用时点击无效", activations, before);
    b.setEnabled(true);
}

// ---------------------------------------------------------------- 3. 折叠

void testOverflow() {
    std::printf("\n[3] 宽度不够时折叠\n");
    BreadcrumbBar b;
    b.setPath("C:/Users/Administrator/Documents/Projects/NakedUI/src/widgets");
    b.setGeometry(Rect(0, 0, 120, 26));
    check(b.isOverflowVisible(), "窄窗口出现「…」");
    check(b.firstVisibleCrumb() > 0, "前面的段被折掉（firstVisible = " +
                                         std::to_string(b.firstVisibleCrumb()) + "）");
    check(!b.overflowRect().isEmpty(), "「…」有矩形");
    check(b.crumbRect(0).isEmpty(), "被折掉的段没有矩形");
    const int last = b.crumbCount() - 1;
    check(!b.crumbRect(last).isEmpty(), "最后一段始终可见");
    check(b.crumbAt(Point(b.overflowRect().x + 2, 13)) == -1, "「…」不算段命中");

    // 「…」点下去会尝试弹菜单；没有窗口时 popup 返回 nullptr，不能崩
    clickAt(b, Point(b.overflowRect().x + 2, 13));
    check(true, "点「…」无窗口时不崩");

    b.setGeometry(Rect(0, 0, 900, 26));
    check(!b.isOverflowVisible(), "拉宽后不再折叠");
    checkInt("全部段都可见", b.firstVisibleCrumb(), 0);

    check(b.sizeHint().h >= b.dp(26), "高度至少 26dp");
    check(b.sizeHint().w > b.minimumSizeHint().w, "长路径的期望宽度更大");
    b.setPath("C:");
    check(b.sizeHint().w < b.dp(300), "短路径期望宽度变小");
}

// ---------------------------------------------------------------- 4. 样式与绘制

void testStyleAndPaint() {
    std::printf("\n[4] 样式与绘制\n");
    BreadcrumbBar b;
    b.setPath("C:/Users/Admin");
    b.setGeometry(Rect(0, 0, 400, 26));
    check(paintCommands(b) >= 4, "四段文字 + 箭头");

    b.setEnabled(false);
    check(paintCommands(b) > 0, "禁用态可绘制");
    b.setEnabled(true);

    BreadcrumbStyle st = b.style();
    st.text = Color::fromHex(0x112233);
    b.setStyle(st);
    check(b.hasExplicitStyle(), "显式样式标记");
    check(b.style().text == Color::fromHex(0x112233), "文字色被覆盖");
    b.notifyStyleChanged();
    check(b.style().text == Color::fromHex(0x112233), "主题变化不冲掉显式样式");
    b.clearStyle();
    check(!b.hasExplicitStyle(), "clearStyle");
    check(b.style().text == Application::instance().theme().textSecondary, "回到主题文字色");

    const int beforeHint = b.sizeHint().w;
    b.setFontSize(13);
    check(b.sizeHint().w > beforeHint, "字号变大后期望宽度变大");

    // 折叠态绘制
    BreadcrumbBar narrow;
    narrow.setPath("C:/a/b/c/d/e/f");
    narrow.setGeometry(Rect(0, 0, 100, 26));
    check(paintCommands(narrow) >= 3, "折叠态可绘制（「…」+ 末段）");
}

} // namespace

int main() {
    setvbuf(stdout, nullptr, _IONBF, 0);
    TtfFontEngine engine(&win32::resolveFontFiles);
    setFontEngine(&engine);

    testSegments();
    testHitAndClick();
    testOverflow();
    testStyleAndPaint();

    std::printf("\npass=%d fail=%d\n", g_pass, g_fail);
    return g_fail == 0 ? 0 : 1;
}

