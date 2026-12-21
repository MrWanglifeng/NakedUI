// NakedUI - 主题切换"穿过底色"淡入专项测试
// 目标：
//   1) setTheme 后窗口进入淡入（themeFade01_ 从 0 起），桌面帧里多出一块整窗蒙皮；
//   2) 中点 alpha 满档（整窗一片纯新底色），随后衰减到 0、蒙皮指令消失；
//   3) 动画总闸门关闭时完全不播（行为与加这个功能之前逐帧一致）；
//   4) 淡入的膜色等于切换后的主题底色（不是旧色）。
// 期望输出末行 fails=0。
#include "nakedui/anim/anim.h"
#include "nakedui/core/application.h"
#include "nakedui/core/window.h"
#include "nakedui/graphics/display_list.h"
#include "nakedui/graphics/font.h"
#include "nakedui/theme/theme.h"
#include "nakedui/widgets/panel.h"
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

StubFontEngine g_stub;

void check(bool ok, const char* tag, const std::string& detail) {
    if (!ok) {
        ++g_fails;
        std::printf("FAIL %-44s %s\n", tag, detail.c_str());
    } else {
        std::printf("PASS %-44s %s\n", tag, detail.c_str());
    }
}

std::string num(int v) { return std::to_string(v); }

struct Veil {
    int count = 0;      // 覆盖整窗的底色填充指令条数
    int minAlpha = 255; // 其中最淡的一条
    Color color;
};

// 统计"覆盖整窗"的填充指令。正常帧只有 1 条（窗口自身背景），淡入期间多一条蒙皮。
Veil scanVeil(const DisplayList& list, const Size& size) {
    Veil out;
    for (const auto& cmd : list.cmds) {
        if (cmd.type != CmdType::FillRect) continue;
        if (cmd.rect.x > 0 || cmd.rect.y > 0 || cmd.rect.w < size.w || cmd.rect.h < size.h) continue;
        ++out.count;
        if (static_cast<int>(cmd.color.a) < out.minAlpha) {
            out.minAlpha = static_cast<int>(cmd.color.a);
            out.color = cmd.color;
        }
    }
    return out;
}

void record(Window& host, const Size& size, DisplayList& list) {
    DisplayListCanvas canvas(list, Rect(0, 0, size.w, size.h), 1.f);
    host.framePaint(canvas, size);
}

} // namespace

int main() {
    setFontEngine(&g_stub);
    Application::instance().init();
    Application::instance().setAnimationsEnabled(true);
    Application::instance().setReducedMotion(false);

    const Size size(800, 600);
    Window host;
    Application::instance().setTheme(Theme::darkModern());
    host.resize(size.w, size.h);
    host.frameResize(size);
    host.setVisible(true);
    auto* panel = new Panel();
    panel->resize(400, 300);
    panel->setParent(&host);

    // 静止帧：只有窗口背景一条整窗填充
    DisplayList idle;
    record(host, size, idle);
    const Veil idleVeil = scanVeil(idle, size);
    check(idleVeil.count == 1, "静止帧只有底色填充", num(idleVeil.count));
    check(!host.themeFading(), "静止时不处于淡入", "");

    // 切主题：立刻进入淡入。进度从 0 起（首帧蒙皮 alpha = 0，等于看不见），
    // 所以"进入淡入"要推一拍才成立 —— 这里顺便守住"首帧不会闪一下深色膜"。
    Application::instance().setTheme(Theme::lightCloud());
    DisplayList first;
    record(host, size, first);
    check(scanVeil(first, size).count == 1, "首帧蒙皮尚未显形", num(scanVeil(first, size).count));
    anim::tickAll(1.0);
    check(host.themeFading(), "setTheme 后进入淡入", "");

    // 走到 1/4（45ms）：蒙皮半透明，色相 = 浅色主题底色
    anim::tickAll(45.0);
    DisplayList quarter;
    record(host, size, quarter);
    const Veil q = scanVeil(quarter, size);
    check(q.count == 2, "中途多出一块整窗蒙皮", num(q.count));
    check(q.minAlpha > 90 && q.minAlpha < 200, "1/4 处蒙皮半透明", num(q.minAlpha));
    const Theme now = Application::instance().theme();
    check(q.color.r == now.windowBackground.r && q.color.g == now.windowBackground.g &&
              q.color.b == now.windowBackground.b,
          "膜色 = 切换后的主题底色", num(q.color.r) + "," + num(q.color.g) + "," + num(q.color.b));

    // 中点（90ms）：整窗一片纯色（alpha 满档）
    anim::tickAll(45.0);
    DisplayList mid;
    record(host, size, mid);
    const Veil m = scanVeil(mid, size);
    check(m.count == 2, "中点仍有整窗蒙皮", num(m.count));
    check(m.minAlpha >= 250, "中点蒙皮满档（换色断点被盖住）", num(m.minAlpha));

    // 走完：蒙皮消失、进度归 1
    anim::tickAll(120.0);
    DisplayList done;
    record(host, size, done);
    check(scanVeil(done, size).count == 1, "淡入结束后蒙皮消失", num(scanVeil(done, size).count));
    check(!host.themeFading(), "淡入结束后状态归位", "");

    // 动画总闸门关闭：不播、不出蒙皮
    Application::instance().setAnimationsEnabled(false);
    Application::instance().setTheme(Theme::darkModern());
    check(!host.themeFading(), "关闭动画后不进入淡入", "");
    DisplayList off;
    record(host, size, off);
    check(scanVeil(off, size).count == 1, "关闭动画后没有蒙皮", num(scanVeil(off, size).count));
    anim::tickAll(200.0);
    DisplayList off2;
    record(host, size, off2);
    check(scanVeil(off2, size).count == 1, "关闭动画后推进也不出蒙皮", num(scanVeil(off2, size).count));

    std::printf("theme fade fails=%d\n", g_fails);
    return g_fails ? 1 : 0;
}
