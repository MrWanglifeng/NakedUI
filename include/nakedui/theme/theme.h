// NakedUI - 设计 token（Design Token）
//
// 三层结构，控件只认最里面那层：
//   Palette（原始调色板，只描述"颜色是什么"）
//     → Theme（语义 token，控件认的名字）
//       → 控件 Style 结构体（纯数据，见 style.h）
//
// 硬约束：**样式解析只发生在创建控件 / 换主题时，绝不进帧循环**。
// 一旦允许每帧重算，"std::string 族名 + 派生色 + 分支"全都会跑到热路径上。
#pragma once

#include "nakedui/core/color.h"
#include "nakedui/anim/easing.h"

#include <string>

namespace nui {

// 密度档：不是另一套控件，只是 metric 的一组预设
enum class Density { Compact, Normal, Comfortable };

struct ThemePresetInfo;

// 语义 token。字段名就是控件里读到的名字，并且带派生能力（换 accent 自动算 hover/pressed）。
struct Theme {
    // ---- 表面 ----
    Color windowBackground = Color::fromHex(0x14161A);
    Color surface = Color::fromHex(0x1C1F24);
    Color surfaceAlt = Color::fromHex(0x23272E);
    // 下拉面板/菜单/右键弹出层专用底色：落在模糊底图之上，需要比表面更实一点才压得住文字，
    // 但仍保留一定透光让高斯模糊透出来。默认不透明，主题可改成带 alpha。
    Color popupSurface = Color::fromHex(0x1E2228);
    Color border = Color::fromHex(0x2E343D);
    Color borderStrong = Color::fromHex(0x3C4450);
    // 窗口最外圈那一像素。无边框窗口的客户区和桌面底色经常撞在一起，
    // 靠这一圈把窗口边界"框"出来；比 border 明显高一档，但也别抢眼。
    Color windowFrame = Color::fromHex(0x4A515C);

    // ---- 文本 ----
    Color textPrimary = Color::fromHex(0xE6E9EF);
    Color textSecondary = Color::fromHex(0x9AA3B2);
    Color textDisabled = Color::fromHex(0x5A6270);
    Color textOnAccent = Color::fromHex(0xFFFFFF);

    // ---- 强调 ----
    Color accent = Color::fromHex(0x4C8DFF);
    Color accentHover = Color::fromHex(0x6BA1FF);
    Color accentPressed = Color::fromHex(0x3B78E0);
    Color accentText = Color::fromHex(0xFFFFFF);  // 兼容旧名，语义等于 textOnAccent
    Color danger = Color::fromHex(0xE81123);
    Color success = Color::fromHex(0x2FC18C);
    Color warning = Color::fromHex(0xE8A33D);

    // ---- 控件 ----
    Color controlBg = Color::fromHex(0x262B33);
    Color controlHover = Color::fromHex(0x2F353F);
    Color controlPressed = Color::fromHex(0x38404C);
    Color track = Color::fromHex(0x2A2F38);
    Color knob = Color::fromHex(0xE6E9EF);
    Color focusRing = Color::fromHex(0x4C8DFF);
    Color selection = Color::rgba(0x4C, 0x8D, 0xFF, 0x66);
    Color overlay = Color::rgba(0x00, 0x00, 0x00, 0xB0);

    // ---- 字体（字号单位 pt，绘制时按 DPI 缩放）----
    // 与 PipeUI 对齐：那一侧用的是 **像素**（fontSize 12px 正文 / fontSizeS1 10px 小字），
    // 96dpi 下 12px = 9pt、10px = 7.5pt。这里以前按 10pt / 9pt 配，等于整体大半档
    // （125% 下 10pt ≈ 16.7px，而 H 版是 15px），"界面文本看着偏大"就是这么来的。
    std::string fontFamily = "Microsoft YaHei UI";
    std::string fontMono = "Consolas";
    int fontSmall = 8;   // ≈ 10.7px，对 H 版 fontSizeS1(10px)
    int fontNormal = 9;  // ≈ 12px，对 H 版 fontSize(12px)
    int fontHeading = 13;
    int fontTitle = 22;

    // ---- 度量（逻辑像素）----
    int radiusSmall = 4;
    int radius = 6;
    int radiusLarge = 14;
    int radiusPill = 999;
    int borderWidth = 1;
    int focusRingWidth = 1;
    int controlHeight = 34;
    int controlHeightSmall = 28;
    int controlHeightLarge = 40;
    int padX = 14;
    int padY = 6;
    int spacing = 10;  // 兼容旧名，等于 gapMedium
    int margin = 16;
    int gapSmall = 6;
    int gapMedium = 10;
    int gapLarge = 16;

    // ---- 动效 token：控件不写死毫秒数，一律问这里 ----
    int motionFastMs = 90;
    int motionNormalMs = 150;
    int motionSlowMs = 240;
    int motionLayoutMs = 210;
    int motionEnterMs = 180;
    int motionExitMs = 140;
    Easing motionStandard = ease::cubicBezier(0.4f, 0.f, 0.2f, 1.f);
    Easing motionEnter = ease::outCubic();
    Easing motionExit = ease::inQuad();
    int dialogShadowBlur = 12;
    int dialogBackdropBlur = 0; // 0 = 只使用遮罩，适合频繁更新的内容
    // 顶层光晕总开关：同时控制输入框焦点光晕，以及按钮（Button / CommandButton / Ribbon / Toolbar）的
    // hover / 按下光晕。false 时所有控件都不再绘制外发光，只保留常规边框与底色反馈。
    bool glowEnabled = true;

    // 换主色：hover / pressed / 其上文字全部自动派生，品牌方只改一个值
    void setAccent(const Color& c);
    // 按密度档重算间距 / 控件高度 / 圆角（幂等，可反复调用）
    void setDensity(Density d);
    // 派生色自检：主色上的文字对比度不足就打印（只在调试时调）
    bool checkContrast(float minRatio = 4.5f) const;

    // ---- 官方主题 ----
static Theme darkModern();      // 现代圆角：radius 8、强调蓝、控件 34 高
static Theme darkIndustrial();  // 工业方角：radius 2、紧凑 28 高、青灰强调

// ---- 10 套现代主题（5 亮色 + 5 暗色）----
static Theme lightCloud();      // 云白蓝：干净白底 + 钴蓝
static Theme lightWarm();       // 暖沙琥珀：暖纸底 + 琥珀棕
static Theme lightMist();       // 薄雾青：冷雾底 + 深青
static Theme lightRose();       // 樱雾玫瑰：粉雾底 + 玫瑰红
static Theme lightSage();       // 苔原绿：鼠尾草绿底 + 橄榄绿
static Theme darkMidnight();    // 午夜蓝：深海军蓝 + 星蓝
static Theme darkGraphite();    // 曜石绿：石墨底 + 薄荷绿
static Theme darkForest();      // 深林青：墨绿底 + 青柠
static Theme darkPlum();        // 暮紫：深紫底 + 紫罗兰
static Theme darkEmber();       // 熔岩橙：暖炭棕 + 琥珀

// 内置主题列表：0=darkModern，1=darkIndustrial，2..11=上述 10 套现代主题
static int builtinThemeCount();
static ThemePresetInfo builtinThemeInfo(int index);
static Theme builtinTheme(int index);
};

// 内置主题描述：用于主题选择器/画廊列出名称，不携带 Theme 对象本身（按 index 现取）。
struct ThemePresetInfo {
    std::string id;
    std::string name;
    bool dark = true;
};

} // namespace nui
