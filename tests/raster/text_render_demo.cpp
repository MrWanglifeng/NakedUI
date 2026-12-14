// 文本渲染样例：把自研字体引擎的几条能力画成一页图，落成 PNG 便于人眼验收。
// 覆盖：CJK 排版、字距（AV/To）、连字（fi/fl）、合成粗体、COLR 彩色字形。
// 用法：text_render_demo [输出.png]
//       text_render_demo sharpness [输出.png]   —— 小字清晰度四档对比页
#include "platform/win32/win32_font_catalog.h"
#include "nakedui/graphics/display_list.h"
#include "nakedui/graphics/font.h"
#include "nakedui/graphics/surface.h"
#include "raster/display_list_canvas.h"
#include "raster/renderer.h"
#include "raster/text_tuning.h"
#include "text/ttf_font_engine.h"

#include <cmath>
#include <cstdio>
#include <cstring>
#include <string>
#include <vector>

using namespace nui;

namespace {

// ---- 最小 PNG 写出（未压缩 deflate 块 + CRC32）：样例图不需要压缩率，省掉 zlib 依赖 ----
uint32_t crcTable[256];
bool crcReady = false;

void initCrc() {
    if (crcReady) return;
    for (uint32_t n = 0; n < 256; ++n) {
        uint32_t c = n;
        for (int k = 0; k < 8; ++k) c = (c & 1) ? (0xEDB88320u ^ (c >> 1)) : (c >> 1);
        crcTable[n] = c;
    }
    crcReady = true;
}

uint32_t crc32(const uint8_t* data, size_t n, uint32_t crc = 0xFFFFFFFFu) {
    initCrc();
    for (size_t i = 0; i < n; ++i) crc = crcTable[(crc ^ data[i]) & 0xFF] ^ (crc >> 8);
    return crc;
}

void putU32(std::vector<uint8_t>& out, uint32_t v) {
    out.push_back(static_cast<uint8_t>(v >> 24));
    out.push_back(static_cast<uint8_t>(v >> 16));
    out.push_back(static_cast<uint8_t>(v >> 8));
    out.push_back(static_cast<uint8_t>(v));
}

void putChunk(std::vector<uint8_t>& out, const char* type, const std::vector<uint8_t>& body) {
    putU32(out, static_cast<uint32_t>(body.size()));
    const uint32_t start = static_cast<uint32_t>(out.size());
    out.insert(out.end(), type, type + 4);
    out.insert(out.end(), body.begin(), body.end());
    const uint32_t c = crc32(out.data() + start, out.size() - start) ^ 0xFFFFFFFFu;
    putU32(out, c);
}

bool writePng(const char* path, const uint32_t* pixels, int w, int h) {
    // 原始扫描线：filter 0 + RGB（丢掉 alpha，样例图不透明）
    std::vector<uint8_t> raw;
    raw.reserve(static_cast<size_t>(h) * (1 + static_cast<size_t>(w) * 3));
    for (int y = 0; y < h; ++y) {
        raw.push_back(0);
        for (int x = 0; x < w; ++x) {
            const uint32_t p = pixels[y * w + x];
            raw.push_back(static_cast<uint8_t>((p >> 16) & 0xFF));
            raw.push_back(static_cast<uint8_t>((p >> 8) & 0xFF));
            raw.push_back(static_cast<uint8_t>(p & 0xFF));
        }
    }
    // zlib：header + 若干个 stored 块 + adler32
    std::vector<uint8_t> z;
    z.push_back(0x78);
    z.push_back(0x01);
    size_t pos = 0;
    while (pos < raw.size()) {
        const size_t n = std::min<size_t>(65535, raw.size() - pos);
        z.push_back(static_cast<uint8_t>(pos + n >= raw.size() ? 1 : 0));  // BFINAL
        z.push_back(static_cast<uint8_t>(n & 0xFF));
        z.push_back(static_cast<uint8_t>((n >> 8) & 0xFF));
        z.push_back(static_cast<uint8_t>(~n & 0xFF));
        z.push_back(static_cast<uint8_t>((~n >> 8) & 0xFF));
        z.insert(z.end(), raw.begin() + static_cast<long>(pos), raw.begin() + static_cast<long>(pos + n));
        pos += n;
    }
    uint32_t a = 1, b = 0;
    for (uint8_t byte : raw) {
        a = (a + byte) % 65521u;
        b = (b + a) % 65521u;
    }
    putU32(z, (b << 16) | a);

    std::vector<uint8_t> png = {0x89, 'P', 'N', 'G', 0x0D, 0x0A, 0x1A, 0x0A};
    std::vector<uint8_t> ihdr;
    putU32(ihdr, static_cast<uint32_t>(w));
    putU32(ihdr, static_cast<uint32_t>(h));
    ihdr.push_back(8);  // bit depth
    ihdr.push_back(2);  // color type: truecolor
    ihdr.push_back(0);
    ihdr.push_back(0);
    ihdr.push_back(0);
    putChunk(png, "IHDR", ihdr);
    putChunk(png, "IDAT", z);
    putChunk(png, "IEND", {});

    std::FILE* f = std::fopen(path, "wb");
    if (f == nullptr) return false;
    const size_t written = std::fwrite(png.data(), 1, png.size(), f);
    std::fclose(f);
    return written == png.size();
}

// 竖排演示：左横排、右竖排同一段文字，竖排走 TextVertical（vhea 字高推进 + vert/vrt2 标点）
void renderVerticalPage(const std::string& outPath) {
    const int W = 760;
    const int H = 300;
    std::vector<uint32_t> pixels(static_cast<size_t>(W) * H, 0xFFFFFFFFu);
    Surface surface = Surface::fromBuffer(pixels.data(), W, H, W, PixelFormat::BGRA8);
    surface.clip = Rect(0, 0, W, H);
    DisplayList list;
    DisplayListCanvas canvas(list, Rect(0, 0, W, H), 1.f);

    FontSpec title;
    title.family = "Microsoft YaHei";
    title.pointSize = 14;
    title.bold = true;
    canvas.setFont(title);
    canvas.drawText(Rect(16, 10, W - 32, 22), "竖排排版：vhea/vmtx 字高推进 + vert/vrt2 标点替换", Color(24, 32, 44, 255), 0);

    FontSpec label;
    label.family = "Microsoft YaHei";
    label.pointSize = 11;
    canvas.setFont(label);
    canvas.drawText(Rect(16, 36, 240, 16), "横排（对照）", Color(150, 156, 166, 255), 0);

    FontSpec body;
    body.family = "Microsoft YaHei";
    body.pointSize = 15;
    canvas.setFont(body);
    const std::string text = "《管道设计手册》2026：公称直径 DN100，壁厚 6.02mm。";
    canvas.drawText(Rect(16, 56, 220, 150), text, Color(24, 32, 44, 255), TextWordWrap);

    // 竖排：四条参考列线，方便肉眼确认"列宽 = 行高"和换列位置
    const int colX = 300;
    const int colW = 30;
    canvas.fillRect(Rect(colX, 56, colW * 4, 210), Color(248, 249, 251, 255));
    for (int i = 0; i <= 4; ++i) {
        canvas.drawLine(Point(colX + i * colW, 56), Point(colX + i * colW, 266), Color(228, 231, 236, 255), 1);
    }

    canvas.setFont(label);
    canvas.drawText(Rect(colX, 36, 300, 16), "竖排（TextVertical，列高 210 自动换列）",
                    Color(150, 156, 166, 255), 0);

    canvas.setFont(body);
    canvas.drawText(Rect(colX + 2, 56, colW * 4 - 4, 210), text, Color(24, 32, 44, 255),
                    TextVertical | TextWordWrap | TextClip);

    // 拉丁/数字在竖排里保持正立，不做 90° 旋转
    FontSpec latin;
    latin.family = "Calibri";
    latin.pointSize = 15;
    canvas.setFont(latin);
    canvas.drawText(Rect(colX + colW * 4 + 24, 56, 40, 210), "DN100 PN16", Color(24, 32, 44, 255),
                    TextVertical | TextClip);

    Renderer renderer;
    renderer.render(surface, list);

    if (!writePng(outPath.c_str(), pixels.data(), W, H)) {
        std::printf("写 PNG 失败：%s\n", outPath.c_str());
        return;
    }
    std::printf("已输出 %s（%dx%d，%zu 条图元）\n", outPath.c_str(), W, H, renderer.lastPrimitiveCount());
}

// Bidi + UAX#14 演示：右起段落自动右对齐、RTL 单元内部视觉反序、CJK 避头尾
void renderBidiPage(const std::string& outPath) {
    const int W = 760;
    const int H = 430;
    std::vector<uint32_t> pixels(static_cast<size_t>(W) * H, 0xFFFFFFFFu);
    Surface surface = Surface::fromBuffer(pixels.data(), W, H, W, PixelFormat::BGRA8);
    surface.clip = Rect(0, 0, W, H);
    DisplayList list;
    DisplayListCanvas canvas(list, Rect(0, 0, W, H), 1.f);

    FontSpec title;
    title.family = "Microsoft YaHei";
    title.pointSize = 14;
    title.bold = true;
    canvas.setFont(title);
    canvas.drawText(Rect(16, 10, W - 32, 22),
                   "双向文本与断行：UAX#9 段落/单元重排 + UAX#14 避头尾", Color(24, 32, 44, 255), 0);

    FontSpec label;
    label.family = "Microsoft YaHei";
    label.pointSize = 11;
    canvas.setFont(label);

    // 三段：希伯来 / 阿拉伯 / 中英混排，都画在同样的淡框里，方便看起笔边
    struct Row {
        const char* caption;
        const char* family;
        const char* text;
        int boxW;
        int lines;
    };
    const Row rows[] = {
        {"希伯来（RTL，右起段自动右对齐）", "Tahoma",
         "\xD7\xA9\xD7\x9C\xD7\x95\xD7\x9D 2026 \xD7\x9E\xD7\x93\xD7\xA8\xD7\x99\xD7\x9A 42", W - 32, 2},
        {"阿拉伯（RTL，暂为孤立形）", "Tahoma",
         "\xD9\x85\xD8\xB1\xD8\xAD\xD8\xA8\xD8\xA7 DN100 \xD8\xAE\xD8\xB7 6.02mm", W - 32, 2},
        {"中英混排（LTR，窄列多行：标点不落行首、括号不落行尾）", "Microsoft YaHei",
         "管道设计：中文，标点不能在行首；句号。也不能。（括号像这样）不能起行。", 300, 4},
        {"同段文字（宽列对照）", "Microsoft YaHei",
         "管道设计：中文，标点不能在行首；句号。也不能。（括号像这样）不能起行。", W - 32, 2},
    };

    int y = 48;
    for (const Row& r : rows) {
        const Rect box(16, y, r.boxW, 22 * r.lines);
        canvas.fillRect(Rect(box.x, box.y, box.w, 1), Color(228, 231, 236, 255));
        canvas.setFont(label);
        canvas.drawText(Rect(box.x, box.y - 18, box.w, 16), r.caption, Color(150, 156, 166, 255), 0);

        FontSpec body;
        body.family = r.family;
        body.pointSize = 15;
        canvas.setFont(body);
        // 不给对齐标志：RTL 段落由渲染器按右对齐落笔，LTR 仍靠左
        canvas.drawText(Rect(box.x + 6, box.y + 8, box.w - 12, 22 * r.lines), r.text,
                        Color(24, 32, 44, 255), TextWordWrap);
        y += 22 * r.lines + 18;
    }

    Renderer renderer;
    renderer.render(surface, list);

    if (!writePng(outPath.c_str(), pixels.data(), W, H)) {
        std::printf("写 PNG 失败：%s\n", outPath.c_str());
        return;
    }
    std::printf("已输出 %s（%dx%d，%zu 条图元）\n", outPath.c_str(), W, H, renderer.lastPrimitiveCount());
}

// 命中测试/光标/选区演示：选区高亮 + 插入点竖线，LTR / 多行 / RTL 各一段
void renderCaretPage(const std::string& outPath) {
    const int W = 760;
    const int H = 320;
    std::vector<uint32_t> pixels(static_cast<size_t>(W) * H, 0xFFFFFFFFu);
    Surface surface = Surface::fromBuffer(pixels.data(), W, H, W, PixelFormat::BGRA8);
    surface.clip = Rect(0, 0, W, H);
    DisplayList list;
    DisplayListCanvas canvas(list, Rect(0, 0, W, H), 1.f);

    FontSpec title;
    title.family = "Microsoft YaHei";
    title.pointSize = 14;
    title.bold = true;
    canvas.setFont(title);
    canvas.drawText(Rect(16, 10, W - 32, 22), "命中测试 / 光标 / 选区：插入点表在排版阶段生成",
                   Color(24, 32, 44, 255), 0);

    FontSpec label;
    label.family = "Microsoft YaHei";
    label.pointSize = 11;

    struct Case {
        const char* caption;
        const char* family;
        int size;
        Rect box;
        const char* text;
        int selBegin;
        int selEnd;
        int caret;
        int flags;
    };
    const Case cases[] = {
        {"单行：选中「设计手册 Pip」，光标在选区尾", "Microsoft YaHei", 16, Rect(16, 56, W - 32, 26),
         "管道设计手册 PipeDraw 2026", 2, 9, 9, 0},
        {"多行（宽 320，自动换行）：选区跨三行，整行选满不缩进", "Microsoft YaHei", 16, Rect(16, 132, 320, 70),
         "中文混排：选择一段跨行文字，句号。不能落行首。", 3, 14, 3, TextWordWrap},
        {"RTL（希伯来）：行首在右边，下标 0 的光标在右端", "Tahoma", 16, Rect(16, 240, W - 32, 26),
         "\xD7\xA9\xD7\x9C\xD7\x95\xD7\x9D \xD7\xA2\xD7\x95\xD7\x9C\xD7\x9D 2026", 0, 4, 0, 0},
    };

    for (const Case& c : cases) {
        canvas.setFont(label);
        canvas.drawText(Rect(c.box.x, c.box.y - 20, c.box.w, 16), c.caption, Color(150, 156, 166, 255), 0);

        FontSpec spec;
        spec.family = c.family;
        spec.pointSize = c.size;
        const Font font(spec, 1.f);
        if (!font.valid()) continue;
        const TextLayout layout = layoutText(c.text, font, c.box.w, (c.flags & TextWordWrap) != 0);
        const int lh = layout.lineHeight > 0 ? layout.lineHeight : font.lineHeight();

        // 选区先画（文字盖在上面）；RTL 行没有显式对齐时渲染器按右对齐落笔，这里跟着补偏移
        auto lineOffset = [&](int lineIdx) {
            const int k = std::min(lineIdx, static_cast<int>(layout.lines.size()) - 1);
            const float base = static_cast<float>(c.box.x);
            if (layout.rtl && k >= 0) return base + static_cast<float>(c.box.w - layout.lines[static_cast<std::size_t>(k)].width);
            return base;
        };
        for (const Rect& r : selectionRects(layout, c.selBegin, c.selEnd)) {
            const int lineIdx = lh > 0 ? r.y / lh : 0;
            canvas.fillRect(Rect(static_cast<int>(std::lround(lineOffset(lineIdx))) + r.x, c.box.y + r.y, r.w, r.h),
                            Color(198, 219, 246, 255));
        }
        const Rect cr = caretRect(layout, c.caret);
        const int crLine = lh > 0 ? cr.y / lh : 0;
        canvas.fillRect(Rect(static_cast<int>(std::lround(lineOffset(crLine))) + cr.x, c.box.y + cr.y, 1, cr.h),
                        Color(30, 110, 210, 255));

        canvas.setFont(spec);
        canvas.drawText(c.box, c.text, Color(24, 32, 44, 255), c.flags);
    }

    Renderer renderer;
    renderer.render(surface, list);

    if (!writePng(outPath.c_str(), pixels.data(), W, H)) {
        std::printf("写 PNG 失败：%s\n", outPath.c_str());
        return;
    }
    std::printf("已输出 %s（%dx%d，%zu 条图元）\n", outPath.c_str(), W, H, renderer.lastPrimitiveCount());
}

} // namespace

namespace {

struct BandVariant {
    const char* label;
    TextTuning tuning;
};

// 小字清晰度对比：同一段文字用四组微调参数各画一遍，并量"软边像素"占比。
// 软边占比越低，边缘越干净；实心像素数会随笔画量化略减（更细）。
void renderSharpnessPage(const std::string& outPath) {
    const int W = 760;
    const int BAND = 96;
    const int bands = 4;
    const int H = BAND * bands + 6;

    const TextTuning base = textTuning();
    std::vector<BandVariant> variants;
    {
        TextTuning t = base;
        t.hStemAlign = false;
        variants.push_back({"A 现状：竖笔吸附 + 1/4px 亚像素", t});
        t.hStemAlign = true;
        variants.push_back({"B 加横笔吸附", t});
        t.subpixel = false;
        variants.push_back({"C 再加整数落笔（关亚像素）", t});
        t.stemWidthQuantize = true;
        variants.push_back({"D 再加笔画宽度量化（1.3px→1px）", t});
    }

    std::vector<uint32_t> page(static_cast<size_t>(W) * H, 0xFFFFFFFFu);
    std::vector<uint32_t> band(static_cast<size_t>(W) * BAND, 0xFFFFFFFFu);
    const uint32_t ink = 0x18202Cu;  // Color(24,32,44)

    for (int bi = 0; bi < bands; ++bi) {
        std::fill(band.begin(), band.end(), 0xFFFFFFFFu);
        Surface surface = Surface::fromBuffer(band.data(), W, BAND, W, PixelFormat::BGRA8);
        surface.clip = Rect(0, 0, W, BAND);
        DisplayList list;
        DisplayListCanvas canvas(list, Rect(0, 0, W, BAND), 1.f);
        setTextTuning(variants[bi].tuning);

        FontSpec lab;
        lab.family = "Microsoft YaHei";
        lab.pointSize = 12;
        canvas.setFont(lab);
        canvas.drawText(Rect(16, 4, W - 32, 18), variants[bi].label, Color(150, 156, 166, 255), 0);

        FontSpec body;
        body.family = "Microsoft YaHei";
        body.pointSize = 13;
        canvas.setFont(body);
        canvas.drawText(Rect(16, 24, W - 32, 20),
                        "管道设计参数表 2026：公称直径 DN100 壁厚 6.02mm 材质 20# 碳钢", Color(24, 32, 44, 255), 0);

        FontSpec small;
        small.family = "Microsoft YaHei";
        small.pointSize = 12;
        canvas.setFont(small);
        canvas.drawText(Rect(16, 48, W - 32, 18),
                        "12px 小字：阀门／法兰／垫片 密封面 RF 压力等级 CL300 Handgloves", Color(24, 32, 44, 255), 0);

        FontSpec latin;
        latin.family = "Calibri";
        latin.pointSize = 14;
        canvas.setFont(latin);
        canvas.drawText(Rect(16, 68, W - 32, 20),
                        "abcdefghijklm ABCDEFG 0123456789  e-mail: pipe@example.com", Color(24, 32, 44, 255), 0);

        Renderer renderer;
        renderer.render(surface, list);

        // 纯白=背景，纯字色=实心笔画，其余=半覆盖软边；haze 统计"中间灰"（视觉上就是糊）
        int soft = 0;
        int solid = 0;
        int haze = 0;
        for (int y = 22; y < BAND; ++y) {
            for (int x = 0; x < W; ++x) {
                const uint32_t p = band[static_cast<size_t>(y) * W + static_cast<size_t>(x)] & 0xFFFFFFu;
                if (p == 0xFFFFFFu) continue;
                const int r = static_cast<int>((p >> 16) & 0xFF);
                if (r >= 64 && r <= 224) ++haze;
                if (p == ink) {
                    ++solid;
                } else {
                    ++soft;
                }
            }
        }
        std::printf("%-40s solid=%5d soft=%5d softRatio=%5.1f%% haze=%5d\n", variants[bi].label, solid, soft,
                    (solid + soft) > 0 ? 100.0 * soft / (solid + soft) : 0.0, haze);

        for (int y = 0; y < BAND; ++y) {
            std::memcpy(&page[static_cast<size_t>(bi * BAND + y) * W], &band[static_cast<size_t>(y) * W],
                        sizeof(uint32_t) * static_cast<size_t>(W));
        }
    }
    setTextTuning(base);
    if (!writePng(outPath.c_str(), page.data(), W, H)) {
        std::printf("写 PNG 失败：%s\n", outPath.c_str());
        return;
    }
    std::printf("已输出 %s（%dx%d，四档对比）\n", outPath.c_str(), W, H);

    // 再出一张 3 倍最近邻放大的局部图：小字差异在原始像素下看不出来
    const int zoom = 3;
    const int cx = 16;
    const int cy = 22;
    const int cw = 220;
    const int ch = 64;
    const int ZW = cw * zoom;
    const int ZH = ch * zoom * bands + 4 * bands;
    std::vector<uint32_t> zpage(static_cast<size_t>(ZW) * ZH, 0xFFFFFFFFu);
    for (int bi = 0; bi < bands; ++bi) {
        for (int y = 0; y < ch * zoom; ++y) {
            const int sy = bi * BAND + cy + y / zoom;
            for (int x = 0; x < cw * zoom; ++x) {
                const int sx = cx + x / zoom;
                zpage[static_cast<size_t>(bi * (ch * zoom + 4) + y) * ZW + static_cast<size_t>(x)] =
                    page[static_cast<size_t>(sy) * W + static_cast<size_t>(sx)];
            }
        }
    }
    std::string zPath = outPath;
    const size_t dot = zPath.rfind(".png");
    if (dot != std::string::npos) {
        zPath = zPath.substr(0, dot) + "_zoom.png";
    } else {
        zPath += "_zoom.png";
    }
    if (writePng(zPath.c_str(), zpage.data(), ZW, ZH)) {
        std::printf("已输出 %s（%dx%d，3 倍放大）\n", zPath.c_str(), ZW, ZH);
    }
}

// 下划线 / 删除线：位置与粗细取自字体（post / OS/2），顺带对照微软雅黑与 Arial
void renderDecorationPage(const std::string& outPath) {
    const int W = 760;
    const int H = 540;
    std::vector<uint32_t> pixels(static_cast<size_t>(W) * H, 0xFFFFFFFFu);
    Surface surface = Surface::fromBuffer(pixels.data(), W, H, W, PixelFormat::BGRA8);
    surface.clip = Rect(0, 0, W, H);
    DisplayList list;
    DisplayListCanvas canvas(list, Rect(0, 0, W, H), 1.f);

    FontSpec title;
    title.family = "Microsoft YaHei";
    title.pointSize = 14;
    title.bold = true;
    canvas.setFont(title);
    canvas.drawText(Rect(16, 10, W - 32, 22), "文本装饰线：位置/粗细取自 post 与 OS/2，随字号缩放",
                   Color(24, 32, 44, 255), 0);

    struct Row {
        const char* caption;
        const char* family;
        int pointSize;
        const char* text;
        int flags;
    };
    const Row rows[] = {
        {"无装饰（对照）", "Microsoft YaHei", 22, "管道设计手册 PipeDraw 2026", 0},
        {"下划线（post.underline*）", "Microsoft YaHei", 22, "管道设计手册 PipeDraw 2026", TextUnderline},
        {"删除线（OS/2.yStrikeout*）", "Microsoft YaHei", 22, "管道设计手册 PipeDraw 2026", TextStrikeOut},
        {"两者同开", "Microsoft YaHei", 22, "管道设计手册 PipeDraw 2026", TextUnderline | TextStrikeOut},
        {"12pt 小字（线自动保 1px）", "Microsoft YaHei", 12, "DN100 PN16 壁厚 6.02mm", TextUnderline},
        {"40pt 大字（线跟着变粗）", "Microsoft YaHei", 40, "DN100", TextUnderline | TextStrikeOut},
        {"Arial（另一套度量）", "Arial", 22, "Pressure Rating PN16", TextUnderline},
        {"分散对齐也盖满", "Microsoft YaHei", 18, "甲乙丙丁", TextUnderline | TextJustify},
    };

    int y = 42;
    for (const Row& r : rows) {
        FontSpec cap;
        cap.family = "Microsoft YaHei";
        cap.pointSize = 11;
        canvas.setFont(cap);
        canvas.drawText(Rect(16, y, 260, 16), r.caption, Color(140, 148, 160, 255), 0);

        FontSpec body;
        body.family = r.family;
        body.pointSize = r.pointSize;
        canvas.setFont(body);
        const Font probe(body, 1.f);
        const int lh = probe.valid() ? probe.lineHeight() : r.pointSize * 2;
        canvas.drawText(Rect(16, y + 16, W - 32, lh + 24), r.text, Color(20, 28, 40, 255), r.flags);
        y += 22 + lh;
    }

    Renderer renderer;
    renderer.render(surface, list);
    if (writePng(outPath.c_str(), pixels.data(), W, H)) {
        std::printf("已输出 %s（%dx%d，%zu 条图元）\n", outPath.c_str(), W, H, renderer.lastPrimitiveCount());
    }
}

// 阿拉伯连写 / 镜像括号 / 泰文断词 / 国旗 emoji：一页看四件事
void renderScriptPage(const std::string& outPath) {
    const int W = 820;
    const int H = 470;
    std::vector<uint32_t> pixels(static_cast<size_t>(W) * H, 0xFFFFFFFFu);
    Surface surface = Surface::fromBuffer(pixels.data(), W, H, W, PixelFormat::BGRA8);
    surface.clip = Rect(0, 0, W, H);
    DisplayList list;
    DisplayListCanvas canvas(list, Rect(0, 0, W, H), 1.f);

    FontSpec title;
    title.family = "Microsoft YaHei";
    title.pointSize = 14;
    title.bold = true;
    canvas.setFont(title);
    canvas.drawText(Rect(16, 10, W - 32, 22), "复杂脚本：阿拉伯连写 · L4 镜像 · 泰文断词 · RI 配对",
                   Color(24, 32, 44, 255), 0);

    struct Row {
        const char* caption;
        const char* family;
        int pointSize;
        const char* text;
        int boxWidth;
        int flags;
    };
    const Row rows[] = {
        {"阿拉伯整句（init/medi/fina）", "Tahoma", 28, "السلام عليكم", W - 320, 0},
        {"同一字母：词首 / 词中 / 词尾 / 孤立", "Tahoma", 28, "ببب بب ب", W - 320, 0},
        {"RTL 段里的括号（L4 镜像）", "Tahoma", 24, "الإصدار (v2.6) جاهز", W - 320, 0},
        {"希伯来 + 连字符（LB21a 不在连字符后断）", "Tahoma", 22, "שלום-עולם", W - 320, 0},
        {"泰文窄框（按字断 + 前置元音粘连）", "Tahoma", 22, "ภาษาไทยประเทศไทย", 190, TextWordWrap},
        {"彩色 emoji（COLR/CBDT 路径）", "Segoe UI Emoji", 26, "😀🚀🎨", W - 320, 0},
    };

    int y = 44;
    for (const Row& r : rows) {
        FontSpec cap;
        cap.family = "Microsoft YaHei";
        cap.pointSize = 11;
        canvas.setFont(cap);
        canvas.drawText(Rect(16, y + 8, 290, 18), r.caption, Color(140, 148, 160, 255), 0);

        FontSpec body;
        body.family = r.family;
        body.pointSize = r.pointSize;
        canvas.setFont(body);
        const Font probe(body, 1.f);
        const int lh = probe.valid() ? probe.lineHeight() : r.pointSize * 2;
        // 窄框那几行要看换行效果，行高按三行留
        const int boxH = (r.boxWidth < W - 320) ? lh * 3 : lh + 8;
        canvas.drawText(Rect(310, y, r.boxWidth, boxH), r.text, Color(20, 28, 40, 255), r.flags);
        y += (r.boxWidth < W - 320 ? lh * 3 : lh) + 24;
    }

    Renderer renderer;
    renderer.render(surface, list);
    if (writePng(outPath.c_str(), pixels.data(), W, H)) {
        std::printf("已输出 %s（%dx%d，%zu 条图元）\n", outPath.c_str(), W, H, renderer.lastPrimitiveCount());
    }
}

// 可变字体轴：同一族不同 wght/opsz，笔画与字面宽度的变化
void renderVariablePage(const std::string& outPath) {
    const int W = 760;
    const int H = 620;
    std::vector<uint32_t> pixels(static_cast<size_t>(W) * H, 0xFFFFFFFFu);
    Surface surface = Surface::fromBuffer(pixels.data(), W, H, W, PixelFormat::BGRA8);
    surface.clip = Rect(0, 0, W, H);
    DisplayList list;
    DisplayListCanvas canvas(list, Rect(0, 0, W, H), 1.f);

    FontSpec title;
    title.family = "Microsoft YaHei";
    title.pointSize = 14;
    title.bold = true;
    canvas.setFont(title);
    canvas.drawText(Rect(16, 10, W - 32, 22), "可变字体轴：FontSpec.axes 走 gvar/HVAR，不是合成加粗",
                   Color(24, 32, 44, 255), 0);

    struct Row {
        const char* caption;
        std::vector<FontAxis> axes;
        const char* text;
    };
    const Row rows[] = {
        {"默认实例（不带轴）", {}, "Sitka 管道设计 DN100"},
        {"wght 300（细）", {{"wght", 300.f}}, "Sitka 管道设计 DN100"},
        {"wght 400（正文字重）", {{"wght", 400.f}}, "Sitka 管道设计 DN100"},
        {"wght 550（半粗）", {{"wght", 550.f}}, "Sitka 管道设计 DN100"},
        {"wght 700（最粗）", {{"wght", 700.f}}, "Sitka 管道设计 DN100"},
        {"opsz 8（小字号光学尺寸）", {{"opsz", 8.f}}, "Pressure 16 bar, DN100"},
        {"opsz 27（大字号光学尺寸）", {{"opsz", 27.f}}, "Pressure 16 bar, DN100"},
    };

    int y = 44;
    for (const Row& r : rows) {
        FontSpec cap;
        cap.family = "Microsoft YaHei";
        cap.pointSize = 11;
        canvas.setFont(cap);
        canvas.drawText(Rect(16, y, 320, 16), r.caption, Color(140, 148, 160, 255), 0);

        FontSpec body;
        body.family = "Sitka";
        body.pointSize = 26;
        body.axes = r.axes;
        canvas.setFont(body);
        const Font probe(body, 1.f);
        const int lh = probe.valid() ? probe.lineHeight() : 40;
        canvas.drawText(Rect(16, y + 16, W - 32, lh + 20), r.text, Color(20, 28, 40, 255), 0);
        y += 22 + lh;
    }

    Renderer renderer;
    renderer.render(surface, list);
    if (writePng(outPath.c_str(), pixels.data(), W, H)) {
        std::printf("已输出 %s（%dx%d，%zu 条图元）\n", outPath.c_str(), W, H, renderer.lastPrimitiveCount());
    }
}

} // namespace

// 小字 hinting 对比：同一段文字，hinting 关 / 开 各三个字号，人眼直接比锐度
void renderHintPage(const std::string& outPath, TtfFontEngine& engine) {
    const int W = 760;
    const int BAND = 84;
    struct Row {
        const char* label;
        int px;
        bool on;
    };
    const Row rows[] = {
        {"11px · hinting 关（对照）", 11, false}, {"11px · hinting 开", 11, true},
        {"12px · hinting 关（对照）", 12, false}, {"12px · hinting 开", 12, true},
        {"14px · hinting 关（对照）", 14, false}, {"14px · hinting 开", 14, true},
    };
    const int bands = static_cast<int>(sizeof(rows) / sizeof(rows[0]));
    const int H = BAND * bands + 6;

    std::vector<uint32_t> page(static_cast<size_t>(W) * H, 0xFFFFFFFFu);
    std::vector<uint32_t> band(static_cast<size_t>(W) * BAND, 0xFFFFFFFFu);

    for (int bi = 0; bi < bands; ++bi) {
        std::fill(band.begin(), band.end(), 0xFFFFFFFFu);
        Surface surface = Surface::fromBuffer(band.data(), W, BAND, W, PixelFormat::BGRA8);
        surface.clip = Rect(0, 0, W, BAND);
        DisplayList list;
        DisplayListCanvas canvas(list, Rect(0, 0, W, BAND), 1.f);
        engine.setHintingEnabled(rows[bi].on);

        FontSpec lab;
        lab.family = "Microsoft YaHei";
        lab.pointSize = 12;
        canvas.setFont(lab);
        canvas.drawText(Rect(16, 4, W - 32, 18), rows[bi].label, Color(150, 156, 166, 255), 0);

        FontSpec cjk;
        cjk.family = "Microsoft YaHei";
        cjk.pointSize = rows[bi].px;
        canvas.setFont(cjk);
        canvas.drawText(Rect(16, 24, W - 32, rows[bi].px + 10),
                        "管道设计参数表：公称直径 DN100 壁厚 6.02mm 阀门法兰垫片", Color(24, 32, 44, 255), 0);

        FontSpec latin;
        latin.family = "Arial";
        latin.pointSize = rows[bi].px;
        canvas.setFont(latin);
        canvas.drawText(Rect(16, 50, W - 32, rows[bi].px + 12),
                        "Handgloves 0123456789  e-mail: pipe@example.com", Color(24, 32, 44, 255), 0);

        Renderer renderer;
        renderer.render(surface, list);

        int soft = 0, solid = 0;
        for (int y = 22; y < BAND; ++y) {
            for (int x = 0; x < W; ++x) {
                const uint32_t p = band[static_cast<size_t>(y) * W + static_cast<size_t>(x)] & 0xFFFFFFu;
                if (p == 0xFFFFFFu) continue;
                if (p == 0x18202Cu) ++solid; else ++soft;
            }
        }
        std::printf("%-34s solid=%5d soft=%5d softRatio=%5.1f%%\n", rows[bi].label, solid, soft,
                    (solid + soft) > 0 ? 100.0 * soft / (solid + soft) : 0.0);

        for (int y = 0; y < BAND; ++y) {
            std::memcpy(&page[static_cast<size_t>(bi * BAND + y) * W], &band[static_cast<size_t>(y) * W],
                        sizeof(uint32_t) * static_cast<size_t>(W));
        }
    }
    engine.setHintingEnabled(true);

    if (!writePng(outPath.c_str(), page.data(), W, H)) {
        std::printf("写 PNG 失败：%s\n", outPath.c_str());
        return;
    }
    std::printf("已输出 %s（%dx%d）\n", outPath.c_str(), W, H);

    // 3 倍最近邻放大：12px 那一对（第 2、3 段）的局部，人眼比小字锐度靠它
    const int zoom = 3;
    const int cx = 14, cy = 22, cw = 250, ch = 46;
    const int srcBands[2] = {2, 3};
    const int ZW = cw * zoom;
    const int ZH = ch * zoom * 2 + 4;
    std::vector<uint32_t> zpage(static_cast<size_t>(ZW) * ZH, 0xFFFFFFFFu);
    for (int k = 0; k < 2; ++k) {
        const int bi = srcBands[k];
        for (int y = 0; y < ch * zoom; ++y) {
            const int sy = bi * BAND + cy + y / zoom;
            for (int x = 0; x < cw * zoom; ++x) {
                const int sx = cx + x / zoom;
                zpage[static_cast<size_t>(k * (ch * zoom + 4) + y) * ZW + static_cast<size_t>(x)] =
                    page[static_cast<size_t>(sy) * W + static_cast<size_t>(sx)];
            }
        }
    }
    std::string zPath = outPath;
    const size_t dot = zPath.rfind(".png");
    zPath = dot == std::string::npos ? zPath + "_zoom.png" : zPath.substr(0, dot) + "_zoom.png";
    if (writePng(zPath.c_str(), zpage.data(), ZW, ZH)) {
        std::printf("已输出 %s（%dx%d，3 倍放大）\n", zPath.c_str(), ZW, ZH);
    }
}

int main(int argc, char** argv) {
    if (argc > 1 && std::strcmp(argv[1], "vertical") == 0) {
        const std::string out = argc > 2 ? argv[2] : "text_vertical.png";
        TtfFontEngine engine(&win32::resolveFontFiles);
        setFontEngine(&engine);
        renderVerticalPage(out);
        return 0;
    }
    if (argc > 1 && std::strcmp(argv[1], "caret") == 0) {
        const std::string out = argc > 2 ? argv[2] : "text_caret.png";
        TtfFontEngine engine(&win32::resolveFontFiles);
        setFontEngine(&engine);
        renderCaretPage(out);
        return 0;
    }
    if (argc > 1 && std::strcmp(argv[1], "variable") == 0) {
        const std::string out = argc > 2 ? argv[2] : "text_variable.png";
        TtfFontEngine engine(&win32::resolveFontFiles);
        setFontEngine(&engine);
        engine.addFontFile("C:\\Windows\\Fonts\\SitkaVF.ttf");
        renderVariablePage(out);
        return 0;
    }
    if (argc > 1 && std::strcmp(argv[1], "decoration") == 0) {
        const std::string out = argc > 2 ? argv[2] : "text_decoration.png";
        TtfFontEngine engine(&win32::resolveFontFiles);
        setFontEngine(&engine);
        renderDecorationPage(out);
        return 0;
    }
    if (argc > 1 && std::strcmp(argv[1], "bidi") == 0) {
        const std::string out = argc > 2 ? argv[2] : "text_bidi.png";
        TtfFontEngine engine(&win32::resolveFontFiles);
        setFontEngine(&engine);
        renderBidiPage(out);
        return 0;
    }
    if (argc > 1 && std::strcmp(argv[1], "script") == 0) {
        const std::string out = argc > 2 ? argv[2] : "text_script.png";
        TtfFontEngine engine(&win32::resolveFontFiles);
        setFontEngine(&engine);
        renderScriptPage(out);
        return 0;
    }
    if (argc > 1 && std::strcmp(argv[1], "hint") == 0) {
        const std::string out = argc > 2 ? argv[2] : "text_hint.png";
        TtfFontEngine engine(&win32::resolveFontFiles);
        setFontEngine(&engine);
        renderHintPage(out, engine);
        return 0;
    }
    if (argc > 1 && std::strcmp(argv[1], "sharpness") == 0) {
        const std::string out = argc > 2 ? argv[2] : "text_sharpness.png";
        TtfFontEngine engine(&win32::resolveFontFiles);
        setFontEngine(&engine);
        renderSharpnessPage(out);
        return 0;
    }
    const std::string outPath = argc > 1 ? argv[1] : "render_font_demo.png";

    TtfFontEngine engine(&win32::resolveFontFiles);
    setFontEngine(&engine);

    const int W = 760;
    const int H = 430;
    std::vector<uint32_t> pixels(static_cast<size_t>(W) * H, 0xFFFFFFFFu);
    Surface surface = Surface::fromBuffer(pixels.data(), W, H, W, PixelFormat::BGRA8);
    surface.clip = Rect(0, 0, W, H);

    DisplayList list;
    DisplayListCanvas canvas(list, Rect(0, 0, W, H), 1.f);

    FontSpec title;
    title.family = "Microsoft YaHei";
    title.pointSize = 20;
    canvas.setFont(title);
    canvas.drawText(Rect(24, 18, W - 48, 30), "NakedUI 自研字体引擎（nfont）渲染样例", Color(24, 32, 44, 255), 0);

    FontSpec body;
    body.family = "Microsoft YaHei";
    body.pointSize = 13;
    canvas.setFont(body);
    canvas.drawText(Rect(24, 48, W - 48, 20),
                    "默认引擎：TTF（不再经过 GDI）· 字距/连字由 GSUB+GPOS 完成 · 无真粗体时轮廓外扩",
                    Color(96, 106, 120, 255), 0);

    canvas.drawLine(Point(24, 76), Point(W - 24, 76), Color(222, 226, 232, 255), 1);

    // 1. 字距：AV / To / Wa 紧密，对比等宽堆叠
    FontSpec kern;
    kern.family = "Calibri";
    kern.pointSize = 26;
    canvas.setFont(kern);
    canvas.drawText(Rect(28, 92, 400, 36), "AVAVA To Wa Yo", Color(20, 24, 32, 255), 0);

    FontSpec small;
    small.family = "Microsoft YaHei";
    small.pointSize = 11;
    canvas.setFont(small);
    canvas.drawText(Rect(28, 128, 400, 18), "GPOS 字距：AV、To、Wa 已收紧", Color(120, 128, 140, 255), 0);

    // 2. 连字：fi fl ffi
    canvas.setFont(kern);
    canvas.drawText(Rect(430, 92, 300, 36), "fi fl ffi", Color(20, 24, 32, 255), 0);
    canvas.setFont(small);
    canvas.drawText(Rect(430, 128, 300, 18), "GSUB 连字：fi / fl / ffi", Color(120, 128, 140, 255), 0);

    // 3. 合成粗体（Microsoft YaHei 没有真粗体文件，走 embolden）
    FontSpec boldCjk;
    boldCjk.family = "Microsoft YaHei";
    boldCjk.pointSize = 18;
    boldCjk.bold = true;
    canvas.setFont(boldCjk);
    canvas.drawText(Rect(28, 156, W - 56, 26), "合成粗体：管道设计参数表 2026（轮廓外扩，非系统模拟加粗）",
                    Color(20, 24, 32, 255), 0);

    // 4. 彩色字形（COLR）
    FontSpec emoji;
    emoji.family = "Segoe UI Emoji";
    emoji.pointSize = 30;
    canvas.setFont(emoji);
    canvas.drawText(Rect(28, 182, W - 56, 68), "\xC2\xAE \xC2\xA9 \xE2\x84\xA2 \xF0\x9F\x98\x80 \xF0\x9F\x9A\x80",
                    Color(20, 24, 32, 255), 0);
    canvas.setFont(small);
    canvas.drawText(Rect(28, 254, W - 56, 18), "COLR v1：逐层轮廓 + 渐变/角度画刷 + 节点仿射变换，不经位图",
                    Color(120, 128, 140, 255), 0);

    // 5. 中英混排 + 换行
    FontSpec mixed;
    mixed.family = "Microsoft YaHei";
    mixed.pointSize = 14;
    canvas.setFont(mixed);
    canvas.drawText(Rect(28, 268, W - 56, 90),
                    "中英混排：DN150×100 的管件放在 PipeRack 第二层，间距 2.5D；AutoCAD 图纸里标注为 16MnR。"
                    "换行由 layoutText 的贪心算法处理，字形位置带 1/4 像素亚相",
                    Color(34, 40, 50, 255), TextWordWrap);

    Renderer renderer;
    renderer.render(surface, list);

    if (!writePng(outPath.c_str(), pixels.data(), W, H)) {
        std::printf("写 PNG 失败：%s\n", outPath.c_str());
        return 1;
    }
    std::printf("已输出 %s（%dx%d，%zu 条图元）\n", outPath.c_str(), W, H, renderer.lastPrimitiveCount());
    setFontEngine(nullptr);
    return 0;
}

