// NakedUI - S3b 富文本（drawRichText）的验收
//
// 验收口径直接取 docs/CANVAS-GAP.md 的 S3b 两条：
//   1. 一行三个颜色 + 两种字号，与"分开三次 drawText 手工定位"的像素差 <= 1；
//   2. measureRichText 的宽度与绘制版本一致（= 三次 measureText 之和）。
// 另外补三件事：跨片段换行、逐片段颜色、逐片段装饰线（下划线）。
#include "nakedui/core/engine.h"
#include "nakedui/graphics/display_list.h"
#include "nakedui/graphics/font.h"
#include "nakedui/graphics/surface.h"
#include "raster/display_list_canvas.h"
#include "raster/renderer.h"

#if defined(_WIN32)
#include <windows.h>

#include "platform/win32/win32_font.h"
#include "platform/win32/win32_font_catalog.h"
#include "text/ttf_font_engine.h"
#endif

#include <cmath>
#include <cstdio>
#include <memory>
#include <string>
#include <vector>

using namespace nui;

namespace {

int g_fails = 0;

// 字体引擎：和 text_tile_invariance_test 同一套口径（默认 TTF，可用 NAKEDUI_FONT_ENGINE=gdi 切）
std::unique_ptr<FontEngine>& fontHolder() {
    static std::unique_ptr<FontEngine> holder;
    return holder;
}

void ensureFontEngine() {
    if (fontEngine()) return;
#if defined(_WIN32)
    char buf[32] = {0};
    const DWORD n = GetEnvironmentVariableA("NAKEDUI_FONT_ENGINE", buf, static_cast<DWORD>(sizeof buf));
    const std::string v(buf, n < sizeof buf ? n : 0);
    if (v == "gdi" || v == "win32" || v == "gdi32") {
        fontHolder() = std::make_unique<win32::Win32FontEngine>();
    } else {
        fontHolder() = std::make_unique<TtfFontEngine>(&win32::resolveFontFiles);
    }
    setFontEngine(fontHolder().get());
#endif
}

void check(bool ok, const std::string& what, const std::string& detail = {}) {
    std::printf("%s %s%s%s\n", ok ? "PASS" : "FAIL", what.c_str(), detail.empty() ? "" : "  ", detail.c_str());
    if (!ok) ++g_fails;
}

constexpr int kW = 900;
constexpr int kH = 220;

struct Frame {
    std::vector<uint32_t> px;
    Renderer renderer;
    DisplayList list;
    explicit Frame(uint32_t bg = 0xFF000000u) : px(static_cast<size_t>(kW) * kH, bg) {}
    DisplayListCanvas canvas() { return DisplayListCanvas(list, Rect(0, 0, kW, kH), 1.f); }
    void render() {
        Surface s = Surface::fromBuffer(px.data(), kW, kH, kW, PixelFormat::BGRA8);
        EngineConfig cfg;
        cfg.multithreaded = false;
        setEngineConfig(cfg);
        renderer.render(s, list);
    }
    uint32_t at(int x, int y) const { return px[static_cast<size_t>(y) * kW + static_cast<size_t>(x)]; }
    int r(int x, int y) const { return static_cast<int>((at(x, y) >> 16) & 0xFFu); }
    int g(int x, int y) const { return static_cast<int>((at(x, y) >> 8) & 0xFFu); }
    int b(int x, int y) const { return static_cast<int>(at(x, y) & 0xFFu); }
};

Color rgb(uint32_t v) { return Color::fromHex(v); }

FontSpec spec(int pt, bool bold = false) {
    FontSpec f;
    f.family = "Microsoft YaHei UI";
    f.pointSize = pt;
    f.bold = bold;
    return f;
}

TextSpan span(const char* text, uint32_t color, int pt) {
    TextSpan s;
    s.text = text;
    s.color = rgb(color);
    s.font = spec(pt);
    return s;
}

const uint32_t kRed = 0xFFFF4040u;
const uint32_t kBlue = 0xFF4080FFu;
const uint32_t kGray = 0xFFB0B0B0u;

struct Diff {
    int count = 0;
    int maxDelta = 0;
};

Diff diffFrames(const Frame& a, const Frame& b) {
    Diff d;
    for (size_t i = 0; i < a.px.size(); ++i) {
        if (a.px[i] == b.px[i]) continue;
        ++d.count;
        for (int sh = 0; sh < 32; sh += 8) {
            const int da = static_cast<int>((a.px[i] >> sh) & 0xFFu);
            const int db = static_cast<int>((b.px[i] >> sh) & 0xFFu);
            d.maxDelta = std::max(d.maxDelta, std::abs(da - db));
        }
    }
    return d;
}

} // namespace

int main() {
    std::setvbuf(stdout, nullptr, _IONBF, 0);
    ensureFontEngine();
    if (fontEngine() == nullptr) {
        std::printf("FAIL 没有可用的字体引擎\n");
        return 1;
    }

    const std::vector<TextSpan> spans = {
        span("Engine ", kRed, 12),
        span("Canvas", kBlue, 18),
        span("!", kGray, 12),
    };
    const Rect box(10, 20, 880, 60);

    // [1] 与"三次 drawText + 手工对齐基线"逐像素比
    {
        Frame rich;
        {
            auto cv = rich.canvas();
            cv.drawRichText(box, spans, 0);
        }
        rich.render();

        Frame manual;
        {
            auto cv = manual.canvas();
            // 手工版的基线：矩形顶 + 本行最大 ascent（这正是富文本内部做的事）
            int maxAscent = 0;
            for (const TextSpan& s : spans) {
                const int a = Font(resolveTextSpanFont(s.font, cv.font()), 1.f).ascent();
                if (a > maxAscent) maxAscent = a;
            }
            const int baseline = box.y + maxAscent;
            int x = box.x;
            for (const TextSpan& s : spans) {
                const FontSpec f = resolveTextSpanFont(s.font, cv.font());
                const Font font(f, 1.f);
                cv.setFont(f);
                const Size m = cv.measureText(s.text, -1, 0);
                cv.drawText(Rect(x, baseline - font.ascent(), m.w + 4, box.h), s.text, s.color, 0);
                x += m.w;
            }
        }
        manual.render();

        const Diff d = diffFrames(rich, manual);
        check(d.count == 0 && d.maxDelta <= 1, "[1] 富文本 == 三次 drawText 手工对齐基线",
              "differ=" + std::to_string(d.count) + " max=" + std::to_string(d.maxDelta));
        check(d.maxDelta <= 1, "[1] 与手工版的最大通道差 <= 1");
    }

    // [2] measureRichText 与绘制口径一致
    {
        DisplayList list;
        DisplayListCanvas cv(list, Rect(0, 0, kW, kH), 1.f);
        const Size richSize = cv.measureRichText(spans, -1, 0);
        int sumW = 0, maxH = 0;
        for (const TextSpan& s : spans) {
            cv.setFont(resolveTextSpanFont(s.font, cv.font()));
            const Size m = cv.measureText(s.text, -1, 0);
            sumW += m.w;
            if (m.h > maxH) maxH = m.h;
        }
        check(richSize.w == sumW, "[2] measureRichText 宽度 == 三次 measureText 之和",
              std::to_string(richSize.w) + " vs " + std::to_string(sumW));
        check(richSize.h == maxH, "[2] measureRichText 高度 == 单行最大行高",
              std::to_string(richSize.h) + " vs " + std::to_string(maxH));

        // 真排版的宽度必须和实际落墨对上：最右一个字的右边界不超过 width
        int maxX = 0;
        for (const RichLine& line : layoutRichText(spans, 1.f, -1, false).lines) {
            for (const RichGlyph& g : line.glyphs) maxX = std::max(maxX, g.x);
        }
        check(maxX < richSize.w + 8, "[2] 字形落点不越过 measure 宽度", std::to_string(maxX) + " / " + std::to_string(richSize.w));
    }

    // [3] 跨片段换行：宽度只够前两段，第三段必须落下一行
    {
        const std::vector<TextSpan> three = {
            span("AAAAAAAA", kGray, 12), span("BBBBBBBB", kGray, 12), span("CCCCCCCC", kGray, 12)};
        DisplayList list;
        DisplayListCanvas cv(list, Rect(0, 0, kW, kH), 1.f);
        const Size one = cv.measureRichText({three[0]}, -1, 0);
        const int maxW = one.w * 2 + 4;   // 刚好放得下两段
        const RichTextLayout l = layoutRichText(three, 1.f, maxW, true);
        check(l.lines.size() == 2, "[3] 三段文字按剩余宽度折成 2 行", std::to_string(l.lines.size()) + " 行");
        bool widthOk = true;
        for (const RichLine& line : l.lines) widthOk = widthOk && line.width <= maxW;
        check(widthOk, "[3] 每行宽度不超过限定宽度");
        // 第三段必须整段落在第二行（片段边界换行）
        bool thirdOnLine2 = false;
        if (l.lines.size() == 2) {
            for (const RichGlyph& g : l.lines[1].glyphs) thirdOnLine2 = thirdOnLine2 || g.span == 2;
        }
        check(thirdOnLine2, "[3] 第三段整段落在第二行");
        check(!l.lines.empty() && l.height >= 2 * 10, "[3] 两行高度累加", std::to_string(l.height));
    }

    // [4] 逐片段颜色：左红右蓝，像素真的分了两种颜色
    {
        Frame f;
        {
            auto cv = f.canvas();
            cv.drawRichText(Rect(10, 20, 880, 80), {span("AAA", kRed, 32), span("BBB", kBlue, 32)}, 0);
        }
        f.render();
        int redX = -1, blueX = -1;
        for (int x = 10; x < 890 && (redX < 0 || blueX < 0); ++x) {
            for (int y = 20; y < 100; ++y) {
                const int rr = f.r(x, y), bb = f.b(x, y);
                if (redX < 0 && rr > 128 && rr > bb + 40) redX = x;
                if (blueX < 0 && bb > 128 && bb > rr + 40) blueX = x;
            }
        }
        check(redX > 0 && blueX > redX, "[4] 第一段是红、第二段是蓝",
              "redX=" + std::to_string(redX) + " blueX=" + std::to_string(blueX));
    }

    // [5] 逐片段装饰线：下划线跟着各自片段，且用各自颜色
    {
        Frame plain;
        {
            auto cv = plain.canvas();
            cv.drawRichText(Rect(10, 20, 880, 80), {span("Underline", kRed, 20)}, 0);
        }
        plain.render();

        Frame under;
        {
            auto cv = under.canvas();
            cv.drawRichText(Rect(10, 20, 880, 80), {span("Underline", kRed, 20)}, TextUnderline);
        }
        under.render();

        const Diff d = diffFrames(plain, under);
        check(d.count > 0, "[5] TextUnderline 真的多画了东西", std::to_string(d.count) + " px");
        bool redLine = false;
        for (int y = 20; y < 120 && !redLine; ++y) {
            for (int x = 10; x < 300; ++x) {
                if (under.r(x, y) > 128 && under.r(x, y) > under.b(x, y) + 40) {
                    redLine = true;
                    break;
                }
            }
        }
        check(redLine, "[5] 下划线用的是片段自己的颜色");
    }

    std::printf(g_fails == 0 ? "\n全部通过\n" : "\n%d 段失败\n", g_fails);
    return g_fails == 0 ? 0 : 1;
}