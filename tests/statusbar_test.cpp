// 状态条验收：StatusBar
//
// 口径（与 docs/HANDOFF.md §4.8 对齐）：
//   * 左边临时消息槽 + 右侧常驻槽位；槽位是真控件（Label / Button 都行）；
//   * showMessage 期间左侧常驻槽隐藏、clearMessage 后原样回来，右侧永不可见性变化；
//   * 手动摆放：右侧从右往左按 sizeHint 摆，左侧从左往右摆，中间全归消息区。
#include "backend/win32/win32_font_catalog.h"
#include "nakedui/application.h"
#include "nakedui/font.h"
#include "nakedui/widgets/button.h"
#include "nakedui/widgets/label.h"
#include "nakedui/widgets/statusbar.h"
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

int paintCommands(StatusBar& s) {
    DisplayList list;
    DisplayListCanvas canvas(list, Rect(0, 0, s.width(), s.height()), 1.f);
    s.paint(canvas);
    return list.size();
}

// ---------------------------------------------------------------- 1. 默认

void testDefaults() {
    std::printf("\n[1] 默认状态\n");
    const Theme& t = Application::instance().theme();
    StatusBar s;
    check(s.message().empty(), "默认没有消息");
    checkInt("左侧 0 槽", s.leftSlotCount(), 0);
    checkInt("右侧 0 槽", s.rightSlotCount(), 0);
    check(s.style().background == t.surfaceAlt, "底板 = theme.surfaceAlt");
    check(s.style().border == t.border, "顶线 = theme.border");
    checkInt("默认高度 26dp", s.sizeHint().h, s.dp(26));
    check(s.leftSlot(0) == nullptr, "越界左槽 nullptr");
    check(s.rightSlot(3) == nullptr, "越界右槽 nullptr");
}

// ---------------------------------------------------------------- 2. 槽位摆放

void testSlots() {
    std::printf("\n[2] 槽位摆放\n");
    StatusBar s;
    s.setGeometry(Rect(0, 0, 400, 26));
    auto* left = new Label("就绪");
    auto* r1 = new Label("Ln 1, Col 1");
    auto* r2 = new Label("100%");
    s.addWidget(left);
    s.addPermanentWidget(r1);
    s.addPermanentWidget(r2);
    s.setGeometry(Rect(0, 0, 400, 26));

    const int pad = s.dp(10);
    const int gap = s.dp(10);
    checkInt("左槽贴左留白", left->x(), pad);
    checkInt("右槽贴右留白", s.width() - (r2->x() + r2->width()), pad);
    checkInt("右侧两槽间隔", r2->x() - (r1->x() + r1->width()), gap);
    check(r1->y() >= 0 && r1->height() <= s.height(), "右槽在条内垂直居中");
    check(s.rightAreaX() > left->x() + left->width(), "右侧区在左槽之后");
    checkInt("左右槽数量", s.leftSlotCount() * 10 + s.rightSlotCount(), 12);
    check(s.leftSlot(0) == left, "leftSlot 取回");
    check(s.rightSlot(1) == r2, "rightSlot 取回");

    s.removeWidget(r1);
    checkInt("摘掉后右槽数", s.rightSlotCount(), 1);
    check(!r1->isVisible(), "摘掉的槽隐藏");
    s.removeWidget(nullptr);
    checkInt("nullptr 安全", s.rightSlotCount(), 1);
}

// ---------------------------------------------------------------- 3. 消息

void testMessage() {
    std::printf("\n[3] 临时消息\n");
    StatusBar s;
    s.setGeometry(Rect(0, 0, 400, 26));
    auto* left = new Label("就绪");
    auto* right = new Label("Ln 1");
    s.addWidget(left);
    s.addPermanentWidget(right);
    s.setGeometry(Rect(0, 0, 400, 26));

    check(left->isVisible(), "无消息时左槽可见");
    s.showMessage("已保存到 D:/out.pdf");
    check(s.message() == "已保存到 D:/out.pdf", "message 记录");
    check(!left->isVisible(), "有消息时左槽隐藏");
    check(right->isVisible(), "右槽永远可见");
    check(s.messageRect().w > 0, "消息区有宽度");
    check(s.messageRect().right() <= s.rightAreaX(), "消息区不压右侧区");

    s.showMessage("已保存到 D:/out.pdf");
    check(s.message() == "已保存到 D:/out.pdf", "重复设置同一消息");

    s.clearMessage();
    check(s.message().empty(), "清空消息");
    check(left->isVisible(), "清空后左槽回来");
    checkInt("左槽位置不变", left->x(), s.dp(10));
}

// ---------------------------------------------------------------- 4. 尺寸

void testMetrics() {
    std::printf("\n[4] 尺寸提示\n");
    StatusBar s;
    check(s.sizeHint().w >= s.dp(160), "空状态条有基础宽度");
    auto* longLabel = new Label("一个相当长的常驻状态文字");
    s.addPermanentWidget(longLabel);
    check(s.sizeHint().w > s.dp(160) + longLabel->sizeHint().w,
          "宽度随右侧槽增长（" + std::to_string(s.sizeHint().w) + "）");
    check(s.minimumSizeHint().w <= s.sizeHint().w, "最小宽度不超过期望");
    checkInt("最小高度同期望", s.minimumSizeHint().h, s.sizeHint().h);
}

// ---------------------------------------------------------------- 5. 样式与绘制

void testStyleAndPaint() {
    std::printf("\n[5] 样式与绘制\n");
    StatusBar s;
    s.setGeometry(Rect(0, 0, 300, 26));
    check(paintCommands(s) >= 2, "底板 + 顶线");

    s.showMessage("就绪");
    check(paintCommands(s) >= 3, "带消息多一条文字");

    s.setEnabled(false);
    check(paintCommands(s) >= 3, "禁用态照常画");
    s.setEnabled(true);

    StatusBarStyle st = s.style();
    const int withLine = paintCommands(s);
    st.background = Color::fromHex(0x101418);
    st.border = Color(0, 0, 0, 0);
    st.padX = 4;
    s.setStyle(st);
    check(s.hasExplicitStyle(), "显式样式标记");
    check(paintCommands(s) == withLine - 1, "去掉顶线少一条指令");

    StatusBar noBorder;
    noBorder.setGeometry(Rect(0, 0, 200, 26));
    noBorder.showMessage("x");
    StatusBarStyle nb = noBorder.style();
    nb.border = Color(0, 0, 0, 0);
    noBorder.setStyle(nb);
    StatusBar withBorder;
    withBorder.setGeometry(Rect(0, 0, 200, 26));
    withBorder.showMessage("x");
    check(paintCommands(noBorder) < paintCommands(withBorder), "去掉顶线少一条指令");

    s.notifyStyleChanged();
    check(s.style().background == Color::fromHex(0x101418), "主题变化不冲掉显式样式");
    s.clearStyle();
    check(s.style().background == Application::instance().theme().surfaceAlt, "clearStyle 回主题");
}

} // namespace

int main() {
    setvbuf(stdout, nullptr, _IONBF, 0);
    TtfFontEngine engine(&win32::resolveFontFiles);
    setFontEngine(&engine);

    testDefaults();
    testSlots();
    testMessage();
    testMetrics();
    testStyleAndPaint();

    std::printf("\npass=%d fail=%d\n", g_pass, g_fail);
    return g_fail == 0 ? 0 : 1;
}
