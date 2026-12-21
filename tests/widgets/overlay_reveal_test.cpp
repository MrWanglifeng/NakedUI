// NakedUI - 弹层出场口径专项测试
// 目标：验证 detail::revealTransform（窗内浮层 / 顶层弹窗 / Win32 伴生阴影层共用）：
//   1) 分级缩放：<260dp → 0.90、260–420dp → 0.94、>420dp → 0.97，reveal=1 恒为 1；
//   2) 边缘位移（(1-起始比例)×尺寸）在典型面板尺寸上 ≤ 25dp —— 防止以后有人塞回全局 0.85；
//   3) 上浮方向 = 从 origin 指向卡片中心，长度 = 8dp × (1 - reveal)，reveal=1 时归零；
//   4) 真实绘制：窗内浮层在 reveal 中间帧带组透明（PushOpacity < 1），走完后回到不透明。
// 期望输出末行 fails=0。
#include "nakedui/core/application.h"
#include "nakedui/core/window.h"
#include "nakedui/graphics/display_list.h"
#include "nakedui/graphics/font.h"
#include "nakedui/theme/theme.h"
#include "nakedui/widgets/panel.h"
#include "raster/display_list_canvas.h"

#include <cmath>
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

std::string f2(float v) {
    char buf[32];
    std::snprintf(buf, sizeof(buf), "%.3f", v);
    return buf;
}

void gradedScale() {
    const Rect card(0, 0, 240, 200);
    const Point origin(120, 0);
    check(std::fabs(detail::revealTransform(0.f, 240, card, origin).scale - 0.90f) < 1e-4f,
          "240dp 起点 0.90", f2(detail::revealTransform(0.f, 240, card, origin).scale));
    check(std::fabs(detail::revealTransform(0.f, 360, Rect(0, 0, 360, 300), origin).scale - 0.94f) < 1e-4f,
          "360dp 起点 0.94", f2(detail::revealTransform(0.f, 360, Rect(0, 0, 360, 300), origin).scale));
    check(std::fabs(detail::revealTransform(0.f, 600, Rect(0, 0, 600, 400), origin).scale - 0.97f) < 1e-4f,
          "600dp 起点 0.97", f2(detail::revealTransform(0.f, 600, Rect(0, 0, 600, 400), origin).scale));
    // 中间帧单调递增，终点归 1
    float prev = -1.f;
    bool mono = true;
    for (int i = 0; i <= 10; ++i) {
        const float s = detail::revealTransform(static_cast<float>(i) / 10.f, 240, card, origin).scale;
        if (s < prev - 1e-5f) mono = false;
        prev = s;
    }
    check(mono, "缩放随 reveal 单调上升", "");
    check(std::fabs(detail::revealTransform(1.f, 240, card, origin).scale - 1.f) < 1e-5f,
          "reveal=1 缩放归 1", f2(detail::revealTransform(1.f, 240, card, origin).scale));
}

void edgeDisplacement() {
    // 典型面板尺寸（菜单 180–240、日期面板 300–360、Ribbon 溢出 480–600）
    const int sizes[] = {180, 240, 300, 360, 480, 560, 600};
    float worst = 0.f;
    for (int s : sizes) {
        const Rect card(0, 0, s, s);
        const float from = detail::revealTransform(0.f, s, card, Point(s / 2, 0)).scale;
        const float disp = (1.f - from) * static_cast<float>(s);
        if (disp > worst) worst = disp;
    }
    check(worst <= 25.f, "典型尺寸边缘位移 ≤ 25dp", f2(worst));
    // 分级单调：面板越大，起始比例越接近 1（不会出现"大面板缩得更狠"）
    const float s180 = detail::revealTransform(0.f, 180, Rect(0, 0, 180, 180), Point(0, 0)).scale;
    const float s300 = detail::revealTransform(0.f, 300, Rect(0, 0, 300, 300), Point(0, 0)).scale;
    const float s600 = detail::revealTransform(0.f, 600, Rect(0, 0, 600, 600), Point(0, 0)).scale;
    check(s180 <= s300 && s300 <= s600, "起始比例随尺寸递增", f2(s180) + "<=" + f2(s300) + "<=" + f2(s600));
}

void overlayDurations() {
    // 浮层进出场时长：主题值只能把浮层调得更慢，不能比基线更快（原来 180/140 一闪就完了）。
    check(detail::overlayOpenMs(0) == detail::kOverlayOpenMs, "主题入场 0 时用浮层基线", "");
    check(detail::overlayOpenMs(180) == detail::kOverlayOpenMs, "主题 180 被抬到浮层基线",
          f2(static_cast<float>(detail::overlayOpenMs(180))));
    check(detail::overlayOpenMs(500) == 500, "主题更慢时听主题的",
          f2(static_cast<float>(detail::overlayOpenMs(500))));
    check(detail::overlayCloseMs(140) == detail::kOverlayCloseMs, "退场基线",
          f2(static_cast<float>(detail::overlayCloseMs(140))));
    check(detail::overlayCloseMs(400) == 400, "退场跟更慢的主题值",
          f2(static_cast<float>(detail::overlayCloseMs(400))));
    check(detail::kOverlayOpenMs >= 280 && detail::kOverlayCloseMs >= 200, "基线时长够看出来",
          f2(static_cast<float>(detail::kOverlayOpenMs)) + "/" + f2(static_cast<float>(detail::kOverlayCloseMs)));
}

void liftVector() {
    const Rect card(0, 0, 240, 200);
    // 原点在卡片上边中点：应向卡片中心（下方）浮，主要是 +y
    const detail::RevealTransform rt = detail::revealTransform(0.f, 240, card, Point(120, 0));
    check(std::fabs(rt.liftY - 8.f) < 0.01f && std::fabs(rt.liftX) < 0.01f,
          "上浮方向指向卡片中心（原点在上边）", f2(rt.liftX) + "," + f2(rt.liftY));
    // 原点在卡片左边中点：应向 +x
    const detail::RevealTransform rt2 = detail::revealTransform(0.f, 240, card, Point(0, 100));
    check(std::fabs(rt2.liftX - 8.f) < 0.01f && std::fabs(rt2.liftY) < 0.01f,
          "上浮方向指向卡片中心（原点在左边）", f2(rt2.liftX) + "," + f2(rt2.liftY));
    // 原点在卡片正中心：向上浮 8dp（兜底方向）
    const detail::RevealTransform rt3 = detail::revealTransform(0.f, 240, card, Point(120, 100));
    check(std::fabs(rt3.liftY + 8.f) < 0.01f && std::fabs(rt3.liftX) < 0.01f,
          "原点居中时向上浮", f2(rt3.liftX) + "," + f2(rt3.liftY));
    // 长度随 reveal 线性收敛到 0
    float prev = 100.f;
    bool mono = true;
    for (int i = 0; i <= 10; ++i) {
        const float r = static_cast<float>(i) / 10.f;
        const detail::RevealTransform t = detail::revealTransform(r, 240, card, Point(120, 0));
        const float len = std::sqrt(t.liftX * t.liftX + t.liftY * t.liftY);
        if (len > prev + 1e-4f) mono = false;
        prev = len;
    }
    check(mono, "上浮长度随 reveal 单调收敛", f2(prev));
    check(prev < 1e-4f, "reveal=1 上浮归零", f2(prev));
}

void overlayRender() {
    Window host;
    Application::instance().setTheme(Theme::darkModern());
    host.resize(640, 480);
    host.frameResize(Size(640, 480));
    host.setVisible(true);

    auto* panel = new Panel();
    panel->resize(200, 120);
    panel->setOverlayOrigin(Point(300, 200));
    host.addOverlay(panel, Window::OverlayPolicy::Sticky);

    auto record = [&](float reveal, DisplayList& list) {
        panel->setOverlayReveal(reveal);
        const Size size(640, 480);
        DisplayListCanvas canvas(list, Rect(0, 0, size.w, size.h), 1.f);
        host.framePaint(canvas, size);
    };
    auto maxOpacity = [](const DisplayList& list) {
        float lowest = 1.f;
        for (const auto& cmd : list.cmds) {
            if (cmd.type == CmdType::PushOpacity) lowest = std::min(lowest, cmd.opacity);
        }
        return lowest;
    };

    DisplayList mid;
    record(0.5f, mid);
    const float midAlpha = maxOpacity(mid);
    check(midAlpha > 0.4f && midAlpha < 0.7f, "中间帧浮层带组透明", f2(midAlpha));

    DisplayList done;
    record(1.f, done);
    check(maxOpacity(done) > 0.999f, "出场结束不再有半透明组", f2(maxOpacity(done)));
    host.removeOverlay(panel);
    delete panel;
}

} // namespace

int main() {
    setFontEngine(&g_stub);
    Application::instance().init();
    Application::instance().setAnimationsEnabled(false);   // 只测几何，不跑帧循环
    gradedScale();
    edgeDisplacement();
    overlayDurations();
    liftVector();
    overlayRender();
    std::printf("overlay reveal fails=%d\n", g_fails);
    return g_fails ? 1 : 0;
}
