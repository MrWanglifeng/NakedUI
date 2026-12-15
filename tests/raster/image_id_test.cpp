// NakedUI - 图像版本标识（I5）验收
//
// 验收口径（按重要性排序）：
//   1. **身份唯一**：uid 单调递增、互不相同；拷贝/赋值产生**新** uid（副本是另一张图）；
//   2. **小图按内容标识**：同内容不同对象 identity 相等（这正是图层/遮罩能命中缓存的前提）；
//      改一个像素必须变；
//   3. **大图按 (uid,version) 标识**：同内容不同对象 identity **不等**（大图不扫像素）；
//      改内容（mutablePixels）后必须变；
//   4. **原地改内容的可见性**：Bitmap 改像素后重画，画面必须变（修"改图不动"）；
//   5. **图层复用**：图层里的小图每帧换成内容相同的新对象，图层必须命中（不重建）；
//      换成内容不同的，必须重建且画面出现新色；
//   6. **图像遮罩不串味**：遮罩图换成同内容新对象 → 像素不变；换成异内容 → 像素变；
//   7. mip 链在改内容后必须被丢弃（否则缩略图显示上一版）；
//   8. tile/线程划分逐位相同。
#include "nakedui/core/engine.h"
#include "nakedui/graphics/display_list.h"
#include "nakedui/graphics/image.h"
#include "nakedui/graphics/surface.h"
#include "raster/display_list_canvas.h"
#include "raster/renderer.h"

#include <algorithm>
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

std::string num(int v) { return std::to_string(v); }
std::string num64(uint64_t v) { return std::to_string(v); }

constexpr int kW = 320;
constexpr int kH = 96;
constexpr uint32_t kBg = 0xFF101014u;

struct Rgba {
    int r, g, b, a;
};

Rgba unpack(uint32_t v) {
    return Rgba{static_cast<int>((v >> 16) & 0xFFu), static_cast<int>((v >> 8) & 0xFFu),
                static_cast<int>(v & 0xFFu), static_cast<int>((v >> 24) & 0xFFu)};
}

int diffCount(const std::vector<uint32_t>& a, const std::vector<uint32_t>& b) {
    int n = 0;
    for (size_t i = 0; i < a.size(); ++i) {
        if (a[i] != b[i]) ++n;
    }
    return n;
}

uint32_t at(const std::vector<uint32_t>& px, int x, int y) {
    return px[static_cast<size_t>(y) * kW + static_cast<size_t>(x)];
}

// 造一张纯色预乘图（size 可控，用来跨过 kIdentityByContentMaxBytes 门槛）
ImageRef solid(int w, int h, uint32_t premul) {
    auto d = std::make_shared<ImageData>();
    d->width = w;
    d->height = h;
    d->pixels.assign(static_cast<size_t>(w) * static_cast<size_t>(h), premul);
    return d;
}

// 内容相同但对象独立
ImageRef cloneOf(const ImageRef& src) {
    auto d = std::make_shared<ImageData>();
    d->width = src->width;
    d->height = src->height;
    d->pixels = src->pixels;
    return d;
}

// 一次渲染：返回像素 + Renderer 的统计（图层命中/重建）
struct Frame {
    std::vector<uint32_t> px;
    size_t layerBlits = 0;
    size_t layerRebuilds = 0;
};

template <typename Paint>
Frame renderFrame(Renderer& r, Paint&& paint, bool mt = false, int tile = 256) {
    EngineConfig cfg;
    cfg.multithreaded = mt;
    cfg.tileSize = tile;
    setEngineConfig(cfg);

    Frame f;
    f.px.assign(static_cast<size_t>(kW) * kH, kBg);
    Surface s = Surface::fromBuffer(f.px.data(), kW, kH, kW, PixelFormat::BGRA8);
    DisplayList list;
    DisplayListCanvas cv(list, Rect(0, 0, kW, kH), 1.f);
    paint(cv);
    r.render(s, list);
    f.layerBlits = r.lastLayerBlits();
    f.layerRebuilds = r.lastLayerRebuilds();
    setEngineConfig(EngineConfig{});
    return f;
}

// ---------------------------------------------------------------- 1. 身份唯一性

void testUidUnique() {
    auto a = std::make_shared<ImageData>();
    auto b = std::make_shared<ImageData>();
    check(a->uid != 0 && b->uid != 0, "uid 从 1 起（0 保留给\"没有图\"）");
    check(b->uid > a->uid, "uid 单调递增", num64(a->uid) + " -> " + num64(b->uid));

    ImageData copy(*a);
    check(copy.uid != a->uid, "拷贝构造分配新 uid（副本是另一张图）", num64(a->uid) + " / " + num64(copy.uid));
    check(copy.version == 1, "拷贝构造 version 归 1");

    ImageData assigned;
    const uint64_t before = assigned.uid;
    assigned = *a;
    check(assigned.uid != before && assigned.uid != a->uid, "赋值也换新 uid（内容换了就不是同一张图）");
}

// ---------------------------------------------------------------- 2. 小图按内容

void testSmallByIdentityContent() {
    const ImageRef a = solid(16, 16, 0xFF204060u);
    const ImageRef b = cloneOf(a);
    check(a.get() != b.get(), "两张图确实是不同对象（不同地址）");
    check(a->identity() == b->identity(), "同内容小图 identity 相等（缓存能命中的前提）");

    // 改一个像素（ImageRef 是 shared_ptr<const>，要走可写句柄）
    auto c = std::make_shared<ImageData>(*a);
    c->pixels[5] = 0xFF102030u;
    check(ImageRef(c)->identity() != a->identity(), "改一个像素 identity 就变");

    // 尺寸不同、像素序列相同
    const ImageRef wide = solid(32, 8, 0xFF204060u);
    const ImageRef tall = solid(8, 32, 0xFF204060u);
    check(wide->identity() != tall->identity(), "像素序列相同但尺寸不同：identity 必须不同");

    // 空图不炸
    auto empty = std::make_shared<ImageData>();
    check(empty->identity() != 0, "空图 identity 也是确定值（不返回未算哨兵 0）");
}

// ---------------------------------------------------------------- 3. 大图按 uid+version

void testLargeByUid() {
    // 64 KB / 4 = 16384 px，取 128x128 = 16384 px（正好在门槛上）与 200x200（超过）
    const ImageRef a = solid(200, 200, 0xFF3060A0u);
    const ImageRef b = cloneOf(a);
    check(a->bytes() > kIdentityByContentMaxBytes, "200x200 确实超过内容门槛", num(a->bytes()) + " B");
    check(a->identity() != b->identity(), "同内容大图 identity **不等**（不扫像素，按对象）");

    auto c = std::make_shared<ImageData>(*a);
    check(c->uid != a->uid, "大图副本也是新对象");
    check(c->identity() != a->identity(), "大图副本 identity 不同");

    // version 参与（走可写句柄：ImageRef 是 shared_ptr<const>）
    auto w = std::make_shared<ImageData>(*a);
    const ImageRef wr(w);
    const uint64_t v1 = wr->identity();
    ++w->version;
    check(wr->identity() != v1, "大图 version 变化 identity 就变");
}

// ---------------------------------------------------------------- 4. 原地改内容的可见性

void testMutablePixelsInvalidates() {
    // --- 独占场景（use_count == 1）：原地改，uid 不变、version 必须前进 ---
    {
        Bitmap bm(32, 32);
        check(bm.valid(), "Bitmap(32,32) 有效");
        uint32_t* p = bm.mutablePixels();
        check(p != nullptr, "mutablePixels 有指针");
        for (int i = 0; i < 32 * 32; ++i) p[i] = 0xFFFF0000u;  // A=FF,R=FF：不透明红

        // 不取 ref，保持独占，直接读内部：再改一次必须让 version 前进
        const uint32_t v0 = bm.ref()->version;
        // ref() 拿到的是副本，用完释放后仍是独占
        bm.mutablePixels()[0] = 0xFF00FF00u;
        const uint32_t v1 = bm.ref()->version;
        check(v1 > v0, "独占时 mutablePixels 让 version 前进",
              num(static_cast<int>(v0)) + " -> " + num(static_cast<int>(v1)));
    }

    // --- 共享场景（prim 缓存/外部 ref 持有）：COW 出新对象，identity 必须变 ---
    {
        Bitmap bm(32, 32);
        uint32_t* p = bm.mutablePixels();
        for (int i = 0; i < 32 * 32; ++i) p[i] = 0xFFFF0000u;
        const ImageRef held = bm.ref();  // 模拟缓存持有
        const uint64_t tag1 = held->identity();
        const uint64_t uid1 = held->uid;

        uint32_t* p2 = bm.mutablePixels();  // use_count>1 -> detach 复制
        for (int i = 0; i < 32 * 32; ++i) p2[i] = 0xFF00FF00u;
        const ImageRef after = bm.ref();
        check(after->uid != uid1, "共享时改内容：COW 出新对象（新 uid）");
        check(after->identity() != tag1, "共享时改内容：identity 变");
        check(held->identity() == tag1, "旧持有者（缓存里那份）内容不受影响");

        // 小图：指纹反映新内容
        const ImageRef same = solid(32, 32, 0xFF00FF00u);
        check(after->identity() == same->identity(), "改后的小图与同内容新图 identity 一致");
    }
}

// ---------------------------------------------------------------- 5. mip 链丢弃

void testMipDroppedOnMutation() {
    Bitmap bm(64, 64);
    uint32_t* p = bm.mutablePixels();
    for (int i = 0; i < 64 * 64; ++i) p[i] = 0xFF123456u;
    const ImageRef base = bm.ref();
    const ImageRef half = mipNext(*base);
    check(half && half->mipLevel == 1, "mipNext 生成了第 1 级");
    check(base->mipNext != nullptr, "mip 链已挂到父级");

    bm.mutablePixels();  // 只是取指针（内容不变也必须丢掉 mip：宁可多建一次）
    check(bm.ref()->mipNext == nullptr, "mutablePixels 后旧 mip 链被丢弃（否则缩略图显示上一版）");
}

// ---------------------------------------------------------------- 6. 图层复用

void testLayerReuse() {
    const ImageRef iconA = solid(24, 24, 0xFF2050A0u);
    const ImageRef iconB = solid(24, 24, 0xFF20A050u);  // 不同内容

    auto drawLayer = [](Canvas& cv, const ImageRef& img) {
        cv.beginLayer(7, Rect(0, 0, kW, kH));
        cv.fillRect(Rect(0, 0, kW, kH), Color(30, 34, 44));
        for (int i = 0; i < 6; ++i) {
            cv.drawImage(img, Rect(0, 0, 24, 24), Rect(20 + i * 40, 30, 24, 24), 1.f, ImageQuality::Bilinear);
        }
        cv.endLayer();
    };

    Renderer r;
    // 预热：建层
    renderFrame(r, [&](Canvas& cv) { drawLayer(cv, iconA); });
    Frame f2 = renderFrame(r, [&](Canvas& cv) { drawLayer(cv, iconA); });
    check(f2.layerBlits == 1 && f2.layerRebuilds == 0, "同对象：图层命中（基线）",
          "blits=" + num(static_cast<int>(f2.layerBlits)) + " rebuild=" + num(static_cast<int>(f2.layerRebuilds)));

    // 换成内容相同的新对象
    const ImageRef iconAClone = cloneOf(iconA);
    Frame f3 = renderFrame(r, [&](Canvas& cv) { drawLayer(cv, iconAClone); });
    check(f3.layerBlits == 1 && f3.layerRebuilds == 0,
          "换成内容相同的新对象：图层仍然命中（I5 的核心收益）",
          "blits=" + num(static_cast<int>(f3.layerBlits)) + " rebuild=" + num(static_cast<int>(f3.layerRebuilds)));
    check(diffCount(f3.px, f2.px) == 0, "画面与换对象前逐位相同");

    // 换成内容不同的
    Frame f4 = renderFrame(r, [&](Canvas& cv) { drawLayer(cv, iconB); });
    check(f4.layerRebuilds >= 1, "换成内容不同的图：图层必须重建",
          "rebuild=" + num(static_cast<int>(f4.layerRebuilds)));
    check(diffCount(f4.px, f3.px) > 0, "画面确实变了（不是拿旧层顶着）", "diff=" + num(diffCount(f4.px, f3.px)));
}

// ---------------------------------------------------------------- 7. 图像遮罩不串味

void testImageMaskIdentity() {
    // 遮罩图：左半不透明、右半全透明
    auto makeMask = [](bool leftOpaque) {
        auto d = std::make_shared<ImageData>();
        d->width = 32;
        d->height = 32;
        d->pixels.resize(32 * 32);
        for (int y = 0; y < 32; ++y)
            for (int x = 0; x < 32; ++x) {
                const bool on = leftOpaque ? (x < 16) : (x >= 16);
                d->pixels[static_cast<size_t>(y) * 32 + x] = on ? 0xFFFFFFFFu : 0x00000000u;
            }
        return ImageRef(d);
    };
    const ImageRef mA = makeMask(true);
    const ImageRef mB = makeMask(false);

    auto paint = [](Canvas& cv, const ImageRef& m) {
        cv.beginMask(m, Rect(0, 0, 32, 32), Rect(0, 0, kW, kH));
        cv.fillRect(Rect(0, 0, kW, kH), Color(240, 240, 240));
        cv.endMask();
    };

    Renderer r;
    Frame a = renderFrame(r, [&](Canvas& cv) { paint(cv, mA); });
    const Rgba leftOn = unpack(at(a.px, 40, 40));
    const Rgba rightOff = unpack(at(a.px, kW - 40, 40));
    check(leftOn.r > 200 && rightOff.r < 60, "遮罩 A：左亮右暗（形状正确）");

    // 同内容新对象：像素必须一模一样
    Frame a2 = renderFrame(r, [&](Canvas& cv) { paint(cv, cloneOf(mA)); });
    check(diffCount(a2.px, a.px) == 0, "遮罩换成同内容新对象：画面逐位不变");

    // 异内容：左右必须翻过来
    Frame b = renderFrame(r, [&](Canvas& cv) { paint(cv, mB); });
    const Rgba leftOff = unpack(at(b.px, 40, 40));
    const Rgba rightOn = unpack(at(b.px, kW - 40, 40));
    check(leftOff.r < 60 && rightOn.r > 200, "遮罩换成异内容：左右翻转（不串味）",
          "L=" + num(leftOff.r) + " R=" + num(rightOn.r));
}

// ---------------------------------------------------------------- 8. 改内容画面必须变

void testMutationVisible() {
    Bitmap bm(40, 40);
    uint32_t* p = bm.mutablePixels();
    for (int i = 0; i < 40 * 40; ++i) p[i] = 0xFFFF0000u;  // A=FF,R=FF：不透明红

    Renderer r;
    auto draw = [](Canvas& cv, const ImageRef& img) {
        cv.drawImage(img, Rect(0, 0, 40, 40), Rect(40, 20, 120, 120), 1.f, ImageQuality::Bilinear);
    };
    Frame f1 = renderFrame(r, [&](Canvas& cv) { draw(cv, bm.ref()); });
    const Rgba before = unpack(at(f1.px, 100, 80));
    check(before.r > 150 && before.b < 80, "首帧是红图", "r=" + num(before.r) + " b=" + num(before.b));

    // 原地改像素（此时 prim 缓存持有 ref，use_count>1 → COW 出新 ImageData）
    uint32_t* p2 = bm.mutablePixels();
    for (int i = 0; i < 40 * 40; ++i) p2[i] = 0xFF0000FFu;  // B=FF：不透明蓝
    Frame f2 = renderFrame(r, [&](Canvas& cv) { draw(cv, bm.ref()); });
    const Rgba after = unpack(at(f2.px, 100, 80));
    check(after.b > 150 && after.r < 80, "改像素后重画：画面必须变蓝（修\"改图不动\"）",
          "r=" + num(after.r) + " b=" + num(after.b));
}

// ---------------------------------------------------------------- 9. tile / 线程

void testTileAndThreads() {
    const ImageRef icon = solid(20, 20, 0xFF804020u);
    auto paint = [](Canvas& cv, const ImageRef& img) {
        cv.fillRect(Rect(0, 0, kW, kH), Color(20, 22, 28));
        for (int i = 0; i < 8; ++i) {
            cv.drawImage(img, Rect(0, 0, 20, 20), Rect(10 + i * 35, 30, 20, 20), 0.8f, ImageQuality::Box);
        }
    };
    Renderer r0;
    const std::vector<uint32_t> ref = renderFrame(r0, [&](Canvas& cv) { paint(cv, icon); }).px;

    int bad = 0;
    for (int tile : {32, 64, 128, 256}) {
        for (bool mt : {false, true}) {
            Renderer r;
            const Frame f = renderFrame(r, [&](Canvas& cv) { paint(cv, icon); }, mt, tile);
            if (diffCount(f.px, ref) != 0) ++bad;
        }
    }
    check(bad == 0, "tile 32/64/128/256 × 单线程/多线程 逐位相同", "bad=" + num(bad));
}

} // namespace

int main() {
    std::printf("== I5 图像版本标识验收 ==\n");
    std::printf("sizeof(ImageData)=%zu kIdentityByContentMaxBytes=%zu\n", sizeof(ImageData), kIdentityByContentMaxBytes);

    testUidUnique();
    testSmallByIdentityContent();
    testLargeByUid();
    testMutablePixelsInvalidates();
    testMipDroppedOnMutation();
    testLayerReuse();
    testImageMaskIdentity();
    testMutationVisible();
    testTileAndThreads();

    std::printf(g_fails == 0 ? "\nALL PASS (0 failures)\n" : "\nfails=%d\n", g_fails);
    return g_fails == 0 ? 0 : 1;
}