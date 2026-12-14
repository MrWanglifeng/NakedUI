#include "nakedui/theme/theme.h"

#include "nakedui/core/color_util.h"

#include <cstdio>

namespace nui {

void Theme::setAccent(const Color& c) {
    accent = c;
    // 暗色主题的方向：hover 提亮、pressed 压暗。
    // 这两个值以前是手写的，一旦品牌方改了主色就会和底色打架，所以改成派生。
    accentHover = lighten(c, 0.16f);
    accentPressed = darken(c, 0.12f);
    // 白优先（见 color_util.h 里 readableOn 的说明）：蓝底上的勾/字必须是白的，
    // 不能因为"黑字对比度更高"就让勾选框变成蓝底黑勾。
    accentText = readableOn(c);
    textOnAccent = accentText;
    focusRing = c;
}

void Theme::setDensity(Density d) {
    switch (d) {
    case Density::Compact:
        controlHeight = 28;
        controlHeightSmall = 24;
        controlHeightLarge = 34;
        padX = 10;
        padY = 4;
        gapSmall = 4;
        gapMedium = 8;
        gapLarge = 12;
        spacing = gapMedium;
        margin = 12;
        fontNormal = 10;
        break;
    case Density::Normal:
        controlHeight = 34;
        controlHeightSmall = 28;
        controlHeightLarge = 40;
        padX = 14;
        padY = 6;
        gapSmall = 6;
        gapMedium = 10;
        gapLarge = 16;
        spacing = gapMedium;
        margin = 16;
        fontNormal = 10;
        break;
    case Density::Comfortable:
        controlHeight = 40;
        controlHeightSmall = 32;
        controlHeightLarge = 46;
        padX = 18;
        padY = 9;
        gapSmall = 8;
        gapMedium = 14;
        gapLarge = 20;
        spacing = gapMedium;
        margin = 20;
        fontNormal = 11;
        break;
    }
}

bool Theme::checkContrast(float minRatio) const {
    bool ok = true;
    const struct {
        const char* what;
        Color fg;
        Color bg;
    } checks[] = {
        {"textPrimary on surface", textPrimary, surface},
        {"textSecondary on surface", textSecondary, surface},
        {"accentText on accent", accentText, accent},
        {"textPrimary on controlBg", textPrimary, controlBg},
    };
    for (const auto& c : checks) {
        const float r = contrastRatio(c.fg, c.bg);
        if (r < minRatio) {
            std::printf("[theme] 对比度不足 %.2f (< %.2f): %s\n", r, minRatio, c.what);
            ok = false;
        }
    }
    return ok;
}

Theme Theme::darkModern() {
    Theme t;
    t.setAccent(Color::fromHex(0x4C8DFF));
    t.setDensity(Density::Normal);
    t.radiusSmall = 4;
    t.radius = 8;
    t.radiusLarge = 14;
    t.windowFrame = Color::fromHex(0x4A515C);
    return t;
}

// 工业软件风：方角、紧凑、灰阶为主、强调色压低饱和度（PipeDraw 那类界面）
Theme Theme::darkIndustrial() {
    Theme t;
    t.windowBackground = Color::fromHex(0x1A1C1F);
    t.surface = Color::fromHex(0x212429);
    t.surfaceAlt = Color::fromHex(0x282C32);
    t.border = Color::fromHex(0x33383F);
    t.borderStrong = Color::fromHex(0x424852);
    t.windowFrame = Color::fromHex(0x4E545E);
    t.textPrimary = Color::fromHex(0xDCE0E6);
    t.textSecondary = Color::fromHex(0x8E96A3);
    t.controlBg = Color::fromHex(0x2A2E34);
    t.controlHover = Color::fromHex(0x33383F);
    t.controlPressed = Color::fromHex(0x3C424A);
    t.knob = Color::fromHex(0xDCE0E6);
    t.setAccent(Color::fromHex(0x2E9E8F));  // 青灰
    t.setDensity(Density::Compact);
    t.radiusSmall = 0;
    t.radius = 2;
    t.radiusLarge = 4;
    t.borderWidth = 1;
    t.fontNormal = 9;
    t.fontHeading = 12;
    t.fontTitle = 20;
    // 工业软件偏"快、硬"：动效时间更短，曲线更接近线性
    t.motionFastMs = 60;
    t.motionNormalMs = 100;
    t.motionSlowMs = 160;
    t.motionStandard = ease::outQuad();
    return t;
}

} // namespace nui