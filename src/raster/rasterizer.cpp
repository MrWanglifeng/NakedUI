#include "rasterizer.h"
#include "coverage_profile.h"

#include "nakedui/core/engine.h"
#include "nakedui/core/sort_algos.h"
#include "render_control.h"
#include "graphics/shapes.h"
#include "simd.h"
#include "text_tuning.h"

#include <algorithm>
#include <cmath>
#include <cstring>

namespace nui {

namespace {

// 形状/遮罩的垂直子采样数：从 EngineConfig 读（默认 4 = 历史行为，逐位相同）。
// 为什么是运行期而不是常量：同一份代码要同时服务 UI（4 档够、要快）和 PDF（16 档更细腻），
// 编译期常量做不到；而每次 fill 只读一个 int，相对光栅化本体可以忽略。
int shapeSubSamples() {
    const int n = engineConfig().aaSamples;
    if (n <= 1) return 1;
    if (n > 64) return 64;
    return n;
}
// 字形蒙版的垂直子采样数。只在 glyph_atlas 建蒙版时用到，之后再走缓存，
// 所以可以开得很足；16 级已经足够让 1px 粗的横笔画拿到准确的覆盖率。
constexpr int kGlyphSubSamples = 16;

// ---------------------------------------------------------------- gamma 表

struct GammaTables {
    float toLinear[256];
    uint8_t toSrgb8[4096];

    GammaTables() {
        for (int i = 0; i < 256; ++i) {
            const double c = i / 255.0;
            const double l = (c <= 0.04045) ? (c / 12.92) : std::pow((c + 0.055) / 1.055, 2.4);
            toLinear[i] = static_cast<float>(l);
        }
        for (int i = 0; i < 4096; ++i) {
            const double l = i / 4095.0;
            const double s = (l <= 0.0031308) ? (l * 12.92) : (1.055 * std::pow(l, 1.0 / 2.4) - 0.055);
            int v = static_cast<int>(s * 255.0 + 0.5);
            if (v < 0) v = 0;
            if (v > 255) v = 255;
            toSrgb8[i] = static_cast<uint8_t>(v);
        }
    }

    uint8_t encode(float linear) const {
        int idx = static_cast<int>(linear * 4095.f + 0.5f);
        if (idx < 0) idx = 0;
        if (idx > 4095) idx = 4095;
        return toSrgb8[idx];
    }
};

const GammaTables& gammaTables() {
    static const GammaTables t;
    return t;
}

// ---------------------------------------------------------------- 混合

// 预乘 source-over：out = src*cov + dst*(1 - src.a*cov)
// alpha 恒为 255 的源（最常见：不透明色 + 覆盖率）走同一条式子，结果是 dst/src 按 cov 线性插值，
// 和旧实现逐 bit 相同；只有"半透明填充"这一种情况被修正。
inline uint32_t blendSrgb(uint32_t dst, uint32_t src, uint32_t cov) {
    return blendPremultiplied(dst, src, cov);
}

// 目标是不透明窗口表面：输出 alpha = 源有效 alpha
inline uint32_t blendLinear(uint32_t dst, const RasterBrush& b, uint32_t cov) {
    if (cov == 0) return dst;
    const float cf = static_cast<float>(cov) * (1.f / 255.f);
    const float aEff = b.alpha * cf;  // 源在目标上的实际覆盖率
    if (aEff >= 0.999f) return b.srgb;
    if (aEff <= 0.f) return dst;

    const GammaTables& t = gammaTables();
    const float k = 1.f - aEff;
    const float d0 = t.toLinear[dst & 0xFF];
    const float d1 = t.toLinear[(dst >> 8) & 0xFF];
    const float d2 = t.toLinear[(dst >> 16) & 0xFF];
    // b.l* 已经是"线性 × 源 alpha"，再乘 cf 即线性预乘 × 有效覆盖率
    const uint32_t o0 = t.encode(b.l0 * cf + d0 * k);
    const uint32_t o1 = t.encode(b.l1 * cf + d1 * k);
    const uint32_t o2 = t.encode(b.l2 * cf + d2 * k);
    // over 的 alpha 是 aEff + dstA*(1-aEff)，不是 aEff。
    // 少了目标 alpha 这一项，画到不透明画布上会留下半透明像素（RGB 对、alpha 错），
    // 之后任何一次"读回来再合成"（图层 blit、抓屏）都会和直绘对不上。
    const float da = static_cast<float>((dst >> 24) & 0xFFu) * (1.f / 255.f);
    const uint32_t outA = std::min(255u, static_cast<uint32_t>((aEff + da * k) * 255.f + 0.5f));
    return (outA << 24) | (o2 << 16) | (o1 << 8) | o0;
}

inline uint32_t blendPixel(uint32_t dst, const RasterBrush& b, uint32_t cov) {
    return b.gamma ? blendLinear(dst, b, cov) : blendSrgb(dst, b.srgb, cov);
}

// 逐像素色的混合入口（渐变用）：把直通色临时定值成画刷再走同一段数学，
// 保证"渐变填充"与"纯色填充"在 gamma / 半透明两种设置下用完全相同的公式。
inline uint32_t blendColor(uint32_t dst, const Color& c, uint32_t cov, PixelFormat fmt, bool gamma) {
    if (cov == 0 || c.a == 0) return dst;
    const RasterBrush b = makeBrush(c, fmt, gamma);
    return b.gamma ? blendLinear(dst, b, cov) : blendSrgb(dst, b.srgb, cov);
}

// ---------------------------------------------------------------- 扫描线

struct Edge {
    float x0, y0, x1, y1;
};

struct ScanSpan { float start, end; };

template<class T>
void appendScratch(std::vector<T>& values, size_t& count, const T& value) {
    if (count == values.size()) values.push_back(value);
    else values[count] = value;
    ++count;
}

void addSpan(std::vector<float>& cov, int base, int width, float xa, float xb, float weight) {
    if (xb <= xa) return;
    float fa = xa - static_cast<float>(base);
    float fb = xb - static_cast<float>(base);
    if (fb <= 0.f || fa >= static_cast<float>(width)) return;
    if (fa < 0.f) fa = 0.f;
    if (fb > static_cast<float>(width)) fb = static_cast<float>(width);
    int i0 = static_cast<int>(std::floor(fa));
    int i1 = static_cast<int>(std::floor(fb));
    if (i0 < 0 || i0 >= width) return;
    if (i0 == i1) {
        cov[static_cast<size_t>(i0)] += (fb - fa) * weight;
        return;
    }
    cov[static_cast<size_t>(i0)] += (static_cast<float>(i0 + 1) - fa) * weight;
    for (int i = i0 + 1; i < i1 && i < width; ++i) cov[static_cast<size_t>(i)] += weight;
    if (i1 >= 0 && i1 < width) cov[static_cast<size_t>(i1)] += (fb - static_cast<float>(i1)) * weight;
}

// sink(y, base, 覆盖率数组, 宽度, 内部整段起点, 内部整段终点)
// subSamples 是垂直方向的子采样数：图形填充用 shapeSubSamples()（EngineConfig::aaSamples，默认 4），
// 字形蒙版用 kGlyphSubSamples（16）—— 文字只有 1~2px 粗的横笔画，4 级量化
// 会让覆盖率只能落在 0/0.25/0.5/0.75/1 上，笔画看起来就是发灰发虚。
// 字形蒙版进图集后只生成一次，多花的这点光栅时间完全值。
template <typename Sink>
void scanContours(const Contours& cs, const Rect& area, std::vector<float>& cov, bool allowInterior,
                  int subSamples, FillRule rule, Sink&& sink) {
    const int W = area.w;
    if (W <= 0 || area.h <= 0) return;

    static thread_local std::vector<Edge> edges;
    static thread_local std::vector<int> order;
    static thread_local std::vector<int> active;
    static thread_local std::vector<float> xs;
    static thread_local std::vector<int> dirs;
    static thread_local std::vector<ScanSpan> spans;
    // 大交点集的排序用：下标数组 + 一次性置换的两个临时缓冲（不换的话 xs/dirs 得来回搬）
    static thread_local std::vector<int> xi;
    static thread_local std::vector<float> xsTmp;
    static thread_local std::vector<int> dirsTmp;

    size_t edgeCount = 0;
    for (size_t index = 0; index < cs.size(); ++index) {
        const auto& c = cs[index];
        if (c.size() < 3) continue;
        for (size_t i = 0; i < c.size(); ++i) {
            if (!(i & 255u) && renderStopRequested()) return;
            const PointF& a = c[i];
            const PointF& b = c[(i + 1) % c.size()];
            if (a.y == b.y) continue;
            appendScratch(edges, edgeCount, Edge{a.x, a.y, b.x, b.y});
        }
    }
    if (!edgeCount) return;
    const bool evenOdd = (rule == FillRule::EvenOdd);

    const int n = static_cast<int>(edgeCount);
    if (order.size() < edgeCount) order.resize(edgeCount);
    for (int i = 0; i < n; ++i) order[static_cast<size_t>(i)] = i;
    std::sort(order.data(), order.data() + edgeCount, [&](int a, int b) {
        const float ya = std::min(edges[static_cast<size_t>(a)].y0, edges[static_cast<size_t>(a)].y1);
        const float yb = std::min(edges[static_cast<size_t>(b)].y0, edges[static_cast<size_t>(b)].y1);
        return ya < yb;
    });

    // 每条边在一次采样中至多贡献一个交点。保留线程本地的工作区，
    // 只更新有效长度，避免在热循环中反复注册、失效 STL 调试迭代器。
    if (active.size() < edgeCount) active.resize(edgeCount);
    size_t activeCount = 0;
    int cursor = 0;

    for (int y = area.top(); y < area.bottom(); ++y) {
        if (renderStopRequested()) return;
        const float bandLo = static_cast<float>(y);
        const float bandHi = static_cast<float>(y + 1);

        while (cursor < n) {
            const Edge& e = edges[static_cast<size_t>(order[static_cast<size_t>(cursor)])];
            if (std::min(e.y0, e.y1) >= bandHi) break;
            active[activeCount++] = order[static_cast<size_t>(cursor)];
            ++cursor;
        }
        size_t keep = 0;
        for (size_t i = 0; i < activeCount; ++i) {
            const Edge& e = edges[static_cast<size_t>(active[i])];
            if (std::max(e.y0, e.y1) > bandLo) active[keep++] = active[i];
        }
        activeCount = keep;
        if (!activeCount) continue;
        if (xs.size() < activeCount) xs.resize(activeCount);
        if (dirs.size() < activeCount) dirs.resize(activeCount);

        size_t spanCount = 0;
        float rowMin = 1e30f;
        float rowMax = -1e30f;
        float maxStart = -1e30f;
        float minEnd = 1e30f;
        bool uniform = true;

        for (int k = 0; k < subSamples; ++k) {
            const float sy = static_cast<float>(y) + (static_cast<float>(k) + 0.5f) / static_cast<float>(subSamples);
            int m = 0;
            for (size_t i = 0; i < activeCount; ++i) {
                const Edge& e = edges[static_cast<size_t>(active[i])];
                if ((e.y0 <= sy && sy < e.y1) || (e.y1 <= sy && sy < e.y0)) {
                    // 竖边（x0==x1）在 UI 轮廓里占绝大多数：矩形/圆角矩形的四条直边、
                    // 表格线、分隔线都是。此时 t*(x1-x0) 必然等于 +0，直接取 x0 ——
                    // 与通用式逐位相同（除法结果乘 0 得 0，x0+0 还是 x0），但省掉一次除法。
                    // 分块光栅下每行只有 1KB 级 memset 能掩盖延迟，这笔除法是实打实露在外面的。
                    const float x = (e.x0 == e.x1)
                                        ? e.x0
                                        : e.x0 + ((sy - e.y0) / (e.y1 - e.y0)) * (e.x1 - e.x0);
                    xs[m] = x;
                    dirs[m] = e.y1 > e.y0 ? 1 : -1;
                    ++m;
                }
            }
            if (m < 2) {
                uniform = false;
                continue;
            }
            // 横切点必须按 x 升序。边表是按 ymin 入表的，x 序基本是随机的，手写插入排序
            // 在这种输入上退化 O(m²)：238 段虚线一条扫描行约 478 个交点 -> 实测 178 µs/行
            // （同一批轮廓拆成 8 次 fill 只要 48 µs，差 3.6×）。
            // 小规模（≤24）插入排序常数最小、照旧走；大规模换成稳定归并。
            // "稳定"是硬要求：相等 x 的边必须保持入表次序，否则非零环绕的 span 配对立变 -> 像素差。
            if (m > 24) {
                xi.resize(static_cast<size_t>(m));
                for (int i = 0; i < m; ++i) xi[static_cast<size_t>(i)] = i;
                sortMergeStable(xi, [&](int a, int b) {
                    return xs[static_cast<size_t>(a)] < xs[static_cast<size_t>(b)];
                });
                if (xsTmp.size() < activeCount) xsTmp.resize(activeCount);
                if (dirsTmp.size() < activeCount) dirsTmp.resize(activeCount);
                for (int i = 0; i < m; ++i) {
                    const size_t src = static_cast<size_t>(xi[static_cast<size_t>(i)]);
                    xsTmp[static_cast<size_t>(i)] = xs[src];
                    dirsTmp[static_cast<size_t>(i)] = dirs[src];
                }
                xs.swap(xsTmp);
                dirs.swap(dirsTmp);
            } else {
                for (int i = 1; i < m; ++i) {
                    const float x = xs[static_cast<size_t>(i)];
                    const int d = dirs[static_cast<size_t>(i)];
                    int j = i - 1;
                    while (j >= 0 && xs[static_cast<size_t>(j)] > x) {
                        xs[static_cast<size_t>(j + 1)] = xs[static_cast<size_t>(j)];
                        dirs[static_cast<size_t>(j + 1)] = dirs[static_cast<size_t>(j)];
                        --j;
                    }
                    xs[static_cast<size_t>(j + 1)] = x;
                    dirs[static_cast<size_t>(j + 1)] = d;
                }
            }
            // 环绕配对：非零按"绕组数 == 0 出、!= 0 入"，奇偶按"交点个数的奇偶"。
            // 奇偶不看 dirs（与绕向无关，这正是它的用途），但排序规则完全一样 ——
            // 排序必须是稳定的，否则相等 x 的边在两种规则下配出的 span 会抖。
            // 奇偶规则不另写一份配对循环，而是把"规则"变成数据：
            // 奇偶 = 每穿过一个交点就翻转内外，等价于让方向按 +1/-1 交替 ——
            // 同一个"绕组归零出、非零入"的配对逻辑随即退化成按交点个数配对。
            // 这样热循环（每条扫描行 × 每个子采样都要跑）的指令流与 G7 之前
            // 逐字节相同，不会因为多一个恒假分支而挤掉寄存器或改变循环布局。
            if (evenOdd) {
                for (int i = 0; i < m; ++i) dirs[static_cast<size_t>(i)] = (i & 1) ? -1 : 1;
            }
            int wind = 0;
            float st = 0.f;
            int cnt = 0;
            for (int i = 0; i < m; ++i) {
                if (wind == 0) st = xs[static_cast<size_t>(i)];
                wind += dirs[static_cast<size_t>(i)];
                if (wind != 0) continue;  // 刚进内部，还没到出
                const float en = xs[static_cast<size_t>(i)];
                if (en > st) {
                    appendScratch(spans, spanCount, ScanSpan{st, en});
                    rowMin = std::min(rowMin, st);
                    rowMax = std::max(rowMax, en);
                    if (cnt == 0) {
                        maxStart = std::max(maxStart, st);
                        minEnd = std::min(minEnd, en);
                    }
                    ++cnt;
                }
            }
            if (cnt != 1) uniform = false;
        }

        if (rowMin > rowMax) continue;

        int base = static_cast<int>(std::floor(rowMin)) - 1;
        int endX = static_cast<int>(std::ceil(rowMax)) + 1;
        if (base < area.left()) base = area.left();
        if (endX > area.right()) endX = area.right();
        const int width = endX - base;
        if (width <= 0) continue;

        if (static_cast<int>(cov.size()) < width) cov.resize(static_cast<size_t>(width));

        int iStart = endX;
        int iEnd = endX;
        if (allowInterior && uniform) {
            iStart = std::max(base, static_cast<int>(std::ceil(maxStart)));
            iEnd = std::min(endX, static_cast<int>(std::floor(minEnd)));
            // 内部整段必须夹在 [base, endX] 里：maxStart/minEnd 是**不受 area 约束**的交点
            // 坐标（椭圆顶端那种"整行跨度都在本 tile 右边"的行，交点能落到 endX 之外），
            // 之前只夹了一头，iStart 会跑到 endX 右边，于是 sink 的 leftTo = iStart-base
            // 超过 w —— 既读越界覆盖率，又把 row+iStart 写到本 tile 外面去。
            if (iStart > endX) iStart = endX;
            if (iEnd < base) iEnd = base;
            if (iEnd < iStart) iEnd = iStart;
        }

        if (allowInterior) {
            const int leftTo = std::max(0, iStart - base);
            const int rightFrom = std::max(0, iEnd - base);
            if (leftTo > 0) std::fill_n(cov.data(), leftTo, 0.f);
            if (rightFrom < width) std::fill_n(cov.data() + rightFrom, width - rightFrom, 0.f);

            const float fStart = static_cast<float>(iStart);
            const float fEnd = static_cast<float>(iEnd);
            for (size_t i = 0; i < spanCount; ++i) {
                const auto [a, b] = spans[i];
                addSpan(cov, base, width, a, std::min(b, fStart), 1.f / static_cast<float>(subSamples));
                addSpan(cov, base, width, std::max(a, fEnd), b, 1.f / static_cast<float>(subSamples));
            }
        } else {
            std::fill_n(cov.data(), width, 0.f);
            for (size_t i = 0; i < spanCount; ++i) {
                addSpan(cov, base, width, spans[i].start, spans[i].end, 1.f / static_cast<float>(subSamples));
            }
        }

        sink(y, base, cov.data(), width, iStart, iEnd);
    }
}

} // namespace

RasterBrush makeBrush(const Color& c, PixelFormat format, bool gamma) {
    RasterBrush b;
    b.srgb = packPremultiplied(c, format);
    b.gamma = gamma;
    b.alpha = static_cast<float>(c.a) * (1.f / 255.f);
    if (gamma) {
        const GammaTables& t = gammaTables();
        const float a = static_cast<float>(c.a) / 255.f;
        const uint8_t s0 = (format == PixelFormat::BGRA8) ? c.b : c.r;
        const uint8_t s2 = (format == PixelFormat::BGRA8) ? c.r : c.b;
        b.l0 = t.toLinear[s0] * a;
        b.l1 = t.toLinear[c.g] * a;
        b.l2 = t.toLinear[s2] * a;
    }
    return b;
}

Rect contoursBounds(const Contours& cs) {
    float minX = 1e30f, minY = 1e30f, maxX = -1e30f, maxY = -1e30f;
    bool any = false;
    for (const auto& c : cs) {
        for (const auto& p : c) {
            any = true;
            minX = std::min(minX, p.x);
            minY = std::min(minY, p.y);
            maxX = std::max(maxX, p.x);
            maxY = std::max(maxY, p.y);
        }
    }
    if (!any) return Rect();
    const int x0 = static_cast<int>(std::floor(minX));
    const int y0 = static_cast<int>(std::floor(minY));
    const int x1 = static_cast<int>(std::ceil(maxX));
    const int y1 = static_cast<int>(std::ceil(maxY));
    return Rect(x0, y0, std::max(0, x1 - x0), std::max(0, y1 - y0));
}

// ---------------------------------------------------------------- 渐变

// t 只由几何决定：把"求 t"和"按 t 取色"拆开，前者逐像素、后者可以查表
static float gradientT(const Brush& g, float x, float y) {
    if (g.kind == BrushKind::LinearGradient) {
        const float dx = g.to.x - g.from.x;
        const float dy = g.to.y - g.from.y;
        const float len2 = dx * dx + dy * dy;
        return (len2 <= 1e-6f) ? 0.f : (((x - g.from.x) * dx + (y - g.from.y) * dy) / len2);
    }
    const float dx = x - g.center.x;
    const float dy = y - g.center.y;
    if (g.kind == BrushKind::SweepGradient) {
        // 角度渐变：t 是"从起始角转到像素"的占比，绕一圈回到起点
        float span = g.endAngle - g.startAngle;
        if (!(span > 1e-4f) || span > 6.2831853f * 2.f) span = 6.2831853f;  // 非法/整圈
        float ang = std::atan2(dy, dx) - g.startAngle;
        const float tau = 6.2831853f;
        ang = std::fmod(ang, tau);
        if (ang < 0.f) ang += tau;
        if (span < tau && ang > span) ang = span;  // 超出弧段就压在末端色标
        return ang / span;
    }
    const float r = g.radius <= 0.f ? 1.f : g.radius;
    return std::sqrt(dx * dx + dy * dy) / r;
}

static Color gradientAt(const Brush& g, float t) {
    if (g.kind == BrushKind::Solid) return g.color;
    if (!g.ramp || g.ramp->count == 0) return g.color;
    return gradientRampColor(*g.ramp, t);  // 与 Brush::representativeColor 同一套插值 + midpoint
}

Color sampleGradient(const Brush& g, float x, float y) { return gradientAt(g, gradientT(g, x, y)); }

namespace {

// 渐变查找表：把 t 量化成 256 级，预先算好"已转换到目标格式的预乘像素"。
// 逐像素就退化成"算 t → 查表 → 写"，省掉每像素一次的 Color::lerp + 格式转换 + 混合。
// 全部色标都不透明时还能直接覆写（不混合），这就是渐变最贵的那一半开销。
struct GradLut {
    uint32_t px[256];
    bool opaque = true;
};

void buildGradLut(const Brush& g, PixelFormat fmt, bool gamma, GradLut& lut) {
    lut.opaque = true;
    for (int i = 0; i < 256; ++i) {
        const Color c = gradientAt(g, static_cast<float>(i) / 255.f);
        if (c.a < 255) lut.opaque = false;
        lut.px[i] = makeBrush(c, fmt, gamma).srgb;
    }
}

inline int lutIndex(float t) {
    const float v = t * 255.f + 0.5f;
    if (v <= 0.f) return 0;
    if (v >= 255.f) return 255;
    return static_cast<int>(v);
}

// 渐变 LUT 缓存。
// 为什么值得：LUT 只跟"色标 + 像素格式"有关，跟图元落在哪一像素无关；而 UI 里同一支
// 主题渐变会被成百个控件反复画。一张 120x40 的小卡片逐像素成本约 1.4 us，
// 重新构建这 256 项 LUT 又是差不多的时间 —— 小渐变上等于翻倍。
// 4 条容量覆盖同屏几支主渐变足够（同屏渐变超过 4 支时退化成"每次重建"，行为正确）。
struct GradLutCache {
    uint64_t h[4] = {0, 0, 0, 0};
    bool used[4] = {false, false, false, false};
    GradLut lut[4];
    int next = 0;
};

inline void gradLutHashMix(uint64_t& h, uint32_t v) {
    h ^= v;
    h *= 1099511628211ull;  // FNV-1a
}

inline uint64_t gradLutHash(const Brush& g, PixelFormat fmt) {
    uint64_t h = 1469598103934665603ull;
    gradLutHashMix(h, static_cast<uint32_t>(g.kind));
    gradLutHashMix(h, static_cast<uint32_t>(fmt));
    gradLutHashMix(h, static_cast<uint32_t>(g.stopCount()));
    gradLutHashMix(h, g.color.argbValue());
    for (int i = 0; i < g.stopCount(); ++i) {
        const GradientStop& st = g.stopAt(i);
        uint32_t posBits = 0;
        std::memcpy(&posBits, &st.pos, sizeof posBits);  // 按位比较，-0.0 / NaN 也不会混
        gradLutHashMix(h, posBits);
        gradLutHashMix(h, st.color.argbValue());
        // midpoint（C4）改的是 LUT 内容本身：只调中点、颜色不动时也必须换表
        uint32_t midBits = 0;
        std::memcpy(&midBits, &st.mid, sizeof midBits);
        gradLutHashMix(h, midBits);
    }
    return h;
}

const GradLut& gradLutFor(const Brush& g, PixelFormat fmt) {
    static thread_local GradLutCache cache;
    const uint64_t h = gradLutHash(g, fmt);
    for (int i = 0; i < 4; ++i) {
        if (cache.used[i] && cache.h[i] == h) return cache.lut[i];
    }
    const int slot = cache.next;
    cache.next = (cache.next + 1) & 3;
    buildGradLut(g, fmt, false, cache.lut[slot]);
    cache.h[slot] = h;
    cache.used[slot] = true;
    return cache.lut[slot];
}

// Brush → 一行渐变内核的参数。只有线性 / 径向能翻（角度渐变要 atan2 + fmod，
// 逐像素复刻到 SIMD 里付出的复杂度换不回收益）；退化线性返回 false 由调用方单独处理。
inline bool makeGradRow(const Brush& g, float cy, simd::GradRow& p) {
    p.cy = cy;
    if (g.kind == BrushKind::LinearGradient) {
        const float dx = g.to.x - g.from.x;
        const float dy = g.to.y - g.from.y;
        const float len2 = dx * dx + dy * dy;
        if (!(len2 > 1e-6f)) return false;  // gradientT 里这一支恒返回 0
        p.radial = false;
        p.ox = g.from.x;
        p.oy = g.from.y;
        p.dx = dx;
        p.dy = dy;
        p.len2 = len2;
        return true;
    }
    if (g.kind == BrushKind::RadialGradient) {
        p.radial = true;
        p.ox = g.center.x;
        p.oy = g.center.y;
        p.len2 = g.radius <= 0.f ? 1.f : g.radius;  // 与 gradientT 的兜底一致
        return true;
    }
    return false;
}

// 把第 y 行 [x0, x0+n) 上的各层裁剪遮罩乘成一层。
//
// 三层含义：
//   * 单层时零拷贝直接返回原指针（最常见：只有一个圆角遮罩）；
//   * 多层时逐层 (v*m)/255 **精确截断**写进 buf，与 ClipMask::at() 逐位一致；
//   * 层数上限是 ClipMask::kMaxLayers（4），循环按 count 走 —— 早先这里写死了
//     b0/b1/b2 三层，count==4 时第 4 层会被静默漏掉（遮罩没乘满，画面偏亮）。
inline const uint8_t* composeMaskRow(const ClipMask* cm, int y, int x0, int n, std::vector<uint8_t>& buf) {
    if (!cm || cm->count <= 0 || n <= 0) return nullptr;
    const uint8_t* first = cm->rowBase(y, 0) + x0;
    if (cm->count == 1) return first;
    buf.resize(static_cast<size_t>(n));
    std::memcpy(buf.data(), first, static_cast<size_t>(n));
    const int layers = cm->count < ClipMask::kMaxLayers ? cm->count : ClipMask::kMaxLayers;
    for (int k = 1; k < layers; ++k) {
        const uint8_t* mk = cm->rowBase(y, k) + x0;
        for (int i = 0; i < n; ++i) {
            const size_t idx = static_cast<size_t>(i);
            buf[idx] = static_cast<uint8_t>((buf[idx] * mk[i]) / 255u);
        }
    }
    return buf.data();
}

// 渐变一行的快路径：把 [x0, x1) 按覆盖率 255 切成段，整段交给 SIMD 内核，
// 遮罩边缘那圈零散像素仍走逐像素标量（与改动前的代码一字不差）。
// 返回 false 表示这一行没碰，调用方继续走自己的标量循环。
//
// 为什么值得切段：圆角遮罩的覆盖率行里 255 是绝大多数（一整行内部全 255），
// 真正的"边缘"只有左右各一两像素。
inline bool gradRowSpan(Surface& s, int y, int x0, int x1, const Brush& g, const GradLut& lut, bool cover,
                        const ClipMask* cm) {
    if (x1 <= x0) return true;
    simd::GradRow gr;
    if (!makeGradRow(g, static_cast<float>(y) + 0.5f, gr)) return false;
    uint32_t* row = s.row(y);
    const int n = x1 - x0;
    if (!cm || cm->count == 0) {
        // 无遮罩：整段一次搞定。cover（LUT 全不透明）直接写，否则 over 合成 ——
        // overPremultiplied 与 blendPremultiplied(dst, px, 255) 逐位相同。
        simd::gradRow(row, x0, n, gr, lut.px, !cover);
        return true;
    }
    // 多层遮罩先乘成一层再走同一段：以前这里直接 return false 退回标量，
    // 等于"圆角卡片上的渐变"完全吃不到 SIMD。
    static thread_local std::vector<uint8_t> maskRow;
    const uint8_t* m = composeMaskRow(cm, y, x0, n, maskRow);
    if (!m) return false;
    int pos = 0, rs = 0, re = 0;
    while (simd::mask255Run(m, n, pos, rs, re)) simd::gradRow(row, x0 + rs, re - rs, gr, lut.px, !cover);
    // 剩下的非 255 像素：逐像素（含 m==0 的跳过）
    const float cy = static_cast<float>(y) + 0.5f;
    for (int i = 0; i < n; ++i) {
        const uint32_t mv = m[i];
        if (mv >= 255u || mv == 0u) continue;
        const int x = x0 + i;
        const uint32_t px = lut.px[lutIndex(gradientT(g, static_cast<float>(x) + 0.5f, cy))];
        row[x] = blendPremultiplied(row[x], px, mv);
    }
    return true;
}

} // namespace

void Rasterizer::fillRectFast(Surface& s, const Rect& r, const RasterBrush& brush, const ClipMask* cm) const {
    if (s.isEmpty()) return;
    const Rect d = r.intersected(s.safeClip());
    if (d.isEmpty()) return;
    const uint32_t a = (brush.srgb >> 24) & 0xFFu;
    // 遮罩分母：单层直接读原表；多层每行先合成到本线程缓冲，再走同一段内循环。
    // 合成仍用精确 /255（与 ClipMask::at 逐位一致），不做近似。
    static thread_local std::vector<uint8_t> covRow;
    const int w = d.width();
    for (int y = d.top(); y < d.bottom(); ++y) {
        if (renderStopRequested()) return;
        uint32_t* row = s.row(y);
        if (!cm) {
            if (a == 255u) {
                std::fill(row + d.left(), row + d.right(), brush.srgb);
            } else if (!brush.gamma) {
                // 半透明纯色（高亮底、蒙层、禁用态、组透明折叠）：走 SIMD 常量覆盖，
                // 逐位等于 blendPixel → blendPremultiplied(dst, srgb, 255)。
                simd::fillRowPremul(row + d.left(), w, brush.srgb);
            } else {
                for (int x = d.left(); x < d.right(); ++x) row[x] = blendPixel(row[x], brush, 255u);
            }
            continue;
        }
        if (a != 255u && !brush.gamma) {
            // 半透明笔刷 + 遮罩：圆角卡片/半透明蒙层是 UI 里的常客。
            // 内部仍是"255 连续段"，这些段直接走 SIMD 常量覆盖（与 cov==255 的
            // blendPremultiplied 逐位一致），只有边缘的亚像素覆盖率逐像素算。
            const uint8_t* p0 = composeMaskRow(cm, y, d.left(), w, covRow);
            if (!p0) continue;
            const uint32_t srgb = brush.srgb;
            int x = d.left();
            const int xe = d.right();
            int i = 0;
            while (x < xe) {
                const uint32_t cov = p0[i];
                if (cov == 255u) {
                    const int start = x;
                    while (x < xe && p0[i] == 255u) { ++x; ++i; }
                    simd::fillRowPremul(row + start, x - start, srgb);
                    continue;
                }
                if (cov != 0) row[x] = blendPremultiplied(row[x], srgb, cov);
                ++x;
                ++i;
            }
            continue;
        }
        if (a != 255u || brush.gamma) {
            for (int x = d.left(); x < d.right(); ++x) {
                const uint32_t cov = cm->at(x, y);
                if (cov == 0) continue;
                row[x] = blendPixel(row[x], brush, cov);
            }
            continue;
        }
        // 不透明笔刷 + 遮罩：覆盖率直接当 over 的 alpha 用，省掉 RasterBrush 那一套。
        // 内层按"255 连续段"批量覆写 —— 圆角矩形遮罩内部几乎全是 255，
        // 逐像素调 blendPremultiplied 是纯浪费（实测这一档占了遮罩填充的大头）。
        const uint8_t* p0 = composeMaskRow(cm, y, d.left(), w, covRow);
        if (!p0) continue;
        int x = d.left();
        const int xe = d.right();
        const uint32_t srgb = brush.srgb;
        int i = 0;
        while (x < xe) {
            const uint32_t cov = p0[i];
            if (cov == 255u) {
                const int start = x;
                while (x < xe && p0[i] == 255u) { ++x; ++i; }
                std::fill(row + start, row + x, srgb);
                continue;
            }
            if (cov != 0) row[x] = blendPremultiplied(row[x], srgb, cov);
            ++x;
            ++i;
        }
    }
}

// ---------------------------------------------------------------- 亚像素矩形（G3）
//
// 覆盖率可分离：cov(x,y) = cx(x) · cy(y)。于是
//   · 内部整块（x 在 [ceil(x0), floor(x1))、y 在 [ceil(y0), floor(y1))）恒为 255 → 走 fillRectFast；
//   · 上下两条残行、左右两条残列各自只算一次一维重叠，交给 blitCoverage；
//   · 四个角 = 残行 ∩ 残列，已经包含在残行那一段里（残列只补中间那几行），不会叠两次。
// 矩形与像素的相交面积是解析解，没有子采样误差 —— 这是 fillRectSub 比轮廓扫描更准的原因。
void Rasterizer::fillRectSub(Surface& s, const RectF& rf, const RasterBrush& brush, const ClipMask* cm) const {
    if (s.isEmpty() || rf.w <= 0.f || rf.h <= 0.f) return;
    const Rect area = coveringRect(rf).intersected(s.safeClip());
    if (area.isEmpty()) return;

    const float x0 = rf.x;
    const float y0 = rf.y;
    const float x1 = rf.right();
    const float y1 = rf.bottom();

    // 一维重叠长度（像素 [a, a+1) 与区间 [b0, b1) 的相交）
    auto ov = [](float a, float b0, float b1) {
        const float lo = std::max(a, b0);
        const float hi = std::min(a + 1.f, b1);
        return hi > lo ? hi - lo : 0.f;
    };

    const int xl = std::max(area.x, static_cast<int>(std::ceil(x0)));
    const int xr = std::min(area.right(), static_cast<int>(std::floor(x1)));
    const int yl = std::max(area.y, static_cast<int>(std::ceil(y0)));
    const int yr = std::min(area.bottom(), static_cast<int>(std::floor(y1)));

    // 1) 内部整块：与 fillRectFast 完全同一条路（遮罩 / 半透明 / gamma 口径一致）
    if (xr > xl && yr > yl) fillRectFast(s, Rect(xl, yl, xr - xl, yr - yl), brush, cm);

    // 2) 上下残行：x 覆盖整条可见跨度（含两个角），y 用真实重叠
    const int xs0 = std::max(area.x, static_cast<int>(std::floor(x0)));
    const int xs1 = std::min(area.right(), static_cast<int>(std::ceil(x1)));
    const int n = xs1 - xs0;
    if (n <= 0) return;

    static thread_local std::vector<uint8_t> cov;
    if (cov.size() < static_cast<size_t>(n)) cov.resize(static_cast<size_t>(n));

    const int yTop = static_cast<int>(std::floor(y0));
    const int yBot = static_cast<int>(std::floor(y1));
    for (int pass = 0; pass < 2; ++pass) {
        const int y = pass == 0 ? yTop : yBot;
        if (pass == 1 && yBot == yTop) break;  // 高度 < 1 时上下是同一行，别叠两遍
        if (y < area.y || y >= area.bottom()) continue;
        if (y >= yl && y < yr) continue;  // 已经是"整行"了，归 fillRectFast
        const float fy = ov(static_cast<float>(y), y0, y1);
        if (fy <= 0.002f) continue;
        bool any = false;
        for (int i = 0; i < n; ++i) {
            const float fx = ov(static_cast<float>(xs0 + i), x0, x1);
            int a = static_cast<int>(fx * fy * 255.f + 0.5f);
            if (a > 255) a = 255;
            cov[static_cast<size_t>(i)] = static_cast<uint8_t>(a);
            if (a != 0) any = true;
        }
        if (any) blitCoverage(s, xs0, y, cov.data(), n, 1, n, brush, cm);
    }

    // 3) 左右残列：只补中间那几行（角已经在上一步画过）
    const int h = yr - yl;
    if (h <= 0) return;
    const int xL = static_cast<int>(std::floor(x0));
    const int xR = static_cast<int>(std::floor(x1));
    for (int pass = 0; pass < 2; ++pass) {
        const int x = pass == 0 ? xL : xR;
        if (pass == 1 && xR == xL) break;  // 宽度 < 1 时左右是同一列
        if (x < area.x || x >= area.right()) continue;
        if (x >= xl && x < xr) continue;  // 已经是"整列"了
        const float fx = ov(static_cast<float>(x), x0, x1);
        if (fx <= 0.002f) continue;
        int a = static_cast<int>(fx * 255.f + 0.5f);
        if (a > 255) a = 255;
        if (a == 0) continue;
        if (cov.size() < static_cast<size_t>(h)) cov.resize(static_cast<size_t>(h));
        std::fill(cov.begin(), cov.begin() + h, static_cast<uint8_t>(a));
        blitCoverage(s, x, yl, cov.data(), 1, h, 1, brush, cm);
    }
}
void Rasterizer::fill(Surface& s, const Contours& cs, const RasterBrush& brush, const ClipMask* cm,
                      FillRule rule) const {
    if (s.isEmpty() || cs.empty()) return;
    fill(s, cs, contoursBounds(cs), brush, cm, rule);
}

void Rasterizer::fill(Surface& s, const Contours& cs, const Rect& boundsHint, const RasterBrush& brush,
                      const ClipMask* cm, FillRule rule) const {
    if (s.isEmpty() || cs.empty()) return;
    const Rect area = boundsHint.intersected(s.safeClip());
    if (area.isEmpty()) return;

    if (engineConfig().rasterAlgorithm == RasterAlgorithm::AreaCoverage) {
        static thread_local std::vector<uint8_t> fixed;
        areaCoverage(cs, area, fixed, rule);
        if (renderStopRequested()) return;
        blitCoverage(s, area.x, area.y, fixed.data(), area.w, area.h, area.w, brush, cm);
        return;
    }

    static thread_local std::vector<float> cov;
    // 只有"完全不透明的源"才能把实心段直接覆写；半透明源必须逐像素合成
    const bool opaque = brush.alpha >= 0.999f && cm == nullptr;
    scanContours(cs, area, cov, true, shapeSubSamples(), rule, [&](int y, int base, const float* c, int w, int iStart, int iEnd) {
        uint32_t* row = s.row(y);
        if (iEnd > iStart) {
            if (opaque) {
                std::fill(row + iStart, row + iEnd, brush.srgb);
            } else if (!brush.gamma && !cm) {
                // 半透明纯色 + 无遮罩的实心段：SIMD 常量覆盖（逐位等于 blendPixel(..., 255)）
                simd::fillRowPremul(row + iStart, iEnd - iStart, brush.srgb);
            } else {
                for (int x = iStart; x < iEnd; ++x) {
                    const uint32_t m = cm ? cm->at(x, y) : 255u;
                    if (m == 0) continue;
                    row[x] = blendPixel(row[x], brush, m);
                }
            }
        }

        const int leftTo = std::max(0, iStart - base);
        const int rightFrom = std::max(0, iEnd - base);
        for (int pass = 0; pass < 2; ++pass) {
            const int from = (pass == 0) ? 0 : rightFrom;
            const int to = (pass == 0) ? leftTo : w;
            for (int i = from; i < to; ++i) {
                const float v = c[i];
                if (v <= 0.002f) continue;
                int a = static_cast<int>(v * 255.f + 0.5f);
                if (a > 255) a = 255;
                const int x = base + i;
                if (cm) {
                    a = static_cast<int>(static_cast<uint32_t>(a) * cm->at(x, y) / 255u);
                    if (a == 0) continue;
                }
                row[x] = blendPixel(row[x], brush, static_cast<uint32_t>(a));
            }
        }
    });
}

void Rasterizer::fillToCoverage(const Contours& cs, const Rect& area, std::vector<uint8_t>& out,
                                FillRule rule) const {
    if (area.w <= 0 || area.h <= 0) {
        out.clear();
        return;
    }
    out.assign(static_cast<size_t>(area.w) * static_cast<size_t>(area.h), 0);
    if (cs.empty()) return;

    if (engineConfig().rasterAlgorithm == RasterAlgorithm::AreaCoverage) {
        areaCoverage(cs, area, out, rule);
        return;
    }

    // 轮廓与 area 都用世界坐标，scanContours 的输入与 fill 逐条相同 —— 这是"逐字节一致"
    // 的前提。area 只在这里当"输出窗口"，索引时才减 area.x/area.y。
    // scanContours 的 uniform / maxStart / minEnd / spans 只由边表和 y 行决定，area 只夹
    // base/endX 与 iStart/iEnd，所以窗口比块更大或更小，都不会改变窗口内像素的取值。
    const int ax = area.x;
    static thread_local std::vector<float> cov;
    scanContours(cs, area, cov, true, shapeSubSamples(), rule,
                 [&](int y, int base, const float* c, int width, int iStart, int iEnd) {
                     uint8_t* dst = out.data() + static_cast<size_t>(y - area.y) * area.w;
                     // 内部整段：fill 那边是"alpha 255 的整段覆写/常量混合"，这里直接记 255
                     if (iEnd > iStart) std::fill(dst + (iStart - ax), dst + (iEnd - ax), 255);
                     // 两侧残边：与 fill 的 for (pass) 循环逐字对应（含 <=0.002 的丢弃阈值）
                     const int leftTo = std::max(0, iStart - base);
                     const int rightFrom = std::max(0, iEnd - base);
                     for (int pass = 0; pass < 2; ++pass) {
                         const int from = (pass == 0) ? 0 : rightFrom;
                         const int to = (pass == 0) ? leftTo : width;
                         for (int i = from; i < to; ++i) {
                             const float v = c[i];
                             if (v <= 0.002f) continue;
                             int a = static_cast<int>(v * 255.f + 0.5f);
                             if (a > 255) a = 255;
                             if (a == 0) continue;
                             dst[base + i - ax] = static_cast<uint8_t>(a);
                         }
                     }
                 });
}

void Rasterizer::fillGradient(Surface& s, const Contours& cs, const Rect& boundsHint, const Brush& g, PixelFormat fmt,
                              bool gamma, const ClipMask* cm, FillRule rule) const {
    if (s.isEmpty() || cs.empty() || !g.valid()) return;
    const Rect area = boundsHint.intersected(s.safeClip());
    if (area.isEmpty()) return;

    if (engineConfig().rasterAlgorithm == RasterAlgorithm::AreaCoverage) {
        static thread_local std::vector<uint8_t> coverage;
        areaCoverage(cs, area, coverage, rule);
        for (int y=area.y; y<area.bottom(); ++y) {
            if (renderStopRequested()) return;
            auto* row = s.row(y);
            const auto* src = coverage.data() + size_t(y-area.y)*area.w;
            for (int x=area.x; x<area.right(); ++x) {
                unsigned a = src[x-area.x];
                if (cm) a = (a * cm->at(x,y) + 127)/255;
                if (a) row[x] = blendColor(row[x], sampleGradient(g,x+.5f,y+.5f),a,fmt,gamma);
            }
        }
        return;
    }
    static const GradLut noLut{};  // gamma 分支不查表，占位用（进 .bss，零成本）
    const bool fast = !gamma;
    const GradLut& lut = fast ? gradLutFor(g, fmt) : noLut;
    const bool cover = fast && lut.opaque && cm == nullptr;

    static thread_local std::vector<float> cov;
    scanContours(cs, area, cov, true, shapeSubSamples(), rule, [&](int y, int base, const float* c, int w, int iStart, int iEnd) {
        uint32_t* row = s.row(y);
        const float cy = static_cast<float>(y) + 0.5f;
        // 内部整段：能 SIMD 就整段交给行内核（覆盖率为 255 的部分直写 / over），
        // 遮罩边缘与角度渐变留给下面的标量循环。
        if (fast && iEnd > iStart && gradRowSpan(s, y, iStart, iEnd, g, lut, cover, cm)) {
            // 已处理
        } else {
            for (int x = iStart; x < iEnd; ++x) {
                const uint32_t m = cm ? cm->at(x, y) : 255u;
                if (m == 0) continue;
                if (!fast) {
                    row[x] = blendColor(row[x], sampleGradient(g, static_cast<float>(x) + 0.5f, cy), m, fmt, gamma);
                    continue;
                }
                const uint32_t px = lut.px[lutIndex(gradientT(g, static_cast<float>(x) + 0.5f, cy))];
                row[x] = (cover && m >= 255u) ? px : blendPremultiplied(row[x], px, m);
            }
        }

        const int leftTo = std::max(0, iStart - base);
        const int rightFrom = std::max(0, iEnd - base);
        for (int pass = 0; pass < 2; ++pass) {
            const int from = (pass == 0) ? 0 : rightFrom;
            const int to = (pass == 0) ? leftTo : w;
            for (int i = from; i < to; ++i) {
                const float v = c[i];
                if (v <= 0.002f) continue;
                int a = static_cast<int>(v * 255.f + 0.5f);
                if (a > 255) a = 255;
                const int x = base + i;
                if (cm) {
                    a = static_cast<int>(static_cast<uint32_t>(a) * cm->at(x, y) / 255u);
                    if (a == 0) continue;
                }
                if (!fast) {
                    row[x] = blendColor(row[x], sampleGradient(g, static_cast<float>(x) + 0.5f, cy),
                                        static_cast<uint32_t>(a), fmt, gamma);
                    continue;
                }
                const uint32_t px = lut.px[lutIndex(gradientT(g, static_cast<float>(x) + 0.5f, cy))];
                row[x] = blendPremultiplied(row[x], px, static_cast<uint32_t>(a));
            }
        }
    });
}

void Rasterizer::blitCoverage(Surface& s, int x, int y, const uint8_t* cov, int cw, int ch, int covStride,
                             const RasterBrush& brush, const ClipMask* cm) const {
    if (!cov || cw <= 0 || ch <= 0) return;
    NUI_PROFILE_SCOPE(blitTime, blit);
    const Rect clip = s.safeClip();  // 每块只算一次，循环里不能重复求交
    for (int j = 0; j < ch; ++j) {
        const int dy = y + j;
        if (dy < clip.top() || dy >= clip.bottom()) continue;
        const uint8_t* src = cov + static_cast<size_t>(j) * covStride;
        uint32_t* row = s.row(dy);
        int x0 = 0;
        int x1 = cw;
        if (x < clip.left()) x0 = clip.left() - x;
        if (x + cw > clip.right()) x1 = clip.right() - x;
        const int span = x1 - x0;
        if (span <= 0) continue;
        NUI_PROFILE_ADD(blendPixels, span);
        NUI_PROFILE_ADD(maskPixels, cm ? span : 0);
        // 无裁剪、无 gamma 时整段交给 SIMD：这条公式（7 次 /255）是字形贴图、
        // 圆角遮罩填充、阴影软边的公共热点，8/16 lane 并行比逐像素省一个数量级。
        // gamma 分支要走线性空间查表，SIMD 版没做，保持标量以免差位。
        if (!cm && !brush.gamma) {
            NUI_PROFILE_ADD(simdRowPixels, span);
            simd::blendMaskRow(row + x + x0, src + x0, span, brush.srgb);
            continue;
        }
        // 带裁剪遮罩（圆角卡片、图层裁剪、带裁剪的字形/阴影）以前整段是标量，
        // 实测比无遮罩慢 8.5x(1 层)~10.7x(2 层)，是 M6 里最大的一块。
        // 这里把"覆盖率 × 各层遮罩"交给 SIMD 先调制、再复用同一个混合内核：
        // 调制逐层 (a*m)/255 精确截断，与 cm->at() 完全一致，所以像素不变。
        if (cm && !brush.gamma && cm->count > 0 && cm->count <= ClipMask::kMaxLayers) {
            const uint8_t* mrows[ClipMask::kMaxLayers] = {nullptr, nullptr, nullptr, nullptr};
            for (int k = 0; k < cm->count; ++k) mrows[k] = cm->rowBase(dy, k) + (x + x0);
            NUI_PROFILE_ADD(simdRowPixels, span);
            simd::blendMaskRowLayered(row + x + x0, src + x0, mrows, cm->count, span, brush.srgb);
            continue;
        }
        for (int i = x0; i < x1; ++i) {
            uint32_t a = src[i];
            if (a == 0) continue;
            if (cm) {
                a = (a * cm->at(x + i, dy)) / 255u;
                if (a == 0) continue;
            }
            uint32_t& px = row[x + i];
            px = blendPixel(px, brush, a);
        }
    }
}

// 逆时针 90° 贴图：目标宽高与源互换。等价 rotate(-90) 后再 blit，
// 但只做一次转置索引，不必真的拷一份旋转后的缓冲。
//   目标 (dx,dy) ← 源 (cw-1-dy, dx)
void Rasterizer::blitCoverageRot90(Surface& s, int x, int y, const uint8_t* cov, int cw, int ch, int covStride,
                                   const RasterBrush& brush, const ClipMask* cm) const {
    if (!cov || cw <= 0 || ch <= 0) return;
    const int dw = ch;
    const int dh = cw;
    const Rect clip = s.safeClip();
    for (int dy = 0; dy < dh; ++dy) {
        const int py = y + dy;
        if (py < clip.top() || py >= clip.bottom()) continue;
        uint32_t* row = s.row(py);
        const uint8_t* col = cov + static_cast<size_t>(cw - 1 - dy);
        int x0 = 0;
        int x1 = dw;
        if (x < clip.left()) x0 = clip.left() - x;
        if (x + dw > clip.right()) x1 = clip.right() - x;
        for (int i = x0; i < x1; ++i) {
            uint32_t a = col[static_cast<size_t>(i) * covStride];
            if (a == 0) continue;
            if (cm) {
                a = (a * cm->at(x + i, py)) / 255u;
                if (a == 0) continue;
            }
            uint32_t& px = row[x + i];
            px = blendPixel(px, brush, a);
        }
    }
}

void Rasterizer::coverage(const Contours& cs, int w, int h, std::vector<uint8_t>& out, FillRule rule) {
    out.assign(static_cast<size_t>(w) * static_cast<size_t>(h), 0);
    if (cs.empty() || w <= 0 || h <= 0) return;
    std::vector<float> scratch;
    // 覆盖率先量化到 0..255，再过 gamma 查找表：字形边缘的半覆盖像素按视觉预期加权，
    // 小字号不会因为"几何面积正确、视觉偏细"而发灰。
    const uint8_t* lut = coverageLut();
    scanContours(cs, Rect(0, 0, w, h), scratch, false, kGlyphSubSamples, rule,
                 [&](int y, int base, const float* c, int width, int, int) {
                     uint8_t* dst = out.data() + static_cast<size_t>(y) * w;
                     for (int i = 0; i < width; ++i) {
                         int a = static_cast<int>(c[i] * 255.f + 0.5f);
                         a = std::min(255, std::max(0, a));
                         dst[base + i] = lut[a];
                     }
                 });
}

// gamma 模式下的预乘源 over：直绘走的是"线性空间插值"，blit 必须走同一条，
// 否则同一个像素"先建层再 blit"和"直接画"会差几十个通道（实测最大 254）。
// 做法：预乘 sRGB → 反预乘 → 转线性 → 线性 over → 编码回 sRGB。
// 注意：这里不能写 inline —— 本 TU 内所有调用点都会被内联掉，GCC 就不再产出
// 外部定义，renderer.cpp 那边跨 TU 调用会 undefined reference（已踩）。
uint32_t blendPremulLinear(uint32_t dst, uint32_t src, uint32_t cov) {
    const uint32_t sa = (src >> 24) & 0xFFu;
    if (sa == 0 || cov == 0) return dst;
    if (sa == 255u && cov >= 255u) return src;  // 全不透明全遮盖：和直绘的 aEff>=0.999 同义

    const GammaTables& t = gammaTables();
    // 预乘 sRGB 通道 ≈ linear(色) × a，反预乘要乘 255/sa 才回到 linear(色)
    const float inv = 255.f / static_cast<float>(sa);
    const float aEff = (static_cast<float>(sa) * (1.f / 255.f)) * (static_cast<float>(cov) * (1.f / 255.f));
    const float k = 1.f - aEff;

    const float sl0 = t.toLinear[src & 0xFFu] * inv;
    const float sl1 = t.toLinear[(src >> 8) & 0xFFu] * inv;
    const float sl2 = t.toLinear[(src >> 16) & 0xFFu] * inv;
    const float d0 = t.toLinear[dst & 0xFFu];
    const float d1 = t.toLinear[(dst >> 8) & 0xFFu];
    const float d2 = t.toLinear[(dst >> 16) & 0xFFu];
    const float da = static_cast<float>((dst >> 24) & 0xFFu) * (1.f / 255.f);

    const uint32_t o0 = t.encode(sl0 * aEff + d0 * k);
    const uint32_t o1 = t.encode(sl1 * aEff + d1 * k);
    const uint32_t o2 = t.encode(sl2 * aEff + d2 * k);
    const uint32_t outA = std::min(255u, static_cast<uint32_t>((aEff + da * k) * 255.f + 0.5f));
    return (outA << 24) | (o2 << 16) | (o1 << 8) | o0;
}


void Rasterizer::fillRectGradient(Surface& s, const Rect& r, const Brush& g, PixelFormat fmt, bool gamma,
                                  const ClipMask* cm) const {
    if (s.isEmpty() || !g.valid()) return;
    const Rect d = r.intersected(s.safeClip());
    if (d.isEmpty()) return;

    static const GradLut noLut{};  // gamma 分支不查表，占位用（进 .bss，零成本）
    const bool fast = !gamma;
    const GradLut& lut = fast ? gradLutFor(g, fmt) : noLut;
    const bool cover = fast && lut.opaque && cm == nullptr;

    // 最常见的两种：纯竖向 / 纯横向线性渐变。
    // 竖向渐变每行的 t 是常量 → 一整行同色，可以直接 fill，快得像铺纯色。
    // 横向渐变每行逐像素都不同，但它**逐行完全相同**：算一行模板，其余行 memcpy。
    const bool linear = g.kind == BrushKind::LinearGradient;
    const bool vertical = linear && g.from.x == g.to.x && g.from.y != g.to.y;
    const bool horizontal = linear && g.from.y == g.to.y && g.from.x != g.to.x;
    // 模板只能缓存"一行像素值"，所以只在 LUT 全不透明、无遮罩时用（否则每行还得跟 dst 合成）。
    // 模板刻意用现成的 simd::gradRow 生成：dy == 0 时 gradientT 与行中心 y 无关
    // （(cy-oy)*0 恒为 ±0，加到分子上逐位不变），所以"第一行 + 逐行复制"与
    // "每行各跑一次 gradRow"逐位相同，不需要自己再写一套取色公式。
    static thread_local std::vector<uint32_t> rowTpl;
    bool tplReady = false;
    if (cover && horizontal) {
        simd::GradRow gr;
        if (makeGradRow(g, static_cast<float>(d.top()) + 0.5f, gr) && d.right() > 0) {
            rowTpl.assign(static_cast<size_t>(d.right()), 0u);
            simd::gradRow(rowTpl.data(), d.left(), d.right() - d.left(), gr, lut.px, false);
            tplReady = true;
        }
    }
    const int tplN = d.right() - d.left();

    for (int y = d.top(); y < d.bottom(); ++y) {
        if (renderStopRequested()) return;
        uint32_t* row = s.row(y);
        const float cy = static_cast<float>(y) + 0.5f;
        if (!fast) {
            for (int x = d.left(); x < d.right(); ++x) {
                const uint32_t cov = cm ? cm->at(x, y) : 255u;
                if (cov == 0) continue;
                row[x] = blendColor(row[x], sampleGradient(g, static_cast<float>(x) + 0.5f, cy), cov, fmt, gamma);
            }
            continue;
        }
        if (cover && vertical) {
            std::fill(row + d.left(), row + d.right(), lut.px[lutIndex(gradientT(g, cy, cy))]);
            continue;
        }
        if (tplReady && tplN > 0) {
            std::memcpy(row + d.left(), rowTpl.data() + d.left(), sizeof(uint32_t) * static_cast<size_t>(tplN));
            continue;
        }
        // 横向渐变原来有一条 "t += dt" 的增量快路：它和 "每像素重算 t" 的结果并不逐位相同
        // （增量会漂），而且现在已经打不过 SIMD 行内核，直接去掉 —— 走下面的精确路径。
        if (!gamma && gradRowSpan(s, y, d.left(), d.right(), g, lut, cover, cm)) continue;
        for (int x = d.left(); x < d.right(); ++x) {
            const uint32_t cov = cm ? cm->at(x, y) : 255u;
            if (cov == 0) continue;
            const uint32_t px = lut.px[lutIndex(gradientT(g, static_cast<float>(x) + 0.5f, cy))];
            if (cover) {
                row[x] = px;
            } else {
                row[x] = gamma ? blendPremulLinear(row[x], px, cov) : blendPremultiplied(row[x], px, cov);
            }
        }
    }
}

// ---------------------------------------------------------------- 圆角遮罩

// 圆角矩形的有符号距离场（内部为负），按 1px 过渡换算成覆盖率。
// 逐像素只做一次 sqrt，且只在"建遮罩时"做一次；渲染时是查表 + 一次乘法。
void makeRoundRectMask(int w, int h, float radius, std::vector<uint8_t>& out) {
    out.assign(static_cast<size_t>(w > 0 ? w : 0) * static_cast<size_t>(h > 0 ? h : 0), 0);
    if (w <= 0 || h <= 0) return;

    float r = radius;
    const float maxR = 0.5f * static_cast<float>(std::min(w, h));
    if (r < 0.f) r = 0.f;
    if (r > maxR) r = maxR;

    const float hw = static_cast<float>(w) * 0.5f;
    const float hh = static_cast<float>(h) * 0.5f;
    const float innerW = hw - r;
    const float innerH = hh - r;

    for (int y = 0; y < h; ++y) {
        if (renderStopRequested()) return;
        const float py = static_cast<float>(y) + 0.5f - hh;
        uint8_t* row = out.data() + static_cast<size_t>(y) * static_cast<size_t>(w);
        for (int x = 0; x < w; ++x) {
            const float px = static_cast<float>(x) + 0.5f - hw;
            const float qx = std::fabs(px) - innerW;
            const float qy = std::fabs(py) - innerH;
            const float cx = qx > 0.f ? qx : 0.f;
            const float cy = qy > 0.f ? qy : 0.f;
            const float outer = std::sqrt(cx * cx + cy * cy);
            const float inner = std::min(std::max(qx, qy), 0.f);
            const float d = outer + inner - r;  // <0 在内部
            float cov = 0.5f - d;
            if (cov <= 0.f) continue;
            if (cov >= 1.f) {
                row[x] = 255;
                continue;
            }
            row[x] = static_cast<uint8_t>(cov * 255.f + 0.5f);
        }
    }
}

void makeRoundRectMask(int w, int h, const Corners& corners, std::vector<uint8_t>& out) {
    if (corners.uniform()) {
        makeRoundRectMask(w, h, corners.tl, out);
        return;
    }
    out.assign(static_cast<size_t>(w > 0 ? w : 0) * static_cast<size_t>(h > 0 ? h : 0), 0);
    if (w <= 0 || h <= 0) return;
    const Contours cs = makeRoundRectContour(Rect(0, 0, w, h), corners);
    Rasterizer::coverage(cs, w, h, out);
}
void blitPremulMasked(Surface& dst, const uint32_t* src, int sw, int sh, const Point& at, bool gamma,
                      const ClipMask& cm) {
    if (!src || sw <= 0 || sh <= 0 || dst.isEmpty() || cm.empty()) return;
    const Rect area = Rect(at.x, at.y, sw, sh).intersected(dst.safeClip());
    if (area.isEmpty()) return;
    // 无 gamma 时整行走 SIMD：这是图层缓存的每帧必经路径（圆角图层的 blit），
    // 以前逐像素 cm.at() + blendPremultiplied，640x480 实测 2.45 ns/px。
    // 多层遮罩先乘成一层（composeMaskRow，与 cm.at() 逐位一致），再交给同一个内核。
    static thread_local std::vector<uint8_t> mrow;
    for (int y = area.top(); y < area.bottom(); ++y) {
        if (renderStopRequested()) return;
        const uint32_t* srow = src + static_cast<size_t>(y - at.y) * static_cast<size_t>(sw);
        uint32_t* drow = dst.row(y);
        if (!gamma) {
            const uint8_t* m = composeMaskRow(&cm, y, area.left(), area.width(), mrow);
            if (!m) continue;
            simd::blendSrcRow(drow + area.left(), srow + (area.left() - at.x), m, area.width());
            continue;
        }
        for (int x = area.left(); x < area.right(); ++x) {
            const uint32_t s = srow[x - at.x];
            if ((s >> 24) == 0) continue;
            const uint32_t cov = cm.at(x, y);
            if (cov == 0) continue;
            drow[x] = blendPremulLinear(drow[x], s, cov);
        }
    }
}

void blitPremul(Surface& dst, const uint32_t* src, int sw, int sh, const Point& at, bool gamma) {
    if (!src || sw <= 0 || sh <= 0 || dst.isEmpty()) return;
    const Rect area = Rect(at.x, at.y, sw, sh).intersected(dst.safeClip());
    if (area.isEmpty()) return;

    // 预乘源 over 到目标 = blendPremultiplied(dst, src, 255)
    // 走同一条数学，保证"缓存后 blit"与"直接画"逐像素一致。
    // 无 gamma 时整行交给 SIMD（masks=nullptr 即覆盖率恒 255），640x480 实测 0.99 -> 0.34 ns/px。
    for (int y = area.top(); y < area.bottom(); ++y) {
        if (renderStopRequested()) return;
        const uint32_t* srow = src + static_cast<size_t>(y - at.y) * static_cast<size_t>(sw);
        uint32_t* drow = dst.row(y);
        if (!gamma) {
            simd::blendSrcRow(drow + area.left(), srow + (area.left() - at.x), nullptr, area.width());
            continue;
        }
        for (int x = area.left(); x < area.right(); ++x) {
            const uint32_t s = srow[x - at.x];
            if ((s >> 24) == 0) continue;
            drow[x] = blendPremulLinear(drow[x], s, 255u);
        }
    }
}

void blitOpaque(Surface& dst, const uint32_t* src, int sw, int sh, const Point& at) {
    if (!src || sw <= 0 || sh <= 0 || dst.isEmpty()) return;
    const Rect area = Rect(at.x, at.y, sw, sh).intersected(dst.safeClip());
    if (area.isEmpty()) return;
    const size_t bytes = static_cast<size_t>(area.w) * sizeof(uint32_t);
    for (int y = area.top(); y < area.bottom(); ++y) {
        if (renderStopRequested()) return;
        const uint32_t* srow = src + static_cast<size_t>(y - at.y) * static_cast<size_t>(sw) +
                               static_cast<size_t>(area.x - at.x);
        std::memcpy(dst.row(y) + area.left(), srow, bytes);
    }
}

namespace {

// 双线性（预乘空间，8 位权重）。权重和为 256*256，所以整体 >>16。
inline uint32_t bilerp(uint32_t p00, uint32_t p10, uint32_t p01, uint32_t p11, uint32_t fx, uint32_t fy) {
    const uint32_t w00 = (256u - fx) * (256u - fy);
    const uint32_t w10 = fx * (256u - fy);
    const uint32_t w01 = (256u - fx) * fy;
    const uint32_t w11 = fx * fy;
    const auto ch = [&](int sh) {
        return (((p00 >> sh) & 0xFFu) * w00 + ((p10 >> sh) & 0xFFu) * w10 + ((p01 >> sh) & 0xFFu) * w01 +
                ((p11 >> sh) & 0xFFu) * w11) >>
               16;
    };
    return (ch(24) << 24) | (ch(16) << 16) | (ch(8) << 8) | ch(0);
}

} // namespace

void blitImage(Surface& dst, const ImageData& img, const Rect& srcIn, const Rect& dstIn, float alpha,
               const ClipMask* cm, bool smooth, bool gamma) {
    if (img.empty() || srcIn.isEmpty() || dstIn.isEmpty() || dst.isEmpty()) return;
    const Rect area = dstIn.intersected(dst.safeClip());
    if (area.isEmpty()) return;

    const Rect src = srcIn.intersected(Rect(0, 0, img.width, img.height));
    if (src.isEmpty()) return;

    const uint32_t a8 = static_cast<uint32_t>(std::min(std::max(alpha, 0.f), 1.f) * 255.f + 0.5f);
    if (a8 == 0) return;

    const int dw = dstIn.w > 0 ? dstIn.w : 1;
    const int dh = dstIn.h > 0 ? dstIn.h : 1;
    const bool exact = (src.w == dw && src.h == dh);

    const int xMax = src.x + src.w - 1;
    const int yMax = src.y + src.h - 1;
    const uint32_t* base = img.pixels.data();

    // 合成一小段：把覆盖率（遮罩 × 整体 alpha）乘进预乘源
    const auto composite = [&](uint32_t* drow, int x, int y, uint32_t c) {
        if ((c >> 24) == 0) return;
        uint32_t cov = cm ? cm->at(x, y) : 255u;
        if (a8 != 255u) cov = cov * a8 / 255u;
        if (cov == 0) return;
        drow[x] = gamma ? blendPremulLinear(drow[x], c, cov) : blendPremultiplied(drow[x], c, cov);
    };

    if (exact) {
        // 1:1：直接取样，不做插值（缩放为 1 时双线性结果与原点字节相同，只是更慢）
        for (int y = area.top(); y < area.bottom(); ++y) {
            if (renderStopRequested()) return;
            const uint32_t* srow = base + static_cast<size_t>(src.y + (y - dstIn.y)) * static_cast<size_t>(img.width);
            uint32_t* drow = dst.row(y);
            for (int x = area.left(); x < area.right(); ++x) composite(drow, x, y, srow[src.x + (x - dstIn.x)]);
        }
        return;
    }

    // 16.16 定点步长：每前进一个目标像素，源坐标前进多少
    const int32_t stepX = static_cast<int32_t>((static_cast<int64_t>(src.w) << 16) / dw);
    const int32_t stepY = static_cast<int32_t>((static_cast<int64_t>(src.h) << 16) / dh);

    if (!smooth) {
        for (int y = area.top(); y < area.bottom(); ++y) {
            if (renderStopRequested()) return;
            int iy = src.y + static_cast<int>((static_cast<int64_t>(y - dstIn.y) * stepY) >> 16);
            if (iy > yMax) iy = yMax;
            const uint32_t* srow = base + static_cast<size_t>(iy) * static_cast<size_t>(img.width);
            uint32_t* drow = dst.row(y);
            for (int x = area.left(); x < area.right(); ++x) {
                int ix = src.x + static_cast<int>((static_cast<int64_t>(x - dstIn.x) * stepX) >> 16);
                if (ix > xMax) ix = xMax;
                composite(drow, x, y, srow[ix]);
            }
        }
        return;
    }

    // 双线性缩放：gamma off / 整体 alpha 满档时整行走 SIMD（4 点 gather）。
    // 逐位等价由 simd_blend_test 的 [5] 段验证；不满足条件仍走下面的标量循环。
    //
    // 带遮罩时不再整段退回标量（"圆角图片"是 UI 里最常见的图片用法）：把 bilinearRowPremul
    // 的目标指到一块零缓冲，它内部的 over(0, s) 在三条分支上都恰好等于 s，于是这块缓冲
    // 就是纯插值结果（ca==0 的像素被 keep 逻辑留在 0，blendSrcRow 对 sa==0 也保持 dst，
    // 两边一致）。再整行 blendSrcRow 施加遮罩 —— 省掉了一个和现有内核重复的"纯插值"版本。
    //
    // a8 != 255 仍留标量：把整体 alpha 折进遮罩（cov*a8/255）与折进源色（sa*a8/255）
    // 多一次截断的位置不同，会差 1，破坏 0 像素差。
    const bool simdRow = !gamma && a8 == 255u;
    static thread_local std::vector<uint32_t> tmpRow;
    static thread_local std::vector<uint8_t> mrowBuf;
    const int64_t sx16First64 = (static_cast<int64_t>(src.x) << 16) +
                                static_cast<int64_t>(area.left() - dstIn.x) * stepX + (stepX - (1 << 16)) / 2;
    const int64_t sx16Last64 = sx16First64 + static_cast<int64_t>(area.width() - 1) * stepX;
    const bool simdSafe = sx16First64 > -2147483647LL && sx16Last64 < 2147483647LL;

    for (int y = area.top(); y < area.bottom(); ++y) {
        if (renderStopRequested()) return;
        // +0.5 像素的中心采样：源坐标 = src.y + (dy + 0.5) * step - 0.5
        const int32_t sy16 = (src.y << 16) + static_cast<int32_t>(static_cast<int64_t>(y - dstIn.y) * stepY) +
                             (stepY - (1 << 16)) / 2;
        int iy = sy16 >> 16;
        int fy = (sy16 >> 8) & 0xFF;
        if (iy < src.y) {
            iy = src.y;
            fy = 0;
        }
        if (iy > yMax) iy = yMax;
        const int iy1 = iy + 1 > yMax ? yMax : iy + 1;
        const uint32_t* r0 = base + static_cast<size_t>(iy) * static_cast<size_t>(img.width);
        const uint32_t* r1 = base + static_cast<size_t>(iy1) * static_cast<size_t>(img.width);
        uint32_t* drow = dst.row(y);
        if (simdRow && simdSafe) {
            const int n = area.width();
            if (!cm) {
                simd::bilinearRowPremul(drow + area.left(), r0, r1, static_cast<int32_t>(sx16First64), stepX, src.x,
                                        xMax, static_cast<uint32_t>(fy), n);
                continue;
            }
            if (static_cast<int>(tmpRow.size()) < n) tmpRow.resize(static_cast<size_t>(n), 0u);
            std::fill(tmpRow.begin(), tmpRow.begin() + n, 0u);
            simd::bilinearRowPremul(tmpRow.data(), r0, r1, static_cast<int32_t>(sx16First64), stepX, src.x, xMax,
                                    static_cast<uint32_t>(fy), n);
            const uint8_t* m = composeMaskRow(cm, y, area.left(), n, mrowBuf);
            if (m) simd::blendSrcRow(drow + area.left(), tmpRow.data(), m, n);
            continue;
        }
        for (int x = area.left(); x < area.right(); ++x) {
            const int32_t sx16 = (src.x << 16) + static_cast<int32_t>(static_cast<int64_t>(x - dstIn.x) * stepX) +
                                 (stepX - (1 << 16)) / 2;
            int ix = sx16 >> 16;
            int fx = (sx16 >> 8) & 0xFF;
            if (ix < src.x) {
                ix = src.x;
                fx = 0;
            }
            if (ix > xMax) ix = xMax;
            const int ix1 = ix + 1 > xMax ? xMax : ix + 1;
            composite(drow, x, y, bilerp(r0[ix], r0[ix1], r1[ix], r1[ix1], static_cast<uint32_t>(fx),
                                         static_cast<uint32_t>(fy)));
        }
    }
}

// 任意仿射变换下的位图：逐目标像素逆向映射回"本地目标矩形"，再按比例落到源像素。
// 为什么不先变换四角再做四点透视：仿射变换的逆仍然是仿射，逐像素两次乘加就够，
// 四分块做透视插值不但更慢，还会在近退化情形（大角度 + 极小缩放）抖。
void blitImageQuad(Surface& dst, const ImageData& img, const Rect& srcIn, const Rect& localDst, const Mat2x3& xform,
                   float alpha, const ClipMask* cm, bool smooth, bool gamma) {
    if (img.empty() || srcIn.isEmpty() || localDst.isEmpty() || dst.isEmpty()) return;
    Mat2x3 inv;
    if (!xform.invert(inv)) return;   // 退化矩阵（缩放为 0）：什么都不画

    const bool strict = engineConfig().rasterAlgorithm == RasterAlgorithm::AreaCoverage;
    Rect area = xform.mapRectF(localDst).isEmpty()
                    ? Rect()
                    : Rect(static_cast<int>(std::floor(xform.mapRectF(localDst).x)),
                           static_cast<int>(std::floor(xform.mapRectF(localDst).y)),
                           static_cast<int>(std::ceil(xform.mapRectF(localDst).right())) -
                               static_cast<int>(std::floor(xform.mapRectF(localDst).x)),
                           static_cast<int>(std::ceil(xform.mapRectF(localDst).bottom())) -
                               static_cast<int>(std::floor(xform.mapRectF(localDst).y)));
    area = area.intersected(dst.safeClip());
    if (area.isEmpty()) return;

    const Rect src = srcIn.intersected(Rect(0, 0, img.width, img.height));
    if (src.isEmpty()) return;

    const uint32_t a8 = static_cast<uint32_t>(std::min(std::max(alpha, 0.f), 1.f) * 255.f + 0.5f);
    if (a8 == 0) return;

    const int xMax = src.x + src.w - 1;
    const int yMax = src.y + src.h - 1;
    const uint32_t* base = img.pixels.data();
    const float lw = static_cast<float>(localDst.w) > 0.f ? static_cast<float>(localDst.w) : 1.f;
    const float lh = static_cast<float>(localDst.h) > 0.f ? static_cast<float>(localDst.h) : 1.f;
    // 本地 → 源像素的线性部分（合并进一次矩阵乘法，循环里只做两次乘加）
    const float kx = static_cast<float>(src.w) / lw;
    const float ky = static_cast<float>(src.h) / lh;

    const auto composite = [&](uint32_t* drow, int x, int y, uint32_t c) {
        if ((c >> 24) == 0) return;
        uint32_t cov = cm ? cm->at(x, y) : 255u;
        if (a8 != 255u) cov = cov * a8 / 255u;
        if (cov == 0) return;
        drow[x] = gamma ? blendPremulLinear(drow[x], c, cov) : blendPremultiplied(drow[x], c, cov);
    };

    for (int y = area.top(); y < area.bottom(); ++y) {
        if (renderStopRequested()) return;
        uint32_t* drow = dst.row(y);
        const float dy = static_cast<float>(y) + 0.5f;
        for (int x = area.left(); x < area.right(); ++x) {
            const float dx = static_cast<float>(x) + 0.5f;
            // 设备 → 本地
            const float lx = inv.a * dx + inv.c * dy + inv.e;
            const float ly = inv.b * dx + inv.d * dy + inv.f;
            // Clamp sampling taps, never extend a transformed PDF image past
            // its own half-open footprint (a visible halo on magnified scans).
            if (strict && (lx < localDst.x || ly < localDst.y ||
                           lx >= localDst.right() || ly >= localDst.bottom())) continue;
            // 本地 → 源像素（含 0.5 中心采样）
            const float u = (lx - static_cast<float>(localDst.x)) * kx + static_cast<float>(src.x) - 0.5f;
            const float v = (ly - static_cast<float>(localDst.y)) * ky + static_cast<float>(src.y) - 0.5f;
            if (u < static_cast<float>(src.x) - 1.f || v < static_cast<float>(src.y) - 1.f ||
                u > static_cast<float>(src.x + src.w) || v > static_cast<float>(src.y + src.h)) {
                continue;
            }
            if (!smooth) {
                const int ix = std::max(src.x, std::min(xMax, static_cast<int>(std::lround(u))));
                const int iy = std::max(src.y, std::min(yMax, static_cast<int>(std::lround(v))));
                composite(drow, x, y, base[static_cast<size_t>(iy) * static_cast<size_t>(img.width) + ix]);
                continue;
            }
            const float fu = std::floor(u);
            const float fv = std::floor(v);
            const int ix = static_cast<int>(fu);
            const int iy = static_cast<int>(fv);
            const int fx = static_cast<int>((u - fu) * 256.f);
            const int fy = static_cast<int>((v - fv) * 256.f);
            const int ix0 = std::max(src.x, std::min(xMax, ix));
            const int ix1 = std::max(src.x, std::min(xMax, ix + 1));
            const int iy0 = std::max(src.y, std::min(yMax, iy));
            const int iy1 = std::max(src.y, std::min(yMax, iy + 1));
            const uint32_t* r0 = base + static_cast<size_t>(iy0) * static_cast<size_t>(img.width);
            const uint32_t* r1 = base + static_cast<size_t>(iy1) * static_cast<size_t>(img.width);
            composite(drow, x, y,
                      bilerp(r0[ix0], r0[ix1], r1[ix0], r1[ix1], static_cast<uint32_t>(fx),
                             static_cast<uint32_t>(fy)));
        }
    }
}

} // namespace nui
