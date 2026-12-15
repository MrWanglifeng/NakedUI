// NakedUI - 各向异性采样（I2）验收
//
// 验收口径（按重要性排序）：
//   1. **足迹分解正确**：纯缩放、等比旋转、非等比旋转三种形态下 σ0/σ1/主轴方向都要对；
//   2. **退化正确**：轴对齐时 Anisotropic 与 Lanczos3 逐位相同（不走新代码）；
//      各向同性（等比缩放 + 旋转）时椭圆比 1:1，N 落到 1，结果与"只有一维核"一致；
//   3. **斜着放大不糊**：非等比 + 旋转时，与"8×8 超采样参考图"的 RMSE 必须显著低于双线性；
//   4. **不引入摩尔纹**：1px 条纹图大比例斜缩小后，亮度方差必须明显低于双线性
//      （双线性在这里等于点抽样，条纹会跳成一块块明暗带）；
//   5. maxAnisotropy 是性能闸门：设成 1 时退化成各向同性，设大值不劣化；
//   6. mip 降级不改变"看得清"的结论；
//   7. tile/线程划分逐位相同；半透明图与纯色图走同一套合成。
#include "nakedui/core/engine.h"
#include "nakedui/graphics/display_list.h"
#include "nakedui/graphics/image.h"
#include "nakedui/graphics/surface.h"
#include "raster/aniso.h"
#include "raster/display_list_canvas.h"
#include "raster/renderer.h"
#include "raster/simd.h"

#include <algorithm>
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

std::string num(int v) { return std::to_string(v); }
std::string numf(float v) {
    char buf[32];
    std::snprintf(buf, sizeof buf, "%.4f", v);
    return buf;
}

constexpr int kW = 320;
constexpr int kH = 320;
constexpr uint32_t kBg = 0xFF101014u;

struct Rgba {
    int r, g, b, a;
};

Rgba unpack(uint32_t v) {
    return Rgba{static_cast<int>((v >> 16) & 0xFFu), static_cast<int>((v >> 8) & 0xFFu),
                static_cast<int>(v & 0xFFu), static_cast<int>((v >> 24) & 0xFFu)};
}

uint32_t at(const std::vector<uint32_t>& px, int x, int y) {
    return px[static_cast<size_t>(y) * kW + static_cast<size_t>(x)];
}

int diffCount(const std::vector<uint32_t>& a, const std::vector<uint32_t>& b) {
    int n = 0;
    for (size_t i = 0; i < a.size(); ++i) {
        if (a[i] != b[i]) ++n;
    }
    return n;
}

struct Frame {
    std::vector<uint32_t> px;
};

template <typename Paint>
Frame renderFrameWith(const EngineConfig& base, Paint&& paint, bool mt = false, int tile = 256) {
    EngineConfig cfg = base;
    cfg.multithreaded = mt;
    cfg.tileSize = tile;
    setEngineConfig(cfg);

    Frame f;
    f.px.assign(static_cast<size_t>(kW) * kH, kBg);
    Surface s = Surface::fromBuffer(f.px.data(), kW, kH, kW, PixelFormat::BGRA8);
    DisplayList list;
    DisplayListCanvas cv(list, Rect(0, 0, kW, kH), 1.f);
    paint(cv);
    Renderer r;
    r.render(s, list);
    setEngineConfig(EngineConfig{});
    return f;
}

template <typename Paint>
Frame renderFrame(Paint&& paint, bool mt = false, int tile = 256) {
    return renderFrameWith(EngineConfig{}, std::forward<Paint>(paint), mt, tile);
}

// ---------------------------------------------------------------- 素材

// 1px 竖条纹（黑/白交替）。任何"点抽样"的重采样都会在它上面露馅。
ImageRef makeStripes(int w, int h) {
    auto d = std::make_shared<ImageData>();
    d->width = w;
    d->height = h;
    d->pixels.resize(static_cast<size_t>(w) * h);
    for (int y = 0; y < h; ++y)
        for (int x = 0; x < w; ++x)
            d->pixels[static_cast<size_t>(y) * w + x] = (x & 1) ? 0xFFFFFFFFu : 0xFF000000u;
    return d;
}

// 半黑半白的斜边（检查边缘过渡宽度）
ImageRef makeChecker(int w, int h) {
    auto d = std::make_shared<ImageData>();
    d->width = w;
    d->height = h;
    d->pixels.resize(static_cast<size_t>(w) * h);
    for (int y = 0; y < h; ++y)
        for (int x = 0; x < w; ++x) {
            const bool on = ((x / 4) + (y / 4)) & 1;
            d->pixels[static_cast<size_t>(y) * w + x] = on ? 0xFFFFFFFFu : 0xFF202020u;
        }
    return d;
}

// 亮度（0..255），用于方差/RMSE
float luma(uint32_t v) {
    const Rgba c = unpack(v);
    return 0.299f * static_cast<float>(c.r) + 0.587f * static_cast<float>(c.g) + 0.114f * static_cast<float>(c.b);
}

// 中心区域的亮度标准差（越大 = 明暗带越厉害 = 摩尔纹）
float lumaStdDev(const std::vector<uint32_t>& px, int x0, int y0, int x1, int y1) {
    double sum = 0, sum2 = 0;
    int n = 0;
    for (int y = y0; y < y1; ++y)
        for (int x = x0; x < x1; ++x) {
            const double v = luma(at(px, x, y));
            sum += v;
            sum2 += v * v;
            ++n;
        }
    if (n == 0) return 0.f;
    const double mean = sum / n;
    return static_cast<float>(std::sqrt(std::max(0.0, sum2 / n - mean * mean)));
}

// 参考图：对每个目标像素做 sub×sub 超采样（双线性取样后平均）。
// 这不是"另一个算法"，而是"积分定义本身"的暴力计算，作为质量基准。
ImageRef superSampledReference(const ImageRef& src, int dstW, int dstH, const Mat2x3& xform, int sub) {
    auto out = std::make_shared<ImageData>();
    out->width = dstW;
    out->height = dstH;
    out->pixels.assign(static_cast<size_t>(dstW) * dstH, 0);
    Mat2x3 inv;
    if (!xform.invert(inv)) return out;

    const ImageData& img = *src;
    for (int y = 0; y < dstH; ++y) {
        for (int x = 0; x < dstW; ++x) {
            float acc[4] = {0, 0, 0, 0};
            int hit = 0;
            for (int sy = 0; sy < sub; ++sy) {
                for (int sx = 0; sx < sub; ++sx) {
                    const float dx = static_cast<float>(x) + (static_cast<float>(sx) + 0.5f) / sub;
                    const float dy = static_cast<float>(y) + (static_cast<float>(sy) + 0.5f) / sub;
                    const PointF s = inv.apply(PointF{dx, dy});
                    const float u = s.x - 0.5f, v = s.y - 0.5f;
                    const int x0 = static_cast<int>(std::floor(u));
                    const int y0 = static_cast<int>(std::floor(v));
                    const float fx = u - static_cast<float>(x0);
                    const float fy = v - static_cast<float>(y0);
                    const auto px = [&](int px0, int py0) -> uint32_t {
                        const int cx = std::max(0, std::min(img.width - 1, px0));
                        const int cy = std::max(0, std::min(img.height - 1, py0));
                        return img.pixels[static_cast<size_t>(cy) * img.width + cx];
                    };
                    const uint32_t p00 = px(x0, y0), p01 = px(x0 + 1, y0), p10 = px(x0, y0 + 1),
                                   p11 = px(x0 + 1, y0 + 1);
                    for (int ch = 0; ch < 4; ++ch) {
                        const int sh = 24 - ch * 8;
                        const float a = static_cast<float>((p00 >> sh) & 0xFFu);
                        const float b = static_cast<float>((p01 >> sh) & 0xFFu);
                        const float c = static_cast<float>((p10 >> sh) & 0xFFu);
                        const float dd = static_cast<float>((p11 >> sh) & 0xFFu);
                        const float top = a + (b - a) * fx;
                        const float bot = c + (dd - c) * fx;
                        acc[ch] += top + (bot - top) * fy;
                    }
                    ++hit;
                }
            }
            const float invN = 1.f / static_cast<float>(hit > 0 ? hit : 1);
            const int A = std::max(0, std::min(255, static_cast<int>(acc[0] * invN + 0.5f)));
            const int R = std::max(0, std::min(A, static_cast<int>(acc[1] * invN + 0.5f)));
            const int G = std::max(0, std::min(A, static_cast<int>(acc[2] * invN + 0.5f)));
            const int B = std::max(0, std::min(A, static_cast<int>(acc[3] * invN + 0.5f)));
            out->pixels[static_cast<size_t>(y) * dstW + x] = (static_cast<uint32_t>(A) << 24) |
                                                             (static_cast<uint32_t>(R) << 16) |
                                                             (static_cast<uint32_t>(G) << 8) |
                                                             static_cast<uint32_t>(B);
        }
    }
    return out;
}

// RMSE（只比 RGB，不算 alpha）
float rmse(const std::vector<uint32_t>& a, const std::vector<uint32_t>& b, int x0, int y0, int x1, int y1) {
    double sum = 0;
    int n = 0;
    for (int y = y0; y < y1; ++y)
        for (int x = x0; x < x1; ++x) {
            const Rgba p = unpack(at(a, x, y));
            const Rgba q = unpack(at(b, x, y));
            for (int ch : {p.r, p.g, p.b}) (void)ch;
            sum += static_cast<double>(p.r - q.r) * (p.r - q.r);
            sum += static_cast<double>(p.g - q.g) * (p.g - q.g);
            sum += static_cast<double>(p.b - q.b) * (p.b - q.b);
            n += 3;
        }
    return n ? static_cast<float>(std::sqrt(sum / n)) : 0.f;
}

// ---------------------------------------------------------------- 1. 足迹分解

void testFootprint() {
    {
        // 纯缩放：源 200x100 → 目标 100x50 ⇒ 每设备像素在源空间是 2x2
        const AnisoFootprint f = decomposeFootprint(2.f, 0.f, 0.f, 2.f);
        check(std::fabs(f.sigma0 - 2.f) < 1e-4f && std::fabs(f.sigma1 - 2.f) < 1e-4f,
              "纯等比缩放：σ0 = σ1 = 2（各向同性）", numf(f.sigma0) + " / " + numf(f.sigma1));
        check(std::fabs(std::fabs(f.axis0x) - 1.f) < 1e-4f, "各向同性时主轴落在坐标轴上");
    }
    {
        // 非等比：x 方向压 6 倍、y 方向 1 倍
        const AnisoFootprint f = decomposeFootprint(6.f, 0.f, 0.f, 1.f);
        check(std::fabs(f.sigma0 - 6.f) < 1e-4f && std::fabs(f.sigma1 - 1.f) < 1e-4f,
              "非等比缩放：σ0 = 6, σ1 = 1", numf(f.sigma0) + " / " + numf(f.sigma1));
        check(std::fabs(f.axis0x - 1.f) < 1e-4f && std::fabs(f.axis1y - 1.f) < 1e-4f, "主轴 = x，次轴 = y");
    }
    {
        // 旋转 30° 之后再非等比缩放：主轴必须是"转过去的 x 轴"
        const float t = 30.f * 3.14159265358979323846f / 180.f;
        const float c = std::cos(t), s = std::sin(t);
        // 源 = R(30) · diag(6,1) 作用在设备像素上
        const float j00 = c * 6.f, j01 = -s * 1.f;
        const float j10 = s * 6.f, j11 = c * 1.f;
        const AnisoFootprint f = decomposeFootprint(j00, j01, j10, j11);
        check(std::fabs(f.sigma0 - 6.f) < 1e-3f && std::fabs(f.sigma1 - 1.f) < 1e-3f,
              "旋转 30° + 非等比：σ0 = 6, σ1 = 1（SVD 与旋转无关）",
              numf(f.sigma0) + " / " + numf(f.sigma1));
        const float dot = f.axis0x * c + f.axis0y * s;
        check(std::fabs(std::fabs(dot) - 1.f) < 1e-3f, "主轴就是旋转后的 x 轴（方向正确）", numf(dot));
        check(std::fabs(f.axis0x * f.axis1x + f.axis0y * f.axis1y) < 1e-4f, "主轴与次轴正交");
    }
    {
        // 各向同性 + 旋转：σ0 == σ1，方向必须稳定（不能随角度乱翻）
        const float t = 45.f * 3.14159265358979323846f / 180.f;
        const float c = std::cos(t), s = std::sin(t);
        const AnisoFootprint f = decomposeFootprint(c * 3.f, -s * 3.f, s * 3.f, c * 3.f);
        check(std::fabs(f.sigma0 - 3.f) < 1e-3f && std::fabs(f.sigma1 - 3.f) < 1e-3f,
              "等比旋转 45°：σ0 = σ1 = 3", numf(f.sigma0) + " / " + numf(f.sigma1));
    }
    {
        const AnisoFootprint f = decomposeFootprint(0.f, 0.f, 0.f, 0.f);
        check(f.sigma0 == 0.f && f.sigma1 == 0.f, "退化矩阵：σ 全 0（不产生 NaN）");
    }
}

// ---------------------------------------------------------------- 2. 轴对齐退化

void testAxisAlignedSameAsLanczos() {
    const ImageRef img = makeChecker(96, 96);
    const Rect src(0, 0, 96, 96);
    const Rect dst(40, 40, 200, 200);  // 放大 2.08x

    const Frame a = renderFrame([&](Canvas& cv) { cv.drawImage(img, src, dst, 1.f, ImageQuality::Lanczos3); });
    const Frame b = renderFrame([&](Canvas& cv) { cv.drawImage(img, src, dst, 1.f, ImageQuality::Anisotropic); });
    check(diffCount(a.px, b.px) == 0, "轴对齐时 Anisotropic 与 Lanczos3 逐位相同（走同一条 resampleImage）");
}

// ---------------------------------------------------------------- 3. 斜着缩小：质量

void testObliqueQuality() {
    // 1px 竖条纹 128x128，rotate(45°) + scale(0.25, 1) 画到中心。
    // **必须让椭圆长轴指向条纹的变化方向**（这里 scale 压 x、条纹也沿 x 变化）：
    // 各向异性要解决的是"被压缩那个方向的欠采样"。反过来用 scale(4,1) 把 x 拉宽，
    // 长轴落在 y 上而条纹沿 x 变化 —— 那是放大方向，不该有任何低通，
    // 用那种素材测只会得到"各向异性毫无作用"的假结论。
    // 足迹：设备 1 像素 = 源 1/(0.25*0.8)=5 像素 × 1/(1*0.8)=1.25 像素，比 4:1。
    const ImageRef img = makeStripes(128, 128);
    const int cx = kW / 2, cy = kH / 2;
    const Rect local(-80, -80, 160, 160);

    auto paint = [&](ImageQuality q) {
        return [&, q](Canvas& cv) {
            cv.save();
            cv.translate(cx, cy);
            cv.rotate(45.f);
            cv.scale(0.25f, 1.f);
            cv.drawImage(img, Rect(0, 0, 128, 128), local, 1.f, q);
            cv.restore();
        };
    };

    const Frame bil = renderFrame(paint(ImageQuality::Bilinear));
    const Frame ani = renderFrame(paint(ImageQuality::Anisotropic));

    // 参考：把同一个变换矩阵交给超采样（8x8）。
    // **缩放因子是 local/src = 160/128 = 1.25，不是 128/160**：这里写反会让参考图
    // 整体差 1.56 倍，两边 RMSE 一起虚高（第一版就是这样把 aniso 判死的）。
    Mat2x3 m = Mat2x3::translation(static_cast<float>(cx), static_cast<float>(cy)) *
               Mat2x3::rotation(45.f) * Mat2x3::scaling(0.25f, 1.f) *
               Mat2x3::translation(static_cast<float>(local.x), static_cast<float>(local.y)) *
               Mat2x3::scaling(static_cast<float>(local.w) / 128.f, static_cast<float>(local.h) / 128.f);
    // superSampledReference 接受"源 → 设备"的正映射，内部自己求逆
    const ImageRef ref = superSampledReference(img, kW, kH, m, 8);

    // 只比条纹覆盖到的中心区域（scale 后图形在设备上只有 40x160，旋转 45°），避开边缘与背景
    const int x0 = cx - 15, x1 = cx + 15, y0 = cy - 15, y1 = cy + 15;
    const float rBil = rmse(bil.px, ref->pixels, x0, y0, x1, y1);
    const float rAni = rmse(ani.px, ref->pixels, x0, y0, x1, y1);
    check(rAni < rBil, "斜缩小：各向异性的 RMSE 低于双线性（更接近积分真值）",
          "bilinear=" + numf(rBil) + " aniso=" + numf(rAni));
    check(rAni < rBil * 0.75f, "斜缩小：改善幅度 ≥ 25%",
          std::string("ratio=") + numf(rAni / (rBil > 1e-6f ? rBil : 1e-6f)));

    // 摩尔纹：双线性在条纹上会产生大块明暗带，标准差远高于参考
    const float sdRef = lumaStdDev(ref->pixels, x0, y0, x1, y1);
    const float sdBil = lumaStdDev(bil.px, x0, y0, x1, y1);
    const float sdAni = lumaStdDev(ani.px, x0, y0, x1, y1);
    check(std::fabs(sdAni - sdRef) < std::fabs(sdBil - sdRef),
          "斜缩小：亮度分布比双线性更贴近参考（明暗带更少）",
          "ref=" + numf(sdRef) + " bil=" + numf(sdBil) + " ani=" + numf(sdAni));
}

// ---------------------------------------------------------------- 4. 摩尔纹：大比例

void testMoireSuppression() {
    const ImageRef img = makeStripes(256, 256);
    const Rect dst(60, 60, 200, 200);  // 缩小 1.28x，但条纹是 1px ⇒ 强混叠

    const Frame bil = renderFrame([&](Canvas& cv) { cv.drawImage(img, Rect(0, 0, 256, 256), dst, 1.f, ImageQuality::Bilinear); });
    const Frame ani = renderFrame([&](Canvas& cv) { cv.drawImage(img, Rect(0, 0, 256, 256), dst, 1.f, ImageQuality::Anisotropic); });
    const Frame lan = renderFrame([&](Canvas& cv) { cv.drawImage(img, Rect(0, 0, 256, 256), dst, 1.f, ImageQuality::Lanczos3); });

    const float sdBil = lumaStdDev(bil.px, dst.x + 20, dst.y + 20, dst.right() - 20, dst.bottom() - 20);
    const float sdAni = lumaStdDev(ani.px, dst.x + 20, dst.y + 20, dst.right() - 20, dst.bottom() - 20);
    check(sdAni < sdBil * 0.5f, "条纹缩小时：各向异性压掉了双线性的明暗跳变",
          "bil=" + numf(sdBil) + " ani=" + numf(sdAni));
    // 轴对齐时两者同一条路
    check(diffCount(ani.px, lan.px) == 0, "轴对齐条纹：与 Lanczos3 逐位相同");
}

// ---------------------------------------------------------------- 5. maxAnisotropy 闸门

void testMaxAnisoClamp() {
    // 素材：1px 竖条纹（沿 x 变化）。变换压 x（scale(0.3, 1)）⇒ 椭圆长轴落在 x 上，
    // **和条纹的变化方向一致**，这才是"需要多抽头"的方向。
    // 第一版用 scale(4, 1)（放大 x）+ 4px 宽条：长轴落在 y，而条纹沿 x 变化，
    // 沿长轴取 1 个还是 4 个样本采到的都是同一列像素 ⇒ 逐位相同，
    // 于是把"闸门没生效"误判成 bug（实际是素材没有触发各向异性）。
    const int sw = 128, sh = 96;
    const ImageRef img = makeStripes(sw, sh);

    const Rect src(0, 0, sw, sh);
    const Rect local(-70, -50, 140, 100);
    auto paint = [&](ImageQuality q) {
        return [&, q](Canvas& cv) {
            cv.save();
            cv.translate(kW / 2, kH / 2);
            cv.rotate(30.f);
            cv.scale(0.3f, 1.f);
            cv.drawImage(img, src, local, 1.f, q);
            cv.restore();
        };
    };

    auto withAniso = [&](int n) {
        EngineConfig cfg;
        cfg.maxAnisotropy = n;
        return renderFrameWith(cfg, paint(ImageQuality::Anisotropic));
    };

    const Frame one = withAniso(1);
    const Frame four = withAniso(4);
    const Frame sixteen = withAniso(16);

    check(diffCount(one.px, four.px) > 0, "maxAnisotropy=1 与 4 结果不同（闸门真的在起作用）",
          "diff=" + num(diffCount(one.px, four.px)));
    const float sd1 = lumaStdDev(one.px, kW / 2 - 18, kH / 2 - 18, kW / 2 + 18, kH / 2 + 18);
    const float sd4 = lumaStdDev(four.px, kW / 2 - 18, kH / 2 - 18, kW / 2 + 18, kH / 2 + 18);
    const float sd16 = lumaStdDev(sixteen.px, kW / 2 - 18, kH / 2 - 18, kW / 2 + 18, kH / 2 + 18);
    check(sd4 <= sd1 + 0.5f, "样本数上去之后明暗带不增加 (1 → 4)", numf(sd1) + " -> " + numf(sd4));
    check(sd16 <= sd4 + 0.5f, "继续加样本不劣化 (4 → 16)", numf(sd4) + " -> " + numf(sd16));
}

// ---------------------------------------------------------------- 6. mip 开关

void testMipNeutral() {
    const ImageRef img = makeStripes(256, 256);
    const Rect dst(40, 40, 48, 48);  // 缩 5.33x，1px 条纹 ⇒ 周期 0.19 设备像素，远低于 Nyquist
    auto run = [&](bool useMip, ImageQuality q = ImageQuality::Anisotropic) {
        EngineConfig cfg;
        cfg.mipmapDownscale = useMip;
        cfg.maxAnisotropy = 8;
        return renderFrameWith(cfg, [&](Canvas& cv) {
            cv.save();
            cv.rotate(20.f);
            cv.drawImage(img, Rect(0, 0, 256, 256), dst, 1.f, q);
            cv.restore();
        });
    };
    const Frame on = run(true);
    const Frame off = run(false);
    const Frame bil = run(false, ImageQuality::Bilinear);
    const float sdOn = lumaStdDev(on.px, dst.x + 5, dst.y + 5, dst.right() - 5, dst.bottom() - 5);
    const float sdOff = lumaStdDev(off.px, dst.x + 5, dst.y + 5, dst.right() - 5, dst.bottom() - 5);
    const float sdBil = lumaStdDev(bil.px, dst.x + 5, dst.y + 5, dst.right() - 5, dst.bottom() - 5);
    // **关 mip 时不要把阈值定成"必须完全平"**：5.33 倍等比缩小 1px 条纹，
    // 要让 2px 周期的信号彻底消失，沿主轴需要 ≥ 11 个均匀采样点（每周期 4 点），
    // 而 maxAniso 的设计上限是 8 —— 这是物理限制，不是算法缺陷。
    // 关 mip 的合理期望是"仍明显优于双线性"；要彻底干净必须开 mip。
    check(sdOn < 40.f, "大比例斜缩小：开 mip 后没有明暗带", "on=" + numf(sdOn));
    check(sdOff < sdBil, "关 mip 时仍优于双线性（但不如 mip 干净）",
          "off=" + numf(sdOff) + " bilinear=" + numf(sdBil));
}

// ---------------------------------------------------------------- 7. tile / 线程

void testTileAndThreads() {
    const ImageRef img = makeChecker(64, 64);
    auto paint = [&](Canvas& cv) {
        cv.save();
        cv.translate(160, 160);
        cv.rotate(37.f);
        cv.scale(3.f, 0.8f);
        cv.drawImage(img, Rect(0, 0, 64, 64), Rect(-60, -60, 120, 120), 1.f, ImageQuality::Anisotropic);
        cv.restore();
    };
    const Frame ref = renderFrame(paint);
    int bad = 0;
    for (int tile : {32, 64, 128, 256}) {
        for (bool mt : {false, true}) {
            const Frame f = renderFrame(paint, mt, tile);
            if (diffCount(f.px, ref.px) != 0) ++bad;
        }
    }
    check(bad == 0, "tile 32/64/128/256 × 单线程/多线程 逐位相同", "bad=" + num(bad));
}

// ---------------------------------------------------------------- 8. SIMD / 标量逐位一致

void testSimdMatchesScalar() {
    // SIMD 内核的硬约束：与标量参考**逐位相同**（浮点结合顺序都必须一致）。
    // 这里用一个同时踩到下列边界的内容：旋转 + 非等比 + 半透明 + 源矩形贴边。
    const ImageRef img = makeChecker(64, 64);
    auto paint = [&](Canvas& cv) {
        cv.save();
        cv.translate(160, 160);
        cv.rotate(37.f);
        cv.scale(2.4f, 0.7f);
        cv.drawImage(img, Rect(0, 0, 64, 64), Rect(-60, -60, 120, 120), 0.9f, ImageQuality::Anisotropic);
        cv.restore();
    };
    simd::setLevelOverride(simd::cpuLevel());
    const Frame withSimd = renderFrame(paint);
    simd::setLevelOverride(simd::Level::Scalar);
    const Frame withScalar = renderFrame(paint);
    simd::setLevelOverride(simd::cpuLevel());

    const int d = diffCount(withSimd.px, withScalar.px);
    check(d == 0, "SIMD 与标量参考逐位相同", "diff=" + num(d) + " activeLevel=" + simd::levelName(simd::activeLevel()));
}

// ---------------------------------------------------------------- 9. 半透明合成

void testAlphaComposite() {
    auto mk = [](bool half) {
        auto d = std::make_shared<ImageData>();
        d->width = 64;
        d->height = 64;
        d->pixels.assign(64 * 64, half ? 0x80C08040u : 0xFFC08040u);
        return ImageRef(d);
    };
    // **按值捕获 img**：paint(mk(false)) 传进来的是一个临时 ImageRef，
    // 引用捕获会在完整表达式结束后悬垂 —— 表现为"图根本没画上"（不是渲染器的问题）
    auto paint = [&](ImageRef img) {
        return [&, img](Canvas& cv) {
            cv.save();
            cv.translate(160, 160);
            cv.rotate(25.f);
            cv.scale(2.f, 1.f);
            cv.drawImage(img, Rect(0, 0, 64, 64), Rect(-50, -50, 100, 100), 0.75f, ImageQuality::Anisotropic);
            cv.restore();
        };
    };
    const Frame opaque = renderFrame(paint(mk(false)));
    const Frame half = renderFrame(paint(mk(true)));
    // 半透明版本的像素一定比不透明的更接近背景（不会冒出白边/彩色光晕）
    const Rgba o = unpack(at(opaque.px, 160, 160));
    const Rgba h = unpack(at(half.px, 160, 160));
    const Rgba bg = unpack(kBg);
    const int dO = std::abs(o.r - bg.r) + std::abs(o.g - bg.g) + std::abs(o.b - bg.b);
    const int dH = std::abs(h.r - bg.r) + std::abs(h.g - bg.g) + std::abs(h.b - bg.b);
    check(dH < dO, "半透明图合成后更接近背景（alpha 有参与）", "opaque=" + num(dO) + " half=" + num(dH));
    check(h.a == 255, "合成结果不透明（背景不透明时）");
}

} // namespace

int main() {
    std::printf("== I2 各向异性采样验收 ==\n");
    std::printf("sizeof(AnisoFootprint)=%zu\n", sizeof(AnisoFootprint));

    testFootprint();
    testAxisAlignedSameAsLanczos();
    testObliqueQuality();
    testMoireSuppression();
    testMaxAnisoClamp();
    testMipNeutral();
    testTileAndThreads();
    testSimdMatchesScalar();
    testAlphaComposite();

    std::printf(g_fails == 0 ? "\nALL PASS (0 failures)\n" : "\nfails=%d\n", g_fails);
    return g_fails == 0 ? 0 : 1;
}
