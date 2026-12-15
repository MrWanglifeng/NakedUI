// NakedUI 内核：高质量位图重采样（轴对齐、预乘空间、两遍可分离）
//
// 为什么不复用 blitImage 的双线性：4 邻点插值没有低通能力。缩小时它只"抽"4 个点，
// 被跳过的像素直接丢掉 —— 棋盘格缩一半会变成纯色块或摩尔纹；放大时它是"帐篷"核，
// 边缘发软。UI 资源（九宫格底、装饰图、卡片阴影位图）尺寸都很小，质量优先，
// 于是单开一条核加权的路。
//
// 关键设计：
//   · 核按 1/scale 自动加宽。缩小时 Box(0.5) 变成 [0.5/scale] 的面积平均，
//     CatmullRom/Lanczos 变成带抗锯齿的低通 —— 这才是"缩小不摩尔纹"的正确做法。
//   · 权重归一化。边缘越界按 clamp-to-edge 取样（同一像素被多次取到 = 权重自然合并），
//     与 Qt/浏览器 的 edge 模式一致。
//   · 行式实现，不分配 dst 大小的临时缓冲：一个 tile 256×256 的临时缓冲已经 256KB，
//     多线程下很容易把 L2 冲掉；这里只按目标宽/高各建一张 tap 表。
//   · 合成严格走 blitImage 同一套公式（覆盖率 × alpha → blendPremultiplied / blendPremulLinear），
//     所以"高质量档"和"双线性档"在同尺寸时输出逐位一致。
#include "resample.h"

#include "nakedui/core/engine.h"  // effectiveScheduler / engineConfig（I3 行分带并行）

#include <algorithm>
#include <cmath>
#include <vector>

namespace nui {

namespace {

inline int clampInt(int v, int lo, int hi) { return v < lo ? lo : (v > hi ? hi : v); }

// 目标像素 i 对应的源坐标（源矩形局部、像素中心对齐）
inline float srcCenter(int i, int dstLen, int srcLen) {
    return (static_cast<float>(i) + 0.5f) * static_cast<float>(srcLen) / static_cast<float>(dstLen) - 0.5f;
}

float kernelValue(ImageQuality q, float t) {
    const float at = std::fabs(t);
    switch (q) {
    case ImageQuality::Box:
        return at <= 0.5f ? 1.f : 0.f;
    case ImageQuality::CatmullRom:
        // a = -0.5 的 Mitchell-Netravali 三次核：无过冲、边缘干净
        if (at < 1.f) return (1.5f * at - 2.5f) * at * at + 1.f;
        if (at < 2.f) return ((-0.5f * at + 2.5f) * at - 4.f) * at + 2.f;
        return 0.f;
    case ImageQuality::Lanczos3: {
        if (at < 1e-6f) return 1.f;
        if (at >= 3.f) return 0.f;
        constexpr float kPi = 3.14159265358979323846f;
        const float pa = kPi * at;
        return (std::sin(pa) / pa) * (std::sin(pa / 3.f) / (pa / 3.f));
    }
    default:
        return 0.f;
    }
}

float kernelSupport(ImageQuality q) {
    switch (q) {
    case ImageQuality::Box: return 0.5f;
    case ImageQuality::CatmullRom: return 2.f;
    case ImageQuality::Lanczos3: return 3.f;
    default: return 0.f;
    }
}

// 一维 tap 表：第 i 个目标像素取源 [lo[i], lo[i] + count[i]) 这段（可能越界，取样时 clamp）
struct TapList {
    std::vector<int> lo;     // 起点（未 clamp，可为负 / 超尾）
    std::vector<int> count;  // 抽头个数
    std::vector<float> w;    // 扁平权重，按 [off[i], off[i+1]) 取
    std::vector<int> off;

    int tapsAt(int i) const { return count[static_cast<size_t>(i)]; }
    const float* weightsAt(int i) const { return w.data() + off[static_cast<size_t>(i)]; }
};

TapList buildTaps(int srcLen, int dstLen, ImageQuality q) {
    TapList t;
    t.lo.resize(static_cast<size_t>(dstLen));
    t.count.resize(static_cast<size_t>(dstLen));
    t.off.resize(static_cast<size_t>(dstLen) + 1);

    const float scale = static_cast<float>(dstLen) / static_cast<float>(srcLen);
    // 缩小时核要按 1/scale 加宽，否则降采样等于点抽样（丢像素 → 摩尔纹）
    const float widen = scale < 1.f ? 1.f / scale : 1.f;
    const float support = kernelSupport(q) * widen;

    size_t total = 0;
    for (int i = 0; i < dstLen; ++i) {
        const float c = srcCenter(i, dstLen, srcLen);
        int lo = static_cast<int>(std::floor(c - support + 0.5f));
        int hi = static_cast<int>(std::ceil(c + support - 0.5f));
        // 至少一个抽头：极窄缩小时 support 可能 < 0.5
        if (hi < lo) hi = lo;

        float sum = 0.f;
        const size_t base = total;
        for (int k = lo; k <= hi; ++k) {
            // 零权重也照样入表：抽头必须与 [lo, hi] 连续对齐，
            // 跳过零值会让后面的抽头整体错位（缩到边缘时表现为整条边发黑/发白）
            const float wv = kernelValue(q, (static_cast<float>(k) - c) / widen);
            t.w.push_back(wv);
            sum += wv;
            ++total;
        }
        if (sum == 0.f) {  // 理论上不会发生（核在 t=0 处为 1），兜底成最近邻
            t.w.resize(base);
            total = base;
            lo = clampInt(static_cast<int>(std::lround(c)), 0, srcLen - 1);
            t.w.push_back(1.f);
            ++total;
            sum = 1.f;
        }
        // 归一化，否则边缘/放大时整体亮度会漂
        const float inv = sum != 0.f ? 1.f / sum : 0.f;
        for (size_t k = base; k < total; ++k) t.w[k] *= inv;

        t.lo[static_cast<size_t>(i)] = lo;
        t.count[static_cast<size_t>(i)] = static_cast<int>(total - base);
        t.off[static_cast<size_t>(i) + 1] = static_cast<int>(total);
    }
    return t;
}

} // namespace

void resampleImage(Surface& dst, const ImageData& img, const Rect& srcIn, const Rect& dstIn, float alpha,
                   const ClipMask* cm, ImageQuality quality, bool gamma, bool useMip, bool parallel) {
    if (img.empty() || srcIn.isEmpty() || dstIn.isEmpty() || dst.isEmpty()) return;
    if (quality != ImageQuality::Box && quality != ImageQuality::CatmullRom &&
        quality != ImageQuality::Lanczos3) {
        return;
    }
    const Rect area = dstIn.intersected(dst.safeClip());
    if (area.isEmpty()) return;

    Rect src = srcIn.intersected(Rect(0, 0, img.width, img.height));
    if (src.isEmpty()) return;

    const uint32_t a8 = static_cast<uint32_t>(std::min(std::max(alpha, 0.f), 1.f) * 255.f + 0.5f);
    if (a8 == 0) return;

    const int dw = dstIn.w > 0 ? dstIn.w : 1;
    const int dh = dstIn.h > 0 ? dstIn.h : 1;
    // 1:1 直接交给原有精确路径：保证"高质量档"在不需要缩放时逐位等于双线性档
    if (src.w == dw && src.h == dh) {
        blitImage(dst, img, srcIn, dstIn, alpha, cm, true, gamma);
        return;
    }

    // ---- I1：mip 降级 ----
    // 只在"源矩形就是整张图"时走（九宫格切片、图集子图这类 srcIn 是子矩形的情况
    // 如果硬套 mip，边界要么落在半像素上要么要重算映射，收益不抵风险）。
    // 阈值严格 < 0.5：比例正好 1/2 时宽核本身就是精确的面积平均，不必换级
    // （resample_test 里"棋盘格缩一半"那条就是钉这个的）。
    const ImageData* image = &img;
    ImageRef mipRef;  // 持有选中那一级，保证 image 指针有效
    if (useMip && src.x == 0 && src.y == 0 && src.w == img.width && src.h == img.height) {
        const ImageData* lv = &img;
        // 只沿"当前这一级还嫌太大（剩余比例 < 0.5）"的方向降，降完后剩余比例落到 [0.5,1)，
        // 核只需加宽 ≤2 倍。降到比例 ≥0.5 就停 —— 再降就成了放大，等于丢细节。
        const auto scaleOf = [dw, dh](const ImageData* d) {
            return std::min(static_cast<float>(dw) / static_cast<float>(d->width),
                            static_cast<float>(dh) / static_cast<float>(d->height));
        };
        while (scaleOf(lv) < 0.5f && (lv->width > 2 || lv->height > 2)) {
            ImageRef nx = mipNext(*lv);
            if (!nx) break;
            mipRef = nx;
            lv = nx.get();
        }
        if (mipRef) {
            image = lv;
            src = Rect(0, 0, image->width, image->height);
        }
    }

    const TapList tx = buildTaps(src.w, dw, quality);
    const TapList ty = buildTaps(src.h, dh, quality);

    const uint32_t* base = image->pixels.data();
    const size_t stride = static_cast<size_t>(image->width);
    const int sxMax = src.w - 1;
    const int syMax = src.h - 1;

    // 逐行独立：分带并行时各 band 只碰自己的目标行，结果与单线程逐位相同
    const auto doRows = [&](int yBegin, int yEnd) {
        for (int y = yBegin; y < yEnd; ++y) {
            const int tyi = y - dstIn.y;
            const int ny = ty.tapsAt(tyi);
            const int ys0 = ty.lo[static_cast<size_t>(tyi)];  // 抽头从 ys0 开始，逐个 +1
            const float* yw = ty.weightsAt(tyi);
            uint32_t* drow = dst.row(y);

            for (int x = area.left(); x < area.right(); ++x) {
                const int txi = x - dstIn.x;
                const int nx = tx.tapsAt(txi);
                const int xs0 = tx.lo[static_cast<size_t>(txi)];
                const float* xw = tx.weightsAt(txi);

                float accA = 0.f, accR = 0.f, accG = 0.f, accB = 0.f;
                for (int j = 0; j < ny; ++j) {
                    const int sy = src.y + clampInt(ys0 + j, 0, syMax);
                    const uint32_t* srow = base + static_cast<size_t>(sy) * stride;
                    const float wy = yw[j];
                    for (int i = 0; i < nx; ++i) {
                        const int sx = src.x + clampInt(xs0 + i, 0, sxMax);
                        const uint32_t p = srow[sx];
                        const float wgt = xw[i] * wy;
                        accA += static_cast<float>((p >> 24) & 0xFFu) * wgt;
                        accR += static_cast<float>((p >> 16) & 0xFFu) * wgt;
                        accG += static_cast<float>((p >> 8) & 0xFFu) * wgt;
                        accB += static_cast<float>(p & 0xFFu) * wgt;
                    }
                }

                // 负瓣（CatmullRom/Lanczos）会算出 <0 或 >255 的值：先 clamp，再把 RGB 压到 A 以内，
                // 否则预乘空间里 R>A 会在合成时冒出白色/彩色光晕。
                const int a = clampInt(static_cast<int>(std::lround(accA)), 0, 255);
                if (a == 0) continue;
                int r = clampInt(static_cast<int>(std::lround(accR)), 0, a);
                int g = clampInt(static_cast<int>(std::lround(accG)), 0, a);
                int b = clampInt(static_cast<int>(std::lround(accB)), 0, a);

                const uint32_t c = (static_cast<uint32_t>(a) << 24) | (static_cast<uint32_t>(r) << 16) |
                                   (static_cast<uint32_t>(g) << 8) | static_cast<uint32_t>(b);
                uint32_t cov = cm ? cm->at(x, y) : 255u;
                if (a8 != 255u) cov = cov * a8 / 255u;
                if (cov == 0) continue;
                drow[x] = gamma ? blendPremulLinear(drow[x], c, cov) : blendPremultiplied(drow[x], c, cov);
            }
        }
    };

    // ---- I3：按目标行分带并行 ----
    // 一条 band 至少 8 行才值得开线程：调度本身（含线程池唤醒）比几行滤波贵。
    const int totalRows = area.h;
    if (parallel && totalRows >= 32) {
        TaskScheduler* sched = effectiveScheduler();
        if (sched && engineConfig().multithreaded) {
            const int workers = sched->workerCount();
            int bands = std::min(workers, totalRows / 8);
            if (bands >= 2) {
                const int yTop = area.top();
                sched->parallelFor(bands, [&doRows, bands, totalRows, yTop](int i) {
                    const int b = yTop + totalRows * i / bands;
                    const int e = yTop + totalRows * (i + 1) / bands;
                    doRows(b, e);
                });
                return;
            }
        }
    }
    doRows(area.top(), area.bottom());
}

} // namespace nui
