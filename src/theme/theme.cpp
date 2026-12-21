#include "nakedui/theme/theme.h"

#include "nakedui/core/color_util.h"

#include <algorithm>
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
    t.radius = 6;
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
    // 方角但不再是硬直角：三档统一 4，命令组/输入框/卡片都是同一个角，
    // 与"现代主题 6"只差一档，两套主题切换时不会一个 0 一个 6 那样突兀。
    t.radiusSmall = 4;
    t.radius = 4;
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

namespace {

// 现代主题构造器：统一生成语义派生色（selection / overlay / disabled / accent 派生），
// 调色板本身留给各主题只写差异项，避免十套主题出现字段口径不一致。
Theme makeLightTheme(Color windowBg, Color surface, Color surfaceAlt, Color border, Color borderStrong,
                     Color textPrimary, Color textSecondary, Color controlBg, Color controlHover,
                     Color controlPressed, Color accent, Color track, Color knob,
                     Color danger, Color success, Color warning, int radius) {
    Theme t;
    t.windowBackground = windowBg;
    t.surface = surface;
    t.surfaceAlt = surfaceAlt;
    t.popupSurface = surface;
    t.border = border;
    t.borderStrong = borderStrong;
    t.windowFrame = borderStrong;
    t.textPrimary = textPrimary;
    t.textSecondary = textSecondary;
    t.textDisabled = mixColor(textSecondary, surface, 0.55f);
    t.controlBg = controlBg;
    t.controlHover = controlHover;
    t.controlPressed = controlPressed;
    t.track = track;
    t.knob = knob;
    t.danger = danger;
    t.success = success;
    t.warning = warning;
    t.selection = withAlpha(accent, 0x55);
    t.overlay = Color::rgba(0x0F, 0x17, 0x2A, 0x66);
    t.setAccent(accent);
    t.setDensity(Density::Normal);
    t.radiusSmall = std::max(2, radius - 2);
    t.radius = radius;
    t.radiusLarge = radius + 6;
    return t;
}

Theme makeDarkTheme(Color windowBg, Color surface, Color surfaceAlt, Color border, Color borderStrong,
                    Color textPrimary, Color textSecondary, Color controlBg, Color controlHover,
                    Color controlPressed, Color accent, Color track, Color knob,
                    Color danger, Color success, Color warning, int radius) {
    Theme t;
    t.windowBackground = windowBg;
    t.surface = surface;
    t.surfaceAlt = surfaceAlt;
    t.popupSurface = surface;
    t.border = border;
    t.borderStrong = borderStrong;
    t.windowFrame = borderStrong;
    t.textPrimary = textPrimary;
    t.textSecondary = textSecondary;
    t.textDisabled = mixColor(textSecondary, surface, 0.55f);
    t.controlBg = controlBg;
    t.controlHover = controlHover;
    t.controlPressed = controlPressed;
    t.track = track;
    t.knob = knob;
    t.danger = danger;
    t.success = success;
    t.warning = warning;
    t.selection = withAlpha(accent, 0x66);
    t.overlay = Color::rgba(0x00, 0x00, 0x00, 0xB0);
    t.setAccent(accent);
    t.setDensity(Density::Normal);
    t.radiusSmall = std::max(2, radius - 2);
    t.radius = radius;
    t.radiusLarge = radius + 6;
    return t;
}

} // namespace

// ---- 10 套现代主题：5 亮 + 5 暗 ----

Theme Theme::lightCloud() {
    return makeLightTheme(
        Color::fromHex(0xEEF3FA), Color::fromHex(0xFFFFFF), Color::fromHex(0xF6F9FD),
        Color::fromHex(0xDCE5F0), Color::fromHex(0xC3D0E0),
        Color::fromHex(0x0F172A), Color::fromHex(0x475569),
        Color::fromHex(0xF1F5FA), Color::fromHex(0xE6EEF8), Color::fromHex(0xD9E4F3),
        Color::fromHex(0x2563EB), Color::fromHex(0xD7E2F0), Color::fromHex(0xFFFFFF),
        Color::fromHex(0xDC2626), Color::fromHex(0x047857), Color::fromHex(0xB45309), 8);
}

Theme Theme::lightWarm() {
    return makeLightTheme(
        Color::fromHex(0xF6F1E9), Color::fromHex(0xFFFDF9), Color::fromHex(0xF8F2E8),
        Color::fromHex(0xE8DDCC), Color::fromHex(0xD3C2AA),
        Color::fromHex(0x2A2118), Color::fromHex(0x6A5A49),
        Color::fromHex(0xF4EDE2), Color::fromHex(0xEBE1D2), Color::fromHex(0xE0D3C0),
        Color::fromHex(0xB45309), Color::fromHex(0xE3D8C7), Color::fromHex(0xFFFDF9),
        Color::fromHex(0xC81E1E), Color::fromHex(0x15803D), Color::fromHex(0xA16207), 6);
}

Theme Theme::lightMist() {
    return makeLightTheme(
        Color::fromHex(0xEDF4F4), Color::fromHex(0xFFFFFF), Color::fromHex(0xF2F8F8),
        Color::fromHex(0xD5E2E2), Color::fromHex(0xB6CACA),
        Color::fromHex(0x102322), Color::fromHex(0x43605D),
        Color::fromHex(0xEEF5F5), Color::fromHex(0xE1EEEE), Color::fromHex(0xD3E4E4),
        Color::fromHex(0x0F766E), Color::fromHex(0xD2E2E2), Color::fromHex(0xFFFFFF),
        Color::fromHex(0xDC2626), Color::fromHex(0x047857), Color::fromHex(0xB45309), 6);
}

Theme Theme::lightRose() {
    return makeLightTheme(
        Color::fromHex(0xF7F1F6), Color::fromHex(0xFFFCFE), Color::fromHex(0xF9F2F7),
        Color::fromHex(0xEADBE6), Color::fromHex(0xD7C0D2),
        Color::fromHex(0x2B1B27), Color::fromHex(0x6B5264),
        Color::fromHex(0xF6EEF3), Color::fromHex(0xEEE1EA), Color::fromHex(0xE4D2DF),
        Color::fromHex(0xBE185D), Color::fromHex(0xE6D6E2), Color::fromHex(0xFFFFFF),
        Color::fromHex(0xB91C1C), Color::fromHex(0x15803D), Color::fromHex(0xB45309), 10);
}

Theme Theme::lightSage() {
    return makeLightTheme(
        Color::fromHex(0xF0F3EC), Color::fromHex(0xFCFEFA), Color::fromHex(0xF5F8F1),
        Color::fromHex(0xDCE3D2), Color::fromHex(0xC2CDB4),
        Color::fromHex(0x1C2617), Color::fromHex(0x4F6047),
        Color::fromHex(0xF0F4EA), Color::fromHex(0xE5ECDE), Color::fromHex(0xD9E2D0),
        Color::fromHex(0x3F6212), Color::fromHex(0xDCE5D3), Color::fromHex(0xFFFFFF),
        Color::fromHex(0xC81E1E), Color::fromHex(0x15803D), Color::fromHex(0xA16207), 8);
}

Theme Theme::darkMidnight() {
    return makeDarkTheme(
        Color::fromHex(0x0B1220), Color::fromHex(0x111A2B), Color::fromHex(0x17233A),
        Color::fromHex(0x22314B), Color::fromHex(0x324766),
        Color::fromHex(0xE6EEF9), Color::fromHex(0x9DB0C9),
        Color::fromHex(0x1A2740), Color::fromHex(0x223354), Color::fromHex(0x2B4068),
        Color::fromHex(0x2563EB), Color::fromHex(0x24324B), Color::fromHex(0xE6EEF9),
        Color::fromHex(0xEF4444), Color::fromHex(0x10B981), Color::fromHex(0xF59E0B), 8);
}

Theme Theme::darkGraphite() {
    return makeDarkTheme(
        Color::fromHex(0x111312), Color::fromHex(0x171B19), Color::fromHex(0x1E2320),
        Color::fromHex(0x2B332E), Color::fromHex(0x3D4A42),
        Color::fromHex(0xE8F0EA), Color::fromHex(0x9FB0A4),
        Color::fromHex(0x202622), Color::fromHex(0x29322C), Color::fromHex(0x334038),
        Color::fromHex(0x34D399), Color::fromHex(0x252E28), Color::fromHex(0xE8F0EA),
        Color::fromHex(0xF87171), Color::fromHex(0x34D399), Color::fromHex(0xFBBF24), 10);
}

Theme Theme::darkForest() {
    return makeDarkTheme(
        Color::fromHex(0x0C1410), Color::fromHex(0x121C16), Color::fromHex(0x18251D),
        Color::fromHex(0x233429), Color::fromHex(0x324B3B),
        Color::fromHex(0xE7F3EA), Color::fromHex(0x9AB3A2),
        Color::fromHex(0x1A2A20), Color::fromHex(0x22372A), Color::fromHex(0x2C4636),
        Color::fromHex(0x4ADE80), Color::fromHex(0x1F3025), Color::fromHex(0xE7F3EA),
        Color::fromHex(0xF87171), Color::fromHex(0x4ADE80), Color::fromHex(0xFBBF24), 6);
}

Theme Theme::darkPlum() {
    return makeDarkTheme(
        Color::fromHex(0x150F1D), Color::fromHex(0x1D1428), Color::fromHex(0x261A35),
        Color::fromHex(0x352547), Color::fromHex(0x4B3564),
        Color::fromHex(0xF1E8FA), Color::fromHex(0xB6A3CB),
        Color::fromHex(0x291C3A), Color::fromHex(0x342548), Color::fromHex(0x402E59),
        Color::fromHex(0x7C3AED), Color::fromHex(0x2E2040), Color::fromHex(0xF1E8FA),
        Color::fromHex(0xF87171), Color::fromHex(0x34D399), Color::fromHex(0xFBBF24), 10);
}

Theme Theme::darkEmber() {
    return makeDarkTheme(
        Color::fromHex(0x17110D), Color::fromHex(0x201713), Color::fromHex(0x2A1E18),
        Color::fromHex(0x3B2A20), Color::fromHex(0x553C2C),
        Color::fromHex(0xF6EBE1), Color::fromHex(0xC2A996),
        Color::fromHex(0x2D211A), Color::fromHex(0x392A20), Color::fromHex(0x483428),
        Color::fromHex(0xFBBF24), Color::fromHex(0x33251C), Color::fromHex(0xF6EBE1),
        Color::fromHex(0xF87171), Color::fromHex(0x34D399), Color::fromHex(0xFBBF24), 8);
}

int Theme::builtinThemeCount() { return 12; }

ThemePresetInfo Theme::builtinThemeInfo(int index) {
    switch (index) {
    case 0: return {"darkModern", "现代深色", true};
    case 1: return {"darkIndustrial", "工业深色", true};
    case 2: return {"lightCloud", "云白蓝", false};
    case 3: return {"lightWarm", "暖沙琥珀", false};
    case 4: return {"lightMist", "薄雾青", false};
    case 5: return {"lightRose", "樱雾玫瑰", false};
    case 6: return {"lightSage", "苔原绿", false};
    case 7: return {"darkMidnight", "午夜蓝", true};
    case 8: return {"darkGraphite", "曜石绿", true};
    case 9: return {"darkForest", "深林青", true};
    case 10: return {"darkPlum", "暮紫", true};
    case 11: return {"darkEmber", "熔岩橙", true};
    default: return {"darkModern", "现代深色", true};
    }
}

Theme Theme::builtinTheme(int index) {
    switch (index) {
    case 1: return darkIndustrial();
    case 2: return lightCloud();
    case 3: return lightWarm();
    case 4: return lightMist();
    case 5: return lightRose();
    case 6: return lightSage();
    case 7: return darkMidnight();
    case 8: return darkGraphite();
    case 9: return darkForest();
    case 10: return darkPlum();
    case 11: return darkEmber();
    case 0:
    default: return darkModern();
    }
}

} // namespace nui