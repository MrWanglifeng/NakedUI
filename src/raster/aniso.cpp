// NakedUI 内核：各向异性重采样（I2）
//
// 见 aniso.h 的设计说明。这里只记实现上的几件事：
//   1. **足迹用闭式 2×2 SVD**：JᵀJ 是对称 2×2，特征值有解析解，不必迭代。
//      σ0 ≥ σ1 ≥ 0；主轴取 λ0 对应的特征向量。q == 0（无斜切）时要能退化到坐标轴，
//      否则 (1,0)/(0,1) 的判断会在对角线附近抖出方向翻转。
//   2. **主轴样本等权、次轴 1D 核**：主轴那 N 个样本代表"把一个长条切成 N 段再各自求均值"，
//      每段的权重相同；段内的形状交给核。N 足够大时它收敛到矩形积分。
//   3. **放大方向不给宽核**：σ < 1 时核宽度按 max(σ,1) 算，且用帐篷核而不是 Lanczos3。
//      否则次轴在放大时会拿负瓣去锐化根本没有被欠采样的细节 —— 实测 1.25× 放大的条纹
//      RMSE 会比双线性还差 42%。
//   4. **采样器必须是双线性的**：主轴样本间距 σ0/N 通常 < 1，四舍五入取最近像素
//      等于给采样相位加随机抖动，等比缩小 5 倍时 6 个样本平均不掉 1px 条纹。
//   5. **格点表与像素循环分离**（aniso_kernel.h）：偏移量和权重只跟变换有关，
//      整幅图元算一次，逐像素只走一条干净的一维循环，SIMD 版本只替换这段循环体。
#include "aniso.h"

#include "aniso_kernel.h"
#include "nakedui/core/engine.h"
#include "raster/simd.h"
#include "resample_kernel.h"

#include <algorithm>
#include <cmath>
#include <vector>

namespace nui {

namespace {

inline int clampInt(int v, int lo, int hi) { return v < lo ? lo : (v > hi ? hi : v); }

// 格点表的 thread_local 复用缓冲：一帧里通常有几十上百个斜切图元，
// 每个都新分配三份 vector 会把分配器推进热点路径。
struct LatticeBuf {
    std::vector<float> offU;
    std::vector<float> offV;
    std::vector<float> w;
    std::vector<float> latW;   // 次轴核的原始权重（只在 total 循环里读，不能被 w 覆盖）
};
LatticeBuf& latticeBuf() {
    static thread_local LatticeBuf b;
    return b;
}

} // namespace

AnisoFootprint decomposeFootprint(float j00, float j01, float j10, float j11) {
    // **分解 JJᵀ，不是 JᵀJ**（这一步写错整条算法就转 90°）：
    //   J = U Σ Vᵀ，JᵀJ 的特征向量是 **V**（设备空间里的方向），
    //   JJᵀ 的特征向量才是 **U**（源空间里的方向）——而采样要找的是"源空间里沿哪个方向走"。
    // 两者在被测矩阵是纯对角时恰好相同，所以只测纯缩放发现不了这个错。
    // JJᵀ = [[p, q], [q, r]]
    const float p = j00 * j00 + j01 * j01;
    const float q = j00 * j10 + j01 * j11;
    const float r = j10 * j10 + j11 * j11;

    const float half = 0.5f * (p + r);
    const float disc = std::sqrt(std::max(0.f, half * half - (p * r - q * q)));
    const float l0 = std::max(0.f, half + disc);
    const float l1 = std::max(0.f, half - disc);

    AnisoFootprint f;
    f.sigma0 = std::sqrt(l0);
    f.sigma1 = std::sqrt(l1);

    // 主轴 = λ0 的特征向量。q == 0 时矩阵已对角，取长度更大的那个轴，
    // 并且**按固定顺序**（先 x 后 y）打破平局，避免方形图元上方向来回翻。
    float ax, ay;
    if (std::fabs(q) <= 1e-12f) {
        if (p >= r) {
            ax = 1.f; ay = 0.f;
        } else {
            ax = 0.f; ay = 1.f;
        }
    } else {
        ax = q;
        ay = l0 - p;
        const float n = std::sqrt(ax * ax + ay * ay);
        if (n <= 1e-12f) {  // 理论上不会：q != 0 时 (q, l0-p) 必非零
            ax = 1.f; ay = 0.f;
        } else {
            ax /= n; ay /= n;
        }
    }
    f.axis0x = ax;
    f.axis0y = ay;
    // 次轴与主轴正交（2D 里只有两个方向），固定取逆时针 90°
    f.axis1x = -ay;
    f.axis1y = ax;
    return f;
}

namespace {

// 标量参考实现。所有 SIMD 档都必须与它逐位一致。
void rowScalarImpl(uint32_t* dst, int y, int x0, int x1, const aniso_detail::RowArgs& a) {
    const float dyf = static_cast<float>(y) + 0.5f;
    const float cull = a.sig0 + 1.f;
    const float uLo = a.uMin - cull, uHi = a.uMax + cull;
    const float vLo = a.vMin - cull, vHi = a.vMax + cull;
    const float* offU = a.offU;
    const float* offV = a.offV;
    const float* wtab = a.w;
    const int total = a.total;

    for (int x = x0; x < x1; ++x) {
        const float dxf = static_cast<float>(x) + 0.5f;
        const float lx = a.invA * dxf + a.invC * dyf + a.invE;
        const float ly = a.invB * dxf + a.invD * dyf + a.invF;
        const float cu = (lx - a.localX) * a.kx + a.srcXf - 0.5f;
        const float cv = (ly - a.localY) * a.ky + a.srcYf - 0.5f;
        if (cu < uLo || cv < vLo || cu > uHi || cv > vHi) continue;

        float accA = 0.f, accR = 0.f, accG = 0.f, accB = 0.f, wsum = 0.f;
        for (int i = 0; i < total; ++i) {
            const float su = cu + offU[i];
            const float sv = cv + offV[i];
            const float fu = std::floor(su);
            const float fv = std::floor(sv);
            const float tx = su - fu, ty = sv - fv;
            const int iu0 = clampInt(static_cast<int>(fu), a.uMinI, a.uMaxI);
            const int iv0 = clampInt(static_cast<int>(fv), a.vMinI, a.vMaxI);
            const int iu1 = clampInt(static_cast<int>(fu) + 1, a.uMinI, a.uMaxI);
            const int iv1 = clampInt(static_cast<int>(fv) + 1, a.vMinI, a.vMaxI);
            const uint32_t* r0 = a.base + static_cast<size_t>(iv0) * a.stride;
            const uint32_t* r1 = a.base + static_cast<size_t>(iv1) * a.stride;
            const uint32_t p00 = r0[iu0], p01 = r0[iu1], p10 = r1[iu0], p11 = r1[iu1];
            const float wi = wtab[i];
            const float w00 = (1.f - tx) * (1.f - ty) * wi;
            const float w01 = tx * (1.f - ty) * wi;
            const float w10 = (1.f - tx) * ty * wi;
            const float w11 = tx * ty * wi;
            accA += static_cast<float>((p00 >> 24) & 0xFFu) * w00 + static_cast<float>((p01 >> 24) & 0xFFu) * w01 +
                    static_cast<float>((p10 >> 24) & 0xFFu) * w10 + static_cast<float>((p11 >> 24) & 0xFFu) * w11;
            accR += static_cast<float>((p00 >> 16) & 0xFFu) * w00 + static_cast<float>((p01 >> 16) & 0xFFu) * w01 +
                    static_cast<float>((p10 >> 16) & 0xFFu) * w10 + static_cast<float>((p11 >> 16) & 0xFFu) * w11;
            accG += static_cast<float>((p00 >> 8) & 0xFFu) * w00 + static_cast<float>((p01 >> 8) & 0xFFu) * w01 +
                    static_cast<float>((p10 >> 8) & 0xFFu) * w10 + static_cast<float>((p11 >> 8) & 0xFFu) * w11;
            accB += static_cast<float>(p00 & 0xFFu) * w00 + static_cast<float>(p01 & 0xFFu) * w01 +
                    static_cast<float>(p10 & 0xFFu) * w10 + static_cast<float>(p11 & 0xFFu) * w11;
            wsum += wi;
        }

        if (wsum <= 0.f) continue;
        const float invW = 1.f / wsum;
        // 快速取整：**不要用 std::lround**（float→long 会走到 libm，每像素 4 次，
        // 是这条循环最贵的一件事）。通道值最终都要 clamp 到 [0,A]，
        // 所以 (int)(v+0.5f) 与 lround 在有效范围内等价（只有 -0.5 附近的负数会差 1，
        // 而它们都被夹成 0）。
        const int aa = clampInt(static_cast<int>(accA * invW + 0.5f), 0, 255);
        if (aa == 0) continue;
        // 负瓣（Lanczos3）会算出 <0 或 >255：先 clamp，再把 RGB 压到 A 以内，
        // 否则预乘空间里 R>A 会在合成时冒出白色/彩色光晕（与 resampleImage 同口径）
        const int rr = clampInt(static_cast<int>(accR * invW + 0.5f), 0, aa);
        const int gg = clampInt(static_cast<int>(accG * invW + 0.5f), 0, aa);
        const int bb = clampInt(static_cast<int>(accB * invW + 0.5f), 0, aa);
        const uint32_t c = (static_cast<uint32_t>(aa) << 24) | (static_cast<uint32_t>(rr) << 16) |
                           (static_cast<uint32_t>(gg) << 8) | static_cast<uint32_t>(bb);
        uint32_t cov = a.cmRow ? a.cmRow[x] : 255u;
        if (a.a8 != 255u) cov = cov * a.a8 / 255u;
        if (cov == 0) continue;
        dst[x] = a.gamma ? blendPremulLinear(dst[x], c, cov) : blendPremultiplied(dst[x], c, cov);
    }
}

} // namespace

namespace aniso_detail {

void rowScalar(uint32_t* dst, int y, int x0, int x1, const RowArgs& a) { rowScalarImpl(dst, y, x0, x1, a); }

} // namespace aniso_detail

void resampleImageQuadAniso(Surface& dst, const ImageData& img, const Rect& srcIn, const Rect& localDst,
                            const Mat2x3& xform, float alpha, const ClipMask* cm, bool gamma, int maxAniso,
                            bool useMip) {
    if (img.empty() || srcIn.isEmpty() || localDst.isEmpty() || dst.isEmpty()) return;
    Mat2x3 inv;
    if (!xform.invert(inv)) return;

    const RectF mapped = xform.mapRectF(localDst);
    if (mapped.isEmpty()) return;
    Rect area(static_cast<int>(std::floor(mapped.x)), static_cast<int>(std::floor(mapped.y)),
              static_cast<int>(std::ceil(mapped.right())) - static_cast<int>(std::floor(mapped.x)),
              static_cast<int>(std::ceil(mapped.bottom())) - static_cast<int>(std::floor(mapped.y)));
    area = area.intersected(dst.safeClip());
    if (area.isEmpty()) return;

    Rect src = srcIn.intersected(Rect(0, 0, img.width, img.height));
    if (src.isEmpty()) return;

    const uint32_t a8 = static_cast<uint32_t>(std::min(std::max(alpha, 0.f), 1.f) * 255.f + 0.5f);
    if (a8 == 0) return;

    const float lw = static_cast<float>(localDst.w) > 0.f ? static_cast<float>(localDst.w) : 1.f;
    const float lh = static_cast<float>(localDst.h) > 0.f ? static_cast<float>(localDst.h) : 1.f;
    const float kx = static_cast<float>(src.w) / lw;   // 本地 x → 源像素
    const float ky = static_cast<float>(src.h) / lh;   // 本地 y → 源像素

    // 设备 → 源的雅可比：u = inv.a·x + inv.c·y + e，再乘 kx；v 同理乘 ky。
    // 四个分量与像素位置无关（仿射），所以整幅图元只算一次 SVD。
    const float j00 = inv.a * kx, j01 = inv.c * kx;
    const float j10 = inv.b * ky, j11 = inv.d * ky;

    const AnisoFootprint fp = decomposeFootprint(j00, j01, j10, j11);
    float s0 = fp.sigma0;
    float s1 = fp.sigma1;

    const ImageData* image = &img;
    ImageRef mipRef;
    int srcX = src.x, srcY = src.y, srcW = src.w, srcH = src.h;

    // ---- mip 降级 ----
    // 按**次轴**（较短的奇异值）决定降几级：次轴决定"各向同性的低通量下限"，
    // 主轴剩下的那部分长度才是 N 个样本要处理的椭圆比。
    // 注意这里的量是 σ（源像素/设备像素），不是 resampleImage 里的 scale（设备/源），
    // 两者互为倒数 —— "缩小 2 倍以上才降级"在这里是 σ > 2，写成 σ < 0.5 会把逻辑整个反过来
    // （永远不降级，且放大时反而去降）。
    // 只在源矩形就是整张图时走，理由同 resampleImage（切片套 mip 边界会落在半像素上）。
    if (useMip && s1 > 0.f && src.x == 0 && src.y == 0 && src.w == img.width && src.h == img.height) {
        const ImageData* lv = &img;
        float scale1 = s1;
        float ratio = 1.f;
        while (scale1 > 2.f && (lv->width > 2 || lv->height > 2)) {
            ImageRef nx = mipNext(*lv);
            if (!nx) break;
            mipRef = nx;
            lv = nx.get();
            // 每一级把源空间的尺度减半 ⇒ σ 也减半
            scale1 *= 0.5f;
            ratio *= 0.5f;
        }
        if (mipRef) {
            image = lv;
            srcX = 0;
            srcY = 0;
            srcW = image->width;
            srcH = image->height;
            s0 *= ratio;
            s1 *= ratio;
        }
    }

    const float sig0 = s0;
    const float sig1 = s1;

    // ---- 主轴样本数 ----
    // N 必须同时满足**两件**独立的事，只取其中一个都会留下可见缺陷：
    //   a) 椭圆比 σ0/σ1 —— 把长条切成 N 段、每段长 ≈ σ1（各向异性的本意）；
    //   b) σ0 本身 —— 即使 σ0 == σ1（等比），主轴方向也必须有"σ0 宽"的低通。
    // 只按 (a) 算时等比缩放的 N 恒为 1，主轴方向退化成**点抽样**：次轴有 31 抽头的
    // Lanczos3，主轴一个点，于是等比缩小 5 倍后摩尔纹比双线性还重（实测 sd 91.6）。
    // 上限 maxAniso 是性能闸门；下限 1 保证放大（σ<1）时只取中心一点。
    int aniso = 1;
    if (sig1 > 1e-6f) {
        const float byRatio = std::ceil(sig0 / sig1 - 1e-4f);
        const float bySpan = std::ceil(sig0 - 1e-4f);
        aniso = static_cast<int>(std::max(byRatio, bySpan));
    }
    aniso = std::max(1, std::min(aniso, std::max(1, maxAniso)));

    // 主轴相邻样本间距（源像素）。各向异性比被 maxAniso 截断时，间距会大于 σ1，
    // 这是有意的：宁可欠采样一点，也不要让一个斜切图元的成本失控。
    const float lodStep = aniso > 1 ? sig0 / static_cast<float>(aniso) : 0.f;

    // ---- 次轴 1D 核 ----
    // **缩小与放大用两种核**，这是质量的关键：
    //   σ > 1（该方向被压缩）→ Lanczos3，支撑 3：这里确实发生了欠采样，必须低通；
    //   σ <= 1（该方向被拉伸）→ 帐篷核，支撑 1：没有被欠采样，任何比"双线性"更宽的核
    //     都只是在抹掉明明可以看清的细节。
    // 阈值必须是"严格大于 1"：σ1 == 1 的含义是"这个方向没缩放"，用 Lanczos3 的负瓣
    // 去锐化它属于无中生有（实测把 1.25× 放大条纹的 RMSE 从 104 推到 148）。
    // 各向异性被 maxAniso 截断时，次轴的等效宽度不能小于 lodStep，
    // 否则主轴相邻样本之间会漏采（出现条纹状空洞）。
    const float lateralRaw = std::max(sig1, lodStep);
    const bool lateralShrink = lateralRaw > 1.001f;
    const float lateralWidth = std::max(1.f, lateralRaw);
    const float support = (lateralShrink ? 3.f : 1.f) * lateralWidth;

    const int latR = std::max(1, static_cast<int>(std::ceil(support - 0.5f)));
    const int latCount = 2 * latR + 1;

    const int total = aniso * latCount;

    LatticeBuf& buf = latticeBuf();
    buf.offU.resize(static_cast<size_t>(total));
    buf.offV.resize(static_cast<size_t>(total));
    buf.w.resize(static_cast<size_t>(total));

    // 次轴核权重（归一化到 1）
    buf.latW.resize(static_cast<size_t>(latCount));
    {
        float sum = 0.f;
        for (int k = 0; k < latCount; ++k) {
            const float d = static_cast<float>(k - latR);  // 以源像素为单位
            const float t = d / lateralWidth;
            const float wv = lateralShrink ? resample::kernelValue(ImageQuality::Anisotropic, t)
                                           : std::max(0.f, 1.f - std::fabs(t));  // 帐篷
            buf.latW[static_cast<size_t>(k)] = wv;
            sum += wv;
        }
        const float invSum = sum != 0.f ? 1.f / sum : 0.f;
        for (int i = 0; i < aniso; ++i) {
            const float t = (static_cast<float>(i) + 0.5f - static_cast<float>(aniso) * 0.5f) * lodStep;
            const float du = fp.axis0x * t;
            const float dv = fp.axis0y * t;
            for (int k = 0; k < latCount; ++k) {
                const float d = static_cast<float>(k - latR);
                const size_t idx = static_cast<size_t>(i) * static_cast<size_t>(latCount) + static_cast<size_t>(k);
                buf.offU[idx] = du + fp.axis1x * d;
                buf.offV[idx] = dv + fp.axis1y * d;
                buf.w[idx] = buf.latW[static_cast<size_t>(k)] * invSum;
            }
        }
    }

    aniso_detail::RowArgs args;
    args.base = image->pixels.data();
    args.stride = image->width;
    args.invA = inv.a; args.invC = inv.c; args.invE = inv.e;
    args.invB = inv.b; args.invD = inv.d; args.invF = inv.f;
    args.kx = kx; args.ky = ky;
    args.localX = static_cast<float>(localDst.x);
    args.localY = static_cast<float>(localDst.y);
    args.srcXf = static_cast<float>(srcX);
    args.srcYf = static_cast<float>(srcY);
    args.offU = buf.offU.data();
    args.offV = buf.offV.data();
    args.w = buf.w.data();
    args.total = total;
    args.uMinI = srcX;
    args.uMaxI = srcX + (srcW > 0 ? srcW - 1 : 0);
    args.vMinI = srcY;
    args.vMaxI = srcY + (srcH > 0 ? srcH - 1 : 0);
    args.a8 = a8;
    args.gamma = gamma;
    args.sig0 = sig0;
    args.uMin = static_cast<float>(srcX);
    args.uMax = static_cast<float>(srcX + srcW) - 1.f;
    args.vMin = static_cast<float>(srcY);
    args.vMax = static_cast<float>(srcY + srcH) - 1.f;

    // 裁剪覆盖率：多层时先按行乘好（count>1 是"嵌套裁剪"的少数情况，
    // 但每像素重算 count 次乘除会白白吃掉斜切图元的预算）
    const int cmLayers = cm ? cm->count : 0;
    std::vector<uint8_t> covBuf;
    if (cmLayers > 1) covBuf.resize(static_cast<size_t>(area.right()));

#if defined(__x86_64__) || defined(__i386__) || defined(_M_X64) || defined(_M_IX86)
    const bool useSimd = simd::activeLevel() != simd::Level::Scalar;
#endif

    for (int y = area.top(); y < area.bottom(); ++y) {
        if (cmLayers == 1) {
            args.cmRow = cm->rowBase(y, 0);   // 每行只算一次基址，索引直接就是 x
        } else if (cmLayers > 1) {
            const uint8_t* r0 = cm->rowBase(y, 0);
            for (int x = area.left(); x < area.right(); ++x) {
                uint32_t v = r0[x];
                for (int l = 1; l < cmLayers; ++l) v = (v * cm->rowBase(y, l)[x]) / 255u;
                covBuf[static_cast<size_t>(x)] = static_cast<uint8_t>(v);
            }
            args.cmRow = covBuf.data();
        } else {
            args.cmRow = nullptr;
        }
        uint32_t* drow = dst.row(y);
#if defined(__x86_64__) || defined(__i386__) || defined(_M_X64) || defined(_M_IX86)
        if (useSimd) {
            aniso_detail::rowSse2(drow, y, area.left(), area.right(), args);
            continue;
        }
#endif
        aniso_detail::rowScalar(drow, y, area.left(), area.right(), args);
    }
}

} // namespace nui