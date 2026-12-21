// NakedUI 内核基准：只测 DisplayList -> 像素，不含上屏与消息循环
#include "nakedui/anim/anim.h"
#include "nakedui/core/visual.h"
#include "nakedui/core/color_util.h"
#include "nakedui/graphics/display_list.h"
#include "nakedui/core/engine.h"
#include "nakedui/core/layout.h"
#include "nakedui/theme/style.h"
#include "nakedui/graphics/surface.h"
#include "nakedui/graphics/font.h"
#include "nakedui/graphics/icon.h"
#include "nakedui/graphics/image.h"
#include "nakedui/graphics/svg.h"
#include "nakedui/core/widget.h"
#include "nakedui/widgets/checkbox.h"
#include "nakedui/widgets/combobox.h"
#include "nakedui/widgets/scrollarea.h"
#include "nakedui/widgets/tableview.h"
#include "nakedui/widgets/virtuallist.h"
#include "nakedui/model/filter_table_model.h"
#include "nakedui/model/vector_table_model.h"
#include "platform/platform.h"
#include "raster/display_list_canvas.h"
#include "raster/rasterizer.h"
#include "raster/renderer.h"
#include "raster/shadow.h"
#include "graphics/shapes.h"

#include <chrono>
#include <unordered_map>
#include <cstdio>
#include <cstring>
#include <memory>
#include <string>
#include <vector>

using namespace nui;

namespace {

double ms() {
    using namespace std::chrono;
    return duration<double, std::milli>(steady_clock::now().time_since_epoch()).count();
}

void addCard(DisplayList& list, int x, int y, int w, int h) {
    DrawCmd& bg = list.push(CmdType::FillRoundRect);
    bg.rect = Rect(x, y, w, h);
    bg.radius = 12;
    bg.color = Color::fromHex(0xFF1B1E26);
    bg.clip = Rect(0, 0, 3840, 2160);

    DrawCmd& border = list.push(CmdType::StrokeRoundRect);
    border.rect = Rect(x, y, w, h);
    border.radius = 12;
    border.thickness = 1;
    border.color = Color::fromHex(0xFF2C3140);
    border.clip = Rect(0, 0, 3840, 2160);
}

void addText(DisplayList& list, int x, int y, int w, const std::string& s, float scale, int pt) {
    DrawCmd& t = list.push(CmdType::Text);
    t.rect = Rect(x, y, w, 24);
    t.color = Color::fromHex(0xFFE6E8EE);
    t.textFlags = AlignLeft | AlignVCenter;
    t.scale = scale;
    t.pointSize = pt;
    t.family = "Microsoft YaHei UI";
    t.text = s;
    t.clip = Rect(0, 0, 3840, 2160);
}

DisplayList buildScene(int w, int h, float scale) {
    DisplayList list;
    DrawCmd& bg = list.push(CmdType::FillRect);
    bg.rect = Rect(0, 0, w, h);
    bg.color = Color::fromHex(0xFF0F1115);
    bg.clip = Rect(0, 0, w, h);

    int x = 24;
    int y = 24;
    for (int i = 0; i < 260; ++i) {
        addCard(list, x, y, 300, 140);
        addText(list, x + 16, y + 16, 260, "NakedUI 软件光栅 内核 Delegate Rasterizer 12345", scale, 10);
        addText(list, x + 16, y + 64, 260, "预乘 alpha 内部 / 直通 alpha 对外 / DisplayList 记录", scale, 9);
        x += 324;
        if (x + 300 > w) {
            x = 24;
            y += 164;
        }
    }
    return list;
}

double timeRender(Renderer& r, Surface& s, const DisplayList& list, int frames) {
    const auto t0 = std::chrono::high_resolution_clock::now();
    for (int i = 0; i < frames; ++i) r.render(s, list);
    const auto t1 = std::chrono::high_resolution_clock::now();
    const double us = std::chrono::duration<double, std::micro>(t1 - t0).count();
    return us / frames / 1000.0;
}

DisplayList buildClearOnly(int w, int h) {
    DisplayList list;
    DrawCmd& bg = list.push(CmdType::FillRect);
    bg.rect = Rect(0, 0, w, h);
    bg.color = Color::fromHex(0xFF0F1115);
    bg.clip = Rect(0, 0, w, h);
    return list;
}

DisplayList buildShapesOnly(int w, int h, float scale) {
    DisplayList list;
    int x = 24;
    int y = 24;
    for (int i = 0; i < 260; ++i) {
        addCard(list, x, y, 300, 140);
        x += 324;
        if (x + 300 > w) {
            x = 24;
            y += 164;
        }
    }
    (void)scale;
    return list;
}

DisplayList buildTextOnly(int w, int h, float scale) {
    DisplayList list;
    int x = 24;
    int y = 24;
    for (int i = 0; i < 520; ++i) {
        addText(list, x + 16, y + 16, 260, "NakedUI 软件光栅 内核 Delegate Rasterizer", scale, 10);
        x += 324;
        if (x + 300 > w) {
            x = 24;
            y += 164;
        }
    }
    return list;
}

} // namespace

namespace {

// 定义在下面（与 runScroll 共用）；这里先声明，供虚拟列表的对照组调用
std::unique_ptr<ScrollArea> makeScrollTree(int rows, int w, int h);

// 虚拟列表的行：一个普通控件，数据靠 setIndex 换（控件池复用的最小单元）
class BenchVRow : public Widget {
public:
    void setIndex(int i) { idx_ = i; }

    void paint(Canvas& c) override {
        c.fillRect(rect(), idx_ % 2 ? Color::fromHex(0x1B1F26) : Color::fromHex(0x171B21));
        c.setFont(FontSpec{"Microsoft YaHei UI", 10, false, false});
        c.drawText(rect().adjusted(14, 0, 12, 0), "行 " + std::to_string(idx_) + " · 虚拟列表 控件池复用 1234567890",
                   Color::fromHex(0xDDE3EC), AlignLeft | AlignVCenter);
    }

private:
    int idx_ = 0;
};

// 虚拟列表：常驻控件数 = 一屏，跟总行数无关
void runVirtual() {
    const int vw = 900;
    const int vh = 600;
    const int rowH = 34;

    VirtualList list;
    list.setRowHeight(rowH);
    list.setOverscan(2);
    list.setItemFactory([]() { return new BenchVRow(); });
    list.setItemBinder([](Widget* w, int i) { static_cast<BenchVRow*>(w)->setIndex(i); });
    list.setGeometry(Rect(0, 0, vw, vh));

    DisplayList cmds;
    DisplayListCanvas canvas(cmds, Rect(0, 0, vw, vh), 1.0f);

    std::printf("\nvirtual     : viewport %dx%d, row %dpx, overscan 2\n", vw, vh, rowH);
    std::printf("  %-9s %10s %6s %6s %6s %10s\n", "rows", "build", "pool", "bound", "cmds", "paint");

    for (int n : {1000, 100000, 1000000}) {
        const auto b0 = std::chrono::high_resolution_clock::now();
        list.setItemCount(n);
        const auto b1 = std::chrono::high_resolution_clock::now();
        const double buildMs = std::chrono::duration<double, std::milli>(b1 - b0).count();

        list.setScrollOffset(0, 0);
        cmds.clear();
        list.paintTree(canvas);
        const size_t cmdCount = cmds.size();
        const int painted = list.paintedRows();

        const int frames = 200;
        const auto t0 = std::chrono::high_resolution_clock::now();
        for (int i = 0; i < frames; ++i) {
            cmds.clear();
            list.paintTree(canvas);
        }
        const auto t1 = std::chrono::high_resolution_clock::now();
        const double ms = std::chrono::duration<double, std::milli>(t1 - t0).count() / frames;

        std::printf("  %-9d %7.3f ms %6d %6d %6zu %7.4f ms  (painted %d)\n", n, buildMs, list.poolSize(),
                    list.boundRowCount(), cmdCount, ms, painted);
    }

    // 滚动代价：每步滚 40px，看"重绑 + 录制"一帧多少
    const int steps = 300;
    const auto s0 = std::chrono::high_resolution_clock::now();
    for (int i = 0; i < steps; ++i) {
        list.scrollBy(0, 40);
        cmds.clear();
        list.paintTree(canvas);
    }
    const auto s1 = std::chrono::high_resolution_clock::now();
    std::printf("  scroll 40px x%d @1M rows: %.3f ms/step, cmds=%zu, pool=%d\n", steps,
                std::chrono::duration<double, std::milli>(s1 - s0).count() / steps, cmds.size(), list.poolSize());

    // 变高行：前缀和重建一次要多久（之后定位靠二分）
    {
        VirtualList vv;
        vv.setGeometry(Rect(0, 0, vw, vh));
        vv.setItemFactory([]() { return new BenchVRow(); });
        vv.setItemBinder([](Widget* w, int i) { static_cast<BenchVRow*>(w)->setIndex(i); });
        vv.setItemCount(100000);
        const auto h0 = std::chrono::high_resolution_clock::now();
        vv.setRowHeightProvider([](int i) { return 26 + (i % 5) * 6; });
        const auto h1 = std::chrono::high_resolution_clock::now();
        cmds.clear();
        vv.setScrollOffset(0, vv.maximumScrollY() / 2);
        vv.paintTree(canvas);
        std::printf("  variable height: 100k rows prefix-sum built in %.3f ms, painted %d rows @mid scroll\n",
                    std::chrono::duration<double, std::milli>(h1 - h0).count(), vv.paintedRows());
    }

    // 对照：同样思路用"真实控件铺满"（ScrollArea + 两万个行控件）
    {
        const int realRows = 20000;
        const auto c0 = std::chrono::high_resolution_clock::now();
        auto area = makeScrollTree(realRows, vw, vh);
        const auto c1 = std::chrono::high_resolution_clock::now();

        DisplayList full;
        DisplayListCanvas fullCanvas(full, Rect(0, 0, vw, realRows * rowH + 8), 1.0f);
        const auto f0 = std::chrono::high_resolution_clock::now();
        area->content()->paintTree(fullCanvas);  // 不裁：全树都录
        const auto f1 = std::chrono::high_resolution_clock::now();
        std::printf("  real widgets %d rows : built %.2f ms, live widgets %d, full-tree cmds %zu in %.2f ms\n",
                    realRows, std::chrono::duration<double, std::milli>(c1 - c0).count(), realRows, full.size(),
                    std::chrono::duration<double, std::milli>(f1 - f0).count());
    }
}

// P0 视觉原料：渐变 / 圆角裁剪 / 组透明的正确性与开销
bool runVisualVerify(int w, int h) {
    // 用真的画布录制，而不是手搓 DrawCmd —— 这样录进去的就是控件 paint() 会录到的东西
    DisplayList scene;
    DisplayListCanvas c(scene, Rect(0, 0, w, h), 1.f);

    // 底：竖向渐变
    c.fillRect(Rect(0, 0, w, h), Brush::linear(Rect(0, 0, w, h), true)
                                     .stop(0.f, Color::fromHex(0x303C56))
                                     .stop(1.f, Color::fromHex(0x101620)));

    // 圆角裁剪：容器 200x120，里面的方块 300 宽，四角应被切圆、右边被切平
    c.save();
    c.clipRoundRect(Rect(20, 20, 200, 120), 18);
    c.fillRect(Rect(20, 20, 300, 120), Color::fromHex(0x2FC18C));
    c.restore();

    // 径向渐变
    c.fillRoundRect(Rect(240, 20, 140, 120), 14,
                    Brush::radial(PointF(310.f, 80.f), 70.f).stop(0.f, Color::fromHex(0x6BA1FF)).stop(1.f, Color::fromHex(0x1B2A44)));

    // 组透明：两个半透明圆重叠，重叠处必须与单圆同亮度
    c.beginOpacity(0.5f);
    c.fillEllipse(Rect(20, 170, 100, 100), Color::fromHex(0x6BA1FF));
    c.fillEllipse(Rect(70, 170, 100, 100), Color::fromHex(0x6BA1FF));
    c.endOpacity();

    std::vector<uint32_t> a(static_cast<size_t>(w) * h, 0u);
    std::vector<uint32_t> b(static_cast<size_t>(w) * h, 0u);
    EngineConfig cfg;
    cfg.multithreaded = false;
    setEngineConfig(cfg);
    Renderer single;
    Surface sa = Surface::fromBuffer(a.data(), w, h, w, PixelFormat::BGRA8);
    single.render(sa, scene);

    const double t0 = ms();
    cfg.multithreaded = hardwareThreadCount() > 1;
    cfg.threadCount = hardwareThreadCount();
    setEngineConfig(cfg);
    Renderer multi;
    Surface sb = Surface::fromBuffer(b.data(), w, h, w, PixelFormat::BGRA8);
    multi.render(sb, scene);
    const double tMulti = ms() - t0;

    cfg.multithreaded = false;
    setEngineConfig(cfg);
    const double t1 = ms();
    single.render(sa, scene);
    const double tSingle = ms() - t1;

    size_t diff = 0;
    int maxd = 0;
    for (size_t i = 0; i < a.size(); ++i) {
        if (a[i] == b[i]) continue;
        ++diff;
        for (int k = 0; k < 4; ++k) {
            const int d = static_cast<int>(reinterpret_cast<const uint8_t*>(&a[i])[k]) -
                          static_cast<int>(reinterpret_cast<const uint8_t*>(&b[i])[k]);
            if (d > maxd) maxd = d;
            if (-d > maxd) maxd = -d;
        }
    }

    auto px = [&](int x, int y) { return a[static_cast<size_t>(y) * w + x]; };
    auto hex = [](uint32_t v) {
        char buf[16];
        std::snprintf(buf, sizeof buf, "%08X", v);
        return std::string(buf);
    };

    // 两圆圆心 (70,220) 与 (120,220)，x=95 处是重叠区，x=40 处只有左圆
    const uint32_t onlyOne = px(40, 220);
    const uint32_t overlap = px(95, 220);
    // 圆角卡片的角上：(20,20) 附近应被切掉（露出渐变底），中心应是纯绿
    const uint32_t corner = px(22, 22);
    const uint32_t center = px(120, 80);
    // 右边超出容器宽度的部分 (225,80) 应被裁掉
    const uint32_t pastClip = px(225, 80);

    std::printf("\nP0 视觉原料 (%dx%d)\n", w, h);
    std::printf("  单线程 / 多线程逐像素 : %zu px differ, max delta = %d\n", diff, maxd);
    std::printf("  raster single/threaded: %.3f / %.3f ms  (%.2fx)\n", tSingle, tMulti,
                tMulti > 0 ? tSingle / tMulti : 0.0);
    std::printf("  组透明 单圆=%s 重叠=%s  %s\n", hex(onlyOne).c_str(), hex(overlap).c_str(),
                onlyOne == overlap ? "OK（无二次衰减）" : "!! 重叠处被加深了");
    std::printf("  圆角   角上=%s 中心=%s  右溢出=%s\n", hex(corner).c_str(), hex(center).c_str(), hex(pastClip).c_str());
    // 角上不等于纯绿、中心等于纯绿，说明圆角真的裁了；右溢出不等于纯绿，说明矩形裁剪也在
    const bool clipOk = center != corner && pastClip != center;
    std::printf("  圆角裁剪              : %s\n", clipOk ? "OK" : "!! 没生效");
    std::printf("  遮罩缓存              : %zu 张 / %zu 字节\n", multi.maskCount(), multi.lastMaskBytes());

    // ---- 单项开销：同一块面积的四种画法，只比"多出来的那一份" ----
    {
        const int bw = 1920, bh = 1080;
        std::vector<uint32_t> buf(static_cast<size_t>(bw) * bh, 0u);
        Surface s = Surface::fromBuffer(buf.data(), bw, bh, bw, PixelFormat::BGRA8);
        Renderer r;
        EngineConfig one;
        one.multithreaded = false;
        setEngineConfig(one);

        auto bench = [&](const char* name, auto&& build) {
            DisplayList l;
            DisplayListCanvas cv(l, Rect(0, 0, bw, bh), 1.f);
            build(cv);
            r.render(s, l);  // 预热（遮罩生成也在这一帧）
            const int n = 30;
            const double t0 = ms();
            for (int i = 0; i < n; ++i) r.render(s, l);
            return (ms() - t0) / n;
        };

        const Color solid = Color::fromHex(0x4C8DFF);
        const Brush grad = Brush::linear(Rect(0, 0, bw, bh), true)
                               .stop(0.f, Color::fromHex(0x303C56))
                               .stop(1.f, Color::fromHex(0x101620));

        const double tSolid = bench("solid", [&](Canvas& c) { c.fillRect(Rect(0, 0, bw, bh), solid); });
        const double tGrad = bench("grad", [&](Canvas& c) { c.fillRect(Rect(0, 0, bw, bh), grad); });

        // 真·对角 / 径向：走不了"一行一色"的快路，每像素都要算 t + 查表 + 合成，
        // 这才是渐变真正的成本所在（竖向渐变那条曲线漂亮是因为它退化成逐行 fill）。
        const Brush gradH = Brush::linear(Rect(0, 0, bw, bh), false)
                                .stop(0.f, Color::fromHex(0x303C56))
                                .stop(1.f, Color::fromHex(0x101620));
        const Brush gradDiag = Brush::linear(PointF(0.f, 0.f), PointF(static_cast<float>(bw), static_cast<float>(bh)))
                                   .stop(0.f, Color::fromHex(0x303C56))
                                   .stop(1.f, Color::fromHex(0x101620));
        const Brush gradRadial = Brush::radial(PointF(bw * 0.5f, bh * 0.5f), bh * 0.7f)
                                     .stop(0.f, Color::fromHex(0x6BA1FF))
                                     .stop(1.f, Color::fromHex(0x1B2A44));
        const double tGradH = bench("gradH", [&](Canvas& c) { c.fillRect(Rect(0, 0, bw, bh), gradH); });
        const double tGradDiag = bench("gradDiag", [&](Canvas& c) { c.fillRect(Rect(0, 0, bw, bh), gradDiag); });
        const double tGradRadial =
            bench("gradRadial", [&](Canvas& c) { c.fillRect(Rect(0, 0, bw, bh), gradRadial); });
        // 圆角 + 斜向渐变：走轮廓填充（每像素还有覆盖率），是卡片/按钮最常见的形态
        const double tGradRound = bench("gradRound", [&](Canvas& c) {
            c.fillRoundRect(Rect(0, 0, bw, bh), 40, gradDiag);
        });
        // 逐帧看遮罩路径：如果前几十帧慢、后面自己变快，就是"暖机"而不是"路径慢"。
        {
            DisplayList l;
            DisplayListCanvas cv(l, Rect(0, 0, bw, bh), 1.f);
            cv.clipRoundRect(Rect(0, 0, bw, bh), 40);
            cv.fillRect(Rect(0, 0, bw, bh), solid);
            std::printf("  遮罩逐帧(位置7)        :");
            for (int i = 0; i < 60; ++i) {
                const double t0 = ms();
                r.render(s, l);
                if (i % 10 == 0) std::printf(" %6.3f", ms() - t0);
            }
            std::printf("\n");
        }
        const double tMask = bench("mask", [&](Canvas& c) {
            c.clipRoundRect(Rect(0, 0, bw, bh), 40);
            c.fillRect(Rect(0, 0, bw, bh), solid);
        });
        // 轮廓路径（每条边逐行求交 + 垂直 4 子采样累加覆盖率）—— 不带遮罩，
        // 纯看扫描线本身的成本：跟"圆角遮罩"那条对比，就知道钱花在扫描线还是遮罩查表上。
        const double tContourRound = bench("contourRound", [&](Canvas& c) {
            c.fillRoundRect(Rect(0, 0, bw, bh), 40, solid);
        });
        const double tContourEllipse = bench("contourEllipse", [&](Canvas& c) {
            c.fillEllipse(Rect(0, 0, bw, bh), solid);
        });
        // 只跑扫描线（覆盖率生成到字节缓冲），不含任何合成 —— 上面两个减去它，
        // 剩下的就是"覆盖率→像素"这段的钱。这条不进 bench()，因为它跟 DisplayList 无关。
        // 注意 coverage() 用的是字形口径（16 子采样 + 不跳内部整段），比填充口径重得多，
        // 只用来看"扫描线随子采样数的变化趋势"。
        // 扫描线净成本：同一块表面、同一支笔，一次 fillRectFast、一次轮廓 fill。
        // 两者只差"边求交 + 子采样累加覆盖率"，差多少就是扫描线本身的账。
        // 再按 256×256 切片调一遍，模拟渲染器的分块光栅 —— 分块后这笔账会翻好几倍，
        // 因为同一行会被每一列 tile 各扫一次（这才是圆角填充真正贵的地方）。
        {
            std::vector<uint32_t> pixels(static_cast<size_t>(bw) * bh, 0xFF000000u);
            Surface fs = Surface::fromBuffer(pixels.data(), bw, bh, bw, PixelFormat::BGRA8);
            const RasterBrush rb = makeBrush(solid, PixelFormat::BGRA8, false);
            Rasterizer rz;
            const Contours rectC = makeRectContour(Rect(0, 0, bw, bh));
            const Contours roundC = makeRoundRectContour(Rect(0, 0, bw, bh), 40);
            const Rect hint(0, 0, bw, bh);
            auto timeIt = [&](auto&& fn) {
                fn();
                const int n = 30;
                const double t0 = ms();
                for (int i = 0; i < n; ++i) fn();
                return (ms() - t0) / n;
            };
            const double tFast = timeIt([&] { rz.fillRectFast(fs, Rect(0, 0, bw, bh), rb, nullptr); });
            const double tRectC = timeIt([&] { rz.fill(fs, rectC, hint, rb, nullptr); });
            const double tRoundC = timeIt([&] { rz.fill(fs, roundC, hint, rb, nullptr); });
            auto tilesOnce = [&](int tw, int th) {
                for (int ty = 0; ty < bh; ty += th) {
                    for (int tx = 0; tx < bw; tx += tw) {
                        Surface tile = fs;
                        tile.ox = tx;
                        tile.oy = ty;
                        tile.width = std::min(tw, bw - tx);
                        tile.height = std::min(th, bh - ty);
                        tile.pixels = fs.pixels + static_cast<size_t>(ty) * bw + tx;
                        tile.stride = bw;
                        tile.clip = Rect(tx, ty, tile.width, tile.height);
                        rz.fill(tile, roundC, hint, rb, nullptr);
                    }
                }
            };
            const double tT1 = timeIt([&] { tilesOnce(bw, bh); });
            const double tT4 = timeIt([&] { tilesOnce(960, 540); });
            const double tT40 = timeIt([&] { tilesOnce(256, 256); });
            std::printf("  扫描线净成本           : 快路 %6.3f / 矩形轮廓 %6.3f / 圆角轮廓 %6.3f ms\n", tFast, tRectC,
                        tRoundC);
            std::printf("  圆角轮廓 分块 1/4/40    : %6.3f / %6.3f / %6.3f ms  (同样的像素，越切越慢)\n", tT1, tT4,
                        tT40);
            // 椭圆单独一组：内接矩形快路能救的是"内部 tile"，救不了"整块落在椭圆外、
            // 却还要把每行都扫一遍再输出空跨度"的那些角落 tile —— 这笔账要单独看见。
            const Contours ellC = makeEllipseContour(Rect(0, 0, bw, bh));
            const double tEll1 = timeIt([&] { rz.fill(fs, ellC, hint, rb, nullptr); });
            auto ellTiles = [&](int tw, int th) {
                for (int ty = 0; ty < bh; ty += th) {
                    for (int tx = 0; tx < bw; tx += tw) {
                        Surface tile = fs;
                        tile.ox = tx;
                        tile.oy = ty;
                        tile.width = std::min(tw, bw - tx);
                        tile.height = std::min(th, bh - ty);
                        tile.pixels = fs.pixels + static_cast<size_t>(ty) * bw + tx;
                        tile.stride = bw;
                        tile.clip = Rect(tx, ty, tile.width, tile.height);
                        rz.fill(tile, ellC, hint, rb, nullptr);
                    }
                }
            };
            const double tEll40 = timeIt([&] { ellTiles(256, 256); });
            std::printf("  椭圆轮廓 分块 1/40      : %6.3f / %6.3f ms  (1 tile 也这么贵 = 不是分块的问题)\n", tEll1,
                        tEll40);
        }

        // 渲染器口径：同样的整屏矩形，一条走 FillRect 快路、一条走 FillRoundRect 轮廓，
        // 单线程 vs 多线程分开看 —— 用来区分"每 tile 的轮廓重建"和"任务分发"两笔账。
        {
            const EngineConfig before = engineConfig();
            auto timeList = [&](CmdType type, bool mt) {
                EngineConfig cfg;
                cfg.multithreaded = mt;
                setEngineConfig(cfg);
                DisplayList l;
                DisplayListCanvas cv(l, Rect(0, 0, bw, bh), 1.f);
                if (type == CmdType::FillRect) {
                    cv.fillRect(Rect(0, 0, bw, bh), solid);
                } else {
                    cv.fillRoundRect(Rect(0, 0, bw, bh), 40, solid);
                }
                r.render(s, l);
                const int n = 30;
                const double t0 = ms();
                for (int i = 0; i < n; ++i) r.render(s, l);
                const double t = (ms() - t0) / n;
                return t;
            };
            const double a = timeList(CmdType::FillRect, false);
            const double b = timeList(CmdType::FillRoundRect, false);
            const double c = timeList(CmdType::FillRect, true);
            const double d = timeList(CmdType::FillRoundRect, true);
            std::printf("  渲染器口径             : 矩形 单线程 %6.3f / 多线程 %6.3f；圆角 单线程 %6.3f / 多线程 %6.3f ms\n",
                        a, c, b, d);
            EngineConfig back = before;  // 必须还原"本块开头"的配置（单线程），不能回默认值
            setEngineConfig(back);
        }

        const double tGroup = bench("group", [&](Canvas& c) {
            c.beginOpacity(0.5f);
            c.fillRect(Rect(0, 0, bw, bh), solid);
            c.endOpacity();
        });
        // 半透明纯色：UI 里的高亮底、蒙层、禁用态、圆角半透明卡片全靠这条
        const Color scrim = Color(76, 141, 255, 128);
        const double tScrim = bench("scrim", [&](Canvas& c) { c.fillRect(Rect(0, 0, bw, bh), scrim); });
        const double tScrimMask = bench("scrimMask", [&](Canvas& c) {
            c.clipRoundRect(Rect(0, 0, bw, bh), 40);
            c.fillRect(Rect(0, 0, bw, bh), scrim);
        });
        const double tScrimRound = bench("scrimRound", [&](Canvas& c) {
            c.fillRoundRect(Rect(0, 0, bw, bh), 40, scrim);
        });
        // 遮罩路径的账：曾经"圆角裁剪 + 不透明填充"是 0.69ms（单色只要 0.21ms），
        // 3.3x 全花在逐像素查覆盖率表上。直边带 tile 摘遮罩之后这条账应该基本抹平。
        // 这里同时打单线程与多线程：UI 实际跑的是多线程，单线程只用来算加速比。
        {
            const EngineConfig before = engineConfig();
            auto split = [&](const char* label, bool opaqueFill, bool clipped, bool mt) {
                EngineConfig c = engineConfig();
                c.multithreaded = mt;
                setEngineConfig(c);
                DisplayList l;
                DisplayListCanvas cv(l, Rect(0, 0, bw, bh), 1.f);
                if (clipped) cv.clipRoundRect(Rect(0, 0, bw, bh), 40);
                cv.fillRect(Rect(0, 0, bw, bh), opaqueFill ? solid : scrim);
                r.render(s, l);
                const int n = 30;
                const double t0 = ms();
                for (int i = 0; i < n; ++i) r.render(s, l);
                const double t = (ms() - t0) / n;
                std::printf("  遮罩拆分 %-14s  : %6.3f ms  (prepare %6.3f / raster %6.3f / tiles %zu)\n", label, t,
                            r.lastPrepareMs(), r.lastRasterMs(), r.lastTileCount());
                EngineConfig back = before;
                setEngineConfig(back);
            };
            split("不透明", true, false, false);
            split("不透明+遮罩", true, true, false);
            split("半透明", false, false, false);
            split("半透明+遮罩", false, true, false);
            split("不透明+遮罩 多线程", true, true, true);
            split("半透明+遮罩 多线程", false, true, true);
            // 同一张图，用 bench() 的口气再测一次：用来区分"是测量方式有别"还是"前后顺序有关"
            const double tMaskLate = bench("maskLate", [&](Canvas& c) {
                c.clipRoundRect(Rect(0, 0, bw, bh), 40);
                c.fillRect(Rect(0, 0, bw, bh), solid);
            });
            std::printf("  遮罩拆分 %-14s  : %6.3f ms  (bench() 口径，同一个图)\n", "benchLate", tMaskLate);
        }

        // 小卡片场景：真实 UI 里的组透明几乎都是"一张小卡片/一段文字"，不是铺满整屏。
        // 铺 200 个 120x40 半透明卡片，直接反映"按组内容包围盒裁剪"的效果。
        auto cards = [&](Canvas& c, bool group) {
            for (int gy = 0; gy < 10; ++gy)
                for (int gx = 0; gx < 20; ++gx) {
                    const Rect r(gx * 94 + 4, gy * 104 + 4, 120, 40);
                    if (group) c.beginOpacity(0.5f);
                    c.fillRect(r, solid);
                    if (group) c.endOpacity();
                }
        };
        const double tCardDirect = bench("cardsDirect", [&](Canvas& c) { cards(c, false); });
        const double tCardGroup = bench("cardsGroup", [&](Canvas& c) { cards(c, true); });
        // 小渐变卡片：真实 UI 里渐变几乎都是卡片/按钮那么小，这时 256 项 LUT 的构建
        // 成本会和逐像素成本同量级 —— 这一行专门检验 LUT 缓存。
        const Brush cardGrad = Brush::linear(PointF(0.f, 0.f), PointF(120.f, 40.f))
                                   .stop(0.f, Color::fromHex(0x3A4A66))
                                   .stop(1.f, Color::fromHex(0x1B2436));
        const double tCardGrad = bench("cardsGrad", [&](Canvas& c) {
            for (int gy = 0; gy < 10; ++gy)
                for (int gx = 0; gx < 20; ++gx) c.fillRect(Rect(gx * 94 + 4, gy * 104 + 4, 120, 40), cardGrad);
        });

        // 固定开销拆解：① 只铺 2000 个小矩形（每图元流水线成本）
        //                ② 套一个 alpha=1 的组（多两条 Push/Pop 图元，但不开离屏）
        //                ③ 真组透明 0.5
        // 三者相减，才知道"每图元流水线" / "组命令扫描" / "离屏+合成"各占多少。
        const double tTinyDirect = bench("tinyDirect", [&](Canvas& c) {
            for (int gy = 0; gy < 40; ++gy)
                for (int gx = 0; gx < 50; ++gx) c.fillRect(Rect(gx * 38 + 2, gy * 26 + 2, 2, 2), solid);
        });
        const double tTinyG1 = bench("tinyGroup1", [&](Canvas& c) {
            for (int gy = 0; gy < 40; ++gy)
                for (int gx = 0; gx < 50; ++gx) {
                    c.beginOpacity(1.0f);
                    c.fillRect(Rect(gx * 38 + 2, gy * 26 + 2, 2, 2), solid);
                    c.endOpacity();
                }
        });
        const double tTiny = bench("tinyGroup", [&](Canvas& c) {
            for (int gy = 0; gy < 40; ++gy)
                for (int gx = 0; gx < 50; ++gx) {
                    c.beginOpacity(0.5f);
                    c.fillRect(Rect(gx * 38 + 2, gy * 26 + 2, 2, 2), solid);
                    c.endOpacity();
                }
        });
        // 阴影：96 张 140x90 卡片。三档对照 —— 无阴影 / 硬阴影（blur=0）/ 软阴影（blur=8），
        // 差值就是"软影那圈半透明面积"的钱。遮罩按尺寸缓存，预热帧之后每帧只剩 blit。
        auto cardShadow = [&](Canvas& c, int mode) {
            for (int gy = 0; gy < 8; ++gy)
                for (int gx = 0; gx < 12; ++gx) {
                    const Rect r(gx * 158 + 12, gy * 132 + 12, 140, 90);
                    if (mode) {
                        Canvas::ShadowSpec sp;
                        sp.dx = 0.f;
                        sp.dy = 3.f;
                        sp.blur = mode == 1 ? 8.f : 0.f;
                        sp.color = Color(0, 0, 0, 90);
                        c.drawShadow(r, 10, sp);
                    }
                    c.fillRoundRect(r, 10, solid);
                }
        };
        const double tShadowNone = bench("shadowNone", [&](Canvas& c) { cardShadow(c, 0); });
        const double tShadowHard = bench("shadowHard", [&](Canvas& c) { cardShadow(c, 2); });
        const double tShadowSoft = bench("shadowSoft", [&](Canvas& c) { cardShadow(c, 1); });
        // 冷启动成本：96 张不同尺寸的软影遮罩从零算起（拖拽缩放时就是这个口径）
        {
            const auto t0 = std::chrono::steady_clock::now();
            size_t bytes = 0;
            for (int i = 0; i < 96; ++i) {
                std::vector<uint8_t> shape;
                makeRoundRectMask(140 + i % 5, 90 + i % 7, 10.f + static_cast<float>(i % 3), shape);
                bytes += shape.size();
            }
            const auto t1 = std::chrono::steady_clock::now();
            const double msShape = std::chrono::duration<double, std::milli>(t1 - t0).count();
            const auto t2 = std::chrono::steady_clock::now();
            size_t bytes2 = 0;
            for (int i = 0; i < 96; ++i) {
                const ShadowMask m =
                    makeOuterShadowMask(140 + i % 5, 90 + i % 7, 10.f + static_cast<float>(i % 3), 8.f);
                bytes2 += m.alpha.size();
            }
            const auto t3 = std::chrono::steady_clock::now();
            const double msFull = std::chrono::duration<double, std::milli>(t3 - t2).count();
            std::printf("  阴影遮罩 96 张冷启动    : %6.3f ms  (%.1f KB; 其中形状 %6.3f ms, 模糊 %6.3f ms)\n",
                        msFull, static_cast<double>(bytes2) / 1024.0, msShape, msFull - msShape);
            (void)bytes;
        }

        const double px = static_cast<double>(bw) * bh;
        std::printf("  单色铺满 1920x1080     : %6.3f ms  (%.0f MPix/s)\n", tSolid, px / 1e6 / (tSolid / 1000.0));
        std::printf("  渐变铺满              : %6.3f ms  (%.2fx 单色)\n", tGrad, tGrad / tSolid);
        std::printf("  横向渐变铺满          : %6.3f ms  (%.2fx 单色)\n", tGradH, tGradH / tSolid);
        std::printf("  对角渐变铺满          : %6.3f ms  (%.2fx 单色)\n", tGradDiag, tGradDiag / tSolid);
        std::printf("  径向渐变铺满          : %6.3f ms  (%.2fx 单色)\n", tGradRadial, tGradRadial / tSolid);
        std::printf("  圆角 + 斜向渐变        : %6.3f ms  (%.2fx 单色)\n", tGradRound, tGradRound / tSolid);
        std::printf("  圆角遮罩 + 单色        : %6.3f ms  (%.2fx 单色)\n", tMask, tMask / tSolid);
        std::printf("  圆角轮廓 + 单色        : %6.3f ms  (%.2fx 单色)\n", tContourRound, tContourRound / tSolid);
        std::printf("  椭圆轮廓 + 单色        : %6.3f ms  (%.2fx 单色)\n", tContourEllipse, tContourEllipse / tSolid);
        std::printf("  组透明 0.5 + 单色      : %6.3f ms  (%.2fx 单色)\n", tGroup, tGroup / tSolid);
        std::printf("  半透明单色 50%%         : %6.3f ms  (%.2fx 单色)\n", tScrim, tScrim / tSolid);
        std::printf("  圆角遮罩 + 半透明      : %6.3f ms  (%.2fx 单色)\n", tScrimMask, tScrimMask / tSolid);
        std::printf("  圆角半透明填充         : %6.3f ms  (%.2fx 单色)\n", tScrimRound, tScrimRound / tSolid);
        std::printf("  200 小卡片 直绘        : %6.3f ms\n", tCardDirect);
        std::printf("  200 小卡片 对角渐变    : %6.3f ms  (%.2fx 直绘)\n", tCardGrad, tCardGrad / tCardDirect);
        std::printf("  200 小卡片 组透明 0.5  : %6.3f ms  (%.2fx 直绘)\n", tCardGroup, tCardGroup / tCardDirect);
        std::printf("  2000 个 2x2 组透明(固定开销): %6.3f ms  (%.3f us/组)\n", tTiny, tTiny * 1000.0 / 2000.0);
        std::printf("   └ 只铺 2x2 不套组        : %6.3f ms  (%.3f us/图元)\n", tTinyDirect,
                    tTinyDirect * 1000.0 / 2000.0);
        std::printf("   └ 套 alpha=1 组(不离屏)  : %6.3f ms  (%.3f us/组)\n", tTinyG1, tTinyG1 * 1000.0 / 2000.0);
        std::printf("  96 卡片 r=10 无阴影      : %6.3f ms\n", tShadowNone);
        std::printf("  96 卡片 + 硬阴影         : %6.3f ms  (+%.3f ms / %.2fx)\n", tShadowHard,
                    tShadowHard - tShadowNone, tShadowHard / tShadowNone);
        std::printf("  96 卡片 + 软阴影 blur=8  : %6.3f ms  (+%.3f ms / %.2fx)\n", tShadowSoft,
                    tShadowSoft - tShadowNone, tShadowSoft / tShadowNone);
    }

    EngineConfig restore;
    setEngineConfig(restore);
    return diff == 0;
}

// 双缓冲逐像素比对：验证多线程结果与单线程完全一致
bool runVerify(const DisplayList& scene, int w, int h) {
    std::vector<uint32_t> a(static_cast<size_t>(w) * h, 0xCCCCCCCCu);
    std::vector<uint32_t> b(static_cast<size_t>(w) * h, 0xCCCCCCCCu);
    Surface sa = Surface::fromBuffer(a.data(), w, h, w, PixelFormat::BGRA8);
    Surface sb = Surface::fromBuffer(b.data(), w, h, w, PixelFormat::BGRA8);

    EngineConfig cfg = engineConfig();

    cfg.multithreaded = false;
    setEngineConfig(cfg);
    Renderer single;
    single.render(sa, scene);

    const int threads = hardwareThreadCount();
    cfg.multithreaded = threads > 1;
    cfg.threadCount = threads;
    setEngineConfig(cfg);
    Renderer multi;
    multi.render(sb, scene);

    size_t diffCount = 0;
    int maxDiff = 0;
    for (size_t i = 0; i < a.size(); ++i) {
        if (a[i] == b[i]) continue;
        ++diffCount;
        const uint8_t* pa = reinterpret_cast<const uint8_t*>(&a[i]);
        const uint8_t* pb = reinterpret_cast<const uint8_t*>(&b[i]);
        for (int k = 0; k < 4; ++k) {
            const int d = static_cast<int>(pa[k]) - static_cast<int>(pb[k]);
            if (d > maxDiff) maxDiff = d;
            if (-d > maxDiff) maxDiff = -d;
        }
    }
    std::printf("verify      : %zu / %zu px differ (%.4f%%), max channel delta = %d  [threads=%d]\n", diffCount,
                a.size(), 100.0 * static_cast<double>(diffCount) / static_cast<double>(a.size()), maxDiff, threads);

    // gamma 开关差异：只应在半透明/抗锯齿边缘上体现
    cfg.gammaCorrectBlend = false;
    setEngineConfig(cfg);
    single.render(sb, scene);  // 重新用 gamma-off 覆盖 b（single 仍单线程）
    cfg.multithreaded = false;
    cfg.gammaCorrectBlend = true;
    setEngineConfig(cfg);
    single.render(sa, scene);
    size_t gDiff = 0;
    int gMax = 0;
    for (size_t i = 0; i < a.size(); ++i) {
        if (a[i] == b[i]) continue;
        ++gDiff;
        const uint8_t* pa = reinterpret_cast<const uint8_t*>(&a[i]);
        const uint8_t* pb = reinterpret_cast<const uint8_t*>(&b[i]);
        for (int k = 0; k < 4; ++k) {
            const int d = static_cast<int>(pa[k]) - static_cast<int>(pb[k]);
            if (d > gMax) gMax = d;
            if (-d > gMax) gMax = -d;
        }
    }
    std::printf("gamma off/on: %zu px differ (%.4f%%), max channel delta = %d\n", gDiff,
                100.0 * static_cast<double>(gDiff) / static_cast<double>(a.size()), gMax);

    // 恢复默认配置：后面的段（滚动/虚拟列表/图层）不能继承单线程 + gamma 的状态
    EngineConfig restore;
    setEngineConfig(restore);
    return diffCount == 0;
}

// 线程扩展性：同一场景，逐档改工作线程数
void runScale(const DisplayList& scene, int w, int h) {
    std::vector<uint32_t> pixels(static_cast<size_t>(w) * h);
    Surface s = Surface::fromBuffer(pixels.data(), w, h, w, PixelFormat::BGRA8);
    Renderer r;

    const int hw = hardwareThreadCount();
    std::printf("\nscale       : hardware threads = %d\n", hw);
    std::printf("  threads      ms/frame   prepare      raster    speedup\n");

    int list[] = {1, 2, 4, 8, 16};
    double base = 0.0;
    for (int n : list) {
        if (n > hw && n != 1) break;
        EngineConfig cfg = engineConfig();
        cfg.multithreaded = n > 1;
        cfg.threadCount = n;
        setEngineConfig(cfg);
        r.render(s, scene);  // 预热（含建池）
        const double ms = timeRender(r, s, scene, 40);
        if (n == 1) base = ms;
        std::printf("  %5d      %7.3f     %6.3f     %7.3f    %5.2fx\n", n, ms, r.lastPrepareMs(), r.lastRasterMs(),
                    base > 0 ? base / ms : 1.0);
    }

    EngineConfig cfg = engineConfig();
    cfg.multithreaded = true;
    cfg.threadCount = 0;
    setEngineConfig(cfg);
}

// 脏区收益：同一条 DisplayList，只重画一小块时的整条管线耗时
void runDirty(const DisplayList& scene, int w, int h) {
    std::vector<uint32_t> pixels(static_cast<size_t>(w) * h);
    Surface s = Surface::fromBuffer(pixels.data(), w, h, w, PixelFormat::BGRA8);
    Renderer r;

    r.render(s, scene);  // 预热：填满 Prim 缓存
    std::printf("\ndirty       : prim cache reuse %zu / rebuild %zu\n", r.lastReusedPrimitives(),
                r.lastRebuiltPrimitives());

    auto measure = [&](const std::vector<Rect>& regions, const char* label) {
        r.render(s, scene, regions);
        const auto t0 = std::chrono::high_resolution_clock::now();
        const int frames = 200;
        for (int i = 0; i < frames; ++i) r.render(s, scene, regions);
        const auto t1 = std::chrono::high_resolution_clock::now();
        const double ms = std::chrono::duration<double, std::milli>(t1 - t0).count() / frames;
        std::printf("  %-22s %7.3f ms   tiles=%zu\n", label, ms, r.lastTileCount());
    };

    measure({Rect(0, 0, w, h)}, "whole frame");
    measure({Rect(1024, 640, 256, 256)}, "1 tile (256x256)");
    measure({Rect(1024, 640, 64, 64)}, "cursor-ish (64x64)");
    measure({Rect(512, 320, 1024, 512)}, "8 tiles (1024x512)");
    std::printf("  after warmup: reuse %zu / rebuild %zu prims\n", r.lastReusedPrimitives(),
                r.lastRebuiltPrimitives());
}

// 滚动视图：视口裁剪到底省掉多少条指令
// 关键指标不是"像素快了多少"，而是"记录阶段少了多少条 DrawCmd"——
// 视口外的整棵子树一条指令都不录，这才是滚动能撑住大列表的原因。
class BenchRow : public Widget {
public:
    explicit BenchRow(int index, Widget* parent) : Widget(parent), idx_(index) {}

    Size sizeHint() const override { return Size(240, 34); }
    Size minimumSizeHint() const override { return Size(80, 34); }

    void paint(Canvas& c) override {
        c.fillRect(rect(), idx_ % 2 ? Color::fromHex(0x1B1F26) : Color::fromHex(0x171B21));
        c.setFont(FontSpec{"Microsoft YaHei UI", 10, false, false});
        c.drawText(rect().adjusted(14, 0, 12, 0), "行 " + std::to_string(idx_) + " · DisplayList 视口裁剪 1234567890",
                   Color::fromHex(0xDDE3EC), AlignLeft | AlignVCenter);
    }

private:
    int idx_ = 0;
};

std::unique_ptr<ScrollArea> makeScrollTree(int rows, int w, int h) {
    auto area = std::make_unique<ScrollArea>();
    area->setGeometry(Rect(0, 0, w, h));

    auto* content = new Widget();
    auto* lay = new Layout(Layout::Vertical, Margins(0), 0);
    content->setLayout(std::unique_ptr<Layout>(lay));
    for (int i = 0; i < rows; ++i) lay->addWidget(new BenchRow(i, content));

    area->setContent(content);
    return area;
}

void runScroll() {
    const int vw = 900;
    const int vh = 600;
    const int rows = 500;
    auto area = makeScrollTree(rows, vw, vh);

    DisplayList list;
    DisplayListCanvas canvas(list, Rect(0, 0, vw, vh), 1.0f);

    std::printf("\nscroll      : viewport %dx%d, %d rows (34px/row)\n", vw, vh, rows);

    auto measure = [&](const char* label, int y) {
        area->setScrollOffset(0, y);
        const int frames = 300;
        list.clear();
        area->paintTree(canvas);
        const size_t cmds = list.size();
        const int painted = area->paintedChildren();

        const auto t0 = std::chrono::high_resolution_clock::now();
        for (int i = 0; i < frames; ++i) {
            list.clear();
            area->paintTree(canvas);
        }
        const auto t1 = std::chrono::high_resolution_clock::now();
        const double ms = std::chrono::duration<double, std::milli>(t1 - t0).count() / frames;
        std::printf("  %-20s cmds=%4zu  rows painted=%2d/%d  %6.3f ms\n", label, cmds, painted, rows, ms);
    };

    measure("scroll top", 0);
    measure("scroll mid", (rows * 34) / 2);
    measure("scroll bottom", rows * 34);

    // 对照：不做视口裁剪，整棵树都录（画布按内容全高开，避免裁边界假象）
    Widget* content = area->content();
    DisplayList full;
    DisplayListCanvas fullCanvas(full, Rect(0, 0, vw, rows * 34 + 8), 1.0f);
    const int frames = 300;
    full.clear();
    content->paintTree(fullCanvas);
    const size_t fullCmds = full.size();
    const auto f0 = std::chrono::high_resolution_clock::now();
    for (int i = 0; i < frames; ++i) {
        full.clear();
        content->paintTree(fullCanvas);
    }
    const auto f1 = std::chrono::high_resolution_clock::now();
    std::printf("  %-20s cmds=%4zu  rows painted=%d/%d  %6.3f ms\n", "no culling (全树)",
                fullCmds, rows, rows,
                std::chrono::duration<double, std::milli>(f1 - f0).count() / frames);
}

// ---------------------------------------------------------------- 图层缓存
// 画一张卡片的"真实内容"：圆角底 + 描边 + 三行字 + 两根色条
void paintCard(Canvas& c, int w, int h, int hue) {
    c.fillRoundRect(Rect(0, 0, w, h), 12, Color::fromHex(0xFF1B1E26));
    c.strokeRoundRect(Rect(0, 0, w, h), 12, Color::fromHex(0xFF2C3140), visualStroke(c, 1));

    const uint32_t cols[3] = {0xFF4C8DFF, 0xFF35C08A, 0xFFE0A038};
    c.fillRoundRect(Rect(16, 16, 6, h - 32), 3, Color::fromHex(cols[hue % 3]));

    c.setFont(FontSpec{"Microsoft YaHei UI", 11, true, false});
    c.drawText(Rect(34, 14, w - 50, 22), "图层缓存 Layer Cache", Color::fromHex(0xFFE6E8EE),
               AlignLeft | AlignVCenter);
    c.setFont(FontSpec{"Microsoft YaHei UI", 9, false, false});
    c.drawText(Rect(34, 40, w - 50, 20), "内容不变 → 光栅化只做一次，之后每帧只 blit",
               Color::fromHex(0xFF9AA4B5), AlignLeft | AlignVCenter);
    c.drawText(Rect(34, 62, w - 50, 20), "滚动 / 平移 / 反复重绘 都是免费",
               Color::fromHex(0xFF6E7A8D), AlignLeft | AlignVCenter);

    for (int i = 0; i < 3; ++i) {
        c.fillRoundRect(Rect(34, 92 + i * 14, w - 68 - i * 40, 6), 3, Color::fromHex(0xFF2A303B));
        c.fillRoundRect(Rect(34, 92 + i * 14, (w - 68 - i * 40) * (60 - i * 15) / 100, 6), 3,
                        Color::fromHex(cols[(hue + i) % 3], 200));
    }
}

// 内容"昂贵"的卡片：多层半透明叠加（发光/渐变/阴影的典型形态）
// 每像素要做十几次预乘合成，这才是图层缓存真正的目标场景
void paintHeavyCard(Canvas& c, int w, int h) {
    c.save();
    c.clipRect(Rect(0, 0, w, h));  // 图层天然裁到自己那块，直画版也得裁，才可比
    c.fillRoundRect(Rect(0, 0, w, h), 12, Color::fromHex(0xFF1B1E26));
    c.strokeRoundRect(Rect(0, 0, w, h), 12, Color::fromHex(0xFF2C3140), visualStroke(c, 1));

    // 24 个同心半透明圆 = 一个软光晕
    const Color glow = Color::fromHex(0xFF4C8DFF, 18);
    for (int i = 24; i >= 1; --i) {
        const int r = i * 5;
        c.fillEllipse(Rect(w - 90 - r, h / 2 - r, r * 2, r * 2), glow);
    }
    // 12 条渐变带（用多条递减 alpha 的矩形模拟）
    for (int i = 0; i < 12; ++i) {
        c.fillRect(Rect(16, 20 + i * 9, w - 32, 9), Color::fromHex(0xFF35C08A, static_cast<uint8_t>(40 - i * 3)));
    }
    c.setFont(FontSpec{"Microsoft YaHei UI", 11, true, false});
    c.drawText(Rect(24, 110, w - 140, 22), "昂贵内容 · 光晕 + 渐变", Color::fromHex(0xFFE6E8EE),
               AlignLeft | AlignVCenter);
    c.restore();
}

template <typename PaintFn>
void runLayerCase(const char* title, PaintFn paint, int w, int h, float scale, int cw, int ch, int gap,
                  int idBase);

void runLayers(int w, int h, float scale) {
    const int cw = 420;
    const int ch = 150;
    const int gap = 16;

    auto paintSimple = [](Canvas& c, int cw2, int ch2) { paintCard(c, cw2, ch2, 0); };
    auto paintHeavy = [](Canvas& c, int cw2, int ch2) { paintHeavyCard(c, cw2, ch2); };

    runLayerCase("simple content (矩形+文字)", paintSimple, w, h, scale, cw, ch, gap, 100);
    runLayerCase("expensive content (光晕+渐变)", paintHeavy, w, h, scale, cw, ch, gap, 300);
}

template <typename PaintFn>
void runLayerCase(const char* title, PaintFn paint, int w, int h, float scale, int cw, int ch, int gap,
                  int idBase) {
    const int cols = (w - gap) / (cw + gap);
    const int rowsCount = (h - gap) / (ch + gap);
    const int count = cols * rowsCount;

    // 一张子列表，所有卡片共用（内容一样，位置不同）
    auto sub = std::make_shared<DisplayList>();
    {
        DisplayListCanvas sc(*sub, Rect(0, 0, cw, ch), scale);
        paint(sc, cw, ch);
    }

    DisplayList layered;
    DisplayList flat;
    for (DisplayList* l : {&layered, &flat}) {
        DrawCmd& bg = l->push(CmdType::FillRect);
        bg.rect = Rect(0, 0, w, h);
        bg.color = Color::fromHex(0xFF0F1115);
        bg.clip = Rect(0, 0, w, h);
    }

    DisplayListCanvas fc(flat, Rect(0, 0, w, h), scale);
    int id = idBase;
    for (int ry = 0; ry < rowsCount; ++ry) {
        for (int cx = 0; cx < cols; ++cx) {
            const int x = gap + cx * (cw + gap);
            const int y = gap + ry * (ch + gap);
            DrawCmd& lc = layered.push(CmdType::Layer);
            lc.rect = Rect(x, y, cw, ch);
            lc.clip = Rect(0, 0, w, h);
            lc.layerId = ++id;
            lc.layer = sub;

            fc.save();
            fc.translate(x, y);
            paint(fc, cw, ch);
            fc.restore();
        }
    }

    std::vector<uint32_t> pxL(static_cast<size_t>(w) * h);
    std::vector<uint32_t> pxF(static_cast<size_t>(w) * h);
    Surface sL = Surface::fromBuffer(pxL.data(), w, h, w, PixelFormat::BGRA8);
    Surface sF = Surface::fromBuffer(pxF.data(), w, h, w, PixelFormat::BGRA8);
    Renderer rL;
    Renderer rF;

    std::printf("\nlayers      : %s, %d 张 %dx%d, 画布 %dx%d\n", title, count, cw, ch, w, h);

    // 首帧：全部重建
    rL.render(sL, layered);
    std::printf("  first frame        : rebuild=%zu blit=%zu  %7.3f ms\n",
                rL.lastLayerRebuilds(), rL.lastLayerBlits(), rL.lastPrepareMs() + rL.lastRasterMs());

    // 稳态：内容一点没变，每帧只有 blit
    const int frames = 200;
    auto t0 = std::chrono::high_resolution_clock::now();
    for (int i = 0; i < frames; ++i) rL.render(sL, layered);
    auto t1 = std::chrono::high_resolution_clock::now();
    const double msL = std::chrono::duration<double, std::milli>(t1 - t0).count() / frames;

    // 对照：同样内容，一层不缓存，每帧老老实实光栅化
    rF.render(sF, flat);
    t0 = std::chrono::high_resolution_clock::now();
    for (int i = 0; i < frames; ++i) rF.render(sF, flat);
    t1 = std::chrono::high_resolution_clock::now();
    const double msF = std::chrono::duration<double, std::milli>(t1 - t0).count() / frames;

    std::printf("  steady (blit only) : rebuild=%zu blit=%zu  mem=%zu KB  %7.3f ms\n",
                rL.lastLayerRebuilds(), rL.lastLayerBlits(), rL.lastLayerBytes() / 1024, msL);
    std::printf("  no layers (flat)   : %7.3f ms  (%zu cmds)\n", msF, flat.size());
    std::printf("  => %.2fx %s, cmds %zu -> %zu\n", msF > msL ? msL / msF : msF / msL,
                msF > msL ? "faster" : "SLOWER", flat.size(), layered.size());

    // 平移场景：卡片整体下移 1px（内容不变）——真滚动就是这样
    t0 = std::chrono::high_resolution_clock::now();
    for (int i = 0; i < frames; ++i) {
        for (auto& cmd : layered.cmds) {
            if (cmd.type == CmdType::Layer) cmd.rect.y += 1;
        }
        rL.render(sL, layered);
        for (auto& cmd : layered.cmds) {
            if (cmd.type == CmdType::Layer) cmd.rect.y -= 1;
        }
    }
    t1 = std::chrono::high_resolution_clock::now();
    std::printf("  translate 1px/frame: rebuild=%zu blit=%zu  %7.3f ms\n", rL.lastLayerRebuilds(),
                rL.lastLayerBlits(), std::chrono::duration<double, std::milli>(t1 - t0).count() / frames);

    // 像素一致性：两条路径应该几乎逐像素相同
    rL.render(sL, layered);
    rF.render(sF, flat);
    size_t diffPixels = 0;
    int worst = 0;
    for (size_t i = 0; i < pxL.size(); ++i) {
        if (pxL[i] == pxF[i]) continue;
        ++diffPixels;
        for (int sh = 0; sh < 32; sh += 8) {
            const int d = std::abs(static_cast<int>((pxL[i] >> sh) & 0xFF) - static_cast<int>((pxF[i] >> sh) & 0xFF));
            if (d > worst) worst = d;
        }
    }
    std::printf("  pixel diff vs flat : %zu / %zu px  (max channel delta %d)\n", diffPixels, pxL.size(),
                worst);
    if (diffPixels > 1000) {
        int n = 0;
        for (size_t i = 0; i < pxL.size() && n < 4; ++i) {
            if (pxL[i] == pxF[i]) continue;
            std::printf("    at (%zu,%zu) layer=%08X flat=%08X\n", i % w, i / w, pxL[i], pxF[i]);
            ++n;
        }
    }

    // ---- 节流：一帧建层不超过 2 ms ----
    // 结论导向：并行建层已经把"全建"压到几毫秒，冷启动不需要节流；
    // 真正需要节流的是"一大批热层同时失效"（换主题、切语言），那时优先 blit 旧内容。
    {
        const EngineConfig saved = engineConfig();
        EngineConfig cfg = saved;
        cfg.layerRebuildBudgetMs = 2.0;
        setEngineConfig(cfg);

        std::vector<uint32_t> pxT(static_cast<size_t>(w) * h);
        Surface sT = Surface::fromBuffer(pxT.data(), w, h, w, PixelFormat::BGRA8);
        Renderer rT;

        rT.render(sT, layered);
        std::printf("  cold + budget 2ms  : rebuild=%zu fallback=%zu stale=%zu  %7.3f ms  (layerMs=%.2f)\n",
                    rT.lastLayerRebuilds(), rT.lastLayerFallback(), rT.lastLayerDeferredStale(),
                    rT.lastPrepareMs() + rT.lastLayerMs() + rT.lastRasterMs(), rT.lastLayerMs());

        // 稳态跑两帧，让自适应预算"学到"这一页的真实建层成本
        rT.render(sT, layered);
        rT.render(sT, layered);

        // 全部热层同时失效：预算生效，只重建一部分，其余 blit 旧内容
        {
            // 零尺寸矩形：只改内容哈希让整批层失效，不落任何像素
            DrawCmd& extra = sub->push(CmdType::FillRect);
            extra.rect = Rect(0, 0, 0, 0);
            extra.clip = Rect(0, 0, cw, ch);
        }
        rT.render(sT, layered);
        std::printf("  hot burst 2nd pass : rebuild=%zu stale=%zu fallback=%zu  layerMs=%.2f  frame=%7.3f ms\n",
                    rT.lastLayerRebuilds(), rT.lastLayerDeferredStale(), rT.lastLayerFallback(), rT.lastLayerMs(),
                    rT.lastPrepareMs() + rT.lastLayerMs() + rT.lastRasterMs());

        int framesToWarm = 0;
        double sumMs = 0;
        for (int i = 1; i <= 120; ++i) {
            rT.render(sT, layered);
            sumMs += rT.lastPrepareMs() + rT.lastLayerMs() + rT.lastRasterMs();
            framesToWarm = i;
            if (rT.lastLayerRebuilds() == 0 && rT.lastLayerFallback() == 0 && rT.lastLayerDeferredStale() == 0) break;
        }
        std::printf("  burst catch-up     : %d 帧补齐, 平均 %6.3f ms/帧\n", framesToWarm, sumMs / framesToWarm);

        // 补齐之后必须与直绘逐像素一致（stale/fallback 两条降级路径不能引入偏差）
        size_t diffT = 0;
        int worstT = 0;
        for (size_t i = 0; i < pxT.size(); ++i) {
            if (pxT[i] == pxF[i]) continue;
            ++diffT;
            for (int sh = 0; sh < 32; sh += 8) {
                const int d = std::abs(static_cast<int>((pxT[i] >> sh) & 0xFF) - static_cast<int>((pxF[i] >> sh) & 0xFF));
                if (d > worstT) worstT = d;
            }
        }
        std::printf("  throttled pixel diff vs flat : %zu / %zu px  (max channel delta %d)\n", diffT, pxT.size(),
                    worstT);
        if (diffT > 0) {
            int n = 0;
            for (size_t i = 0; i < pxT.size() && n < 6; ++i) {
                if (pxT[i] == pxF[i]) continue;
                std::printf("    at (%zu,%zu) card=(%zu,%zu) t=%08X f=%08X\n", i % w, i / w, (i % w) % (cw + gap),
                            (i / w) % (ch + gap), pxT[i], pxF[i]);
                ++n;
            }
        }

        // 极端：硬限 1 层/帧，其余热层必须 blit 旧内容（画面慢几帧，但不卡住）
        cfg.layerRebuildBudgetMs = 0.0;
        cfg.layerRebuildMaxPerFrame = 1;
        setEngineConfig(cfg);
        {
            // 零尺寸矩形：只改内容哈希让整批层失效，不落任何像素
            DrawCmd& extra = sub->push(CmdType::FillRect);
            extra.rect = Rect(0, 0, 0, 0);
            extra.clip = Rect(0, 0, cw, ch);
        }
        rT.render(sT, layered);
        std::printf("  hard cap 1/frame   : rebuild=%zu stale=%zu fallback=%zu  %7.3f ms\n",
                    rT.lastLayerRebuilds(), rT.lastLayerDeferredStale(), rT.lastLayerFallback(),
                    rT.lastPrepareMs() + rT.lastLayerMs() + rT.lastRasterMs());

        setEngineConfig(saved);
    }
}

// ---------------------------------------------------------------- P1：样式与动画

void runStyleAnim() {
    const Theme t = Theme::darkModern();

    // 1) 样式解析一次的成本：这是「每帧重算样式」和「算一次缓存起来」的分界线
    {
        const int n = 200000;
        volatile int sink = 0;
        const double t0 = ms();
        for (int i = 0; i < n; ++i) {
            const ButtonStyle s = resolveButton(t, (i & 3) == 0 ? ButtonVariant::Primary : ButtonVariant::Secondary);
            sink += s.radius + s.padX + s.bg.a;
        }
        const double dt = ms() - t0;
        std::printf("  解析 ButtonStyle      : %6.3f us/次  (%d 次 %6.2f ms)\n", dt * 1000.0 / n, n, dt);
    }
    // 2) 换主题整棵树重解析：1000 个按钮（只算解析，不含绘制）
    {
        const int n = 1000;
        std::vector<ButtonVariant> vs(n, ButtonVariant::Secondary);
        for (int i = 0; i < n; i += 3) vs[i] = ButtonVariant::Primary;
        volatile int sink = 0;
        const double t0 = ms();
        for (int i = 0; i < n; ++i) sink += resolveButton(t, vs[i]).padY;
        const double dt = ms() - t0;
        std::printf("  换主题重解析 x1000   : %6.3f ms  (一次性，非每帧)\n", dt);
    }
    // 3) hover 过渡的每帧成本：一次颜色混合
    {
        const Color a = t.controlBg, b = t.controlHover;
        const int n = 1000000;
        volatile int sink = 0;
        const double t0 = ms();
        for (int i = 0; i < n; ++i) {
            const float k = static_cast<float>(i & 255) / 255.f;
            sink += mixColor(a, b, k).r;
        }
        const double dt = ms() - t0;
        std::printf("  hover 混色            : %6.2f ns/次\n", dt * 1e6 / n);
    }
    // 4) tween 队列稳态成本：64 条循环动画常驻（对应一屏卡片同时呼吸/淡入）
    {
        const int kCount = 64;
        static float targets[kCount] = {};
        std::vector<anim::Animation*> live;
        for (int i = 0; i < kCount; ++i) {
            anim::Tween<float>* a = anim::tween(&targets[i], 0.f, 1.f, 240, ease::outCubic());
            a->setLoop(anim::Loop::Forever);
            a->start();
            live.push_back(a);
        }
        anim::tickAll(8.0);  // 预热
        const int n = 2000;
        const double t0 = ms();
        for (int i = 0; i < n; ++i) anim::tickAll(8.0);
        const double dt = ms() - t0;
        std::printf("  tween tick x64 稳态   : %6.3f us/帧  (%.1f ns/条)\n", dt * 1000.0 / n,
                    dt * 1e6 / n / kCount);
        for (anim::Animation* a : live) a->stop();
        // 队列里可能有历史残留（前面用例留下的），多推几帧让它们自然结束
        for (int i = 0; i < 40; ++i) anim::tickAll(90.0);
        std::printf("  活跃动画残留          : %d 条\n", anim::activeCount());
    }
    // 5) 主题对比度（WCAG：正文 4.5 / 大字 3.0）
    {
        const Theme d = Theme::darkModern();
        const Theme i = Theme::darkIndustrial();
        std::printf("  对比度 darkModern     : 正文 %.2f  次要 %.2f  主按钮字 %.2f\n",
                    contrastRatio(d.textPrimary, d.surface), contrastRatio(d.textSecondary, d.surface),
                    contrastRatio(d.accentText, d.accent));
        std::printf("  对比度 darkIndustrial : 正文 %.2f  次要 %.2f  主按钮字 %.2f\n",
                    contrastRatio(i.textPrimary, i.surface), contrastRatio(i.textSecondary, i.surface),
                    contrastRatio(i.accentText, i.accent));
    }
}

// ---------------------------------------------------------------- P4 图标
// 图标链路：d 字符串 → 解析 → 扁平化（贝塞尔/弧→折线）→ 描边转轮廓（四边形+圆）→ PathData
// 之后每次绘制只是 fillPath：一份共享几何 + 一个落点。
void runIcons() {
    std::printf("\nP4 图标（SVG 路径自绘，按 尺寸+线宽 缓存几何）\n");

    // 1) 冷构建：解析 + 扁平化 + 描边转轮廓（每换一个尺寸才付一次）
    {
        const IconId ids[] = {IconId::Settings, IconId::Trash, IconId::Search, IconId::Grid, IconId::Close};
        const int reps = 120;
        int n = 0;
        const double t0 = ms();
        for (int r = 0; r < reps; ++r) {
            for (IconId id : ids) {
                clearIconCache();  // 每次都当冷启动
                iconGeometry(id, 40, 3.3f);
                ++n;
            }
        }
        const double dt = ms() - t0;
        std::printf("  冷构建几何 @40px        : %6.3f us/个  (%d 次平均)\n", dt * 1000.0 / n, n);
    }

    // 2) 几何规模：描边转轮廓会把每条线段变成 4 点四边形 + 每个顶点一个圆
    {
        const IconId ids[] = {IconId::Grid, IconId::Search, IconId::Settings, IconId::Close};
        for (IconId id : ids) {
            const PathRef g = iconGeometry(id, 40, 3.3f);
            std::printf("  几何 %-8s @40px     : %3zu 轮廓 / %4zu 点\n", iconName(id), g->counts.size(),
                        g->pts.size());
        }
    }

    // 3) 命中缓存：一次 map 查找 + shared_ptr 拷贝
    {
        iconGeometry(IconId::Settings, 20, 1.6f);
        const int n = 1000000;
        size_t sink = 0;
        const double t0 = ms();
        for (int i = 0; i < n; ++i) sink += iconGeometry(IconId::Settings, 20, 1.6f)->pts.size();
        const double dt = ms() - t0;
        std::printf("  命中缓存                : %6.1f ns/次  (sink=%d)\n", dt * 1e6 / n, sink ? 1 : 0);
        std::printf("  缓存条目                : %d 个几何\n", iconCacheSize());
    }

    // 4) 一屏 200 个图标：录制成本 vs 光栅成本
    {
        const int vw = 1920, vh = 1080;
        std::vector<uint32_t> px(static_cast<size_t>(vw) * vh);
        Surface s = Surface::fromBuffer(px.data(), vw, vh, vw, PixelFormat::BGRA8);
        Renderer r;
        DisplayList list;
        DisplayListCanvas canvas(list, Rect(0, 0, vw, vh), 1.0f);
        const IconId cycle[] = {IconId::Settings, IconId::Search, IconId::Trash, IconId::Folder,
                                IconId::Save,     IconId::Grid,   IconId::Close, IconId::Check};
        const int n = 200;

        const auto record = [&]() {
            list.clear();
            for (int i = 0; i < n; ++i) {
                const PathRef g = iconGeometry(cycle[i % 8], 20, 1.67f);
                canvas.fillPath(g, Point((i % 20) * 92 + 40, (i / 20) * 96 + 40), Color::fromHex(0xFF9AA4B5));
            }
        };
        record();
        const size_t cmds = list.size();
        const int frames = 200;
        const double t0 = ms();
        for (int f = 0; f < frames; ++f) record();
        const double rec = (ms() - t0) / frames;
        std::printf("  %d 个图标 录制          : %6.3f ms/帧  (%zu cmd，%.1f us/个)\n", n, rec, cmds,
                    rec * 1000.0 / n);
        std::printf("  %d 个图标 光栅          : %6.3f ms/帧\n", n, timeRender(r, s, list, 40));
    }

    // 5) 同位置两层 50% 叠加：必须比单层深。若轮廓互相抵消，这里会变浅甚至消失
    {
        const int vw = 64, vh = 64;
        std::vector<uint32_t> px(static_cast<size_t>(vw) * vh, 0xFF000000u);
        Surface s = Surface::fromBuffer(px.data(), vw, vh, vw, PixelFormat::BGRA8);
        Renderer r;
        const PathRef g = iconGeometry(IconId::Grid, 40, 3.3f);

        DisplayList one, two;
        {
            DisplayListCanvas c1(one, Rect(0, 0, vw, vh), 1.0f);
            c1.fillPath(g, Point(12, 12), Color::rgba(255, 255, 255, 255));
        }
        {
            DisplayListCanvas c2(two, Rect(0, 0, vw, vh), 1.0f);
            c2.fillPath(g, Point(12, 12), Color::rgba(255, 255, 255, 128));
            c2.fillPath(g, Point(12, 12), Color::rgba(255, 255, 255, 128));
        }
        r.render(s, one);
        int nz1 = 0;
        for (uint32_t v : px) {
            if ((v & 0x00FFFFFFu) != 0) ++nz1;
        }
        const uint32_t a = px[static_cast<size_t>(23) * vw + 19];
        std::fill(px.begin(), px.end(), 0xFF000000u);
        r.render(s, two);
        int nz2 = 0;
        for (uint32_t v : px) {
            if ((v & 0x00FFFFFFu) != 0) ++nz2;
        }
        const uint32_t b = px[static_cast<size_t>(23) * vw + 19];
        std::printf("  两层 50%% 叠加           : 单层 R=%3u (非零 %d px) → 双层 R=%3u (非零 %d px，同几何)\n", a & 0xFF,
                    nz1, b & 0xFF, nz2);
    }
}

// ---------------------------------------------------------------- P4 位图
// 嵌入的 8×8 测试图（PNG），像素 (x,y) = RGBA(20x, 30y, 255-16(x+y), 255-8*((x+y)%2))
// 用它验证"解码 → 预乘 → 采样"整条链的像素值，而不是只验证"能解出东西"。
const uint8_t kTestPng[] = {
    0x89, 0x50, 0x4e, 0x47, 0x0d, 0x0a, 0x1a, 0x0a, 0x00, 0x00, 0x00, 0x0d, 0x49, 0x48, 0x44, 0x52, 0x00, 0x00, 0x00,
    0x08, 0x00, 0x00, 0x00, 0x08, 0x08, 0x06, 0x00, 0x00, 0x00, 0xc4, 0x0f, 0xbe, 0x8b, 0x00, 0x00, 0x00, 0x01, 0x73,
    0x52, 0x47, 0x42, 0x00, 0xae, 0xce, 0x1c, 0xe9, 0x00, 0x00, 0x00, 0x04, 0x67, 0x41, 0x4d, 0x41, 0x00, 0x00, 0xb1,
    0x8f, 0x0b, 0xfc, 0x61, 0x05, 0x00, 0x00, 0x00, 0x09, 0x70, 0x48, 0x59, 0x73, 0x00, 0x00, 0x12, 0x74, 0x00, 0x00,
    0x12, 0x74, 0x01, 0xde, 0x66, 0x1f, 0x78, 0x00, 0x00, 0x00, 0xc7, 0x49, 0x44, 0x41, 0x54, 0x28, 0x53, 0x05, 0xc1,
    0xa1, 0xb1, 0xc5, 0x20, 0x10, 0x05, 0xd0, 0x2d, 0x02, 0xcd, 0xb7, 0xb8, 0xd7, 0xc0, 0xce, 0xa4, 0x84, 0xa0, 0x31,
    0x31, 0xf8, 0xd8, 0x75, 0x34, 0xc0, 0x0c, 0x0e, 0x4b, 0x09, 0x18, 0x7c, 0x4a, 0xc8, 0x0c, 0x0d, 0xbc, 0x12, 0x9e,
    0xbc, 0xf2, 0xfe, 0x73, 0x44, 0x84, 0x74, 0xf2, 0x43, 0x90, 0x2f, 0x55, 0x5e, 0x44, 0x79, 0x98, 0x65, 0xc2, 0x64,
    0xb0, 0x4a, 0x83, 0x88, 0xff, 0xc1, 0xf9, 0x2f, 0x83, 0x7f, 0xa1, 0xfe, 0x61, 0xf4, 0x13, 0xd9, 0x0f, 0x9a, 0x6f,
    0xa8, 0xbe, 0x50, 0x44, 0xbf, 0x74, 0xfa, 0x22, 0xe8, 0x43, 0xd5, 0x89, 0xa8, 0x83, 0x59, 0x1b, 0x4c, 0x0b, 0xab,
    0xde, 0x10, 0x49, 0x2f, 0x5c, 0x7a, 0x18, 0xd2, 0x84, 0xa6, 0xc1, 0x98, 0x1a, 0x72, 0x2a, 0xb4, 0x74, 0xa3, 0xa6,
    0x8b, 0x22, 0xf6, 0xd0, 0xd9, 0x44, 0xb0, 0x41, 0xb5, 0x86, 0x68, 0x85, 0xd9, 0x6e, 0x98, 0x5d, 0xac, 0x76, 0x42,
    0xa4, 0x4f, 0xb8, 0x3e, 0x18, 0x7a, 0x83, 0xf6, 0xc2, 0xd8, 0x6f, 0xe4, 0x7e, 0xd1, 0xfa, 0x89, 0xda, 0x0f, 0x8a,
    0xac, 0x41, 0xb7, 0x1a, 0xc2, 0x2a, 0xd4, 0x75, 0x23, 0xae, 0x8b, 0x79, 0x9d, 0xb0, 0x75, 0xb0, 0xae, 0x0f, 0x44,
    0x76, 0x83, 0xdb, 0x85, 0x61, 0xdf, 0xd0, 0x7d, 0x31, 0xee, 0x13, 0x79, 0x1f, 0xb4, 0xfd, 0x41, 0xdd, 0x7f, 0xfc,
    0x07, 0xa2, 0x22, 0x8e, 0x41, 0x8b, 0xb4, 0x46, 0x53, 0x00, 0x00, 0x00, 0x00, 0x49, 0x45, 0x4e, 0x44, 0xae, 0x42,
    0x60, 0x82};

void runImages() {
    std::printf("\nP4 位图（内核 PNG 解码 + 缩放 blit）\n");

    // 1) 逐像素校验：解码 + 预乘 + 解预乘，整条链的数值必须对得上
    {
        const ImageRef img = png::decodePng(kTestPng, sizeof(kTestPng));
        if (!img) {
            std::printf("  8x8 解码             : 失败 (%s)\n", png::lastError());
        } else {
            int bad = 0;
            int maxDelta = 0;
            for (int y = 0; y < 8; ++y) {
                for (int x = 0; x < 8; ++x) {
                    const Color c = pixelColor(*img, x, y);
                    const int e[4] = {20 * x, 30 * y, 255 - 16 * (x + y), 255 - 8 * ((x + y) % 2)};
                    const int g[4] = {c.r, c.g, c.b, c.a};
                    for (int k = 0; k < 4; ++k) {
                        const int d = std::abs(e[k] - g[k]);
                        if (d > maxDelta) maxDelta = d;
                        if (d > 1) ++bad;
                    }
                }
            }
            std::printf("  8x8 逐像素校验        : %s  (%dx%d, 最大误差 %d)\n", bad == 0 ? "OK" : "FAIL", img->width,
                        img->height, maxDelta);
        }
    }

    // 2) 1:1 绘制 + 放大绘制：采样是否正确（8×8 放大到 32×32，取四个象限中心）
    {
        const ImageRef img = png::decodePng(kTestPng, sizeof(kTestPng));
        if (img) {
            const int vw = 48, vh = 48;
            std::vector<uint32_t> px(static_cast<size_t>(vw) * vh, 0xFF000000u);
            Surface s = Surface::fromBuffer(px.data(), vw, vh, vw, PixelFormat::BGRA8);
            Renderer r;
            DisplayList list;
            DisplayListCanvas canvas(list, Rect(0, 0, vw, vh), 1.0f);
            canvas.drawImage(img, Rect(0, 0, 8, 8), Rect(8, 8, 32, 32), 1.f, false);
            r.render(s, list);
            // 目标 (8+4, 8+4) 对应源像素 (1,1)
            const uint32_t got = px[static_cast<size_t>(12) * vw + 12];
            const Color expect = pixelColor(*img, 1, 1);
            const uint32_t er = (static_cast<uint32_t>(expect.a) << 24) | (static_cast<uint32_t>(expect.r) << 16) |
                                (static_cast<uint32_t>(expect.g) << 8) | expect.b;
            std::printf("  4x 最近邻放大          : 目标 %08X / 源 %08X  %s\n", got, er, got == er ? "OK" : "MISMATCH");
        }
    }

    // 3) 真图解码：assets/demo.png（400×240）
    {
        std::FILE* f = std::fopen("../assets/demo.png", "rb");
        if (!f) f = std::fopen("assets/demo.png", "rb");
        if (f) {
            std::fseek(f, 0, SEEK_END);
            const long n = std::ftell(f);
            std::fseek(f, 0, SEEK_SET);
            std::vector<uint8_t> buf(static_cast<size_t>(n));
            const size_t rd = std::fread(buf.data(), 1, buf.size(), f);
            std::fclose(f);
            buf.resize(rd);
            if (!buf.empty()) {
                ImageRef big;
                const int reps = 20;
                const double t0 = ms();
                for (int i = 0; i < reps; ++i) big = png::decodePng(buf.data(), buf.size());
                const double dt = (ms() - t0) / reps;
                if (big) {
                    std::printf("  解码 demo.png         : %6.3f ms  (%dx%d, %zu KB 像素, 文件 %zu KB)\n", dt,
                                big->width, big->height, big->bytes() / 1024, buf.size() / 1024);
                } else {
                    std::printf("  解码 demo.png         : 失败 (%s)\n", png::lastError());
                }
            }
        }
    }

    // 4) 绘制成本：1024×1024 位图三种落点
    {
        auto photo = std::make_shared<ImageData>();
        photo->width = 1024;
        photo->height = 1024;
        photo->pixels.resize(1024u * 1024u);
        for (int y = 0; y < 1024; ++y) {
            for (int x = 0; x < 1024; ++x) {
                const uint32_t a = 255;
                const uint32_t rr = static_cast<uint32_t>(x * 255 / 1023);
                const uint32_t gg = static_cast<uint32_t>(y * 255 / 1023);
                const uint32_t bb = 128;
                photo->pixels[static_cast<size_t>(y) * 1024 + x] = (a << 24) | (rr << 16) | (gg << 8) | bb;
            }
        }
        const int vw = 1920, vh = 1080;
        std::vector<uint32_t> px(static_cast<size_t>(vw) * vh);
        Surface s = Surface::fromBuffer(px.data(), vw, vh, vw, PixelFormat::BGRA8);
        Renderer r;

        const auto bench = [&](const char* label, const Rect& dst, bool smooth) {
            DisplayList list;
            DisplayListCanvas canvas(list, Rect(0, 0, vw, vh), 1.0f);
            canvas.drawImage(photo, Rect(0, 0, 1024, 1024), dst, 1.f, smooth);
            std::printf("  %-22s: %6.3f ms\n", label, timeRender(r, s, list, 20));
        };
        bench("1024² → 1024² (1:1)", Rect(0, 0, 1024, 1024), true);
        bench("1024² → 1920×1080 (放大)", Rect(0, 0, 1920, 1080), true);
        bench("1024² → 1920×1080 (最近邻)", Rect(0, 0, 1920, 1080), false);
        bench("1024² → 480×270 (缩小)", Rect(0, 0, 480, 270), true);
    }
}

// ---------------------------------------------------------------- P5 表单控件
// 勾选/单选/下拉的核心成本不在图元，而在「每帧解析样式 + 每控件录制几百条图元」。
void runForms() {
    std::printf("\nP5 表单控件（勾选框 / 单选框 / 下拉框）\n");

    // 1) 样式解析：每个控件每帧只解析一次（带 dirty 缓存），这里量单次成本
    {
        const Theme& t = Application::instance().theme();
        const int n = 50000;
        int sink = 0;
        double t0 = ms();
        for (int i = 0; i < n; ++i) {
            const CheckStyle s = resolveCheck(t);
            sink += s.boxSize > 0 ? 1 : 0;
        }
        const double a = ms() - t0;
        t0 = ms();
        for (int i = 0; i < n; ++i) {
            const ComboStyle s = resolveCombo(t);
            sink += s.padX > 0 ? 1 : 0;
        }
        const double b = ms() - t0;
        std::printf("  resolveCheck           : %7.4f us/次\n", a * 1000.0 / n);
        std::printf("  resolveCombo           : %7.4f us/次   (sink=%d)\n", b * 1000.0 / n, sink ? 1 : 0);
    }

    // 2) 一屏 200 个勾选框：录制（样式 + 圆角框 + 勾图标）vs 光栅
    {
        const int vw = 1920, vh = 1080;
        std::vector<uint32_t> px(static_cast<size_t>(vw) * vh);
        Surface s = Surface::fromBuffer(px.data(), vw, vh, vw, PixelFormat::BGRA8);
        Renderer r;
        DisplayList list;
        DisplayListCanvas canvas(list, Rect(0, 0, vw, vh), 1.0f);

        std::vector<std::unique_ptr<CheckBox>> boxes;
        const int n = 200;
        for (int i = 0; i < n; ++i) {
            auto cb = std::make_unique<CheckBox>("显示网格");
            cb->setGeometry(Rect((i % 5) * 320 + 40, (i / 5) * 54 + 40, 200, 28));
            cb->setChecked((i % 3) == 0);
            if ((i % 7) == 0) cb->setTristate(true);
            boxes.push_back(std::move(cb));
        }

        const auto record = [&]() {
            list.clear();
            for (auto& cb : boxes) cb->paint(canvas);
        };
        record();
        const size_t cmds = list.size();
        const int frames = 200;
        const double t0 = ms();
        for (int f = 0; f < frames; ++f) record();
        const double rec = (ms() - t0) / frames;
        std::printf("  %d 个勾选框 录制        : %6.3f ms/帧  (%zu cmd，%.1f us/个)\n", n, rec, cmds,
                    rec * 1000.0 / n);
        std::printf("  %d 个勾选框 光栅        : %6.3f ms/帧\n", n, timeRender(r, s, list, 40));
    }

    // 3) 下拉浮层：列表项是纯文字行，成本应随行数线性
    {
        const int vw = 640, vh = 720;
        std::vector<uint32_t> px(static_cast<size_t>(vw) * vh);
        Surface s = Surface::fromBuffer(px.data(), vw, vh, vw, PixelFormat::BGRA8);
        Renderer r;
        DisplayList list;
        DisplayListCanvas canvas(list, Rect(0, 0, vw, vh), 1.0f);
        const Theme& t = Application::instance().theme();
        const ComboStyle cs = resolveCombo(t);

        const auto record = [&]() {
            list.clear();
            // 浮层底板 + 20 行
            canvas.fillRoundRect(Rect(0, 0, 360, 20 * 34 + 16), 6, Brush::solid(t.surface));
            for (int i = 0; i < 20; ++i) {
                const Rect row(8, 8 + i * 34, 344, 34);
                if (i == 3) canvas.fillRoundRect(row, 4, Brush::solid(t.controlHover));
                canvas.drawText(Rect(row.x + 12, row.y, row.w - 24, row.h), "暗色 · 现代", t.textPrimary,
                                AlignLeft | AlignVCenter);
            }
            (void)cs;
        };
        record();
        const int frames = 300;
        const double t0 = ms();
        for (int f = 0; f < frames; ++f) record();
        std::printf("  下拉 20 行 录制         : %6.3f ms/帧  (%zu cmd)\n", (ms() - t0) / frames, list.size());
        std::printf("  下拉 20 行 光栅         : %6.3f ms/帧\n", timeRender(r, s, list, 40));
    }
}

} // namespace

// 表格：5 万行 × 6 列。录制（DisplayList 指令）与光栅（Renderer）分开量 ——
// "掉帧"只会死在其中一个上，混成一个数字就不知道往哪修。
void runTable() {
    const int vw = 900;
    const int vh = 600;
    const int rows = 50000;
    const int cols = 6;

    VectorTableModel model;
    model.setColumnCount(cols);
    model.setRowCount(rows);
    // 第 4 步起带上表头：表头是每帧都要画的一段文字 + 底边线，成本要算进去
    model.setHeaders({"编号", "名称", "规格", "数量", "单价", "状态"});
    // 真实表格是有字的：先把 30 万格填满，否则光栅量的是"空网格"。
    // 在 setModel 之前填，免得 30 万次 cellChanged 全打到 View 上（那是另一件事）
    for (int i = 0; i < rows; ++i) {
        std::vector<std::string> line;
        line.reserve(static_cast<size_t>(cols));
        line.push_back("DN-" + std::to_string(100000 + i));
        for (int c = 1; c < cols; ++c) {
            line.push_back(std::to_string((i * 7 + c * 13) % 10000) + "." + std::to_string(c));
        }
        model.setRow(i, std::move(line));
    }

    TableView tv;
    tv.setModel(&model);
    tv.setRowHeight(26);
    tv.setColumnWidths(std::vector<int>(cols, 160));   // 6×160dp ≈ 1200px > 900，横滚条亮起来
    tv.setGeometry(Rect(0, 0, vw, vh));

    DisplayList cmds;
    DisplayListCanvas canvas(cmds, Rect(0, 0, vw, vh), 1.0f);

    std::vector<uint32_t> px(static_cast<size_t>(vw) * vh);
    Surface s = Surface::fromBuffer(px.data(), vw, vh, vw, PixelFormat::BGRA8);
    Renderer r;

    std::printf("\ntable       : viewport %dx%d, %d rows x %d cols, row %dh, 表头 %dpx, 横滚 %s, 常驻控件 %d\n", vw,
                vh, rows, cols, tv.rowHeight(), tv.headerHeight(), tv.horizontalScrollBar() ? "on" : "off",
                tv.liveChildren());
    std::printf("  %-20s %7s %5s %6s %10s %10s\n", "scroll", "first", "rows", "cmds", "record", "raster");

    auto measureAt = [&](const char* label, int x, int y) {
        tv.setScrollOffset(x, y);
        cmds.clear();
        tv.paintTree(canvas);
        const size_t n = cmds.size();
        const int first = tv.firstVisibleRow();
        const int painted = tv.paintedRows();

        const int frames = 200;
        const auto t0 = std::chrono::high_resolution_clock::now();
        for (int i = 0; i < frames; ++i) {
            cmds.clear();
            tv.paintTree(canvas);
        }
        const auto t1 = std::chrono::high_resolution_clock::now();
        const double recordMs = std::chrono::duration<double, std::milli>(t1 - t0).count() / frames;

        const auto t2 = std::chrono::high_resolution_clock::now();
        for (int i = 0; i < frames; ++i) r.render(s, cmds);
        const auto t3 = std::chrono::high_resolution_clock::now();
        const double rasterMs = std::chrono::duration<double, std::milli>(t3 - t2).count() / frames;

        std::printf("  %-20s %7d %5d %6zu %7.4f ms %7.4f ms\n", label, first, painted, n, recordMs, rasterMs);
    };
    auto measure = [&](const char* label, int y) { measureAt(label, 0, y); };

    measure("top", 0);
    measure("mid", tv.maximumScrollY() / 2);
    measure("bottom", tv.maximumScrollY());
    // 第 4 步：横向滚到一半，格子要按 scrollX 裁、表头跟着走
    measureAt("mid + 横滚一半", tv.maximumScrollX() / 2, tv.maximumScrollY() / 2);

    // 滚动一步的代价：重录 + 光栅。注意起点必须在"还没到底"的位置——
    // 旧版本这里接着 measure("bottom") 往下滚，每次都被 clamp 回原地，
    // 量到的其实是"同一帧重复画"，比真滚便宜一半多（第 4 步重测时才发现）。
    auto scrollLoop = [&](const char* label, int dx, int dy, int startX, int startY) {
        const int steps = 300;
        tv.setScrollOffset(startX, startY);
        const auto s0 = std::chrono::high_resolution_clock::now();
        for (int i = 0; i < steps; ++i) {
            tv.scrollBy(dx, dy);
            cmds.clear();
            tv.paintTree(canvas);
            r.render(s, cmds);
        }
        const auto s1 = std::chrono::high_resolution_clock::now();
        std::printf("  %-20s %.4f ms/frame (record+raster)\n", label,
                    std::chrono::duration<double, std::milli>(s1 - s0).count() / steps);
        std::printf("  %-20s x %d->%d  y %d->%d\n", "", startX, tv.scrollX(), startY, tv.scrollY());
    };
    scrollLoop("滚一行（从中间起）", 0, tv.rowHeight(), 0, tv.maximumScrollY() / 2);
    scrollLoop("横滚 1/4 屏", tv.dp(30), 0, 0, tv.maximumScrollY() / 2);
    scrollLoop("已在底部（被夹住）", 0, tv.rowHeight(), 0, tv.maximumScrollY());

    // 关键对照：总行数换成 50，单帧成本不该变（这才是"虚拟化"的定义）
    model.setRowCount(50);
    tv.setScrollOffset(0, 0);
    measure("50 rows (对照)", 0);
    std::printf("  50 行时 cells 数 %d、常驻控件 %d —— 与 5 万行同口径\n", model.rowCount(), tv.liveChildren());
}

// ---- 104 万行：现算 Model（不存数据）+ 筛选代理 ----
//
// 这份和 gallery 里那个同构，只是数据更"性能测试"一点：没有覆盖层，
// 并且多一个开关，用来对比"默认 rowMatches（逐列拼串再比）"与"算术覆写"的差距。
// 行数从 1000 万降到 104 万：1000 万会掩盖掉"一帧"本身的成本，104 万才是
// 现实中会遇到的最大表（也正好和 gallery 用同一份数据量，数字可比）。
class HugeTableModel : public TableModel {
public:
    static constexpr int kRows = 1040000;
    static constexpr int kCols = 7;

    int rowCount() const override { return kRows; }
    int columnCount() const override { return kCols; }

    std::string_view headerText(int col) const override {
        static const char* const h[kCols] = {"编号", "名称", "规格", "数量", "单价", "状态", "备注"};
        return (col >= 0 && col < kCols) ? std::string_view(h[col]) : std::string_view();
    }

    std::string_view cellText(int row, int col) const override {
        const auto it = overrides_.find(key(row, col));
        if (it != overrides_.end()) return it->second;
        return generated(row, col);
    }

    bool setCellText(int row, int col, std::string text) override {
        if (row < 0 || row >= kRows || col < 0 || col >= kCols) return false;
        if (text == std::string(generated(row, col))) return false;
        overrides_[key(row, col)] = std::move(text);
        cellChanged.emit(row, col);
        return true;
    }

    std::string_view generated(int row, int col) const {
        switch (col) {
        case 0:
            buf_.assign("DN-");
            buf_ += std::to_string(100000 + row);
            return buf_;
        case 1:
            return nameAt(row);
        case 2:
            return specAt(row);
        case 3:
            buf_.assign(std::to_string(1 + row % 240));
            return buf_;
        case 4:
            buf_.assign(std::to_string(100 + (row * 37) % 900));
            return buf_;
        case 5:
            return stateAt(row);
        default:
            buf_.assign("库位 ");
            buf_ += static_cast<char>('A' + row % 6);
            buf_ += " 号货架 · 批次 2026-";
            buf_ += std::to_string(1 + row % 12);
            return buf_;
        }
    }

    // 算术版：被筛的列直接查表，不拼整行
    bool rowMatches(int row, const TableFilter& f) const override {
        if (f.empty()) return true;
        for (int c = 0; c < kCols; ++c) {
            if (f.columnValues(c).empty()) continue;
            const auto it = overrides_.find(key(row, c));
            const std::string_view v = (it != overrides_.end()) ? std::string_view(it->second)
                                       : (c == 1) ? nameAt(row) : (c == 2) ? specAt(row)
                                       : (c == 5) ? stateAt(row) : generated(row, c);
            if (!f.accepts(v, c)) return false;
        }
        return true;
    }

    static std::string_view nameAt(int r) {
        static const char* const v[] = {"对焊法兰", "弯头 90°", "同心异径管", "闸阀",
                                        "截止阀",   "等径三通", "盲板",       "管帽"};
        return v[r % 8];
    }
    static std::string_view specAt(int r) {
        static const char* const v[] = {"DN100 PN16", "DN80 Sch40", "DN150×100", "DN50 PN25",
                                        "DN200 PN10"};
        return v[r % 5];
    }
    static std::string_view stateAt(int r) {
        static const char* const v[] = {"已入库", "待检验", "已发料", "冻结"};
        return v[r % 4];
    }

private:
    static std::size_t key(int row, int col) {
        return static_cast<std::size_t>(row) * kCols + static_cast<std::size_t>(col);
    }

    mutable std::string buf_;
    std::unordered_map<std::size_t, std::string> overrides_;
};

// 同一个 Model，但故意退回"默认 rowMatches"（逐列 cellText 再比字符串），用来做对照
class HugeTableModelDefault : public HugeTableModel {
public:
    bool rowMatches(int row, const TableFilter& f) const override {
        return TableModel::rowMatches(row, f);
    }
};

// 带格内部件的版本：数量列挂「容器 + 勾选 + 按钮」，状态列挂徽标。
// 只用来量绘制成本——它必须和视口里的格数成正比，和总行数无关。
class HugePartModel : public HugeTableModel {
public:
    void cellLayout(int row, int col, const CellMetrics& m, CellLayout& lay) const override {
        using F = CellPartFlags;
        const auto on = static_cast<std::uint8_t>(F::CellClip | F::CellEnabled | F::CellHoverable);
        if (col == 3) {
            const int bh = (m.h - 6) < 22 ? m.h : 22;
            const int cy = (m.h - bh) / 2;
            const int cw = bh + m.gap + 40;
            const int box = lay.add(-1, Rect(m.w - m.padX - cw, 0, cw, m.h), CellKind::Container, 0,
                                    static_cast<std::uint8_t>(F::CellClip));
            if (box < 0) return;
            lay.add(box, Rect(0, cy, bh, bh), CellKind::Check, 10,
                    static_cast<std::uint8_t>(on | ((row % 3 == 0) ? F::CellChecked : 0)));
            lay.add(box, Rect(bh + m.gap, cy, 40, bh), CellKind::Button, 11, on, "补");
        } else if (col == 5) {
            const int bh = (m.h - 8) < 10 ? m.h : m.h - 8;
            lay.add(-1, Rect(m.w - m.padX - 54, (m.h - bh) / 2, 54, bh), CellKind::Badge, 20,
                    static_cast<std::uint8_t>(F::CellClip | F::CellEnabled), stateAt(row));
        }
    }
};

void runTableHuge() {
    const int vw = 900;
    const int vh = 600;

    HugeTableModel model;
    FilterTableModel proxy;
    proxy.setSource(&model);

    TableView tv;
    tv.setModel(&proxy);
    tv.setRowHeight(26);
    tv.setColumnWidths(std::vector<int>(HugeTableModel::kCols, 160));
    tv.setGeometry(Rect(0, 0, vw, vh));

    DisplayList cmds;
    DisplayListCanvas canvas(cmds, Rect(0, 0, vw, vh), 1.0f);
    std::vector<uint32_t> px(static_cast<size_t>(vw) * vh);
    Surface s = Surface::fromBuffer(px.data(), vw, vh, vw, PixelFormat::BGRA8);
    Renderer r;

    std::printf("\ntable 104万 : viewport %dx%d, %d rows x %d cols, row %dh, 数据不存储（cellText 现拼）\n",
                vw, vh, model.rowCount(), model.columnCount(), tv.rowHeight());
    std::printf("  %-24s %7s %5s %6s %10s %10s\n", "scroll", "first", "rows", "cmds", "record", "raster");

    auto frame = [&](const char* label, int x, int y) {
        tv.setScrollOffset(x, y);
        cmds.clear();
        tv.paintTree(canvas);
        const size_t n = cmds.size();
        const int first = tv.firstVisibleRow();
        const int painted = tv.paintedRows();
        const int frames = 200;
        const auto t0 = std::chrono::high_resolution_clock::now();
        for (int i = 0; i < frames; ++i) {
            cmds.clear();
            tv.paintTree(canvas);
        }
        const auto t1 = std::chrono::high_resolution_clock::now();
        const double recordMs = std::chrono::duration<double, std::milli>(t1 - t0).count() / frames;
        const auto t2 = std::chrono::high_resolution_clock::now();
        for (int i = 0; i < frames; ++i) r.render(s, cmds);
        const auto t3 = std::chrono::high_resolution_clock::now();
        const double rasterMs = std::chrono::duration<double, std::milli>(t3 - t2).count() / frames;
        std::printf("  %-24s %7d %5d %6zu %7.4f ms %7.4f ms\n", label, first, painted, n, recordMs, rasterMs);
    };

    frame("top", 0, 0);
    frame("第 52 万行", 0, tv.maximumScrollY() / 2);
    frame("bottom", 0, tv.maximumScrollY());
    frame("第 52 万行 + 横滚一半", tv.maximumScrollX() / 2, tv.maximumScrollY() / 2);

    // 滚一帧（从中间起，避免被 clamp 在原地）
    {
        const int steps = 300;
        tv.setScrollOffset(0, tv.maximumScrollY() / 2);
        const auto s0 = std::chrono::high_resolution_clock::now();
        for (int i = 0; i < steps; ++i) {
            tv.scrollBy(0, tv.rowHeight());
            cmds.clear();
            tv.paintTree(canvas);
            r.render(s, cmds);
        }
        const auto s1 = std::chrono::high_resolution_clock::now();
        std::printf("  %-24s %.4f ms/frame (record+raster)\n", "滚一行（从中间起）",
                    std::chrono::duration<double, std::milli>(s1 - s0).count() / steps);
    }

    // 自动列宽（表头列边界双击）：按"表头 + 可见 200 行"量一遍。
    // 全 1000 万行扫不动，这是刻意的上限（见 tableview.cpp 的 kAutoFitRows）
    {
        tv.setScrollOffset(0, tv.maximumScrollY() / 2);
        const int rounds = 5;
        const auto t0 = std::chrono::high_resolution_clock::now();
        std::vector<int> w(HugeTableModel::kCols, 0);
        for (int i = 0; i < rounds; ++i) {
            for (int c = 0; c < HugeTableModel::kCols; ++c) w[static_cast<size_t>(c)] = tv.autoFitWidth(c);
        }
        const auto t1 = std::chrono::high_resolution_clock::now();
        const double ms = std::chrono::duration<double, std::milli>(t1 - t0).count() / rounds;
        std::printf("  %-24s %d 列 %.2f ms（每列量 200 行）→", "自动列宽", HugeTableModel::kCols, ms);
        for (int c = 0; c < HugeTableModel::kCols; ++c) std::printf(" %d", w[static_cast<size_t>(c)]);
        std::printf("\n");
    }

    // 筛选：状态列 = 已入库（1/4 命中）
    auto timeFilter = [](TableModel& m, const char* label) {
        FilterTableModel p;
        p.setSource(&m);
        TableFilter f;
        f.setColumn(5, {"已入库"});
        const auto t0 = std::chrono::high_resolution_clock::now();
        p.setFilter(f);
        const auto t1 = std::chrono::high_resolution_clock::now();
        const double ms = std::chrono::duration<double, std::milli>(t1 - t0).count();
        std::printf("  %-24s 命中 %9d 行 / 扫 %9d 行  %8.2f ms\n", label, p.rowCount(), p.scannedRows(), ms);
    };
    timeFilter(model, "筛选 状态=已入库");
    {
        HugeTableModelDefault defModel;
        timeFilter(defModel, "同上 · 默认 rowMatches");
    }

    // 筛选后帧成本：代理的行号映射不能拖慢一帧
    {
        TableFilter f;
        f.setColumn(5, {"已入库"});
        const auto t0 = std::chrono::high_resolution_clock::now();
        proxy.setFilter(f);
        const auto t1 = std::chrono::high_resolution_clock::now();
        std::printf("  %-24s %.2f ms，筛后行数 %d\n", "代理换筛选",
                    std::chrono::duration<double, std::milli>(t1 - t0).count(), proxy.rowCount());
        frame("筛后 top", 0, 0);
        frame("筛后 中部", 0, tv.maximumScrollY() / 2);
    }

    // 查找：只扫编号列（7 列全扫要 7 倍）
    {
        TableView::FindSpec spec;
        spec.text = "DN-950000";
        spec.column = 0;
        const auto t0 = std::chrono::high_resolution_clock::now();
        const int hit = tv.findNext(spec, 0);
        const auto t1 = std::chrono::high_resolution_clock::now();
        std::printf("  %-24s 命中显示行 %d（源 %d）  %.2f ms\n", "查找 编号 DN-950000", hit,
                    proxy.sourceRow(hit), std::chrono::duration<double, std::milli>(t1 - t0).count());
    }

    // 替换一格：代理 → 源 Model 的 cellChanged 要按行号翻译
    {
        const auto t0 = std::chrono::high_resolution_clock::now();
        const bool ok = tv.replaceAt(0, 5, "已入库", "已复核", false);
        const auto t1 = std::chrono::high_resolution_clock::now();
        std::printf("  %-24s %s  %.2f ms（掉出结果则整表重扫）\n", "替换一格（值变了）", ok ? "ok" : "no",
                    std::chrono::duration<double, std::milli>(t1 - t0).count());
        std::printf("  替换后行数 %d\n", proxy.rowCount());
    }

    // 清筛
    {
        const auto t0 = std::chrono::high_resolution_clock::now();
        proxy.clearFilters();
        const auto t1 = std::chrono::high_resolution_clock::now();
        std::printf("  %-24s %d 行  %.3f ms（恒等映射，不用建索引表）\n", "清筛", proxy.rowCount(),
                    std::chrono::duration<double, std::milli>(t1 - t0).count());
    }
    // 格内部件：成本只跟视口里的格数有关。这里同一屏有 2 列挂了部件
    // （1 个容器 + 1 勾选 + 1 按钮 + 1 徽标 = 4 节点/行），和 104 万行这个数字无关。
    {
        HugePartModel pm;
        FilterTableModel pp;
        pp.setSource(&pm);
        TableView pv;
        pv.setModel(&pp);
        pv.setRowHeight(26);
        pv.setColumnWidths(std::vector<int>(HugeTableModel::kCols, 160));
        pv.setGeometry(Rect(0, 0, vw, vh));

        DisplayList c2;
        DisplayListCanvas cv(c2, Rect(0, 0, vw, vh), 1.0f);
        pv.setScrollOffset(0, pv.maximumScrollY() / 2);
        c2.clear();
        pv.paintTree(cv);
        const int cellsN = pv.paintedCells();
        const int nodesN = pv.layoutNodes();
        const int frames = 200;
        const auto t0 = std::chrono::high_resolution_clock::now();
        for (int i = 0; i < frames; ++i) {
            c2.clear();
            pv.paintTree(cv);
        }
        const auto t1 = std::chrono::high_resolution_clock::now();
        std::printf("  %-24s %.4f ms/帧 · 画格 %d · 部件节点 %d · 常驻控件 %d\n", "格内部件（一屏 4 节点/行）",
                    std::chrono::duration<double, std::milli>(t1 - t0).count() / frames, cellsN, nodesN,
                    pv.liveChildren());
    }

    std::printf("  常驻控件 %d / 画格 %d / 部件节点 %d（104 万行常驻仍为 0，画格与节点按视口常数级）\n",
                tv.liveChildren(), tv.paintedCells(), tv.layoutNodes());
}

// 常规计时仍返回成功，只有 --verify 要求两组单、多线程结果均一致。
static constexpr int pixelCheckExitCode(bool verify, bool sceneMatches, bool visualsMatch) {
    return verify && (!sceneMatches || !visualsMatch) ? 1 : 0;
}
static_assert(pixelCheckExitCode(true, true, true) == 0);
static_assert(pixelCheckExitCode(true, false, true) == 1);
static_assert(pixelCheckExitCode(true, true, false) == 1);
static_assert(pixelCheckExitCode(false, false, false) == 0);

int main(int argc, char** argv) {
    detail::platformInit();

    bool verify = false;
    for (int i = 1; i < argc; ++i) {
        if (std::strcmp(argv[i], "--verify") == 0) verify = true;
        if (std::strcmp(argv[i], "--gamma") == 0) {
            EngineConfig cfg = engineConfig();
            cfg.gammaCorrectBlend = true;
            setEngineConfig(cfg);
        }
        if (std::strcmp(argv[i], "--single") == 0) {
            EngineConfig cfg = engineConfig();
            cfg.multithreaded = false;
            setEngineConfig(cfg);
        }
    }

    const int w = 3840;
    const int h = 2160;
    std::vector<uint32_t> pixels(static_cast<size_t>(w) * h);
    Surface s = Surface::fromBuffer(pixels.data(), w, h, w, PixelFormat::BGRA8);

    Renderer renderer;

    const DisplayList clear = buildClearOnly(w, h);
    const DisplayList shapes = buildShapesOnly(w, h, 1.0f);
    const DisplayList texts = buildTextOnly(w, h, 1.0f);
    const DisplayList full = buildScene(w, h, 1.0f);

    for (const DisplayList* l : {&clear, &shapes, &texts, &full}) renderer.render(s, *l);  // 预热

    std::printf("canvas      : %dx%d\n", w, h);
    std::printf("clear       : %.3f ms  (%zu cmd)\n", timeRender(renderer, s, clear, 40), clear.size());
    std::printf("shapes      : %.3f ms  (%zu cmd)\n", timeRender(renderer, s, shapes, 40), shapes.size());
    std::printf("text        : %.3f ms  (%zu cmd, %zu glyphs)\n", timeRender(renderer, s, texts, 40), texts.size(),
                renderer.atlas().glyphCount());
    const double ms = timeRender(renderer, s, full, 40);
    std::printf("full frame  : %.3f ms  (%zu cmd, %.1f MPix/s)\n", ms, full.size(),
                (static_cast<double>(w) * h / 1e6) / (ms / 1000.0));
    {
        // 线程扩展性：同一份 4K 帧，单线程 vs 全核。这一对数比"全帧多线程"更能看出并行效率
        EngineConfig cfg = engineConfig();
        cfg.multithreaded = false;
        setEngineConfig(cfg);
        Renderer r1;
        r1.render(s, full);
        const double t1 = timeRender(r1, s, full, 20);
        cfg.multithreaded = hardwareThreadCount() > 1;
        cfg.threadCount = hardwareThreadCount();
        setEngineConfig(cfg);
        Renderer rn;
        rn.render(s, full);
        const double tn = timeRender(rn, s, full, 20);
        std::printf("full frame 1T / %dT: %.3f / %.3f ms  (%.2fx 扩展)\n", hardwareThreadCount(), t1, tn,
                    tn > 0 ? t1 / tn : 0.0);
        EngineConfig restore;
        setEngineConfig(restore);
    }

    runScale(full, w, h);
    runDirty(full, w, h);
    const bool sceneMatches = !verify || runVerify(full, w, h);
    const bool visualsMatch = runVisualVerify(w, h);
    std::printf("\nP1 样式与动画\n");
    runStyleAnim();
    runIcons();
    runImages();
    runForms();
    runScroll();
    runVirtual();
    runTable();
    runTableHuge();
    runLayers(w, h, 1.0f);
    const int result = pixelCheckExitCode(verify, sceneMatches, visualsMatch);
    if (result != 0) {
        std::fprintf(stderr, "Single-threaded and multi-threaded pixels differ (scene=%s, visuals=%s)\n",
                     sceneMatches ? "ok" : "failed", visualsMatch ? "ok" : "failed");
    }
    return result;
}
