// NakedUI - drawShadow（S1）验收
//
// 阴影这条路只有两层，所以验收也分两层：
//   A. 纯函数（makeOuterShadowMask / makeInnerShadowMask）的性质：
//      对称、中心饱和、角上为 0、模糊不改变总"质量"、内阴影不出形状、pad 随模糊增长。
//      这些是"算得对不对"，与渲染器无关。
//   B. 渲染通路：同一组参数，手工拿遮罩直接 blitCoverage 的结果，必须与 Renderer
//      渲染 DisplayList 的结果逐字节相同（单线程 / 多线程各一遍），且 blur=0 的硬阴影
//      要等于"把圆角矩形平移过去填一遍"。
// 另外验缓存：同尺寸第二次渲染不新增遮罩条目（一张卡片跑动画不该每帧重算模糊）。
#include "nakedui/core/engine.h"
#include "nakedui/graphics/display_list.h"
#include "nakedui/graphics/surface.h"
#include "raster/display_list_canvas.h"
#include "raster/rasterizer.h"
#include "raster/renderer.h"
#include "raster/shadow.h"

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <string>
#include <vector>

using namespace nui;

namespace {

int g_fails = 0;

void check(bool ok, const std::string& what, const std::string& detail = {}) {
    std::printf("%s %s%s%s\n", ok ? "PASS" : "FAIL", what.c_str(), detail.empty() ? "" : "  ", detail.c_str());
    if (!ok) ++g_fails;
}

constexpr int kW = 640;
constexpr int kH = 480;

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

int spreadOf(const Canvas::ShadowSpec& spec) {
    return spec.inset ? 0 : static_cast<int>(std::lround(spec.spread));
}

// 参考实现：手工造遮罩 + 一次 blitCoverage
void refShadow(std::vector<uint32_t>& px, const Rect& card, int radius, const Canvas::ShadowSpec& spec, bool gamma) {
    const int sp = spreadOf(spec);
    const int dx = static_cast<int>(std::lround(spec.dx));
    const int dy = static_cast<int>(std::lround(spec.dy));
    Surface s = Surface::fromBuffer(px.data(), kW, kH, kW, PixelFormat::BGRA8);
    Rasterizer rz;
    const RasterBrush br = makeBrush(spec.color, PixelFormat::BGRA8, gamma);
    if (spec.inset) {
        const ShadowMask m = makeInnerShadowMask(card.w, card.h, static_cast<float>(radius), spec.blur, dx, dy);
        rz.blitCoverage(s, card.x, card.y, m.alpha.data(), m.w, m.h, m.w, br, nullptr);
    } else {
        const ShadowMask m = makeOuterShadowMask(card.w + 2 * sp, card.h + 2 * sp,
                                                 static_cast<float>(radius + sp), spec.blur);
        rz.blitCoverage(s, card.x - sp - m.pad + dx, card.y - sp - m.pad + dy, m.alpha.data(), m.w, m.h, m.w, br,
                        nullptr);
    }
}

// 实测：走渲染器
void runShadow(std::vector<uint32_t>& px, const Rect& card, int radius, const Canvas::ShadowSpec& spec,
               bool multithreaded, bool gamma) {
    Surface s = Surface::fromBuffer(px.data(), kW, kH, kW, PixelFormat::BGRA8);
    DisplayList list;
    DisplayListCanvas cv(list, Rect(0, 0, kW, kH), 1.f);
    cv.drawShadow(card, radius, spec);
    EngineConfig cfg;
    cfg.multithreaded = multithreaded;
    cfg.gammaCorrectBlend = gamma;
    setEngineConfig(cfg);
    Renderer renderer;
    renderer.render(s, list);
}

// 底色必须是浅色：阴影是黑的，画在黑底上等于什么都没画，比对会变成"两边都是空"的假 PASS
std::vector<uint32_t> blank() { return std::vector<uint32_t>(static_cast<size_t>(kW) * kH, 0xFFFFFFFFu); }

void runCase(const char* name, const Rect& card, int radius, const Canvas::ShadowSpec& spec, bool gamma) {
    const std::string tag = std::string(name) + (gamma ? " gamma" : "");
    std::vector<uint32_t> ref = blank();
    std::vector<uint32_t> got = blank();
    refShadow(ref, card, radius, spec, gamma);
    runShadow(got, card, radius, spec, false, gamma);
    const Diff d1 = compare(ref, got);
    check(d1.px == 0, tag, detailOf(d1));

    std::vector<uint32_t> mt = blank();
    runShadow(mt, card, radius, spec, true, gamma);
    const Diff d2 = compare(ref, mt);
    check(d2.px == 0, tag + " (多线程)", detailOf(d2));
}

// ---------------------------------------------------------------- A. 纯函数

void testMaskProperties() {
    // 对称：矩形 + 圆角都关于中心对称，模糊也必须保持
    {
        const ShadowMask m = makeOuterShadowMask(120, 80, 12.f, 6.f);
        bool symX = true;
        bool symY = true;
        for (int y = 0; y < m.h && (symX || symY); ++y) {
            for (int x = 0; x < m.w; ++x) {
                const uint8_t v = m.alpha[static_cast<size_t>(y) * m.w + x];
                if (v != m.alpha[static_cast<size_t>(y) * m.w + (m.w - 1 - x)]) symX = false;
                if (v != m.alpha[static_cast<size_t>(m.h - 1 - y) * m.w + x]) symY = false;
            }
        }
        check(symX && symY, "外阴影关于中心对称");
        check(m.pad == shadowPadFor(6.f) && m.w == 120 + 2 * m.pad && m.h == 80 + 2 * m.pad,
              "外阴影尺寸 = 形状 + 2×pad", std::to_string(m.w) + "x" + std::to_string(m.h));
    }
    // 中心饱和：模糊不该把形状内部中心冲淡
    {
        const ShadowMask m = makeOuterShadowMask(200, 160, 10.f, 5.f);
        const uint8_t c = m.alpha[static_cast<size_t>(m.pad + 80) * m.w + m.pad + 100];
        check(c == 255, "外阴影中心 = 255", std::to_string(static_cast<int>(c)));
    }
    // 角上为 0：形状外的远角必须干干净净（pad 的最外圈）
    {
        const ShadowMask m = makeOuterShadowMask(120, 80, 12.f, 8.f);
        check(m.alpha.front() == 0 && m.alpha.back() == 0, "外阴影四角 = 0");
    }
    // 模糊不改总质量：盒式模糊是归一化卷积，形状外的 0 只是铺开
    {
        const ShadowMask m = makeOuterShadowMask(100, 60, 8.f, 4.f);
        std::vector<uint8_t> shape;
        makeRoundRectMask(100, 60, 8.f, shape);
        long a = 0;
        long b = 0;
        for (uint8_t v : m.alpha) a += v;
        for (uint8_t v : shape) b += v;
        const double rel = std::abs(static_cast<double>(a - b)) / std::max<double>(1.0, static_cast<double>(b));
        check(rel < 0.02, "模糊基本守恒总面积", std::to_string(rel * 100.0) + "%");
    }
    // pad 随模糊增长，blur=0 时没有 pad（硬阴影 = 形状本身）
    {
        check(shadowPadFor(0.f) == 0 && shadowPadFor(-3.f) == 0, "blur<=0 无外扩");
        check(shadowPadFor(2.f) > 0 && shadowPadFor(10.f) > shadowPadFor(2.f), "pad 随模糊增长",
              std::to_string(shadowPadFor(2.f)) + " -> " + std::to_string(shadowPadFor(10.f)));
        const ShadowMask m = makeOuterShadowMask(50, 40, 0.f, 0.f);
        std::vector<uint8_t> shape;
        makeRoundRectMask(50, 40, 0.f, shape);
        check(m.pad == 0 && m.alpha == shape, "blur=0 遮罩 == 形状覆盖率");
    }
    // 内阴影：形状外一个字节都不许有；形状内也要真有阴影（不是空图）
    {
        const ShadowMask m = makeInnerShadowMask(90, 70, 10.f, 6.f, 3, 4);
        std::vector<uint8_t> shape;
        makeRoundRectMask(90, 70, 10.f, shape);
        bool outsideClean = true;
        long inside = 0;
        for (size_t i = 0; i < m.alpha.size(); ++i) {
            if (shape[i] == 0 && m.alpha[i] != 0) outsideClean = false;
            inside += m.alpha[i];
        }
        check(outsideClean && m.pad == 0 && m.w == 90 && m.h == 70, "内阴影只在形状内");
        check(inside > 0, "内阴影非空", "sum=" + std::to_string(inside));
    }
}

// ---------------------------------------------------------------- B. 硬阴影等价

void testHardShadowEqualsOffsetFill() {
    const Rect card(80, 60, 300, 200);
    Canvas::ShadowSpec spec;
    spec.dx = 6.f;
    spec.dy = 8.f;
    spec.blur = 0.f;
    spec.spread = 0.f;
    spec.color = Color(0, 0, 0, 120);

    std::vector<uint32_t> a = blank();
    refShadow(a, card, 16, spec, false);

    // 手算：把圆角矩形整块平移 (6,8) 填一遍 —— blur=0 就是它
    std::vector<uint32_t> b = blank();
    {
        Surface s = Surface::fromBuffer(b.data(), kW, kH, kW, PixelFormat::BGRA8);
        std::vector<uint8_t> bits;
        makeRoundRectMask(card.w, card.h, 16.f, bits);
        ClipMask cm;
        cm.bits[0] = bits.data();
        cm.stride[0] = card.w;
        cm.ox[0] = card.x + 6;
        cm.oy[0] = card.y + 8;
        cm.count = 1;
        Rasterizer rz;
        rz.fillRectFast(s, Rect(card.x + 6, card.y + 8, card.w, card.h),
                        makeBrush(spec.color, PixelFormat::BGRA8, false), &cm);
    }
    check(compare(a, b).px == 0, "blur=0 硬阴影 == 圆角矩形平移填充", detailOf(compare(a, b)));
}

// ---------------------------------------------------------------- C. 平移一致性

void testTranslation() {
    // 卡片整体右移 40px，除被裁掉的部分外像素应当逐位平移
    Canvas::ShadowSpec spec;
    spec.dx = 2.f;
    spec.dy = 4.f;
    spec.blur = 10.f;
    spec.spread = 2.f;
    spec.color = Color(0, 0, 0, 100);

    const Rect a(100, 80, 220, 140);
    const Rect b(a.x + 40, a.y, a.w, a.h);
    std::vector<uint32_t> pa = blank();
    std::vector<uint32_t> pb = blank();
    runShadow(pa, a, 12, spec, false, false);
    runShadow(pb, b, 12, spec, false, false);

    const int pad = shadowPadFor(spec.blur);
    // 只比"两张图都完整覆盖"的区域：x ∈ [b.right()+pad+8, kW)
    long diff = 0;
    const int x0 = b.right() + pad + 8;
    for (int y = 0; y < kH; ++y) {
        for (int x = x0; x < kW; ++x) {
            if (pa[static_cast<size_t>(y) * kW + (x - 40)] == pb[static_cast<size_t>(y) * kW + x]) continue;
            if (x - 40 < 0) continue;
            ++diff;
        }
    }
    check(diff == 0, "平移 40px 后像素逐位平移", std::to_string(diff) + " px differ");
}

// ---------------------------------------------------------------- D. 缓存

void testCache() {
    DisplayList list;
    DisplayListCanvas cv(list, Rect(0, 0, kW, kH), 1.f);
    Canvas::ShadowSpec spec;
    spec.blur = 9.f;
    spec.spread = 1.f;
    cv.drawShadow(Rect(40, 40, 200, 120), 14, spec);
    cv.drawShadow(Rect(300, 40, 200, 120), 14, spec);  // 同尺寸同圆角同模糊：必须共用一份

    setEngineConfig(EngineConfig{});
    Renderer renderer;
    std::vector<uint32_t> px = blank();
    Surface s = Surface::fromBuffer(px.data(), kW, kH, kW, PixelFormat::BGRA8);
    renderer.render(s, list);
    const size_t first = renderer.shadowMaskCount();
    check(first == 1, "同尺寸两张卡片只算一份遮罩", std::to_string(first));

    // 二次渲染（内容不变）：一条都不新增
    std::vector<uint32_t> px2 = blank();
    Surface s2 = Surface::fromBuffer(px2.data(), kW, kH, kW, PixelFormat::BGRA8);
    renderer.render(s2, list);
    check(renderer.shadowMaskCount() == first, "二次渲染命中缓存", std::to_string(renderer.shadowMaskCount()));
    check(compare(px, px2).px == 0, "二次渲染像素一致", detailOf(compare(px, px2)));

    // 尺寸变了才新增一条
    DisplayList list2;
    DisplayListCanvas cv2(list2, Rect(0, 0, kW, kH), 1.f);
    cv2.drawShadow(Rect(40, 40, 240, 120), 14, spec);
    std::vector<uint32_t> px3 = blank();
    Surface s3 = Surface::fromBuffer(px3.data(), kW, kH, kW, PixelFormat::BGRA8);
    renderer.render(s3, list2);
    check(renderer.shadowMaskCount() == first + 1, "尺寸变化才新增遮罩", std::to_string(renderer.shadowMaskCount()));
}

// ---------------------------------------------------------------- E. 越界

void testOutOfBounds() {
    Canvas::ShadowSpec spec;
    spec.dx = 0.f;
    spec.dy = 6.f;
    spec.blur = 12.f;
    spec.color = Color(0, 0, 0, 110);

    // 卡片在视口上沿之外：阴影（往右下）仍然落进画面 —— 不能被当成"不可见"整条丢掉
    std::vector<uint32_t> ref = blank();
    std::vector<uint32_t> got = blank();
    const Rect above(-30, -120, 300, 140);
    refShadow(ref, above, 10, spec, false);
    runShadow(got, above, 10, spec, false, false);
    long lit = 0;
    const std::vector<uint32_t> bg = blank();
    for (size_t i = 0; i < ref.size(); ++i)
        if (ref[i] != bg[i]) ++lit;
    check(lit > 0 && compare(ref, got).px == 0, "卡片在视口外、阴影落进视口",
          std::to_string(lit) + " px lit, " + detailOf(compare(ref, got)));

    // 完全在画面外（阴影也够不着）：一个像素都不该变，也不该崩
    std::vector<uint32_t> far = blank();
    runShadow(far, Rect(-2000, -2000, 300, 140), 10, spec, false, false);
    check(compare(blank(), far).px == 0, "完全在画面外不落任何像素");

    // 尺寸为 0 / 负：整条跳过
    std::vector<uint32_t> zero = blank();
    runShadow(zero, Rect(100, 100, 0, 50), 8, spec, false, false);
    runShadow(zero, Rect(100, 100, 50, -3), 8, spec, false, false);
    check(compare(blank(), zero).px == 0, "空矩形不画");
}

} // namespace

int main() {
    std::setvbuf(stdout, nullptr, _IONBF, 0);
    const EngineConfig before = engineConfig();

    testMaskProperties();
    testHardShadowEqualsOffsetFill();

    Canvas::ShadowSpec soft;
    soft.dx = 3.f;
    soft.dy = 5.f;
    soft.blur = 10.f;
    soft.spread = 0.f;
    soft.color = Color(0, 0, 0, 96);

    for (int pass = 0; pass < 2; ++pass) {
        const bool gamma = pass == 1;
        runCase("卡片 300x200 r=16 软影", Rect(70, 50, 300, 200), 16, soft, gamma);
        // 外扩为负：形状内缩，阴影比卡片窄（"悬浮"效果的另一种做法）
        Canvas::ShadowSpec shrink = soft;
        shrink.spread = -4.f;
        runCase("外扩 -4", Rect(70, 50, 300, 200), 16, shrink, gamma);
        // 大偏移：阴影几乎整块移出卡片
        Canvas::ShadowSpec far = soft;
        far.dx = 18.f;
        far.dy = 24.f;
        runCase("偏移 18/24", Rect(70, 50, 300, 200), 16, far, gamma);
        // 内阴影
        Canvas::ShadowSpec in = soft;
        in.inset = true;
        in.dy = 0.f;
        in.dx = 0.f;
        runCase("内阴影", Rect(70, 50, 300, 200), 16, in, gamma);
        Canvas::ShadowSpec in2 = in;
        in2.dx = 6.f;
        in2.dy = 6.f;
        runCase("内阴影 偏移 6/6", Rect(70, 50, 300, 200), 16, in2, gamma);
        // 无圆角 / 半径超半高
        runCase("r=0", Rect(70, 50, 300, 200), 0, soft, gamma);
        runCase("r=999", Rect(70, 50, 300, 200), 999, soft, gamma);
        // 亚像素模糊（<1px）：盒半径会被抬到 1，不能崩也不能退化成硬边
        Canvas::ShadowSpec tiny = soft;
        tiny.blur = 0.4f;
        runCase("blur=0.4", Rect(70, 50, 300, 200), 16, tiny, gamma);
        // 骑 tile 边界的小阴影
        runCase("骑 tile 边界", Rect(240, 120, 130, 90), 8, soft, gamma);
    }

    testTranslation();
    testCache();
    testOutOfBounds();

    setEngineConfig(before);
    std::printf("\n%s (%d failures)\n", g_fails ? "FAILED" : "ALL PASS", g_fails);
    return g_fails ? 1 : 0;
}
