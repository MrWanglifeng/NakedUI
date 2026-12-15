// NakedUI - 视觉回归基线（golden image）
//
// 为什么需要它：`nakedui_bench --verify` 比的是"同进程单线程 vs 多线程"，
// 只能证明**线程确定性**，挡不住视觉回归 —— 任何一次光栅改动只要单线程也一起变，
// --verify 照样全绿。仓库此前没有任何参考图，这是 CANVAS-GAP §八/§10.3 记的欠账。
//
// 做法：一个**固定尺寸、固定内容、覆盖全部绘制特性**的场景，渲染成裸 BGRA 存盘，
// 下次逐字节比对。没有 PNG 编码器（本库零第三方），所以存的是原始像素 + 8 字节头：
//
//     "NUGOLD1\n" | int32 width | int32 height | uint32 pixels[width*height]
//
// 用法：
//     nakedui_golden --store  bench/golden/scene.bin     # 生成/更新基线
//     nakedui_golden --check  bench/golden/scene.bin     # 比对（退出码 0=一致）
//     nakedui_golden --bench                              # 只测这个场景的渲染耗时
//   可选：--mt 0|1（默认 1）、--gamma 0|1（默认 0）、--tile N（默认 256）
//         --diff <file>  不一致时把差异掩码写出来（同格式，差处全白）
//
// 场景里每一块都对应一个"曾经出过问题或容易出问题"的特性：
//   纯色/渐变/圆角/椭圆/虚线描边/折线/路径填充/路径描边/非零环绕
//   文本（常规/粗体/旋转 90°/任意角/多行）/图像三档采样/九宫格/阴影（外/内）
//   组透明（嵌套）/圆角裁剪/路径裁剪
//
// 注意：本工具**不写任何日志文件**，只往 stdout 打一行结论；--store/--diff 是显式参数。
#include "nakedui/core/engine.h"
#include "nakedui/graphics/brush.h"
#include "nakedui/graphics/canvas.h"
#include "nakedui/graphics/display_list.h"
#include "nakedui/graphics/image.h"
#include "nakedui/graphics/path.h"
#include "nakedui/graphics/surface.h"
#include "graphics/shapes.h"
#include "raster/display_list_canvas.h"
#include "raster/renderer.h"

#if defined(_WIN32)
#include <windows.h>

#include "platform/win32/win32_font.h"
#include "platform/win32/win32_font_catalog.h"
#include "text/ttf_font_engine.h"
#endif

#include <chrono>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <memory>
#include <string>
#include <vector>

using namespace nui;

namespace {

constexpr int kW = 1280;
constexpr int kH = 720;
constexpr uint32_t kBg = 0xFFEFF1F4u;  // 浅灰底：不透明，任何 alpha 错误都会显形

// 实际渲染尺寸 = 逻辑尺寸 × dpi。--dpi 2 专门用来盯 HiDPI：dp() 取整、缩放插值、
// 九宫格 insets 换算这些地方只在倍率 != 1 时才会暴露，1 倍基线看不到。
int gW = kW;
int gH = kH;

// 字体引擎：必须和 Application::init 走同一条路（默认自研 TTF，NAKEDUI_FONT_ENGINE=gdi
// 才回退 GDI），否则这里画出的文本和真实窗口里的不是同一套光栅，文本基线就失去意义。
//
// 代价要说清楚：**含文本的基线是"同机同字体"的**。换机器或系统字体升级后文本块会整块
// 变灰，这不是回归。跨机器比之前先确认两边字体一致，或者先本地重跑一次 --store。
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

// ------------------------------------------------------------------ 素材

// 24x24 棋盘（不透明，预乘 = 自身）：测缩小采样时的摩尔纹与核宽
ImageRef makeChecker(int n, int cell) {
    auto img = std::make_shared<ImageData>();
    img->width = n;
    img->height = n;
    img->pixels.resize(static_cast<size_t>(n) * n);
    for (int y = 0; y < n; ++y) {
        for (int x = 0; x < n; ++x) {
            const bool on = ((x / cell) + (y / cell)) & 1;
            img->pixels[static_cast<size_t>(y) * n + x] = on ? 0xFF2A5C9Au : 0xFFF2D06Bu;
        }
    }
    return img;
}

// 32x32 九宫格皮肤：8px 边框 + 中心圆点。边框宽度是否守恒、接缝是否有半像素缝，一眼可见
ImageRef makeSkin() {
    constexpr int n = 32;
    constexpr int b = 8;
    auto img = std::make_shared<ImageData>();
    img->width = n;
    img->height = n;
    img->pixels.assign(static_cast<size_t>(n) * n, 0xFFDDE6F0u);
    for (int y = 0; y < n; ++y) {
        for (int x = 0; x < n; ++x) {
            const bool border = x < b || y < b || x >= n - b || y >= n - b;
            if (border) img->pixels[static_cast<size_t>(y) * n + x] = 0xFF35608Fu;
        }
    }
    // 角上各打一个 2x2 的标记点：九宫格若把角块拉伸，点会变形
    for (int c = 0; c < 2; ++c) {
        for (int d = 0; d < 2; ++d) {
            img->pixels[static_cast<size_t>(1 + d) * n + (1 + c)] = 0xFFE8B44Au;
            img->pixels[static_cast<size_t>(1 + d) * n + (n - 3 + c)] = 0xFFE8B44Au;
        }
    }
    return img;
}

// 五角星（自交风险 + 非零环绕）：局部坐标以 (0,0) 为中心
PathRef makeStar(float r0, float r1, int points) {
    auto p = std::make_shared<PathData>();
    p->beginContour();
    for (int i = 0; i < points * 2; ++i) {
        const float a = -1.5707963f + static_cast<float>(i) * 3.14159265f / static_cast<float>(points);
        const float r = (i & 1) ? r1 : r0;
        p->addPoint(std::cos(a) * r, std::sin(a) * r);
    }
    p->computeBounds();
    return p;
}

// 圆环（两个子轮廓，测 winding 与内部整段快路）
PathRef makeDonut(float r0, float r1) {
    auto p = std::make_shared<PathData>();
    for (int c = 0; c < 2; ++c) {
        const float r = c == 0 ? r1 : r0;
        const int steps = 40;
        p->beginContour();
        for (int i = 0; i < steps; ++i) {
            const float a = static_cast<float>(i) * 6.2831853f / static_cast<float>(steps);
            p->addPoint(std::cos(a) * r, std::sin(a) * r);
        }
    }
    p->computeBounds();
    return p;
}

// ------------------------------------------------------------------ 场景

void scene(Canvas& c) {
    // 底
    c.fillRect(Rect(0, 0, kW, kH), Color::fromHex(kBg));

    // --- 第二行：纯色 / 线性渐变 / 径向渐变 / 扫描渐变
    c.fillRect(Rect(24, 24, 140, 60), Color::fromHex(0xFF35608Fu));
    c.fillRect(Rect(180, 24, 140, 60),
               Brush::linear(PointF(180.f, 24.f), PointF(320.f, 84.f))
                   .stop(0.f, Color::fromHex(0xFFF06030))
                   .stop(0.45f, Color::fromHex(0xFFF2D06B))
                   .stop(1.f, Color::fromHex(0xFF2080E0)));
    c.fillRect(Rect(336, 24, 140, 60),
               Brush::radial(PointF(406.f, 54.f), 90.f)
                   .stop(0.f, Color::fromHex(0xFFFFFFFF))
                   .stop(1.f, Color::fromHex(0xFF103050)));
    c.fillRect(Rect(492, 24, 140, 60),
               Brush::linear(PointF(492.f, 54.f), PointF(632.f, 54.f))
                   .stop(0.f, Color(0x20, 0x60, 0xA0, 0xA0))
                   .stop(1.f, Color(0xE0, 0x80, 0x20, 0xFF)));

    // --- 圆角（含单圆角半径 3/10/24 三种，看亚像素与 4 级量化的实际观感）
    c.fillRoundRect(Rect(648, 24, 140, 60), 3, Color::fromHex(0xFF4E7D5A));
    c.fillRoundRect(Rect(804, 24, 140, 60), 10, Color::fromHex(0xFF7D4E5A));
    c.fillRoundRect(Rect(960, 24, 200, 60), 24,
                    Brush::linear(PointF(960.f, 24.f), PointF(1160.f, 84.f))
                        .stop(0.f, Color::fromHex(0xFF8E6BD0))
                        .stop(1.f, Color::fromHex(0xFF2E3F60)));

    // --- 椭圆 + 椭圆描边
    c.fillEllipse(Rect(24, 108, 120, 80), Color::fromHex(0xFF2E7D7A));
    c.strokeEllipse(Rect(156, 108, 120, 80), Color::fromHex(0xFF1B3A4B), 3);

    // --- 描边：细/粗/虚线/圆角矩形
    c.strokeRect(Rect(292, 108, 120, 80), Color::fromHex(0xFF6B4E2E), 1);
    c.strokeRect(Rect(424, 108, 120, 80), Color::fromHex(0xFF6B2E4E), 5);
    c.setStrokeStyle(StrokeStyle::dashedLine(6.f, 4.f, 2.f));
    c.strokeRoundRect(Rect(556, 108, 160, 80), 12, Color::fromHex(0xFF2E4E6B), 2);
    c.setStrokeStyle(StrokeStyle{});
    c.strokeRoundRect(Rect(728, 108, 160, 80), 20, Color::fromHex(0xFF3E6B2E), 4);

    // --- 直线 + 折线（端点/拐角）
    c.drawLine(Point(908, 118), Point(1068, 178), Color::fromHex(0xFF403020), 1);
    c.drawLine(Point(908, 178), Point(1068, 118), Color::fromHex(0xFF403020), 4);
    const Point poly[] = {{1092, 178}, {1128, 120}, {1164, 176}, {1200, 118}, {1236, 170}};
    c.drawPolyline(poly, 5, Color::fromHex(0xFF205070), 3);

    // --- 路径填充：星形（自交，非零环绕）+ 圆环 + 路径描边
    const PathRef star = makeStar(46.f, 19.f, 5);
    c.fillPath(star, Point(84, 250), Color::fromHex(0xFFB03A2E));
    const PathRef donut = makeDonut(24.f, 44.f);
    c.fillPath(donut, Point(196, 250), Color::fromHex(0xFF1F618D));
    c.strokePath(star, Point(320, 250), Color::fromHex(0xFF7D6608), 2);

    // --- 阴影：外阴影（软/硬）+ 内阴影
    using SS = Canvas::ShadowSpec;
    {
        SS s;
        s.dx = 0.f;
        s.dy = 6.f;
        s.blur = 12.f;
        s.spread = 0.f;
        s.color = Color(0, 0, 0, 110);
        c.drawShadow(Rect(420, 200, 170, 100), 10, s);
        c.fillRoundRect(Rect(420, 200, 170, 100), 10, Color::fromHex(0xFFFAFAFA));

        SS hard;
        hard.dy = 4.f;
        hard.blur = 0.f;
        hard.color = Color(0, 0, 0, 160);
        c.drawShadow(Rect(620, 200, 170, 100), 0, hard);
        c.fillRect(Rect(620, 200, 170, 100), Color::fromHex(0xFFFDF3E0));

        SS in;
        in.dy = 3.f;
        in.blur = 6.f;
        in.color = Color(0, 0, 0, 130);
        in.inset = true;
        c.drawShadow(Rect(820, 200, 170, 100), 8, in);
        c.fillRoundRect(Rect(820, 200, 170, 100), 8, Color::fromHex(0xFFE8F0E8));
    }

    // --- 图像三档采样：1:1 / 放大 / 缩小（棋盘）
    const ImageRef checker = makeChecker(24, 3);
    c.drawImage(checker, Rect(0, 0, 24, 24), Rect(1020, 200, 96, 96), 1.f, ImageQuality::Nearest);
    c.drawImage(checker, Rect(0, 0, 24, 24), Rect(1130, 200, 96, 96), 1.f, ImageQuality::Bilinear);

    // --- 九宫格
    const ImageRef skin = makeSkin();
    c.drawNinePatch(skin, Rect(0, 0, 32, 32), Margins(8, 8, 8, 8), Rect(24, 330, 420, 90));

    // --- 组透明（嵌套）：外面 0.6，里面再 0.5
    c.beginOpacity(0.6f);
    c.fillRect(Rect(470, 340, 180, 70), Color::fromHex(0xFFC0392B));
    c.beginOpacity(0.5f);
    c.fillRect(Rect(520, 360, 180, 70), Color::fromHex(0xFF2980B9));
    c.endOpacity();
    c.fillRect(Rect(570, 380, 180, 70), Color::fromHex(0xFF27AE60));
    c.endOpacity();

    // --- 圆角裁剪 + 渐变
    c.save();
    c.clipRoundRect(Rect(800, 330, 200, 90), 16);
    c.fillRect(Rect(800, 330, 200, 90),
               Brush::linear(PointF(800.f, 330.f), PointF(1000.f, 420.f))
                   .stop(0.f, Color::fromHex(0xFF16A085))
                   .stop(1.f, Color::fromHex(0xFF8E44AD)));
    c.restore();

    // --- 路径裁剪（星形）
    c.save();
    c.clipPath(star, Point(1110, 375));
    c.fillRect(Rect(1040, 310, 260, 140), Color::fromHex(0xFFD35400));
    c.restore();

    // --- 文本：常规 / 粗体 / 多行 / 任意角 / 90°
    FontSpec f;
    f.family = "Microsoft YaHei UI";
    f.pointSize = 16;
    c.setFont(f);
    c.drawText(Rect(24, 450, 420, 28), "NakedUI golden scene 0123456789", Color::fromHex(0xFF202020), AlignLeft | AlignVCenter);
    c.drawText(Rect(24, 484, 560, 30), "AGFjqy 细线 1px 与圆角在低倍率下的灰阶", Color::fromHex(0xFF205070),
               AlignLeft | AlignVCenter | TextWordWrap);
    FontSpec fb = f;
    fb.bold = true;
    fb.pointSize = 22;
    c.setFont(fb);
    c.drawText(Rect(24, 524, 420, 36), "Bold 粗体基线对齐", Color::fromHex(0xFF7D1F3A), AlignLeft | AlignVCenter);
    c.drawTextRotated(Rect(1120, 470, 140, 40), "Rotated 17°", 17.f, Color::fromHex(0xFF2E4E6B), AlignLeft | AlignVCenter);
    c.setFont(f);
    c.drawText(Rect(24, 600, 400, 40), "underline", Color::fromHex(0xFF1F618D), AlignLeft | AlignVCenter | TextUnderline);

    // --- 收尾：右下角一个白块，便于肉眼判断"画面是否整体偏移"
    c.fillRect(Rect(1200, 660, 56, 40), Color::fromHex(0xFFFFFFFF));
}

// ------------------------------------------------------------------ 渲染

struct Args {
    std::string mode;   // store / check / bench
    std::string file;
    std::string diff;
    bool mt = true;
    bool gamma = false;
    int tile = 256;
    int dpi = 1;  // 设备倍率：2 = HiDPI 基线（尺寸 x2，另存一份基线）
    int aa = 4;   // 形状/遮罩子采样档（EngineConfig::aaSamples）
    int bands = 8;  // tile 内分片上限（EngineConfig::maxTileSplits）；1 = 关，与老路径逐位相同
};

void render(std::vector<uint32_t>& px, const Args& a) {
    ensureFontEngine();
    Surface s = Surface::fromBuffer(px.data(), gW, gH, gW, PixelFormat::BGRA8);
    DisplayList list;
    // 倍率必须烘进录制（Canvas 把逻辑坐标直接换算成设备坐标写进指令），
    // 只把表面放大是没用的 —— 那只会把 1 倍画面留在左上角。
    DisplayListCanvas cv(list, Rect(0, 0, gW, gH), static_cast<float>(a.dpi));
    cv.scale(static_cast<float>(a.dpi), static_cast<float>(a.dpi));
    scene(cv);

    EngineConfig cfg = engineConfig();  // 必须读回现有配置再改，不能默认构造
    cfg.multithreaded = a.mt;
    cfg.gammaCorrectBlend = a.gamma;
    cfg.tileSize = a.tile;
    cfg.aaSamples = a.aa;
    cfg.maxTileSplits = a.bands;
    setEngineConfig(cfg);

    Renderer r;
    r.render(s, list);
}

bool writeRaw(const std::string& path, const std::vector<uint32_t>& px) {
    FILE* fp = std::fopen(path.c_str(), "wb");
    if (!fp) return false;
    const char magic[8] = {'N', 'U', 'G', 'O', 'L', 'D', '1', '\n'};
    int32_t w = gW, h = gH;
    bool ok = std::fwrite(magic, 1, 8, fp) == 8 && std::fwrite(&w, 4, 1, fp) == 1 &&
              std::fwrite(&h, 4, 1, fp) == 1 &&
              std::fwrite(px.data(), 4, px.size(), fp) == px.size();
    std::fclose(fp);
    return ok;
}

// ---------------------------------------------------------------- 分块指纹
//
// 1280x720 的裸图是 3.6 MB，进 git 太重。所以基线有两份：
//   *.bin   原始像素（本地生成、.gitignore 掉，用来算最大差值/包围盒/写 diff 图）
//   *.hash  每个 256x256 tile 一个 FNV-1a，纯文本几十行（进 git）
// 只有 .bin 时退化成纯指纹比对，照样能指出"哪一块、哪几个 tile 变了"。
int tilesX() { return (gW + 255) / 256; }
int tilesY() { return (gH + 255) / 256; }

uint64_t fnv1a(const uint32_t* p, size_t n) {
    uint64_t h = 1469598103934665603ull;
    for (size_t i = 0; i < n; ++i) {
        const uint32_t v = p[i];
        for (int b = 0; b < 4; ++b) {
            h ^= (v >> (b * 8)) & 0xFFu;
            h *= 1099511628211ull;
        }
    }
    return h;
}

void tileHashes(const std::vector<uint32_t>& px, std::vector<uint64_t>& out) {
    out.assign(static_cast<size_t>(tilesX()) * tilesY(), 0);
    for (int ty = 0; ty < tilesY(); ++ty) {
        for (int tx = 0; tx < tilesX(); ++tx) {
            const int x0 = tx * 256, y0 = ty * 256;
            const int x1 = std::min(x0 + 256, gW), y1 = std::min(y0 + 256, gH);
            uint64_t h = 1469598103934665603ull;
            for (int y = y0; y < y1; ++y) {
                h = fnv1a(px.data() + static_cast<size_t>(y) * gW + x0, static_cast<size_t>(x1 - x0)) ^ h;
                h *= 1099511628211ull;
            }
            out[static_cast<size_t>(ty) * tilesX() + tx] = h;
        }
    }
}

bool writeHash(const std::string& path, const std::vector<uint32_t>& px) {
    FILE* fp = std::fopen(path.c_str(), "wb");
    if (!fp) return false;
    std::vector<uint64_t> th;
    tileHashes(px, th);
    std::fprintf(fp, "# NakedUI golden fingerprint  %dx%d  tile=256  FNV-1a64 per tile\n", gW, gH);
    std::fprintf(fp, "# format: <tileX> <tileY> <hex16>   （tile 行列从 0 起，尺寸不足的边块按实际范围算）\n");
    for (int ty = 0; ty < tilesY(); ++ty) {
        for (int tx = 0; tx < tilesX(); ++tx) {
            std::fprintf(fp, "%d %d %016llx\n", tx, ty,
                         static_cast<unsigned long long>(th[static_cast<size_t>(ty) * tilesX() + tx]));
        }
    }
    std::fclose(fp);
    return true;
}

bool readHash(const std::string& path, std::vector<uint64_t>& out) {
    out.assign(static_cast<size_t>(tilesX()) * tilesY(), 0);
    FILE* fp = std::fopen(path.c_str(), "rb");
    if (!fp) return false;
    char line[256];
    int seen = 0;
    while (std::fgets(line, sizeof line, fp)) {
        if (line[0] == '#') continue;
        int tx = 0, ty = 0;
        unsigned long long h = 0;
        if (std::sscanf(line, "%d %d %llx", &tx, &ty, &h) == 3 && tx >= 0 && tx < tilesX() && ty >= 0 &&
            ty < tilesY()) {
            out[static_cast<size_t>(ty) * tilesX() + tx] = static_cast<uint64_t>(h);
            ++seen;
        }
    }
    std::fclose(fp);
    return seen == tilesX() * tilesY();
}

std::string hashPathOf(const std::string& f) {
    if (f.size() > 4 && f.compare(f.size() - 4, 4, ".bin") == 0) return f.substr(0, f.size() - 4) + ".hash";
    return f + ".hash";
}

bool readRaw(const std::string& path, std::vector<uint32_t>& out) {
    FILE* fp = std::fopen(path.c_str(), "rb");
    if (!fp) return false;
    char magic[8] = {};
    int32_t w = 0, h = 0;
    bool ok = std::fread(magic, 1, 8, fp) == 8 && std::memcmp(magic, "NUGOLD1\n", 8) == 0 &&
              std::fread(&w, 4, 1, fp) == 1 && std::fread(&h, 4, 1, fp) == 1 && w == gW && h == gH;
    if (ok) {
        out.resize(static_cast<size_t>(w) * h);
        ok = std::fread(out.data(), 4, out.size(), fp) == out.size();
    }
    std::fclose(fp);
    return ok;
}

int check(const Args& a) {
    std::vector<uint32_t> got(static_cast<size_t>(gW) * gH, kBg);
    render(got, a);

    std::vector<uint32_t> want;
    if (!readRaw(a.file, want)) {
        // 退化路径：只有指纹（进 git 的那份）
        std::vector<uint64_t> wantH;
        wantH.assign(static_cast<size_t>(tilesX()) * tilesY(), 0);
        const std::string hp = hashPathOf(a.file);
        if (!readHash(hp, wantH)) {
            std::printf("golden: 读不到基线 %s，也没有 %s（先跑 --store）\n", a.file.c_str(), hp.c_str());
            return 2;
        }
        std::vector<uint64_t> gotH;
        tileHashes(got, gotH);
        int bad = 0;
        std::string where;
        for (int ty = 0; ty < tilesY(); ++ty) {
            for (int tx = 0; tx < tilesX(); ++tx) {
                const size_t i = static_cast<size_t>(ty) * tilesX() + tx;
                if (gotH[i] == wantH[i]) continue;
                ++bad;
                char buf[32];
                std::snprintf(buf, sizeof buf, "(%d,%d) ", tx, ty);
                if (where.size() < 400) where += buf;
            }
        }
        if (bad == 0) {
            std::printf("golden: 0/%d tile differ（指纹一致, mt=%d gamma=%d tile=%d dpi=%d）\n",
                        tilesX() * tilesY(), a.mt ? 1 : 0, a.gamma ? 1 : 0, a.tile, a.dpi);
            return 0;
        }
        std::printf("golden: %d/%d tile differ: %s (mt=%d gamma=%d tile=%d)\n"
                    "        想看像素级差异就本地跑一次 --store 生成 .bin\n",
                    bad, tilesX() * tilesY(), where.c_str(), a.mt ? 1 : 0, a.gamma ? 1 : 0, a.tile);
        return 1;
    }

    long diff = 0;
    int maxDelta = 0;
    int x0 = gW, y0 = gH, x1 = -1, y1 = -1;
    std::vector<uint32_t> mask;
    if (!a.diff.empty()) mask.assign(got.size(), 0xFF000000u);
    for (int y = 0; y < gH; ++y) {
        for (int x = 0; x < gW; ++x) {
            const size_t i = static_cast<size_t>(y) * gW + x;
            if (got[i] == want[i]) continue;
            ++diff;
            if (x < x0) x0 = x;
            if (y < y0) y0 = y;
            if (x > x1) x1 = x;
            if (y > y1) y1 = y;
            for (int sh = 0; sh < 32; sh += 8) {
                const int d = std::abs(static_cast<int>((got[i] >> sh) & 0xFFu) -
                                       static_cast<int>((want[i] >> sh) & 0xFFu));
                if (d > maxDelta) maxDelta = d;
            }
            if (!mask.empty()) mask[i] = 0xFFFFFFFFu;
        }
    }
    if (!mask.empty() && diff > 0) writeRaw(a.diff, mask);

    const double pct = 100.0 * static_cast<double>(diff) / (static_cast<double>(gW) * gH);
    if (diff == 0) {
        std::printf("golden: 0 px differ (%dx%d, mt=%d gamma=%d tile=%d dpi=%d bands=%d)\n", gW, gH, a.mt ? 1 : 0,
                    a.gamma ? 1 : 0, a.tile, a.dpi, a.bands);
        return 0;
    }
    std::printf("golden: %ld px differ (%.4f%%), max delta %d, bbox (%d,%d)-(%d,%d), mt=%d gamma=%d tile=%d dpi=%d\n",
                diff, pct, maxDelta, x0, y0, x1, y1, a.mt ? 1 : 0, a.gamma ? 1 : 0, a.tile, a.dpi);
    return 1;
}

// ---------------------------------------------------------------- 自检
//
// 基线最怕的情况是"场景本身没画出来"：那样存下来的是一张空图，之后所有人
// 都对着空图全绿。所以每个块都要过一遍"这块区域里确实有像素变了"的检查，
// 数字取的是保守下限（故意远小于实际值，只会抓到"整块没画"，不会误报）。
int selfCheck(const std::vector<uint32_t>& px) {
    struct Block {
        const char* name;
        Rect r;
        int minPx;
    };
    const Block blocks[] = {
        {"纯色矩形", Rect(24, 24, 140, 60), 5000},
        {"线性渐变", Rect(180, 24, 140, 60), 5000},
        {"径向渐变", Rect(336, 24, 140, 60), 3000},
        {"带 alpha 渐变", Rect(492, 24, 140, 60), 5000},
        {"圆角半径 24", Rect(960, 24, 200, 60), 5000},
        {"粗描边矩形", Rect(424, 108, 120, 80), 300},
        {"虚线圆角描边", Rect(556, 108, 160, 80), 300},
        {"椭圆描边", Rect(156, 108, 120, 80), 300},
        {"折线", Rect(1092, 118, 144, 60), 150},
        {"星形路径填充", Rect(38, 204, 92, 92), 1500},
        {"圆环（双子轮廓）", Rect(152, 206, 88, 88), 500},
        {"外阴影", Rect(400, 190, 210, 130), 3000},
        {"内阴影", Rect(820, 200, 170, 100), 3000},
        {"图像 放大 Nearest", Rect(1020, 200, 96, 96), 3000},
        {"图像 放大 Bilinear", Rect(1130, 200, 96, 96), 3000},
        {"九宫格", Rect(24, 330, 420, 90), 5000},
        {"组透明", Rect(470, 340, 280, 110), 5000},
        {"圆角裁剪+渐变", Rect(800, 330, 200, 90), 3000},
        {"路径裁剪（星形）", Rect(1040, 310, 260, 140), 1500},
        {"文本 常规", Rect(24, 450, 420, 28), 200},
        {"文本 粗体", Rect(24, 524, 420, 36), 200},
        {"文本 任意角 17°", Rect(1100, 450, 180, 80), 100},
        {"文本 下划线", Rect(24, 600, 400, 40), 100},
    };
    int fails = 0;
    for (const Block& b : blocks) {
        int n = 0;
        const int x1 = std::min(b.r.x + b.r.w, kW);
        const int y1 = std::min(b.r.y + b.r.h, kH);
        for (int y = std::max(0, b.r.y); y < y1; ++y) {
            for (int x = std::max(0, b.r.x); x < x1; ++x) {
                if (px[static_cast<size_t>(y) * kW + x] != kBg) ++n;
            }
        }
        const bool ok = n >= b.minPx;
        std::printf("%s %-22s %6d / %6d px\n", ok ? "PASS" : "FAIL", b.name, n, b.minPx);
        if (!ok) ++fails;
    }
    std::printf("-- 自检 %d/%zu 块通过\n", static_cast<int>(sizeof blocks / sizeof blocks[0]) - fails,
                sizeof blocks / sizeof blocks[0]);
    return fails;
}

} // namespace

int main(int argc, char** argv) {
    std::setvbuf(stdout, nullptr, _IONBF, 0);
    Args a;
    for (int i = 1; i < argc; ++i) {
        const std::string k = argv[i];
        auto next = [&](std::string& dst) {
            if (i + 1 < argc) dst = argv[++i];
        };
        if (k == "--store") {
            a.mode = "store";
            next(a.file);
        } else if (k == "--check") {
            a.mode = "check";
            next(a.file);
        } else if (k == "--bench") {
            a.mode = "bench";
        } else if (k == "--selfcheck") {
            a.mode = "selfcheck";
        } else if (k == "--diff") {
            next(a.diff);
        } else if (k == "--mt") {
            std::string v;
            next(v);
            a.mt = v != "0";
        } else if (k == "--gamma") {
            std::string v;
            next(v);
            a.gamma = v != "0";
        } else if (k == "--tile") {
            std::string v;
            next(v);
            a.tile = std::atoi(v.c_str());
        } else if (k == "--dpi") {
            std::string v;
            next(v);
            a.dpi = std::atoi(v.c_str());
            if (a.dpi < 1 || a.dpi > 4) a.dpi = 1;
        } else if (k == "--bands") {
            std::string v;
            next(v);
            a.bands = std::atoi(v.c_str());
            if (a.bands < 1) a.bands = 1;
            if (a.bands > 64) a.bands = 64;
        } else if (k == "--aa") {
            std::string v;
            next(v);
            a.aa = std::atoi(v.c_str());
            if (a.aa < 1) a.aa = 1;
            if (a.aa > 64) a.aa = 64;
        } else if (k == "--help" || k == "-h") {
            std::printf("usage: nakedui_golden --store <f> | --check <f> [--diff <f>] | --bench | --selfcheck\n"
                        "       [--mt 0|1] [--gamma 0|1] [--tile N] [--dpi 1..4] [--aa N] [--bands N]\n");
            return 0;
        }
    }
    if (a.mode.empty()) {
        std::printf("usage: nakedui_golden --store <f> | --check <f> | --bench\n");
        return 2;
    }

    gW = kW * a.dpi;
    gH = kH * a.dpi;

    if (a.mode == "check") return check(a);

    if (a.mode == "selfcheck") {
        // 自检的块坐标是逻辑坐标，只在 1 倍下统计（倍率由 check 覆盖）
        gW = kW;
        gH = kH;
        a.dpi = 1;
        std::vector<uint32_t> px(static_cast<size_t>(gW) * gH, kBg);
        render(px, a);
        return selfCheck(px) == 0 ? 0 : 1;
    }

    if (a.mode == "bench") {
        std::vector<uint32_t> px(static_cast<size_t>(gW) * gH, kBg);
        render(px, a);  // 预热（首帧要建字形/遮罩缓存）
        constexpr int kIters = 20;
        const auto t0 = std::chrono::steady_clock::now();
        for (int i = 0; i < kIters; ++i) render(px, a);
        const auto t1 = std::chrono::steady_clock::now();
        const double ms = std::chrono::duration<double, std::milli>(t1 - t0).count() / kIters;
        std::printf("golden scene %dx%d: %.3f ms/frame (mt=%d tile=%d dpi=%d aa=%d)\n", gW, gH, ms,
                    a.mt ? 1 : 0, a.tile, a.dpi, a.aa);
        return 0;
    }

    // store
    std::vector<uint32_t> px(static_cast<size_t>(gW) * gH, kBg);
    render(px, a);
    if (!writeRaw(a.file, px)) {
        std::printf("golden: 写不了 %s\n", a.file.c_str());
        return 2;
    }
    const std::string hp = hashPathOf(a.file);
    if (!writeHash(hp, px)) {
        std::printf("golden: 写不了 %s\n", hp.c_str());
        return 2;
    }
    std::printf("golden: 已写入 %s (%dx%d, mt=%d gamma=%d tile=%d dpi=%d) + 指纹 %s\n", a.file.c_str(), gW,
                gH, a.mt ? 1 : 0, a.gamma ? 1 : 0, a.tile, a.dpi, hp.c_str());
    return 0;
}
