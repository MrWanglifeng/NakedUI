// NakedUI - ProgressBar 单测：范围钳制、百分比文案、几何让位、不确定态动画开关
// 期望输出末行 fails=0。
#include "nakedui/graphics/font.h"
#include "nakedui/widgets/progressbar.h"

#include <cstdio>
#include <string>

using namespace nui;

namespace {

int g_fails = 0;

// 每字固定 10px、行高 16px：宽度与高度的断言才有确定值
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

void check(bool ok, const std::string& tag, const std::string& detail) {
    if (!ok) ++g_fails;
    std::printf("%s %-42s %s\n", ok ? "PASS" : "FAIL", tag.c_str(), detail.c_str());
}

void expectInt(const char* tag, int got, int want) {
    char buf[128];
    std::snprintf(buf, sizeof buf, "got=%d want=%d", got, want);
    check(got == want, tag, buf);
}

void expectStr(const char* tag, const std::string& got, const std::string& want) {
    check(got == want, tag, "got=\"" + got + "\" want=\"" + want + "\"");
}

void expectRect(const char* tag, const Rect& got, const Rect& want) {
    char buf[192];
    std::snprintf(buf, sizeof buf, "got=(%d,%d,%d,%d) want=(%d,%d,%d,%d)", got.x, got.y, got.w, got.h, want.x,
                  want.y, want.w, want.h);
    check(got == want, tag, buf);
}

// ---- 1. 取值范围 ----
void testRange() {
    std::printf("\n[1] 范围与取值\n");
    ProgressBar p;
    expectInt("默认 min", p.minimum(), 0);
    expectInt("默认 max", p.maximum(), 100);
    expectInt("默认 value", p.value(), 0);
    check(p.progress() < 0.0001f, "默认 progress", "== 0");

    p.setValue(150);
    expectInt("setValue(150) 钳到 max", p.value(), 100);
    p.setValue(-5);
    expectInt("setValue(-5) 钳到 min", p.value(), 0);

    p.setRange(200, 100);  // 倒着给：内部交换
    expectInt("setRange 交换后 min", p.minimum(), 100);
    expectInt("setRange 交换后 max", p.maximum(), 200);
    expectInt("换范围后 value 被夹进新范围", p.value(), 100);

    p.setValue(150);
    check(p.progress() > 0.49f && p.progress() < 0.51f, "progress 0.5", "150 在 100..200 中间");

    // 退化范围不能除零
    p.setRange(7, 7);
    check(p.progress() == 0.f, "min==max 时 progress=0", "不除零");
}

// ---- 2. 百分比文案 ----
void testText() {
    std::printf("\n[2] 文案\n");
    ProgressBar p;
    p.setRange(0, 100);
    p.setValue(0);
    expectStr("0%", p.displayText(), "0%");
    p.setValue(35);
    expectStr("35%", p.displayText(), "35%");
    p.setValue(100);
    expectStr("100%", p.displayText(), "100%");

    // 四舍五入到整数：进度条上的小数没有信息量
    p.setValue(1);
    p.setRange(0, 3);
    p.setValue(1);
    expectStr("33%（1/3 取整）", p.displayText(), "33%");

    p.setText("正在导入");
    expectStr("覆盖文案优先", p.displayText(), "正在导入");
    p.setText("");
    expectStr("清空覆盖回到百分比", p.displayText(), "33%");
}

// ---- 3. 几何：带文字时条让出右侧 ----
void testGeometry() {
    std::printf("\n[3] 几何\n");
    ProgressBar p;
    p.setRange(0, 100);
    p.setValue(50);
    p.setGeometry(Rect(0, 0, 300, 40));

    // 无文字：条铺满整个宽度，垂直居中
    expectRect("无文字 barRect", p.barRect(), Rect(0, 17, 300, 6));
    check(p.textRect().isEmpty(), "无文字 textRect 空", "isEmpty");

    p.setTextVisible(true);
    // 文字区按"100%"预留（4 字 × 10px + 2px 余量 = 42），贴在右边
    expectRect("textRect", p.textRect(), Rect(258, 0, 42, 40));
    // 条 = 文字区左边再让出 textGap(8)
    expectRect("带文字 barRect", p.barRect(), Rect(0, 17, 252, 6));
    // 垂直居中不受文字影响
    expectInt("bar 高 = thickness", p.barRect().h, 6);

    // 窗口窄到放不下文字：文字区被夹到控件宽，条宽度不为负
    p.setGeometry(Rect(0, 0, 20, 40));
    check(p.barRect().w >= 0, "极窄时条宽不为负", "w>=0");
}

// ---- 4. 尺寸提示 ----
void testSizeHint() {
    std::printf("\n[4] sizeHint\n");
    ProgressBar p;
    expectInt("默认宽", p.sizeHint().w, 180);
    expectInt("默认高 = thickness", p.sizeHint().h, 6);
    expectInt("最小宽", p.minimumSizeHint().w, 40);

    p.setTextVisible(true);
    // 180 + gap(6) + "100%"(4×10) + 2px 余量
    expectInt("带文字宽", p.sizeHint().w, 228);
    expectInt("带文字高 = 行高", p.sizeHint().h, 16);
    expectInt("带文字最小宽", p.minimumSizeHint().w, 80);

    // 样式覆盖能改厚度
    ProgressStyle s = p.style();
    s.thickness = 12;
    p.setStyle(s);
    check(p.hasExplicitStyle(), "setStyle 生效", "hasExplicitStyle");
    expectInt("改 thickness 后高", p.sizeHint().h, 16);  // 文字行高仍然更高
    p.setTextVisible(false);
    expectInt("无文字时高 = 新厚度", p.sizeHint().h, 12);
    p.clearStyle();
    check(!p.hasExplicitStyle(), "clearStyle 回到主题", "!hasExplicitStyle");
    expectInt("回主题后厚度 6", p.sizeHint().h, 6);
}

// ---- 5. 不确定态：只有它才挂动画帧 ----
void testIndeterminate() {
    std::printf("\n[5] 不确定态\n");
    ProgressBar p;
    check(!p.isIndeterminate(), "默认确定态", "false");
    check(!p.isAnimated(), "确定态不挂动画帧", "isAnimated=false");

    p.setIndeterminate(true);
    check(p.isIndeterminate(), "置为不确定态", "true");
    check(p.isAnimated(), "不确定态挂上动画帧", "isAnimated=true");

    const bool cont = p.animate(100.0);
    check(cont, "animate 返回 true（继续）", "继续");
    const bool cont2 = p.animate(100.0);
    check(cont2, "再来一帧仍继续", "继续");

    p.setIndeterminate(false);
    check(!p.isAnimated(), "退出后动画帧摘掉", "isAnimated=false");
    check(!p.animate(16.0), "animate 返回 false", "停止");
}

}  // namespace

int main() {
    setFontEngine(&g_stubFont);
    std::printf("NakedUI ProgressBar test\n");
    testRange();
    testText();
    testGeometry();
    testSizeHint();
    testIndeterminate();
    std::printf("\nfails=%d\n", g_fails);
    return g_fails == 0 ? 0 : 1;
}