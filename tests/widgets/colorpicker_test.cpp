// 取色系验收：Popover + ColorButton / ColorEditor / ColorPickerPanel / ColorPickerPopup
//
// 口径（与 docs/HANDOFF.md §4.3 对齐）：
//   * HSV 与 RGB 互转往返误差 ≤ 1；
//   * 拖动色板/色相条/透明度条都发 colorChanged，松手发一次 colorCommitted；
//   * 出口是一个 Color（直通 alpha，不做预乘）；
//   * Popover：点外 / Esc 关闭、贴边翻转、Tab 只在浮层内部循环。
#include "platform/win32/win32_font_catalog.h"
#include "nakedui/core/color_hsv.h"
#include "nakedui/graphics/font.h"
#include "nakedui/widgets/colorpicker.h"
#include "nakedui/widgets/popover.h"
#include "nakedui/core/window.h"
#include "raster/display_list_canvas.h"
#include "text/ttf_font_engine.h"

#include <cmath>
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

void press(Widget& w, int x, int y) {
    MouseEvent e(MouseAction::MousePress, Point(x, y), Point(x, y), MouseButton::Left, LeftButton, 0, NoModifier);
    w.mousePressEvent(e);
}

void drag(Widget& w, int x, int y) {
    MouseEvent e(MouseAction::MouseMove, Point(x, y), Point(x, y), MouseButton::None, LeftButton, 0, NoModifier);
    w.mouseMoveEvent(e);
}

void release(Widget& w, int x, int y) {
    MouseEvent e(MouseAction::MouseRelease, Point(x, y), Point(x, y), MouseButton::Left, 0, 0, NoModifier);
    w.mouseReleaseEvent(e);
}

int channelDiff(const Color& a, const Color& b) {
    const int d[4] = {std::abs(a.r - b.r), std::abs(a.g - b.g), std::abs(a.b - b.b), std::abs(a.a - b.a)};
    int m = 0;
    for (int v : d) m = std::max(m, v);
    return m;
}

// ---------------------------------------------------------------- 1. HSV 往返

void testHsv() {
    std::printf("\n[1] HSV 与 RGB 互转\n");
    int worst = 0;
    Color worstIn;
    for (int r = 0; r < 256; r += 17) {
        for (int g = 0; g < 256; g += 17) {
            for (int b = 0; b < 256; b += 17) {
                const Color c(static_cast<uint8_t>(r), static_cast<uint8_t>(g), static_cast<uint8_t>(b), 200);
                const Color back = hsvToRgb(rgbToHsv(c), c.a);
                const int d = channelDiff(c, back);
                if (d > worst) {
                    worst = d;
                    worstIn = c;
                }
            }
        }
    }
    check(worst <= 1, "往返最大通道误差 " + std::to_string(worst) + " ≤ 1");
    if (worst > 1) {
        std::printf("        最差样本 rgb(%d,%d,%d)\n", worstIn.r, worstIn.g, worstIn.b);
    }

    const Hsv red = rgbToHsv(Color::rgb(255, 0, 0));
    check(std::fabs(red.h) < 0.01f && std::fabs(red.s - 1.f) < 0.01f && std::fabs(red.v - 1.f) < 0.01f,
          "红 = h0 s1 v1");
    const Hsv green = rgbToHsv(Color::rgb(0, 255, 0));
    check(std::fabs(green.h - 120.f) < 0.01f, "绿 = h120");
    check(channelDiff(hsvToRgb(Hsv(0.f, 0.f, 1.f)), Color::rgb(255, 255, 255)) == 0, "s0 v1 = 白");
    check(channelDiff(hsvToRgb(Hsv(200.f, 1.f, 0.f)), Color::rgb(0, 0, 0)) == 0, "v0 = 黑");
    check(std::fabs(rgbToHsv(Color::rgb(90, 90, 90)).s) < 0.001f, "灰阶饱和度 = 0");

    Color parsed;
    check(parseHexColor("#4C8DFF", &parsed) && parsed == Color::fromHex(0x4C8DFF), "Hex 六位解析");
    check(parseHexColor("4c8dff", &parsed) && parsed == Color::fromHex(0x4C8DFF), "Hex 小写、无 #");
    check(parseHexColor("#4C8DFF80", &parsed) && parsed.a == 0x80, "Hex 八位带 alpha");
    check(!parseHexColor("#12345", &parsed), "五位 Hex 拒绝");
    check(!parseHexColor("#GGGGGG", &parsed), "非十六进制拒绝");
    check(formatHexColor(Color::fromHex(0x4C8DFF)) == "#4C8DFF", "formatHexColor 六位");
    check(formatHexColor(Color::rgba(0x4C, 0x8D, 0xFF, 0x80), true) == "#4C8DFF80", "formatHexColor 八位");
}

// ---------------------------------------------------------------- 2. 面板几何

void testPanelLayout() {
    std::printf("\n[2] 面板几何\n");
    ColorPickerPanel p;
    const Size hint = p.sizeHint();
    p.setGeometry(Rect(0, 0, hint.w, hint.h));

    const Rect sv = p.svRect();
    const Rect hue = p.hueRect();
    const Rect al = p.alphaRect();
    check(sv.bottom() < hue.top(), "色板在色相条上方");
    check(hue.bottom() < al.top(), "色相条在透明度条上方");
    checkInt("SV 最小宽（PipeUI 口径）", sv.w, p.dp(240));
    checkInt("SV 最小高（PipeUI 口径）", sv.h, p.dp(180));
    check(sv.x == sv.y && sv.x >= p.dp(2), "取色板外侧留出边框落位间隙");
    checkInt("面板宽度 = 色板 + 两侧边框间隙", hint.w, sv.w + sv.x * 2);
    checkInt("默认不带预设（对齐 PipeUI）", p.presetCount(), 0);
    checkInt("面板高度 = 顶部间隙 + SV+8+30+8+30", hint.h, p.dp(3 + 180 + 8 + 30 + 8 + 30));

    std::vector<Color> many;
    for (int i = 0; i < 16; ++i) many.push_back(Color::fromHex(0x112233 + static_cast<unsigned>(i) * 0x010101));
    p.setPresets(many);
    const Rect p0 = p.presetRect(0);
    const Rect p15 = p.presetRect(15);
    check(p0.y > al.bottom(), "显式预设色格在透明度条下方");
    check(p15.bottom() <= p.sizeHint().h, "最后一行预设不越界");
    checkInt("带预设时高度即 sizeHint", p.sizeHint().h, p15.bottom());
    check(std::abs((p0.y + p0.h / 2) - (p.presetRect(8).y + p0.h / 2)) > 0, "预设分两行");

    p.setAlphaVisible(false);
    check(p.sizeHint().h < p.dp(180 + 8 + 30 + 8 + 30 + 40), "关掉透明度条后变矮");
    p.setAlphaVisible(true);
    p.setPresets({});
}

// ---------------------------------------------------------------- 3. 面板交互

void testPanelInteraction() {
    std::printf("\n[3] 面板拖动\n");
    ColorPickerPanel p;
    const Size hint = p.sizeHint();
    p.setGeometry(Rect(0, 0, hint.w, hint.h));
    p.setColor(Color::rgba(30, 40, 50, 128));
    std::vector<Color> palette;
    for (int i = 0; i < 16; ++i) palette.push_back(Color::fromHex(0x112233 + static_cast<unsigned>(i) * 0x010101));
    p.setPresets(palette);
    const Size hint2 = p.sizeHint();
    p.setGeometry(Rect(0, 0, hint2.w, hint2.h));

    int changed = 0;
    int committed = 0;
    p.colorChanged.connect([&changed](const Color&) { ++changed; });
    p.colorCommitted.connect([&committed](const Color&) { ++committed; });

    const Rect sv = p.svRect();
    press(p, sv.x + sv.w / 2, sv.y + sv.h / 2);
    check(changed > 0, "按下色板即发 colorChanged");
    const Hsv mid = rgbToHsv(p.color());
    check(std::fabs(mid.s - 0.5f) < 0.03f, "中点饱和度 ≈ 0.5");
    check(std::fabs(mid.v - 0.5f) < 0.03f, "中点明度 ≈ 0.5");
    checkInt("拖动保留 alpha", p.color().a, 128);

    drag(p, sv.right() - 1, sv.y);
    check(rgbToHsv(p.color()).s > 0.97f && rgbToHsv(p.color()).v > 0.97f, "拖到右上角 = 纯色最亮");
    release(p, sv.right() - 1, sv.y);
    checkInt("松手发一次 colorCommitted", committed, 1);

    // 色相条：正中 ≈ 180°
    p.setColor(Color::rgb(255, 0, 0));
    const Rect hue = p.hueRect();
    press(p, hue.x + hue.w / 2, hue.y + hue.h / 2);
    release(p, hue.x + hue.w / 2, hue.y + hue.h / 2);
    const Color cyan = p.color();
    check(cyan.g > 200 && cyan.b > 200 && cyan.r < 40, "色相中点 ≈ 青色");

    // 透明度条：中点 ≈ 128
    p.setColor(Color::rgba(0, 0, 255, 255));
    const Rect al = p.alphaRect();
    press(p, al.x + al.w / 2, al.y + al.h / 2);
    release(p, al.x + al.w / 2, al.y + al.h / 2);
    check(std::abs(p.color().a - 128) <= 3, "透明度中点 = " + std::to_string(p.color().a));
    check(p.color().b == 255, "改 alpha 不动 RGB");

    // 预设色格
    const Rect cell = p.presetRect(5);
    const Color want = p.presets()[5];
    press(p, cell.x + cell.w / 2, cell.y + cell.h / 2);
    check(p.color() == want, "点预设取到精确色值");
    checkInt("点预设点击也发 committed", committed, 4);
}

// ---------------------------------------------------------------- 4. 数值编辑

void testEditor() {
    std::printf("\n[4] 数值编辑互相同步\n");
    ColorEditor ed;
    ed.setGeometry(Rect(0, 0, ed.sizeHint().w, ed.sizeHint().h));
    ed.setColor(Color::fromHex(0x4C8DFF));

    check(ed.hexField() != nullptr && ed.numberField(0) != nullptr && ed.alphaFieldWidget() != nullptr, "三个输入存在");
    check(ed.hexField()->text() == "#4C8DFF", "Hex 回填 " + ed.hexField()->text());
    check(ed.numberField(0)->text() == "76" && ed.numberField(1)->text() == "141" &&
              ed.numberField(2)->text() == "255",
          "RGB 回填");

    int changed = 0;
    ed.colorChanged.connect([&changed](const Color&) { ++changed; });

    ed.numberField(0)->setText("255");
    checkInt("改 R 生效", ed.color().r, 255);
    check(ed.hexField()->text() == "#FF8DFF", "改 R 后 Hex 同步 " + ed.hexField()->text());

    ed.alphaFieldWidget()->setText("128");
    checkInt("A 输入生效", ed.color().a, 128);
    ed.hexField()->setText("#112233");
    check(ed.color().r == 0x11 && ed.color().g == 0x22 && ed.color().b == 0x33, "Hex 输入生效");
    checkInt("六位 Hex 保留 alpha", ed.color().a, 128);
    ed.hexField()->setText("#44556680");
    checkInt("八位 Hex 带 alpha", ed.color().a, 0x80);
    check(ed.color().r == 0x44 && ed.color().b == 0x66, "八位 Hex 的 RGB");
    check(changed >= 4, "每次有效编辑发一次 colorChanged（" + std::to_string(changed) + "）");

    // 非法输入不能把颜色改坏
    const Color keep = ed.color();
    ed.hexField()->setText("#12");
    ed.numberField(0)->setText("abc");
    check(ed.color() == keep, "非法输入保留原色");
}

// ---------------------------------------------------------------- 5. Popover

void testPopover() {
    std::printf("\n[5] Popover 定位与关闭\n");
    Window win;
    win.resize(800, 600);
    win.setPopupPanelMode(Window::PopupPanelMode::Overlay);
    auto* host = new Widget(&win);
    host->setGeometry(Rect(0, 0, 800, 600));

    // 底部锚点：Auto 应翻到上方
    auto* content = new ColorPickerPanel();
    Popover* pop = Popover::popupAt(host, Rect(700, 560, 60, 20), content);
    check(pop != nullptr, "弹出成功");
    if (pop) {
        checkInt("窗口里恰好一层浮层", static_cast<int>(win.overlays().size()), 1);
        check(pop->y() + pop->height() <= 560, "底部锚点翻到上方（y+h ≤ 560）");
        check(pop->x() >= 0 && pop->x() + pop->width() <= 800, "右边不越界");
        check(content->geometry().x == pop->dp(10) && content->geometry().y == pop->dp(10), "内容按内边距排");

        KeyEvent esc(Key_Escape, NoModifier, "");
        pop->keyPressEvent(esc);
        checkInt("Esc 关掉浮层", static_cast<int>(win.overlays().size()), 0);
    }

    // Tab 只在浮层内部循环
    auto* box = new Widget();
    auto* a = new LineEdit(box);
    auto* b = new LineEdit(box);
    a->setGeometry(Rect(0, 0, 100, 24));
    b->setGeometry(Rect(0, 30, 100, 24));
    Popover* pop2 = Popover::popupAt(host, Rect(100, 100, 100, 20), box);
    check(pop2 != nullptr, "带输入框的浮层弹出");
    if (pop2) {
        check(win.focusWidget() == a, "焦点落在第一个输入框");
        KeyEvent tab(Key_Tab, NoModifier, "");
        pop2->keyPressEvent(tab);
        check(win.focusWidget() == b, "Tab → 第二个输入框");
        pop2->keyPressEvent(tab);
        check(win.focusWidget() == a, "再 Tab 回到第一个（不出浮层）");
        KeyEvent back(Key_Tab, ShiftModifier, "");
        pop2->keyPressEvent(back);
        check(win.focusWidget() == b, "Shift+Tab 反向");
        win.dismissTopOverlay();
        checkInt("dismissTopOverlay 关闭", static_cast<int>(win.overlays().size()), 0);
    }
}

// ---------------------------------------------------------------- 6. 按钮 + 组合浮层

void testColorButton() {
    std::printf("\n[6] ColorButton / ColorPickerPopup\n");
    Window win;
    win.resize(900, 700);
    win.setPopupPanelMode(Window::PopupPanelMode::Overlay);
    auto* host = new Widget(&win);
    host->setGeometry(Rect(0, 0, 900, 700));

    auto* btn = new ColorButton(host);
    btn->setGeometry(Rect(60, 300, 130, btn->sizeHint().h));
    btn->setColor(Color::fromHex(0x4C8DFF));
    check(!btn->isOpen(), "初始未展开");

    int btnChanged = 0;
    btn->colorChanged.connect([&btnChanged](const Color&) { ++btnChanged; });

    press(*btn, 10, 10);
    check(btn->isOpen(), "点击后展开");
    checkInt("窗口一层浮层", static_cast<int>(win.overlays().size()), 1);

    auto* pop = dynamic_cast<Popover*>(win.overlays().empty() ? nullptr : win.overlays().front());
    auto* cp = pop ? dynamic_cast<ColorPickerPopup*>(pop->content()) : nullptr;
    check(cp != nullptr, "浮层内容就是 ColorPickerPopup");
    if (cp) {
        check(cp->color() == Color::fromHex(0x4C8DFF), "初值带进来了");
        // 面板拖一下：编辑器与按钮都要跟着变
        const Rect sv = cp->panel()->svRect();
        press(*cp->panel(), sv.x + sv.w - 2, sv.y + 2);
        check(cp->editor()->color() == cp->panel()->color(), "面板 → 编辑器同步");
        check(btn->color() == cp->panel()->color(), "面板 → 按钮同步");
        check(btnChanged > 0, "按钮转发 colorChanged");
        checkInt("拖色板不改 alpha 口径", btn->color().a, 255);
    }

    // 点外关闭：窗口的 dismissTopOverlay 就是"点外部"那一步
    win.dismissTopOverlay();
    check(!btn->isOpen(), "点外关闭");
    checkInt("浮层清空", static_cast<int>(win.overlays().size()), 0);

    // 键盘也能开
    KeyEvent space(Key_Space, NoModifier, " ");
    btn->keyPressEvent(space);
    check(btn->isOpen(), "空格展开");
    btn->closePopup();
    check(!btn->isOpen(), "closePopup 收起");

    // 透明度可见性
    cp = btn->openPopup();
    check(cp != nullptr, "再开一次");
    if (cp) {
        cp->setAlphaVisible(false);
        check(!cp->panel()->alphaVisible(), "关掉透明度条");
        btn->closePopup();
    }
}

// ---------------------------------------------------------------- 7. 绘制冒烟

void testPaint() {
    std::printf("\n[7] 绘制冒烟\n");
    ColorPickerPanel p;
    const Size hint = p.sizeHint();
    p.setGeometry(Rect(0, 0, hint.w, hint.h));
    p.setColor(Color::rgba(0x4C, 0x8D, 0xFF, 0x80));
    {
        DisplayList list;
        DisplayListCanvas canvas(list, Rect(0, 0, hint.w, hint.h), 1.f);
        p.paint(canvas);
        check(list.size() > 20, "面板一帧录出 " + std::to_string(list.size()) + " 条指令");
    }

    ColorEditor ed;
    ed.setGeometry(Rect(0, 0, ed.sizeHint().w, ed.sizeHint().h));
    {
        DisplayList list;
        DisplayListCanvas canvas(list, Rect(0, 0, ed.sizeHint().w, ed.sizeHint().h), 1.f);
        ed.paint(canvas);
        check(list.size() > 3, "编辑器一帧录出 " + std::to_string(list.size()) + " 条指令");
    }

    ColorButton btn;
    btn.setGeometry(Rect(0, 0, btn.sizeHint().w, btn.sizeHint().h));
    btn.setColor(Color::rgba(1, 2, 3, 64));
    {
        DisplayList list;
        DisplayListCanvas canvas(list, Rect(0, 0, btn.sizeHint().w, btn.sizeHint().h), 1.f);
        btn.paint(canvas);
        check(list.size() > 3, "按钮一帧录出 " + std::to_string(list.size()) + " 条指令（含棋盘格）");
    }
}

} // namespace

int main() {
    setvbuf(stdout, nullptr, _IONBF, 0);
    TtfFontEngine engine(&win32::resolveFontFiles);
    setFontEngine(&engine);

    testHsv();
    testPanelLayout();
    testPanelInteraction();
    testEditor();
    testPopover();
    testColorButton();
    testPaint();

    std::printf("\npass=%d fail=%d\n", g_pass, g_fail);
    return g_fail == 0 ? 0 : 1;
}
