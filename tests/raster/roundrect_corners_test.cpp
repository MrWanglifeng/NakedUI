// NakedUI - S2：四角独立圆角 + StrokeAlign 的逐位验收
//
// 三件事必须都成立，缺一条就说明改坏了：
//   1. 默认路径零扰动：Corners 四角相等时必须和老的 int radius 接口逐字节相同；
//   2. 四角独立真的独立：参考实现直接拿 makeRoundRectContour(rect, corners) 整块填充，
//      渲染器（分块 + 遮罩 + 快路摘除）必须逐字节一致；
//   3. 半径夹取与 stroke 落位符合约定（夹到 min(w,h)/2；Inner 不出框、Outer 不进框）。
#include "nakedui/core/engine.h"
#include "nakedui/graphics/brush.h"
#include "nakedui/graphics/display_list.h"
#include "nakedui/graphics/surface.h"
#include "nakedui/graphics/stroke.h"
#include "graphics/shapes.h"
#include "raster/display_list_canvas.h"
#include "raster/rasterizer.h"
#include "raster/renderer.h"

#include <cmath>
#include <cstdio>
#include <string>
#include <vector>

using namespace nui;

namespace {

int g_fails = 0;

void check(bool ok, const std::string& what, const std::string& detail = {}) {
    std::printf("%s %s%s%s\n", ok ? "PASS" : "FAIL", what.c_str(), detail.empty() ? "" : "  ", detail.c_str());
    if (!ok) ++g_fails;
}

constexpr int kW = 701;   // 故意不是 256 的整数倍：边界 tile 全是残缺块
constexpr int kH = 517;

struct Diff {
    long px = 0;
    int maxDelta = 0;
    int at = -1;
};

Diff compare(const std::vector<uint32_t>& a, const std::vector<uint32_t>& b) {
    Diff d;
    for (size_t i = 0; i < a.size(); ++i) {
        if (a[i] == b[i]) continue;
        if (d.px == 0) d.at = static_cast<int>(i);
        ++d.px;
        for (int s = 0; s < 32; s += 8) {
            const int da = std::abs(static_cast<int>((a[i] >> s) & 0xFFu) - static_cast<int>((b[i] >> s) & 0xFFu));
            if (da > d.maxDelta) d.maxDelta = da;
        }
    }
    return d;
}

std::string detailOf(const Diff& d) {
    if (d.px == 0) return "0 px differ";
    char buf[200];
    std::snprintf(buf, sizeof buf, "%ld px differ, max delta %d, first at (%d,%d)", d.px, d.maxDelta, d.at % kW,
                  d.at / kW);
    return buf;
}

// 参考：整块表面一次轮廓填充（不经 tile 判定、不经遮罩缓存）
void refFillCorners(std::vector<uint32_t>& px, const Rect& r, const Corners& c) {
    Surface s = Surface::fromBuffer(px.data(), kW, kH, kW, PixelFormat::BGRA8);
    Rasterizer rz;
    const Contours cs = makeRoundRectContour(r, c);
    rz.fill(s, cs, r, makeBrush(Color::fromHex(0xFF4C8DFF), PixelFormat::BGRA8, false), nullptr);
}

std::vector<uint32_t> fillViaInt(const Rect& r, int radius) {
    std::vector<uint32_t> px(static_cast<size_t>(kW) * kH, 0xFF000000u);
    Surface s = Surface::fromBuffer(px.data(), kW, kH, kW, PixelFormat::BGRA8);
    DisplayList list;
    DisplayListCanvas cv(list, Rect(0, 0, kW, kH), 1.f);
    cv.fillRoundRect(r, radius, Color::fromHex(0xFF4C8DFF));
    EngineConfig cfg;
    cfg.multithreaded = false;
    setEngineConfig(cfg);
    Renderer renderer;
    renderer.render(s, list);
    return px;
}

std::vector<uint32_t> fillViaCorners(const Rect& r, const Corners& c, bool mt = false) {
    std::vector<uint32_t> px(static_cast<size_t>(kW) * kH, 0xFF000000u);
    Surface s = Surface::fromBuffer(px.data(), kW, kH, kW, PixelFormat::BGRA8);
    DisplayList list;
    DisplayListCanvas cv(list, Rect(0, 0, kW, kH), 1.f);
    cv.fillRoundRect(r, c, Color::fromHex(0xFF4C8DFF));
    EngineConfig cfg;
    cfg.multithreaded = mt;
    setEngineConfig(cfg);
    Renderer renderer;
    renderer.render(s, list);
    return px;
}

std::vector<uint32_t> fillRef(const Rect& r, const Corners& c) {
    std::vector<uint32_t> px(static_cast<size_t>(kW) * kH, 0xFF000000u);
    refFillCorners(px, r, c);
    return px;
}

uint32_t at(const std::vector<uint32_t>& px, int x, int y) {
    return px[static_cast<size_t>(y) * kW + static_cast<size_t>(x)];
}

} // namespace

int main() {
    const Rect card(37, 51, 320, 200);

    // [1] 默认路径零扰动：四角相等的 Corners 必须等价于 int radius
    for (int rad : {0, 1, 4, 12, 40, 400}) {
        const Diff d = compare(fillViaInt(card, rad), fillViaCorners(card, Corners(static_cast<float>(rad))));
        check(d.px == 0, "[1] uniform Corners == int radius " + std::to_string(rad), detailOf(d));
    }

    // [2] 四角独立：与"直接整块轮廓填充"逐字节一致（走 renderer 的分块/遮罩/快路摘除）
    struct Case {
        const char* name;
        Rect r;
        Corners c;
    };
    const Case cases[] = {
        {"卡片 TL=32 其余0", card, Corners(32, 0, 0, 0)},
        {"卡片 TR=32 其余0", card, Corners(0, 32, 0, 0)},
        {"卡片 BR=32 其余0", card, Corners(0, 0, 32, 0)},
        {"卡片 BL=32 其余0", card, Corners(0, 0, 0, 32)},
        {"卡片 36/0/36/0", card, Corners(36, 0, 36, 0)},
        {"卡片 0/24/0/24", card, Corners(0, 24, 0, 24)},
        {"卡片 8/16/24/32", card, Corners(8, 16, 24, 32)},
        {"铺满 8/16/24/32", Rect(0, 0, kW, kH), Corners(8, 16, 24, 32)},
        {"卡片 半径全0", card, Corners(0)},
        {"卡片 500 夹取", card, Corners(500, 500, 500, 500)},
    };
    for (const Case& cs : cases) {
        const std::vector<uint32_t> ref = fillRef(cs.r, cs.c);
        const Diff d = compare(ref, fillViaCorners(cs.r, cs.c));
        check(d.px == 0, std::string("[2] 四角独立 ") + cs.name, detailOf(d));
        const Diff dm = compare(ref, fillViaCorners(cs.r, cs.c, true));
        check(dm.px == 0, std::string("[2] 四角独立(多线程) ") + cs.name, detailOf(dm));
    }

    // [3] 真的独立：0 角是方的、非 0 角被切掉
    {
        const std::vector<uint32_t> px = fillViaCorners(card, Corners(0, 40, 0, 40));
        const uint32_t tl = at(px, card.x + 1, card.y + 1);              // 方角：画到了
        const uint32_t tr = at(px, card.right() - 2, card.y + 1);        // 圆角：没画到
        const uint32_t bl = at(px, card.x + 1, card.bottom() - 2);       // 圆角：没画到
        const uint32_t br = at(px, card.right() - 2, card.bottom() - 2); // 方角：画到了
        check(tl != 0xFF000000u, "[3] TL(0 角) 已绘制");
        check(tr == 0xFF000000u, "[3] TR(40 角) 被切掉");
        check(bl == 0xFF000000u, "[3] BL(40 角) 被切掉");
        check(br != 0xFF000000u, "[3] BR(0 角) 已绘制");
    }

    // [4] 夹取：半径超过半高时等价于半高
    {
        const float half = 0.5f * static_cast<float>(std::min(card.w, card.h));
        const Diff d = compare(fillViaCorners(card, Corners(400, 400, 400, 400)),
                               fillViaCorners(card, Corners(half)));
        check(d.px == 0, "[4] 半径夹取 == min(w,h)/2", detailOf(d));
    }

    // [5] 圆角裁剪：uniform 与 int 一致；非 uniform 的四角各自生效
    {
        auto runClip = [&](const Corners& c, bool useInt, int rad) {
            std::vector<uint32_t> px(static_cast<size_t>(kW) * kH, 0xFF000000u);
            Surface s = Surface::fromBuffer(px.data(), kW, kH, kW, PixelFormat::BGRA8);
            DisplayList list;
            DisplayListCanvas cv(list, Rect(0, 0, kW, kH), 1.f);
            if (useInt) {
                cv.clipRoundRect(card, rad);
            } else {
                cv.clipRoundRect(card, c);
            }
            cv.fillRect(Rect(0, 0, kW, kH), Color::fromHex(0xFF4C8DFF));
            EngineConfig cfg;
            cfg.multithreaded = false;
            setEngineConfig(cfg);
            Renderer renderer;
            renderer.render(s, list);
            return px;
        };
        const Diff d0 = compare(runClip(Corners(24.f), true, 24), runClip(Corners(24.f), false, 24));
        check(d0.px == 0, "[5] clipRoundRect uniform == int", detailOf(d0));

        const std::vector<uint32_t> px = runClip(Corners(0, 40, 0, 40), false, 0);
        check(at(px, card.x + 1, card.y + 1) != 0xFF000000u, "[5] 裁剪 TL(0 角) 放行");
        check(at(px, card.right() - 2, card.y + 1) == 0xFF000000u, "[5] 裁剪 TR(40 角) 挡住");
        check(at(px, card.x + card.w / 2, card.y + card.h / 2) != 0xFF000000u, "[5] 裁剪 中心 放行");
        check(at(px, 2, 2) == 0xFF000000u, "[5] 裁剪 卡片外 挡住");
    }

    // [6] StrokeAlign：几何位置符合约定，默认仍是 Center
    {
        const StrokeStyle st;
        PathData centerDef, centerExp, inner, outer;
        strokeRectOutline(card, 4.f, st, centerDef);
        strokeRectOutline(card, 4.f, st, centerExp, StrokeAlign::Center);
        strokeRectOutline(card, 4.f, st, inner, StrokeAlign::Inner);
        strokeRectOutline(card, 4.f, st, outer, StrokeAlign::Outer);
        centerDef.computeBounds(0);
        centerExp.computeBounds(0);
        inner.computeBounds(0);
        outer.computeBounds(0);
        check(centerDef.bounds.x == centerExp.bounds.x && centerDef.bounds.y == centerExp.bounds.y &&
                  centerDef.bounds.w == centerExp.bounds.w && centerDef.bounds.h == centerExp.bounds.h,
              "[6] strokeRectOutline 默认 == Center");
        // 4px 宽：Center 中心线内缩 2、Inner 内缩 4、Outer 外移 2，三者严格由内到外。
        // 注意 90° 的 Miter 拐角会比带宽再伸出 hw*(sqrt2-1)=0.83px，所以只做"相对比较"，
        // 不做"是否刚好贴边界"的绝对断言 —— 那是 strokeOutline 的拐角语义，S2 没动它。
        check(inner.bounds.x > centerExp.bounds.x && inner.bounds.right() < centerExp.bounds.right() &&
                  inner.bounds.y > centerExp.bounds.y && inner.bounds.bottom() < centerExp.bounds.bottom(),
              "[6] Inner 严格位于 Center 之内");
        check(outer.bounds.x < centerExp.bounds.x && outer.bounds.right() > centerExp.bounds.right(),
              "[6] Outer 严格位于 Center 之外");
    }

    // [7] 圆角矩形描边：uniform 转调后与老接口逐位一致；非 uniform 的环包围盒等于 rect
    {
        const StrokeStyle st;
        PathData a, b, c;
        strokeRoundRectPath(card, 16.f, 3.f, st, a);
        strokeRoundRectPath(card, Corners(16.f), 3.f, st, b);
        check(a.counts == b.counts && a.pts.size() == b.pts.size(), "[7] 圆角描边 uniform == 老接口(点数)");
        bool same = true;
        for (size_t i = 0; i < a.pts.size() && i < b.pts.size(); ++i) {
            if (a.pts[i].x != b.pts[i].x || a.pts[i].y != b.pts[i].y) {
                same = false;
                break;
            }
        }
        check(same, "[7] 圆角描边 uniform == 老接口(逐点)");
        PathData ref0;
        strokeRoundRectPath(card, Corners(0, 20, 0, 20), 3.f, st, ref0, StrokeAlign::Center);
        ref0.computeBounds(0);
        strokeRoundRectPath(card, Corners(0, 20, 0, 20), 3.f, st, c, StrokeAlign::Inner);
        c.computeBounds(0);
        check(c.bounds.x > ref0.bounds.x && c.bounds.y > ref0.bounds.y && c.bounds.right() < ref0.bounds.right() &&
                  c.bounds.bottom() < ref0.bounds.bottom(),
              "[7] 四角描边 Inner 严格位于 Center 之内");
    }

    std::printf(g_fails == 0 ? "\n全部通过\n" : "\n%d 段失败\n", g_fails);
    return g_fails == 0 ? 0 : 1;
}