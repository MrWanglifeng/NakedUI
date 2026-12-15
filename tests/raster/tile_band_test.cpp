// NakedUI - M1 验收：tile 内命令分片（band）
//
// 以前并行粒度固定是"一个 tile"。真实场景里会出现"整帧只有 1 个 tile、里面塞着
// 几千条命令"（一张大图表、一个两万行的表），那时 N 条线程只有 1 条在干活。
// M1 把每个 tile 再按行切成若干 band 交给线程池。
//
// 分片能成立的前提只有一条：**band 之间像素不重叠、也从不相加**。
//   - 重叠就会互相覆盖，结果与顺序有关；
//   - 相加就会让 AA/遮罩的边缘被算两遍。
// 裁剪在 prepare 阶段已经烘进每条 Prim 的 p.clip，所以 band 只是"更小的 tileClip"，
// 不需要重放裁剪栈。于是理论上是逐位相同 —— 本测试就是把"理论上"变成"跑出来"。
//
// 三组验收：
//   [A] 同一张 DisplayList，splits = 1/2/3/4/8 逐字节比对（dpi 1 与 dpi 2）
//       场景里特意塞了渐变、组透明（含嵌套）、阴影、圆角描边、软遮罩、文本：
//       这些是唯一可能"跨像素累计"的东西。
//   [B] 1 tile / 8000 cmd：splits=1 与 splits=8 的耗时对比（本机数字仅供参考，
//       要证明的是"分片确实喂饱了线程"，所以只要求肉眼可见的加速，不卡死阈值）。
//   [C] 分片必须真的发生：taskCount == tiles x splits（否则测了个寂寞）。
#include "nakedui/core/engine.h"
#include "nakedui/graphics/brush.h"
#include "nakedui/graphics/canvas.h"
#include "nakedui/graphics/display_list.h"
#include "nakedui/graphics/surface.h"
#include "raster/display_list_canvas.h"
#include "raster/renderer.h"

#include <algorithm>
#include <chrono>
#include <cmath>
#include <cstdio>
#include <string>
#include <vector>

using namespace nui;

namespace {

int g_fails = 0;

void check(bool ok, const char* what, const std::string& detail = {}) {
    std::printf("%s %s%s%s\n", ok ? "PASS" : "FAIL", what, detail.empty() ? "" : "  ", detail.c_str());
    if (!ok) ++g_fails;
}

// 一块"什么都有"的场景：唯一目的就是把所有可能跨像素累计的特性都画进去
void richScene(Canvas& c, int w, int h) {
    c.fillRect(Rect(0, 0, w, h), Color::fromHex(0xFFF4F4F2));

    // 线性 / 径向渐变（逐行采样，最怕 band 边界把相位算错）
    c.fillRect(Rect(10, 10, 120, 50),
               Brush::linear(PointF(10.f, 10.f), PointF(130.f, 60.f))
                   .stop(0.f, Color::fromHex(0xFFF06030))
                   .stop(0.45f, Color::fromHex(0xFFF2D06B))
                   .stop(1.f, Color::fromHex(0xFF2080E0)));
    c.fillRect(Rect(140, 10, 120, 50),
               Brush::radial(PointF(200.f, 35.f), 80.f)
                   .stop(0.f, Color::fromHex(0xFFFFFFFF))
                   .stop(1.f, Color::fromHex(0xFF103050)));

    // 圆角 + 描边（AA 边缘正好横跨 band 边界）
    for (int i = 0; i < 6; ++i) {
        Rect r(10 + i * 46, 70 + (i % 3) * 30, 40, 24);
        c.fillRoundRect(r, 6, Color::fromHex(0xFF3A6EA5));
        c.strokeRoundRect(r, 6, Color::fromHex(0xFF203040), 2);
    }

    // 组透明（含嵌套）：内部走离屏缓冲，band 化之后缓冲尺寸跟着 band 走
    c.beginOpacity(0.6f);
    c.fillRect(Rect(10, 170, 160, 60), Color::fromHex(0xFFB03040));
    c.beginOpacity(0.5f);
    c.fillRect(Rect(40, 190, 160, 60), Color::fromHex(0xFF2050A0));
    c.endOpacity();
    c.endOpacity();

    // 外阴影 + 内阴影（遮罩按尺寸缓存，band 化之后尺寸变了）
    {
        using SS = Canvas::ShadowSpec;
        SS out;
        out.dx = 3.f;
        out.dy = 4.f;
        out.blur = 8.f;
        out.color = Color(0x20, 0x30, 0x40, 0x90);
        c.drawShadow(Rect(200, 170, 100, 60), 8, out);
        c.fillRoundRect(Rect(200, 170, 100, 60), 8, Color::fromHex(0xFFFAFAFA));

        SS in = out;
        in.inset = true;
        c.drawShadow(Rect(310, 170, 100, 60), 8, in);
        c.fillRoundRect(Rect(310, 170, 100, 60), 8, Color::fromHex(0xFFE8F0E8));
    }

    // 软遮罩（S5）：渐变遮罩乘到内容上，最典型的"跨像素累计"嫌疑犯
    {
        c.beginMask(Rect(10, 250, 320, 40),
                    Brush::linear(PointF(10.f, 250.f), PointF(330.f, 250.f))
                        .stop(0.f, Color(0, 0, 0, 255))
                        .stop(1.f, Color(0, 0, 0, 0)));
        c.fillRect(Rect(10, 250, 320, 40), Color::fromHex(0xFF7040A0));
        c.endMask();
    }

    // 文本（图集 blit + 覆盖率遮罩）
    c.drawText(Rect(10, 300, 320, 24), "band split 0123456789", Color::fromHex(0xFF202020),
               AlignLeft | AlignVCenter);
    c.drawText(Rect(10, 328, 320, 24), "细线 1px 与圆角 AA", Color::fromHex(0xFF205070),
               AlignLeft | AlignVCenter);
}

struct Frame {
    std::vector<uint32_t> px;
    int w = 0;
    int h = 0;
};

Frame renderRich(int w, int h, float scale, int splits, bool mt) {
    Frame f;
    f.w = w;
    f.h = h;
    f.px.assign(static_cast<size_t>(w) * static_cast<size_t>(h), 0xFF000000u);

    DisplayList list;
    DisplayListCanvas cv(list, Rect(0, 0, w, h), scale);
    cv.scale(scale, scale);
    richScene(cv, static_cast<int>(w / scale), static_cast<int>(h / scale));

    Surface s = Surface::fromBuffer(f.px.data(), w, h, w, PixelFormat::BGRA8);
    s.clip = Rect(0, 0, w, h);

    EngineConfig c = engineConfig();
    c.multithreaded = mt;
    c.maxTileSplits = splits;
    setEngineConfig(c);

    Renderer r;
    r.render(s, list);
    return f;
}

// 1 tile / 8000 cmd：整屏只有一个 tile，命令数极多 —— 正是 M1 要解决的那种帧。
//
// 计时之前必须把缓冲复位：真实的一帧是从清屏开始的，如果不复位，
// 第 2 帧就是在第 1 帧上再叠一遍半透明内容，比出来的数字没有意义
// （而且和"单次渲染的参考帧"根本不是一个东西 —— 我第一版就这么错了）。
void benchOneTile(int splits, bool mt, int iters, double& ms, size_t& tasks, long& pxDiff,
                  const std::vector<uint32_t>* ref) {
    constexpr int W = 200;
    constexpr int H = 200;  // tileSize=256 时整屏就 1 个 tile
    constexpr uint32_t kBg = 0xFF202020u;
    std::vector<uint32_t> px(static_cast<size_t>(W) * H, kBg);

    DisplayList list;
    {
        DisplayListCanvas cv(list, Rect(0, 0, W, H), 1.f);
        for (int i = 0; i < 8000; ++i) {
            const int x = (i * 37) % 180;
            const int y = (i * 53) % 180;
            const uint32_t a = static_cast<uint32_t>(0x40 + (i * 7) % 0x80);
            cv.fillRoundRect(Rect(x, y, 14, 10), 3, Color(0xFF, 0x60, 0x30, a));
        }
    }

    Surface s = Surface::fromBuffer(px.data(), W, H, W, PixelFormat::BGRA8);
    s.clip = Rect(0, 0, W, H);

    EngineConfig c = engineConfig();
    c.multithreaded = mt;
    c.maxTileSplits = splits;
    setEngineConfig(c);

    Renderer r;
    r.render(s, list);  // 预热：首帧要建遮罩/字形缓存
    tasks = r.lastTaskCount();

    // 单次渲染 → 与参考逐字节比对
    std::fill(px.begin(), px.end(), kBg);
    r.render(s, list);
    pxDiff = 0;
    if (ref) {
        for (size_t i = 0; i < px.size(); ++i)
            if (px[i] != (*ref)[i]) ++pxDiff;
    }

    // 计时：每帧先复位，只累计 render() 本身
    double total = 0.0;
    for (int i = 0; i < iters; ++i) {
        std::fill(px.begin(), px.end(), kBg);
        const auto a0 = std::chrono::steady_clock::now();
        r.render(s, list);
        const auto a1 = std::chrono::steady_clock::now();
        total += std::chrono::duration<double, std::milli>(a1 - a0).count();
    }
    ms = total / iters;
}
std::vector<uint32_t> g_oneTileRef;

struct PathIndexFrame {
    DisplayList list;
    std::vector<uint32_t> pixels;
};

PathIndexFrame makePathIndexFrame(bool addNonPath = false, bool moveOne = false) {
    constexpr int W = 512;
    constexpr int H = 512;
    PathIndexFrame f;
    f.pixels.assign(static_cast<size_t>(W) * H, 0xFF202020u);
    auto path = std::make_shared<PathData>();
    path->beginContour();
    path->addPoint(0.f, 0.f);
    path->addPoint(9.f, 0.f);
    path->addPoint(4.5f, 9.f);
    path->computeBounds();
    DisplayListCanvas cv(f.list, Rect(0, 0, W, H), 1.f);
    for (int i = 0; i < 5000; ++i) {
        const int x = (i * 37) % 508;
        const int y = (i * 61) % 508;
        cv.fillPath(path, Point(x + (moveOne && i == 0 ? 280 : 0), y),
                    Color(static_cast<uint8_t>(i % 255), 0x70, 0x30, static_cast<uint8_t>(80 + (i % 90))));
    }
    if (addNonPath) cv.fillRect(Rect(0, 0, 2, 2), Color::fromHex(0xFFEEEEEE));
    return f;
}

void testPathBinning() {
    constexpr int W = 512;
    constexpr int H = 512;
    const EngineConfig saved = engineConfig();
    EngineConfig cfg = saved;
    cfg.multithreaded = true;
    cfg.threadCount = 8;
    cfg.tileSize = 256;
    cfg.maxTileSplits = 8;
    setEngineConfig(cfg);

    PathIndexFrame indexed = makePathIndexFrame();
    Surface si = Surface::fromBuffer(indexed.pixels.data(), W, H, W, PixelFormat::BGRA8);
    si.clip = Rect(0, 0, W, H);
    Renderer ri;
    ri.setPathBinningEnabled(true);
    ri.render(si, indexed.list);
    const size_t indexedCandidates = ri.lastPathCandidates();
    check(ri.lastPathBinning(), "[D1] 全 FillPath 场景实际启用路径索引");
    check(indexedCandidates < ri.lastTaskCount() * indexed.list.cmds.size(),
          "[D2] 路径索引候选数显著少于任务数×命令数",
          std::to_string(indexedCandidates));

    PathIndexFrame plain = makePathIndexFrame();
    Surface sp = Surface::fromBuffer(plain.pixels.data(), W, H, W, PixelFormat::BGRA8);
    sp.clip = Rect(0, 0, W, H);
    Renderer rp;
    rp.setPathBinningEnabled(false);
    rp.render(sp, plain.list);
    check(indexed.pixels == plain.pixels, "[D3] 路径索引与关闭索引逐像素一致");

    // 变更一条命令并使其跨过瓦片。随后只改变任务矩形（非零原点、非整块边长）。
    auto shifted = makePathIndexFrame(false, true);
    for (const Rect& dirty : {Rect(0, 0, W, H), Rect(15, 3, 469, 337), Rect(5, 19, 491, 99)}) {
        std::fill(indexed.pixels.begin(), indexed.pixels.end(), 0xFF202020u);
        std::fill(plain.pixels.begin(), plain.pixels.end(), 0xFF202020u);
        ri.render(si, shifted.list, {dirty});
        rp.render(sp, shifted.list, {dirty});
        check(ri.lastPathBinning() && indexed.pixels == plain.pixels,
              "[D] 移动路径或改变区域后重新建立正确的索引");
    }

    // 同一 Renderer 改动命令并只提交局部区域；索引必须随新命令重新准备，不能复用旧桶。
    auto moved = makePathIndexFrame(true, true);
    std::fill(moved.pixels.begin(), moved.pixels.end(), 0xFF202020u);
    Surface sm = Surface::fromBuffer(moved.pixels.data(), W, H, W, PixelFormat::BGRA8);
    sm.clip = Rect(0, 0, W, H);
    ri.render(sm, moved.list, std::vector<Rect>{Rect(0, 0, 256, 256)});
    check(!ri.lastPathBinning(), "[D4] 混入非 FillPath 后不错误使用旧索引");
    PathIndexFrame movedPlain = makePathIndexFrame(true, true);
    Surface smp = Surface::fromBuffer(movedPlain.pixels.data(), W, H, W, PixelFormat::BGRA8);
    smp.clip = Rect(0, 0, W, H);
    rp.render(smp, movedPlain.list, std::vector<Rect>{Rect(0, 0, 256, 256)});
    check(moved.pixels == movedPlain.pixels, "[D5] 变更命令+局部区域结果与关闭索引一致");
    // 同一条路径横跨 16 块，超过每条 8 个下标的总预算时必须用原调度绘制完整画面。
    cfg.tileSize = 128;
    setEngineConfig(cfg);
    DisplayList wide;
    DisplayListCanvas cv(wide, Rect(0, 0, W, H), 1.f);
    auto big = std::make_shared<PathData>();
    big->addPoint(0, 0);
    big->addPoint(W, 0);
    big->addPoint(0, H);
    big->computeBounds();
    cv.fillPath(big, Point(), Color::rgb(10, 20, 30));
    std::fill(indexed.pixels.begin(), indexed.pixels.end(), 0xFFFFFFFFu);
    std::fill(plain.pixels.begin(), plain.pixels.end(), 0xFFFFFFFFu);
    ri.render(si, wide);
    rp.render(sp, wide);
    check(!ri.lastPathBinning() && ri.lastPathCandidates() == 0 && indexed.pixels == plain.pixels &&
          indexed.pixels[10 * W + 10] == 0xFF0A141Eu, "[D6] 索引超预算，保留完整绘制");
    setEngineConfig(saved);
}

} // namespace

int main() {
    std::setvbuf(stdout, nullptr, _IONBF, 0);

    // ---------------- [A] 分片 vs 不分片：逐字节
    {
        struct Case { int w, h; float scale; const char* name; };
        const Case cases[] = {
            {640, 400, 1.f, "[A1] 640x400 dpi=1：splits 1/2/3/4/8 逐字节相同"},
            {640, 400, 2.f, "[A2] 640x400 dpi=2：splits 1/2/3/4/8 逐字节相同"},
            {700, 300, 1.f, "[A3] 非 256 整倍数（700x300）：band 高度带余数"},
        };
        const int spl[] = {1, 2, 3, 4, 8};
        for (const Case& cs : cases) {
            const Frame base = renderRich(cs.w, cs.h, cs.scale, 1, true);
            bool ok = true;
            std::string detail;
            for (int s : spl) {
                const Frame f = renderRich(cs.w, cs.h, cs.scale, s, true);
                long diff = 0;
                for (size_t i = 0; i < base.px.size(); ++i)
                    if (base.px[i] != f.px[i]) ++diff;
                if (diff != 0) {
                    ok = false;
                    detail += " splits=" + std::to_string(s) + " diff=" + std::to_string(diff);
                }
            }
            check(ok, cs.name, detail);
        }
    }

    // ---------------- [C] 分片必须真的发生
    {
        // 640x400 / 256 => 3x2 = 6 个 tile；线程数 20 时 splits=ceil(20/6)=4
        const Frame f = renderRich(640, 400, 1.f, 8, true);
        (void)f;
        // 用 Renderer 的计数核对：1 个 tile、splits=8 时任务数必须 > 1
        const int W = 200, H = 200;
        std::vector<uint32_t> px(static_cast<size_t>(W) * H, 0);
        DisplayList list;
        DisplayListCanvas cv(list, Rect(0, 0, W, H), 1.f);
        cv.fillRect(Rect(0, 0, W, H), Color::fromHex(0xFF808080));
        Surface s = Surface::fromBuffer(px.data(), W, H, W, PixelFormat::BGRA8);
        s.clip = Rect(0, 0, W, H);

        EngineConfig c = engineConfig();
        c.multithreaded = true;
        c.maxTileSplits = 8;
        setEngineConfig(c);
        Renderer r;
        r.render(s, list);
        const size_t tiles = r.lastTileCount();
        const size_t tasks = r.lastTaskCount();
        check(tiles == 1, "[C1] 200x200 整屏只有 1 个 tile", std::to_string(tiles));
        if (hardwareThreadCount() > 1) {
            // 200 高 / 最小 band 32 = 最多 6 条，所以 splits 被高度夹到 6
            check(tasks > 1 && tasks <= 8, "[C2] 单 tile 被切成多个任务", std::to_string(tasks));
        } else {
            check(tasks == 1, "[C2] 单核机器不切（只打数字）", std::to_string(tasks));
        }
        check(r.lastParallel(), "[C3] 单 tile + 分片时仍走并行路径");

        EngineConfig back = engineConfig();
        back.maxTileSplits = 1;
        setEngineConfig(back);
        Renderer r2;
        r2.render(s, list);
        check(r2.lastTaskCount() == tiles, "[C4] splits=1 时任务数 == tile 数",
              std::to_string(r2.lastTaskCount()));
    }

    // ---------------- [B] 1 tile / 8000 cmd：并行收益 + 逐字节
    {
        const int iters = 20;
        double msSerial = 0, msOne = 0, msEight = 0;
        size_t tasksOne = 0, tasksEight = 0;
        long diffSerial = 0, diffEight = 0;

        // 先把参考帧做出来（splits=1、mt=0，纯串行）
        {
            const int W = 200, H = 200;
            std::vector<uint32_t> px(static_cast<size_t>(W) * H, 0xFF202020u);
            DisplayList list;
            {
                DisplayListCanvas cv(list, Rect(0, 0, W, H), 1.f);
                for (int i = 0; i < 8000; ++i) {
                    const int x = (i * 37) % 180;
                    const int y = (i * 53) % 180;
                    const uint32_t a = static_cast<uint32_t>(0x40 + (i * 7) % 0x80);
                    cv.fillRoundRect(Rect(x, y, 14, 10), 3, Color(0xFF, 0x60, 0x30, a));
                }
            }
            Surface s = Surface::fromBuffer(px.data(), W, H, W, PixelFormat::BGRA8);
            s.clip = Rect(0, 0, W, H);
            EngineConfig c = engineConfig();
            c.multithreaded = false;
            c.maxTileSplits = 1;
            setEngineConfig(c);
            Renderer r;
            r.render(s, list);
            g_oneTileRef = px;
        }

        // 注意：benchOneTile 内部会自己重录同一份场景，保证命令序列完全一致
        auto run = [&](int splits, bool mt, double& ms, size_t& tasks, long& diff) {
            benchOneTile(splits, mt, iters, ms, tasks, diff, &g_oneTileRef);
        };
        run(1, false, msSerial, tasksOne, diffSerial);
        run(1, true, msOne, tasksOne, diffSerial);
        run(8, true, msEight, tasksEight, diffEight);

        const int workers = hardwareThreadCount() - 1;
        std::printf("    1 tile / 8000 cmd：串行 %.3f ms | 并行 splits=1 %.3f ms (%zu task) | "
                    "splits=8 %.3f ms (%zu task) | workers=%d\n",
                    msSerial, msOne, tasksOne, msEight, tasksEight, workers);


        check(diffEight == 0, "[B1] 1 tile / 8000 cmd：splits=8 与串行逐字节相同",
              std::to_string(diffEight));
        check(tasksEight > tasksOne, "[B2] 1 tile / 8000 cmd：splits=8 的任务数更多",
              std::to_string(tasksEight) + " vs " + std::to_string(tasksOne));
        if (workers >= 4 && msOne > 0.05) {
            const double speedup = msOne / msEight;
            char buf[64];
            std::snprintf(buf, sizeof(buf), "x%.2f", speedup);
            check(speedup > 1.5, "[B3] 1 tile / 8000 cmd：分片后并行加速 > 1.5x", buf);
        } else {
            check(true, "[B3] 线程不足，跳过加速阈值（只打数字）");
        }
    }

    // ---------------- [D] 大量 FillPath 的选择性路径索引
    testPathBinning();

    std::printf("\n%s (%d 项失败)\n", g_fails == 0 ? "OK" : "FAILED", g_fails);
    return g_fails == 0 ? 0 : 1;
}
