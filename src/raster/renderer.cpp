#include <stdexcept>
#include "renderer.h"
#include "blend_mode.h"  // C2：blendRowMode
#include "blur.h"         // S7 背景模糊：blurRadiusFor / blurPremul3

#include "nakedui/core/clock.h"
#include "nakedui/core/engine.h"
#include "nakedui/graphics/font.h"
#include "nakedui/graphics/ninepatch.h"
#include "graphics/shapes.h"
#include "aniso.h"
#include "resample.h"
#include "simd.h"

#include <algorithm>
#include <chrono>
#include <cmath>
#include <cstdlib>
#include <cstring>
#include <numeric>

namespace nui {

namespace {

inline int thicknessOf(float v) {
    int t = static_cast<int>(v + 0.5f);
    return t < 1 ? 1 : t;
}

// ---------------------------------------------------------------- 指令哈希
// 只哈希"会影响像素"的字段；text/family 逐字节滚动。
struct Hasher {
    uint64_t h = 1469598103934665603ull;

    void mix(uint64_t v) {
        h ^= v;
        h *= 1099511628211ull;
    }
    void mixU32(uint32_t v) { mix(static_cast<uint64_t>(v)); }
    void mixI32(int v) { mix(static_cast<uint64_t>(static_cast<uint32_t>(v))); }
    void mixF32(float f) {
        uint32_t bits = 0;
        std::memcpy(&bits, &f, sizeof(bits));
        mix(bits);
    }
    void mixRect(const Rect& r) {
        mixI32(r.x);
        mixI32(r.y);
        mixI32(r.w);
        mixI32(r.h);
    }
    void mixStr(const std::string& s) {
        mix(s.size());
        for (char c : s) mix(static_cast<uint64_t>(static_cast<unsigned char>(c)));
    }
};

uint64_t maskHash(const MaskSpec& head) {
    Hasher h;
    for (auto* m = &head; m; m = m->parent.get()) {
        h.mixRect(m->rect);
        h.mixRect(m->src);
        h.mix(static_cast<uint64_t>(m->isImage ? 1u : 0u));
        if (m->isImage) {
            h.mix(m->image ? m->image->identity() : 0ull);
        } else {
            h.mixF32(m->brush.from.x);
            h.mixF32(m->brush.from.y);
            h.mixF32(m->brush.to.x);
            h.mixF32(m->brush.to.y);
            h.mixF32(m->brush.center.x);
            h.mixF32(m->brush.center.y);
            h.mixF32(m->brush.radius);
            h.mixF32(m->brush.startAngle);
            h.mixF32(m->brush.endAngle);
            h.mixI32(static_cast<int>(m->brush.kind));
            h.mixI32(m->brush.stopCount());
            for (int i = 0; i < m->brush.stopCount(); ++i) {
                const GradientStop& st = m->brush.stopAt(i);
                h.mixF32(st.pos);
                h.mixU32(st.color.argbValue());
                h.mixF32(st.mid);
            }
        }
    }
    return h.h;
}

uint64_t hashCmd(const DrawCmd& c) {
    Hasher h;
    h.mix(static_cast<uint64_t>(c.type));
    h.mixRect(c.rect);
    h.mixRect(c.clip);
    if (c.pathClip.valid())
        h.mix(c.pathClip.fingerprint ? c.pathClip.fingerprint : c.pathClip.computeFingerprint());
    // 亚像素几何必须进哈希：否则"只把 y 从 10.0 挪到 10.5"会命中上帧哈希、
    // 复用旧的整数像素（动画会卡住）。只在 subpixel 时才多混 10 个 float。
    if (c.subpixel) {
        h.mix(1u);
        h.mixF32(c.rf.x);
        h.mixF32(c.rf.y);
        h.mixF32(c.rf.w);
        h.mixF32(c.rf.h);
        h.mixF32(c.p0f.x);
        h.mixF32(c.p0f.y);
        h.mixF32(c.p1f.x);
        h.mixF32(c.p1f.y);
    } else {
        h.mix(0u);
    }
    h.mixU32(c.color.argbValue());
    // 混合模式（C2）：同一块几何换 mode 就是另一张图，必须进哈希（高亮切换动画靠它）
    h.mixU32(static_cast<uint32_t>(c.blend));
    h.mixF32(c.radius);
    h.mixF32(c.thickness);
    h.mixI32(c.p0.x);
    h.mixI32(c.p0.y);
    h.mixI32(c.p1.x);
    h.mixI32(c.p1.y);
    h.mixI32(c.textFlags);
    h.mixF32(c.scale);
    h.mixI32(c.pointSize);
    h.mix(c.bold ? 1u : 0u);
    h.mix(c.italic ? 1u : 0u);
    if (c.type == CmdType::Text) {
        h.mixStr(c.text);
        h.mixStr(c.family);
        // 斜排角度：同一段文字、同一个矩形只改角度时，少了这一项就会命中上帧哈希、
        // 复用旧角度的像素（旋转动画会卡在第一帧）。
        h.mixF32(c.angle);
    } else if (c.type == CmdType::RichText) {
        // 富文本：每段的文字 / 颜色 / 字体都决定像素，少一项就会在"改了高亮词"
        // 之后继续复用上一帧的字形放置表
        h.mixI32(static_cast<int>(c.spans.size()));
        for (const RichTextSpan& s : c.spans) {
            h.mixStr(s.text);
            h.mixStr(s.family);
            h.mixU32(s.color.argbValue());
            h.mixI32(s.pointSize);
            h.mix(s.bold ? 1u : 0u);
            h.mix(s.italic ? 1u : 0u);
            h.mixI32(static_cast<int>(s.axes.size()));
            for (const FontAxis& ax : s.axes) {
                h.mixStr(ax.tag);
                h.mixF32(ax.value);
            }
        }
    } else if (c.type == CmdType::Layer) {
        h.mixI32(c.layerId);
    } else if (c.type == CmdType::Shadow) {
        // 阴影：投影参数必须全进哈希，否则"位置没变、只把模糊调大"会复用旧的软影像素
        h.mixF32(c.shDx);
        h.mixF32(c.shDy);
        h.mixF32(c.shBlur);
        h.mixF32(c.shSpread);
        h.mix(c.shInset ? 1u : 0u);
    } else {
        // 渐变：形状/色标/方向全部参与哈希，否则"改了渐变色但指令数没变"会复用旧像素
        h.mixU32(static_cast<uint32_t>(c.brush.kind));
        h.mixU32(c.brush.color.argbValue());
        h.mixF32(c.brush.from.x);
        h.mixF32(c.brush.from.y);
        h.mixF32(c.brush.to.x);
        h.mixF32(c.brush.to.y);
        h.mixF32(c.brush.center.x);
        h.mixF32(c.brush.center.y);
        h.mixF32(c.brush.radius);
        h.mixI32(c.brush.stopCount());
        for (int i = 0; i < c.brush.stopCount(); ++i) {
            const GradientStop& st = c.brush.stopAt(i);
            h.mixF32(st.pos);
            h.mixU32(st.color.argbValue());
            // midpoint（C4）：只调中点、颜色不动时像素会变，必须参与哈希
            h.mixF32(st.mid);
        }
    }
    // 圆角裁剪与组透明同样影响像素
    h.mixI32(c.roundCount);
    for (int i = 0; i < c.roundCount && i < 2; ++i) {
        h.mixRect(c.rounds[i].rect);
        h.mixF32(c.rounds[i].radius);
        // 四角独立圆角：半径已由 radius 参与哈希，非 uniform 时逐角补进
        if (!c.rounds[i].corners.uniform()) {
            const Corners& k = c.rounds[i].corners;
            h.mixF32(k.tl);
            h.mixF32(k.tr);
            h.mixF32(k.br);
            h.mixF32(k.bl);
        }
    }
    if (c.type == CmdType::PushOpacity) h.mixF32(c.opacity);
    // 软遮罩（S5）：遮罩内容决定像素，必须参与哈希（否则换遮罩后沿用旧 prim）
    if (c.mask.valid()) h.mix(maskHash(c.mask));
    // 任意路径：形状本体参与哈希（同一份 PathData 换个落点也能正确区分）
    if (c.type == CmdType::FillPath) {
        h.mix(static_cast<uint64_t>(reinterpret_cast<uintptr_t>(c.path.get())));
        h.mix(static_cast<uint64_t>(c.path ? c.path->pointCount() : 0));
        // 填充规则决定"洞在哪"，同一份几何换个规则是另一张图（G7）
        h.mixU32(static_cast<uint32_t>(c.fillRule));
        if (c.independentPaths) h.mixU32(0x42617463u);
    }
    // 位图：源矩形/alpha/采样方式决定像素，三者都要参与。
    // 任意变换的六个分量也必须是哈希的一部分：方形图转 90°/180° 时 AABB 不变，
    // 只比 rect 会把"转了"和"没转"判成同一条指令，命中旧 prim 后画面停在上一帧方向。
    // "哪张图"**按 identity() 而不是裸指针**（I5）：指针有三个毛病——地址会复用
    // （新图落到旧地址 ⇒ 缓存误命中）、表达不了"改过内容"、也表达不了"两张图内容一样"
    // （重载同一张 PNG ⇒ 图层全废）。identity() 对小图给内容指纹、对大图给 (uid,version)，
    // 两种都是 O(1) 读，热路径零新增开销。
    if (c.type == CmdType::Image || c.type == CmdType::NinePatch) {
        h.mix(c.image ? c.image->identity() : 0ull);
        h.mixRect(c.srcRect);
        h.mixU32(static_cast<uint32_t>(c.imageAlpha * 4096.f + 0.5f));
        h.mix(static_cast<uint64_t>(c.quality));
        h.mix(c.hasXform ? 1u : 0u);
        // 九宫格的四边宽度决定九块怎么切，少一项就会在改 insets 之后继续用旧切片
        h.mix(static_cast<uint64_t>(static_cast<uint32_t>(c.insets.left)));
        h.mix(static_cast<uint64_t>(static_cast<uint32_t>(c.insets.top)));
        h.mix(static_cast<uint64_t>(static_cast<uint32_t>(c.insets.right)));
        h.mix(static_cast<uint64_t>(static_cast<uint32_t>(c.insets.bottom)));
        if (c.hasXform) {
            h.mixRect(c.localRect);
            h.mixF32(c.xform.a);
            h.mixF32(c.xform.b);
            h.mixF32(c.xform.c);
            h.mixF32(c.xform.d);
            h.mixF32(c.xform.e);
            h.mixF32(c.xform.f);
        }
    }
    return h.h;
}

// 预乘像素整体缩放 alpha（组透明合成用）：四个通道同乘 a/255
inline uint32_t scalePremul(uint32_t px, uint32_t a) {
    if (a >= 255u) return px;
    const uint32_t al = ((px >> 24) & 0xFFu) * a / 255u;
    const uint32_t r = ((px >> 16) & 0xFFu) * a / 255u;
    const uint32_t g = ((px >> 8) & 0xFFu) * a / 255u;
    const uint32_t b = (px & 0xFFu) * a / 255u;
    return (al << 24) | (r << 16) | (g << 8) | b;
}

} // namespace

uint64_t PathClip::computeFingerprint() const {
    if (!valid()) return 0;
    Hasher h;
    h.mix(0x50415448434c4950ull);
    if (parent) h.mix(parent->fingerprint ? parent->fingerprint : parent->computeFingerprint());
    h.mixRect(bounds);
    h.mixI32(at.x);
    h.mixI32(at.y);
    h.mixU32(static_cast<uint32_t>(rule));
    h.mix(path->counts.size());
    for (int n : path->counts) h.mixI32(n);
    for (const auto& pt : path->pts) {
        h.mixF32(pt.x);
        h.mixF32(pt.y);
    }
    return h.h;
}

// ---------------------------------------------------------------- 准备阶段

void Renderer::prepare(const DisplayList& list, PixelFormat format, bool gamma) {
    // Geometry masks baked into cached primitives depend on the selected AA.
    const auto aa = engineConfig().rasterAlgorithm;
    if (aa != lastAA_) {
        hashes_.clear();
        lastAA_ = aa;
    }
    const size_t n = list.cmds.size();
    prims_.resize(n);
    prevHashes_.swap(hashes_);
    hashes_.resize(n);

    lastReused_ = 0;
    lastRebuilt_ = 0;
    lastLayerRebuilds_ = 0;
    lastLayerBlits_ = 0;
    lastLayerDeferredStale_ = 0;
    lastLayerFallback_ = 0;
    lastLayerMs_ = 0.0;
    layerBudgetUsed_ = 0;
    layerBudgetSpentMs_ = 0.0;
    fallbackPrims_.clear();
    pendingLayers_.clear();
    ++frameNo_;
    // 本帧的旋转文字缓存计数（stats 里暴露，也用来判断改造是否有收益）
    //
    // 调试陷阱（读这个计数前务必先看这条）：
    //   1. 这两个计数**必须每帧清零**。忘了清会让第二帧读到第一帧残留的
    //      builds=6，看起来像"缓存没生效"，实际是计数器没归零。
    //   2. 内容完全不变的第二帧，rotHits 与 rotBuilds **同时为 0** 是正常的，
    //      不是缓存坏了：指令哈希命中 ⇒ buildPrim 整段跳过 ⇒ emitText 根本没跑。
    //      想看命中率，必须让指令哈希发生变化（最省事的是只改颜色 —— T3 的键里
    //      不含颜色，所以几何块会全部命中）。
    lastRotHits_ = 0;
    lastRotBuilds_ = 0;

    // T2：先把本帧要重建的文字字形并行栅格化进图集，下面这个循环里就是纯命中查表。
    prewarmGlyphs(list);

    // 图集坐标代际：clear() / 重打包 / 淘汰都会搬动或作废字形坐标，而 Prim 里烘的是
    // "源矩形"（图集内的绝对坐标）。跨帧复用只比对指令哈希，不比图集布局，所以代际一变
    // 就必须把上一帧攒下的 Prim 全部作废重建 —— 否则会把邻字的覆盖率当本字画出来，
    // 显示上就是整片文字"花屏"（GraphicsView 缩放到新字号时最容易踩到）。
    //
    // 只清 prevHashes_ + 标未就绪，**不能动 hashes_**：本帧的哈希还要逐条写进去，
    // 清空后再按下标写就是越界。
    if (atlas_.generation() != atlasGeneration_) {
        atlasGeneration_ = atlas_.generation();
        prevHashes_.clear();
        for (Prim& p : prims_) p.ready = false;
    }

    // 组透明的配对：Push/Pop 在指令流里是成对的，这里一次扫描把配对写进 Prim
    std::vector<size_t> openGroups;

    for (size_t i = 0; i < n; ++i) {
        if (renderStopRequested()) return;
        const DrawCmd& cmd = list.cmds[i];

        // 组透明标记：没有像素，只维护配对
        if (cmd.type == CmdType::PushOpacity || cmd.type == CmdType::PopOpacity) {
            Prim& p = prims_[i];
            p.ready = true;
            p.type = cmd.type;
            p.opacity = cmd.opacity;
            p.pair = 0;
            p.layer = nullptr;
            p.fbCount = 0;
            p.contours.clear();
            p.glyphs.clear();
            if (cmd.type == CmdType::PushOpacity) {
                openGroups.push_back(i);
            } else if (!openGroups.empty()) {
                const size_t b = openGroups.back();
                openGroups.pop_back();
                prims_[b].pair = i;
                p.pair = b;
            }
            hashes_[i] = 0;
            continue;
        }

        if (cmd.type == CmdType::Layer) {
            // 图层不走普通哈希复用：要么内容没变（blit），要么重建，要么本帧降级
            Prim& p = prims_[i];
            p.ready = true;
            p.type = cmd.type;
            p.rect = cmd.rect;
            p.clip = cmd.clip;
            p.bounds = cmd.rect;
            p.contours.clear();
            p.glyphs.clear();
            p.fbBegin = 0;
            p.fbCount = 0;
            // 图层也可能被圆角裁剪（卡片自己开了图层又被父级 clipRoundRect）：
            // 遮罩要在 blit 时生效，否则角上会顶出一块方形
            p.roundCount = cmd.roundCount;
            for (int k = 0; k < 2; ++k) p.rounds[k] = cmd.rounds[k];
            p.pathClip = cmd.pathClip;
    p.mask = cmd.mask;
            resolveMasks(p);
            p.layer = prepareLayer(cmd, format, gamma);
            if (!p.layer && cmd.layer) {
                // 预算不够 / 内存不够：这层本帧没有可用位图，把子指令就地画。
                // 成本等于"完全不开图层"的那一份，而不是把 150 ms 全压进一帧。
                p.fbBegin = fallbackPrims_.size();
                for (const DrawCmd& sc : cmd.layer->cmds) {
                    Prim sp;
                    buildPrim(sc, sp);
                    sp.ready = true;
                    fallbackPrims_.push_back(std::move(sp));
                }
                p.fbCount = fallbackPrims_.size() - p.fbBegin;
                ++lastLayerFallback_;
            }
            hashes_[i] = 0;  // 图层不吃普通复用路径
            continue;
        }

        const uint64_t h = hashCmd(cmd);
        hashes_[i] = h;

        Prim& p = prims_[i];
        if (p.ready && p.type != CmdType::Layer && i < prevHashes_.size() && prevHashes_[i] == h) {
            // 命中也要更新遮罩的在用帧，防止本次剪枝释放工作线程即将读取的像素。
            if (p.cm.count) resolveMasks(p);
            ++lastReused_;
            continue;
        }
        buildPrim(cmd, p);
        p.layer = nullptr;
        p.fbCount = 0;
        p.ready = true;
        ++lastRebuilt_;
    }

    // 组透明的"整组包围盒"：每个 PushOpacity 记下自己内容（含嵌套组）的真实覆盖范围。
    // 没有它就得以"每个 tile 都派发一次组"的方式工作 —— 2000 个 2x2 的小组要派发 40 遍，
    // 每遍都要 makeBrush / 裁剪求交，即使那一块根本没有这组的像素。
    computeGroupBounds();
    if (atlas_.generation() != atlasGeneration_) {
        // 兜底：本帧 build 过程中又装进新字形（预热没覆盖到的路径），前面重建过的 Prim
        // 源矩形已经旧了。全部标记未就绪，下一帧重建；哪怕多算一帧，也不能把错位的像素画上去。
        // 同样只清 prevHashes_（本帧哈希已经写完，留着供下一帧比对）。
        atlasGeneration_ = atlas_.generation();
        prevHashes_.clear();
        for (Prim& p : prims_) p.ready = false;
    }

    pruneMasks();
    pruneLayers();
    pruneRotBlocks();
}

// ---- T2：字形缓存预热 ----
//
// 为什么要它：`prepare()` 是单线程顺序循环，遇到图集里没有的字形就当场"取轮廓 → 吸附 →
// 扫描线覆盖率"。一屏中文 498 个字形、35~53 µs/字形，首帧 prepare 要 18~30 ms，
// 表现就是"新字号/新页面第一次出现时卡一下"。
//
// 拆法：栅格化那一段（GlyphAtlas::rasterizeGlyph）不碰图集、只读引擎缓存，可以并行；
// 装图集（shelf packing + 像素拷贝）占时极少，留在主线程。于是这条链变成
// "收集 key → 主线程预填 advance → 并行栅格化 → 按 key 升序串行装入"。
//
// 两个要点：
//   1) 只收集"本帧会重建"的指令。整条 Prim 原样复用的指令不重取字形，复用的帧不付这份成本。
//   2) 装入必须按 key 升序。并行完成顺序随线程调度变化，若按完成顺序装，图集内部坐标就会
//      随调度漂移，GlyphPlacement 的源矩形跟着变（像素内容一样，但 repack 时序会带来偶发差异）。
//      排好序再装，图集布局与串行版本逐字节相同。
//
// 相位（phase）只能从排版结果里拿：它是亚像素 pen 位置量化出来的，不能靠"落笔点在哪儿"反推。
// 排版本身有 LayoutCache（带 mutex），所以这里多跑一遍排版几乎不花钱，第二遍直接命中。
void Renderer::prewarmGlyphs(const DisplayList& list) {
    constexpr int kMinPrewarm = 24;  // 少于这么多字形，起线程池不划算

    // 开关（默认开）：NAKEDUI_GLYPH_PREWARM=0 关掉。留给 A/B 对照，线上出问题也能一键回退。
    static const bool prewarmOff = [] {
        const char* v = std::getenv("NAKEDUI_GLYPH_PREWARM");
        return v != nullptr && v[0] == '0';
    }();
    if (prewarmOff) return;

    FontEngine* fe = fontEngine();
    if (!fe) return;

    std::vector<GlyphKey> keys;
    for (size_t i = 0; i < list.cmds.size(); ++i) {
        if (renderStopRequested()) return;
        const DrawCmd& cmd = list.cmds[i];
        if (cmd.type != CmdType::Text && cmd.type != CmdType::RichText) continue;
        if (prims_[i].ready && i < prevHashes_.size() && prevHashes_[i] == hashCmd(cmd)) continue;
        if (cmd.type == CmdType::Text) {
            // 任意角度走"取轮廓 → 旋转 → 当填充路径画"，根本不经过图集
            if (std::fabs(cmd.angle) > 0.01f) continue;
            collectTextGlyphKeys(cmd, keys);
        } else {
            collectRichTextGlyphKeys(cmd, keys);
        }
    }
    if (keys.size() < static_cast<size_t>(kMinPrewarm)) return;

    std::sort(keys.begin(), keys.end());
    keys.erase(std::unique(keys.begin(), keys.end()), keys.end());

    // 已经在图集里的不用再算
    size_t kept = 0;
    for (const GlyphKey& k : keys) {
        if (!atlas_.contains(k.font, k.glyph, k.phase)) keys[kept++] = k;
    }
    keys.resize(kept);
    if (keys.size() < static_cast<size_t>(kMinPrewarm)) return;

    // TtfFontEngine::outline() 内部会取 advance，而 advanceCache 是无锁 unordered_map：
    // 先在主线程把它们全部填进缓存，并行阶段就只剩命中读，不再有并发写。
    for (const GlyphKey& k : keys) fe->advance(k.font, k.glyph);

    std::vector<GlyphAtlas::Raster> rasters(keys.size());
    const int count = static_cast<int>(keys.size());
    auto work = [&keys, &rasters](int i) {
        const GlyphKey& k = keys[static_cast<size_t>(i)];
        GlyphAtlas::rasterizeGlyph(k.font, k.glyph, k.phase, rasters[static_cast<size_t>(i)]);
    };
    TaskScheduler* scheduler = effectiveScheduler();
    if (scheduler != nullptr) {
        scheduler->parallelFor(count, work);
    } else {
        for (int i = 0; i < count; ++i) work(i);
    }

    for (size_t i = 0; i < keys.size(); ++i) {
        const GlyphKey& k = keys[i];
        atlas_.insertRaster(k.font, k.glyph, k.phase, std::move(rasters[i]));
    }
}

void Renderer::collectTextGlyphKeys(const DrawCmd& cmd, std::vector<GlyphKey>& out) {
    FontSpec spec;
    spec.family = cmd.family;
    spec.pointSize = cmd.pointSize;
    spec.bold = cmd.bold;
    spec.italic = cmd.italic;
    spec.axes = cmd.axes;

    const Font font(spec, cmd.scale);
    if (!font.valid()) return;

    const bool wrap = (cmd.textFlags & TextWordWrap) != 0;
    const bool vertical = (cmd.textFlags & TextVertical) != 0;
    const TextLayout layout = vertical ? layoutTextVertical(cmd.text, font, wrap ? cmd.rect.h : -1, wrap)
                                       : layoutText(cmd.text, font, wrap ? cmd.rect.w : -1, wrap);
    for (const TextLine& line : layout.lines) {
        for (const PlacedGlyph& g : line.glyphs) {
            out.push_back(GlyphKey{font.id(), g.glyph, g.sp & 3});
        }
    }
}

void Renderer::collectRichTextGlyphKeys(const DrawCmd& cmd, std::vector<GlyphKey>& out) {
    if (cmd.spans.empty()) return;

    std::vector<TextSpan> spans;
    std::vector<Font> fonts;
    spans.reserve(cmd.spans.size());
    fonts.reserve(cmd.spans.size());
    for (const RichTextSpan& rs : cmd.spans) {
        FontSpec spec;
        spec.family = rs.family;
        spec.pointSize = rs.pointSize;
        spec.bold = rs.bold;
        spec.italic = rs.italic;
        spec.axes = rs.axes;
        TextSpan ts;
        ts.text = rs.text;
        ts.color = rs.color;
        ts.font = spec;
        spans.push_back(std::move(ts));
        fonts.emplace_back(spec, cmd.scale);
    }

    const bool wrap = (cmd.textFlags & TextWordWrap) != 0;
    const RichTextLayout layout = layoutRichText(spans, cmd.scale, wrap ? cmd.rect.w : -1, wrap);
    for (const RichLine& line : layout.lines) {
        for (const RichGlyph& g : line.glyphs) {
            const std::size_t si = static_cast<std::size_t>(g.span);
            if (si >= fonts.size()) continue;
            out.push_back(GlyphKey{fonts[si].id(), g.glyph, g.sp & 3});
        }
    }
}

void Renderer::computeGroupBounds() {
    // 反向扫一遍：栈里放"还没闭合的组"正在累积的包围盒。
    // 组的包围盒 = 组内所有图元 bounds∩clip 的并集，再并上嵌套子组自己的包围盒。
    std::vector<Rect> acc;
    acc.reserve(8);
    for (size_t i = prims_.size(); i-- > 0;) {
        Prim& p = prims_[i];
        if (!p.ready) continue;
        if (p.type == CmdType::PopOpacity) {
            // 只有真正配对的 Pop 才压栈：判据是"双向 pair 自洽"（索引 0 也是合法的组起点，
            // 不能拿 pair==0 当"没有配对"的哨兵）
            if (p.pair >= i || prims_[p.pair].type != CmdType::PushOpacity ||
                prims_[p.pair].pair != i)
                continue;
            acc.push_back(Rect());
            continue;
        }
        if (p.type == CmdType::PushOpacity) {
            Rect g;
            if (!acc.empty()) {
                g = acc.back();
                acc.pop_back();
            }
            p.bounds = g;
            if (!acc.empty() && !g.isEmpty()) {
                acc.back() = acc.back().isEmpty() ? g : acc.back().united(g);
            }
            continue;
        }
        if (acc.empty()) continue;
        const Rect r = p.bounds.intersected(p.clip);
        if (r.isEmpty()) continue;
        acc.back() = acc.back().isEmpty() ? r : acc.back().united(r);
    }
}

// ---------------------------------------------------------------- 图层缓存

const Renderer::Layer* Renderer::prepareLayer(const DrawCmd& cmd, PixelFormat format, bool gamma) {
    if (!cmd.layer || cmd.rect.w <= 0 || cmd.rect.h <= 0) return nullptr;

    const EngineConfig& cfg = engineConfig();
    Layer& L = layers_[cmd.layerId];
    L.seenFrame = frameNo_;

    // 内容哈希：子列表每一条指令 + 尺寸/格式
    Hasher h;
    h.mixRect(cmd.rect);
    h.mixI32(cmd.rect.w);
    h.mixI32(cmd.rect.h);
    h.mixU32(static_cast<uint32_t>(format));
    // 全局渲染开关也算内容：gamma 变了层里的像素就不对了，必须失效重建
    h.mixU32(gamma ? 1u : 0u);
    h.mix(static_cast<uint64_t>(engineConfig().rasterAlgorithm));
    for (const DrawCmd& sc : cmd.layer->cmds) h.mix(hashCmd(sc));
    const uint64_t hh = h.h;

    if (L.valid && L.hash == hh && L.format == format && L.w == cmd.rect.w && L.h == cmd.rect.h) {
        ++lastLayerBlits_;  // 命中：这一层本帧只做一次 blit
        return &L;
    }

    // ---- 需要重建：先看预算 ----
    const bool sameSize = (L.w == cmd.rect.w && L.h == cmd.rect.h && L.format == format);
    const bool hasOldPixels = L.valid && sameSize && !L.pixels.empty();

    // 每帧建层数上限：显式配的 count 与自适应值取小；只配了毫秒预算就用自适应值
    int cap = cfg.layerRebuildMaxPerFrame;
    if (cfg.layerRebuildBudgetMs > 0.0) {
        cap = (cap > 0) ? std::min(cap, layerAdaptiveCap_) : layerAdaptiveCap_;
    }
    const bool overCount = cap > 0 && layerBudgetUsed_ >= cap;

    // 内存准入：这一层放不下就不建（阀门，不是策略）
    const size_t needBytes = static_cast<size_t>(cmd.rect.w) * static_cast<size_t>(cmd.rect.h) * sizeof(uint32_t);
    bool overMemory = false;
    if (cfg.layerMemoryBudgetBytes > 0 && !sameSize) {
        size_t used = 0;
        for (const auto& kv : layers_) used += kv.second.pixels.size() * sizeof(uint32_t);
        overMemory = (used + needBytes) > cfg.layerMemoryBudgetBytes;
    }

    if (overCount || overMemory) {
        if (hasOldPixels) {
            // 有旧内容：本帧先 blit 旧的（几帧后才追上真实内容），代价 ≈ 一次拷贝
            ++lastLayerDeferredStale_;
            return &L;
        }
        // 冷的、还没建过：交给上层走"就地直绘"
        return nullptr;
    }

    // 建 prim 很便宜，但会碰字形图集（插入字形），必须留在单线程的 prepare 里；
    // 真正贵的"把像素画出来"推迟到 flushPendingLayers()，那里可以并行。
    L.w = cmd.rect.w;
    L.h = cmd.rect.h;
    L.format = format;
    L.hash = hh;
    L.valid = true;

    L.prims.resize(cmd.layer->cmds.size());
    for (size_t i = 0; i < cmd.layer->cmds.size(); ++i) {
        Prim& p = L.prims[i];
        p = Prim{};
        buildPrim(cmd.layer->cmds[i], p);
        p.layer = nullptr;
        p.ready = true;
    }
    L.pending = true;
    pendingLayers_.push_back(&L);

    ++layerBudgetUsed_;
    ++lastLayerRebuilds_;
    return &L;
}

// 只画像素：prims 已就绪，写自己的 pixels，不碰图集 → 可多线程
void Renderer::rasterizeLayerPixels(Layer& L, bool gamma) const {
    L.pixels.assign(static_cast<size_t>(L.w) * static_cast<size_t>(L.h), 0u);

    Surface s;
    s.width = L.w;
    s.height = L.h;
    s.stride = L.w;
    s.format = L.format;
    s.pixels = L.pixels.data();
    s.clip = Rect(0, 0, L.w, L.h);

    for (const Prim& p : L.prims) {
        if (!p.ready) continue;
        if (p.bounds.intersected(s.clip).isEmpty()) continue;
        drawPrim(p, s, gamma);
    }

    // 全不透明就不必逐像素合成：blit 直接 memcpy
    L.opaque = true;
    for (uint32_t px : L.pixels) {
        if ((px >> 24) != 255u) {
            L.opaque = false;
            break;
        }
    }
}

void Renderer::flushPendingLayers(bool gamma) {
    if (pendingLayers_.empty()) return;

    const EngineConfig& cfg = engineConfig();
    TaskScheduler* scheduler = effectiveScheduler();
    const double t0 = nui::nowMs();

    const int n = static_cast<int>(pendingLayers_.size());
    // 一层内部是逐条指令顺序画的，层与层之间完全独立——按层并行，天然无锁
    if (scheduler && n >= 2 && cfg.multithreaded) {
        scheduler->parallelFor(n, [this, gamma](int i) { rasterizeLayerPixels(*pendingLayers_[i], gamma); });
    } else {
        for (Layer* L : pendingLayers_) rasterizeLayerPixels(*L, gamma);
    }

    const double ms = nui::nowMs() - t0;
    lastLayerMs_ = ms;
    layerBudgetSpentMs_ += ms;

    // 自适应：预算按"上一帧实测"回灌成层数上限。
    // 初值是 256（≈不限）——并行建层已经把第一帧压到几毫秒，先建完比拖几帧更划算；
    // 只有实测确实超预算时，才按比例收紧，让下一波批量失效分摊到多帧。
    if (cfg.layerRebuildBudgetMs > 0.0) {
        const double budget = cfg.layerRebuildBudgetMs;
        if (ms > budget) {
            const int next = static_cast<int>(static_cast<double>(layerAdaptiveCap_) * (budget / ms) * 0.85);
            layerAdaptiveCap_ = std::clamp(next, 1, 256);
        } else if (ms < budget * 0.5) {
            layerAdaptiveCap_ = std::min(256, layerAdaptiveCap_ * 2);
        }
    }

    for (Layer* L : pendingLayers_) L->pending = false;
    pendingLayers_.clear();
}

void Renderer::pruneLayers() {
    // 本帧没被用到的图层（控件滚出视口/被删除）立刻释放，内存不随时间增长
    size_t bytes = 0;
    for (auto it = layers_.begin(); it != layers_.end();) {
        if (it->second.seenFrame != frameNo_) {
            it = layers_.erase(it);
            continue;
        }
        bytes += it->second.pixels.size() * sizeof(uint32_t);
        ++it;
    }
    lastLayerBytes_ = bytes;
}

void Renderer::pruneRotBlocks() {
    // 旋转字形缓存（T3）的剪枝。两条规则，都是"只删确实没人用的"：
    //   1) 本帧没有任何 Prim 引用（use_count == 1 说明只有缓存表持有）
    //   2) 总量超预算时，按 frame 从旧到新删同一条件下最久没用的
    // 因为 Prim 里存的是 shared_ptr，即便这里判断有偏差也不会出现悬垂指针，
    // 最多是一块内存晚一帧回收。
    size_t bytes = 0;
    for (const auto& kv : rotBlocks_) {
        bytes += static_cast<size_t>(kv.second->w) * static_cast<size_t>(kv.second->h);
    }
    // 预算按"块像素数 × 1 字节"算（8 位覆盖率）。32 MB 够放三万个 32×32 字形块。
    static constexpr size_t kBudget = 32u << 20;
    if (bytes <= kBudget && rotBlocks_.size() <= 4096) {
        // 快路径：不超预算就只做"帧淘汰"，但每帧全表扫一遍不划算，隔帧再扫。
        if ((frameNo_ & 1u) != 0u) {
            lastRotBytes_ = bytes;
            return;
        }
    }
    for (auto it = rotBlocks_.begin(); it != rotBlocks_.end();) {
        const RotBlock& b = *it->second;
        const bool dead = it->second.use_count() == 1 && b.frame < frameNo_;
        if (dead && (bytes > kBudget || b.frame + 2 < frameNo_)) {
            bytes -= static_cast<size_t>(b.w) * static_cast<size_t>(b.h);
            it = rotBlocks_.erase(it);
            continue;
        }
        ++it;
    }
    lastRotBytes_ = bytes;
}

void Renderer::buildPrim(const DrawCmd& cmd, Prim& p) {
    p.type = cmd.type;
    p.rect = cmd.rect;
    p.clip = cmd.clip;
    p.color = cmd.color;
    p.radius = cmd.radius;
    p.thickness = cmd.thickness;
    p.p0 = cmd.p0;
    p.p1 = cmd.p1;
    p.brush = cmd.brush;
    p.roundCount = cmd.roundCount;
    for (int i = 0; i < 2; ++i) p.rounds[i] = cmd.rounds[i];
    p.pathClip = cmd.pathClip;
    p.mask = cmd.mask;
    p.blend = cmd.blend;
    p.fillRule = cmd.fillRule;
    p.independentPaths = cmd.independentPaths;
    p.contours.clear();
    p.glyphs.clear();
    p.glyphImages.clear();
    p.colorLayers.clear();
    p.covBlocks.clear();
    // 亚像素几何：精确几何与覆盖盒一起带过来。覆盖盒（p.rect/p.bounds）参与剔除，
    // 精确几何（p.rf/p0f/p1f）参与建轮廓 —— 两者分工，谁也不替谁兜底。
    p.sub = cmd.subpixel;
    p.rf = cmd.rf;
    p.p0f = cmd.p0f;
    p.p1f = cmd.p1f;
    resolveMasks(p);

    switch (cmd.type) {
    case CmdType::Line: {
        if (cmd.subpixel) {
            // 浮点端点的斜线：包围盒按半线宽外扩（45° 时投影最长，取满 t 就够）
            const float t = std::max(0.5f, cmd.thickness);
            const float x0 = std::min(cmd.p0f.x, cmd.p1f.x) - t;
            const float y0 = std::min(cmd.p0f.y, cmd.p1f.y) - t;
            const float x1 = std::max(cmd.p0f.x, cmd.p1f.x) + t;
            const float y1 = std::max(cmd.p0f.y, cmd.p1f.y) + t;
            p.bounds = coveringRect(RectF(x0, y0, x1 - x0, y1 - y0));
            // 半宽下限 0.125（G8）：0.5px 线画出半覆盖；0.25 以下没意义
            p.contours = makeLineContour(cmd.p0f, cmd.p1f, std::max(0.25f, cmd.thickness));
            break;
        }
        const int t = thicknessOf(cmd.thickness) + 2;
        const int x0 = std::min(cmd.p0.x, cmd.p1.x) - t;
        const int y0 = std::min(cmd.p0.y, cmd.p1.y) - t;
        p.bounds = Rect(x0, y0, std::abs(cmd.p1.x - cmd.p0.x) + 2 * t, std::abs(cmd.p1.y - cmd.p0.y) + 2 * t);
        if (cmd.p0.y != cmd.p1.y && cmd.p0.x != cmd.p1.x) {
            p.contours = makeLineContour(cmd.p0, cmd.p1, static_cast<float>(thicknessOf(cmd.thickness)));
        }
        break;
    }
    case CmdType::Text:
        p.bounds = cmd.rect;
        emitText(cmd, p);
        break;

    case CmdType::RichText:
        p.bounds = cmd.rect;
        emitRichText(cmd, p);
        break;

    case CmdType::Image:
        p.image = cmd.image;
        p.srcRect = cmd.srcRect;
        p.imageAlpha = cmd.imageAlpha;
        p.quality = cmd.quality;
        p.localRect = cmd.localRect;
        p.xform = cmd.xform;
        p.hasXform = cmd.hasXform;
        p.bounds = cmd.rect;
        break;

    case CmdType::NinePatch:
        p.image = cmd.image;
        p.srcRect = cmd.srcRect;
        p.imageAlpha = cmd.imageAlpha;
        p.quality = cmd.quality;
        p.insets = cmd.insets;
        p.bounds = cmd.rect;
        break;

    case CmdType::BackdropBlur: {
        // 屏障型指令：几何就是这块矩形本身。圆角放在 rounds[0]（渲染端按它建覆盖率），
        // 模糊量与不透明度单独记，避免和"卡片投影"那组字段混淆。
        if (cmd.rect.w <= 0 || cmd.rect.h <= 0 || !(cmd.shBlur > 0.f)) break;
        p.bounds = cmd.rect;
        p.blurRadius = cmd.shBlur;
        p.imageAlpha = cmd.imageAlpha;
        p.roundCount = 1;
        p.rounds[0].rect = cmd.rect;
        p.rounds[0].radius = cmd.radius;
        p.rounds[0].corners = cmd.corners;
        break;
    }

    case CmdType::Shadow: {
        // 形状 = 卡片矩形向外扩 spread（内阴影不扩），再模糊。遮罩按"形状尺寸+圆角+模糊"
        // 缓存：一张卡片跑动画时尺寸不变，就只在第一帧算一次，之后每帧只是一次 blit。
        if (cmd.rect.w <= 0 || cmd.rect.h <= 0) break;
        const int sp = cmd.shInset ? 0 : static_cast<int>(std::lround(cmd.shSpread));
        const int sw = cmd.rect.w + 2 * sp;
        const int sh = cmd.rect.h + 2 * sp;
        if (sw <= 0 || sh <= 0) break;
        const float rad = std::max(0.f, (cmd.corners.uniform() ? cmd.radius : cmd.corners.maxRadius()) + static_cast<float>(sp));
        const int dx = static_cast<int>(std::lround(cmd.shDx));
        const int dy = static_cast<int>(std::lround(cmd.shDy));
        p.shadow = shadowMaskFor(sw, sh, rad, cmd.shBlur, dx, dy, cmd.shInset);
        if (!p.shadow) break;
        if (cmd.shInset) {
            p.shadowAt = Point(cmd.rect.x, cmd.rect.y);
        } else {
            // spread 那次外扩已经把 pad 吃进形状尺寸里，落点再退回来
            p.shadowAt = Point(cmd.rect.x - sp - p.shadow->pad + dx, cmd.rect.y - sp - p.shadow->pad + dy);
        }
        p.bounds = Rect(p.shadowAt.x, p.shadowAt.y, p.shadow->w, p.shadow->h);
        break;
    }

    case CmdType::FillRoundRect:
        p.bounds = cmd.rect;
        p.contours = cmd.subpixel ? makeRoundRectContour(cmd.rf, cmd.effectiveCorners())
                                  : makeRoundRectContour(cmd.rect, cmd.effectiveCorners());
        break;

    case CmdType::FillEllipse:
        p.bounds = cmd.rect;
        if (cmd.subpixel) {
            // 浮点下半径不再固定，弧段数按"较大半径"挑：弦高误差 < 0.25px 的老准则
            const float rmax = std::max(cmd.rf.w, cmd.rf.h) * 0.5f;
            int seg = arcSegmentsFor(rmax) * 4;
            if (seg < 12) seg = 12;
            if (seg > 96) seg = 96;
            p.contours = makeEllipseContour(cmd.rf, seg);
        } else {
            p.contours = makeEllipseContour(cmd.rect);
        }
        break;

    case CmdType::FillRect:
        if (cmd.subpixel) {
            p.bounds = cmd.rect;
            p.contours = makeRectContour(cmd.rf);
        } else {
            p.bounds = cmd.rect;
        }
        break;

    case CmdType::StrokeRect:
        p.bounds = cmd.rect;
        if (cmd.subpixel) {
            // 描边也走轮廓：浮点矩形不能拆成四条矩形带（缝在 0.5 偏移下会露）。
            // 波段**跨在边界上**（外扩 hw / 内缩 hw），与 SVG/PDF/AGG 的中心线口径一致；
            // 整数版仍是"往里画"，那是 golden 基线锁住的历史行为，两者各自自洽。
            const float hw = std::max(0.125f, cmd.thickness * 0.5f);
            const RectF outer{cmd.rf.x - hw, cmd.rf.y - hw, cmd.rf.w + 2 * hw, cmd.rf.h + 2 * hw};
            p.bounds = coveringRect(outer);
            Contours oc = makeRectContour(outer);
            if (cmd.rf.w > 2 * hw && cmd.rf.h > 2 * hw) {
                Contours ic = makeRectContour(cmd.rf.adjusted(hw, hw, hw, hw));
                p.contours = makeRing(std::move(oc), std::move(ic));
            } else {
                p.contours = std::move(oc);  // 形状比线宽还窄：整块涂满
            }
        }
        break;

    case CmdType::FillPath: {
        if (!cmd.path || cmd.path->empty()) break;
        const PathData& pd = *cmd.path;
        p.contours.resize(pd.counts.size());
        size_t at = 0;
        // 落点可以是浮点（G3）：PDF 每页 CTM 带小数时这里就是那半个像素的入口
        const float ox = cmd.subpixel ? cmd.p0f.x : static_cast<float>(cmd.p0.x);
        const float oy = cmd.subpixel ? cmd.p0f.y : static_cast<float>(cmd.p0.y);
        for (size_t i = 0; i < pd.counts.size(); ++i) {
            const int n = pd.counts[i];
            std::vector<PointF>& c = p.contours[i];
            c.resize(static_cast<size_t>(n));
            for (int k = 0; k < n; ++k) c[static_cast<size_t>(k)] = PointF{pd.pts[at + k].x + ox, pd.pts[at + k].y + oy};
            at += static_cast<size_t>(n);
        }
        p.bounds = cmd.subpixel ? coveringRect(RectF(pd.bounds.x + ox, pd.bounds.y + oy,
                                                    static_cast<float>(pd.bounds.w), static_cast<float>(pd.bounds.h)))
                                : pd.bounds.translated(cmd.p0);
        break;
    }

    case CmdType::StrokeRoundRect: {
        p.bounds = cmd.rect;
        const Corners oc = cmd.effectiveCorners();
        if (cmd.subpixel) {
            // 中心线口径：波段跨在边界上（外扩 hw / 内缩 hw），与 SVG/PDF/AGG 一致
            const float hw = std::max(0.125f, cmd.thickness * 0.5f);
            const RectF outer{cmd.rf.x - hw, cmd.rf.y - hw, cmd.rf.w + 2 * hw, cmd.rf.h + 2 * hw};
            p.bounds = coveringRect(outer);
            Contours o = makeRoundRectContour(outer, oc.shrunk(-hw));
            if (cmd.rf.w > 2 * hw && cmd.rf.h > 2 * hw) {
                Contours i = makeRoundRectContour(cmd.rf.adjusted(hw, hw, hw, hw), oc.shrunk(hw));
                p.contours = makeRing(std::move(o), std::move(i));
            } else {
                p.contours = std::move(o);
            }
            break;
        }
        const int t = thicknessOf(cmd.thickness);
        Contours outer = makeRoundRectContour(cmd.rect, oc);
        Contours inner = makeRoundRectContour(cmd.rect.adjusted(t, t, t, t), oc.shrunk(static_cast<float>(t)));
        p.contours = makeRing(std::move(outer), std::move(inner));
        break;
    }

    case CmdType::StrokeEllipse: {
        p.bounds = cmd.rect;
        if (cmd.subpixel) {
            // 中心线口径：椭圆环跨在边界上（外扩 hw / 内缩 hw）
            const float hw = std::max(0.125f, cmd.thickness * 0.5f);
            const RectF outer{cmd.rf.x - hw, cmd.rf.y - hw, cmd.rf.w + 2 * hw, cmd.rf.h + 2 * hw};
            const float rmax = std::max(outer.w, outer.h) * 0.5f;
            int seg = arcSegmentsFor(rmax) * 4;
            if (seg < 12) seg = 12;
            if (seg > 96) seg = 96;
            p.bounds = coveringRect(outer);
            Contours o = makeEllipseContour(outer, seg);
            if (cmd.rf.w > 2 * hw && cmd.rf.h > 2 * hw) {
                Contours i = makeEllipseContour(cmd.rf.adjusted(hw, hw, hw, hw), seg);
                p.contours = makeRing(std::move(o), std::move(i));
            } else {
                p.contours = std::move(o);
            }
            break;
        }
        const int t = thicknessOf(cmd.thickness);
        Contours outer = makeEllipseContour(cmd.rect);
        Contours inner = makeEllipseContour(cmd.rect.adjusted(t, t, t, t));
        p.contours = makeRing(std::move(outer), std::move(inner));
        break;
    }

    default:
        p.bounds = cmd.rect;
        break;
    }
}

// ---------------------------------------------------------------- 圆角遮罩

const Renderer::Mask* Renderer::maskFor(const Rect& r, float radius) {
    if (r.isEmpty() || radius <= 0.f) return nullptr;
    // 半径量化到 0.25 设备像素：1.25/1.5 缩放下的浮点抖动不该打散缓存
    const uint32_t rq = static_cast<uint32_t>(radius * 4.f + 0.5f);
    const uint64_t key = static_cast<uint64_t>(static_cast<uint32_t>(r.w)) |
                         (static_cast<uint64_t>(static_cast<uint32_t>(r.h)) << 20) |
                         (static_cast<uint64_t>(rq) << 42);
    auto it = masks_.find(key);
    if (it != masks_.end()) {
        it->second.frame = frameNo_;
        return &it->second;
    }
    Mask m;
    m.w = r.w;
    m.h = r.h;
    m.radius = radius;
    m.frame = frameNo_;
    makeRoundRectMask(r.w, r.h, radius, m.bits);
    auto res = masks_.emplace(key, std::move(m));
    return &res.first->second;
}

const Renderer::Mask* Renderer::maskFor(const Rect& r, const Corners& corners) {
    if (corners.uniform()) return maskFor(r, corners.tl);
    if (r.isEmpty() || corners.empty()) return nullptr;
    // 键：尺寸 | 四角各量化到 0.25 设备像素（与单半径同一量化，uniform 不至于撞键）
    auto q = [](float v) { return static_cast<uint64_t>(static_cast<uint32_t>(v * 4.f + 0.5f)) & 0xFFFFu; };
    const uint64_t key = static_cast<uint64_t>(static_cast<uint32_t>(r.w)) |
                         (static_cast<uint64_t>(static_cast<uint32_t>(r.h)) << 20) |
                         (q(corners.tl) << 40) | (q(corners.tr) << 48) | (q(corners.br) << 56) |
                         (q(corners.bl) << 4) | (uint64_t{1} << 63);
    auto it = masks_.find(key);
    if (it != masks_.end()) {
        it->second.frame = frameNo_;
        return &it->second;
    }
    Mask m;
    m.w = r.w;
    m.h = r.h;
    m.frame = frameNo_;
    makeRoundRectMask(r.w, r.h, corners, m.bits);
    auto res = masks_.emplace(key, std::move(m));
    return &res.first->second;
}

void Renderer::resolveMasks(Prim& p) {
    p.cm = ClipMask{};
    for (int i = 0; i < p.roundCount && i < 2; ++i) {
        const RoundClip& rc = p.rounds[i];
        if (rc.isEmpty()) continue;
        const Mask* m = maskFor(rc.rect, rc.effectiveCorners());
        if (!m) continue;
        const int at = p.cm.count;
        p.cm.bits[at] = m->bits.data();
        p.cm.stride[at] = m->w;
        p.cm.ox[at] = rc.rect.x;
        p.cm.oy[at] = rc.rect.y;
        p.cm.count = at + 1;
    }
    // 路径裁剪作为最后一层：与圆角层相乘，语义等价于"先裁圆角再裁路径"
    if (p.pathClip.valid() && p.cm.count < 3) {
        const Mask* m = maskForPath(p.pathClip);
        if (m) {
            const int at = p.cm.count;
            p.cm.bits[at] = m->bits.data();
            p.cm.stride[at] = m->w;
            p.cm.ox[at] = p.pathClip.bounds.x;
            p.cm.oy[at] = p.pathClip.bounds.y;
            p.cm.count = at + 1;
        }
    }
    // 软遮罩（S5）固定在最后一层：它乘的是"已经裁完的内容"，与 CSS/SVG 的
    // mask 语义一致（mask 作用在 clip 之后）。四层都满了就放弃遮罩——宁可少遮，
    // 不可把别的层的覆盖率挤掉。
    if (p.mask.valid() && p.cm.count < ClipMask::kMaxLayers) {
        const Mask* m = maskForSpec(p.mask);
        if (m) {
            const int at = p.cm.count;
            p.cm.bits[at] = m->bits.data();
            p.cm.stride[at] = m->w;
            p.cm.ox[at] = p.mask.rect.x;
            p.cm.oy[at] = p.mask.rect.y;
            p.cm.count = at + 1;
        }
    }
}

// 软遮罩覆盖率（S5）：把 MaskSpec 铺成一张 8 位覆盖率图。
//   * 渐变遮罩：逐像素取 stop 插值后的 alpha（线性/径向/扫描都由 sampleGradient 统一处理）
//   * 图像遮罩：把 src 双线性缩放取样到 rect，取预乘 BGRA 的 alpha 通道
// 缓存键 = 矩形 + 渐变参数（或图片指针+源矩形）。遮罩是"低频"对象（一张卡片一层），
// 建一次能用一整帧甚至跨帧，所以逐像素算不算热点。
const Renderer::Mask* Renderer::maskForSpec(const MaskSpec& spec) {
    const Rect& r = spec.rect;
    if (!spec.valid() || r.isEmpty()) return nullptr;

    if (uint64_t(r.w) * r.h > 64u*1024*1024) throw std::length_error("mask too large");
    const auto key = maskHash(spec);
    auto it = specMasks_.find(key);
    if (it != specMasks_.end()) {
        it->second.frame = frameNo_;
        return &it->second;
    }

    Mask m;
    m.w = r.w;
    m.h = r.h;
    m.radius = -2.f;  // 标记：软遮罩（排障时与圆角/路径遮罩分开）
    m.frame = frameNo_;
    m.bits.assign(static_cast<size_t>(r.w) * static_cast<size_t>(r.h), 0);

    if (spec.isImage) {
        const int iw = spec.image ? spec.image->width : 0;
        const int ih = spec.image ? spec.image->height : 0;
        if (iw <= 0 || ih <= 0 || spec.src.isEmpty()) return nullptr;
        const uint32_t* px = spec.image->pixels.data();
        // 逆映射：目标像素中心 -> 源坐标（双线性）。缩放比不整除时边缘也不会漏行。
        const float sx = static_cast<float>(spec.src.w) / static_cast<float>(r.w);
        const float sy = static_cast<float>(spec.src.h) / static_cast<float>(r.h);
        for (int y = 0; y < r.h; ++y) {
            const float v = static_cast<float>(spec.src.y) + (static_cast<float>(y) + 0.5f) * sy - 0.5f;
            int y0 = static_cast<int>(std::floor(v));
            const float fy = v - static_cast<float>(y0);
            int y1 = y0 + 1;
            y0 = y0 < spec.src.y ? spec.src.y : (y0 > spec.src.y + spec.src.h - 1 ? spec.src.y + spec.src.h - 1 : y0);
            y1 = y1 < spec.src.y ? spec.src.y : (y1 > spec.src.y + spec.src.h - 1 ? spec.src.y + spec.src.h - 1 : y1);
            if (y0 >= ih) y0 = ih - 1;
            if (y1 >= ih) y1 = ih - 1;
            uint8_t* row = m.bits.data() + static_cast<size_t>(y) * static_cast<size_t>(r.w);
            for (int x = 0; x < r.w; ++x) {
                const float u = static_cast<float>(spec.src.x) + (static_cast<float>(x) + 0.5f) * sx - 0.5f;
                int x0 = static_cast<int>(std::floor(u));
                const float fx = u - static_cast<float>(x0);
                int x1 = x0 + 1;
                x0 = x0 < spec.src.x ? spec.src.x : (x0 > spec.src.x + spec.src.w - 1 ? spec.src.x + spec.src.w - 1 : x0);
                x1 = x1 < spec.src.x ? spec.src.x : (x1 > spec.src.x + spec.src.w - 1 ? spec.src.x + spec.src.w - 1 : x1);
                if (x0 >= iw) x0 = iw - 1;
                if (x1 >= iw) x1 = iw - 1;
                const uint32_t p00 = px[static_cast<size_t>(y0) * static_cast<size_t>(iw) + static_cast<size_t>(x0)];
                const uint32_t p10 = px[static_cast<size_t>(y0) * static_cast<size_t>(iw) + static_cast<size_t>(x1)];
                const uint32_t p01 = px[static_cast<size_t>(y1) * static_cast<size_t>(iw) + static_cast<size_t>(x0)];
                const uint32_t p11 = px[static_cast<size_t>(y1) * static_cast<size_t>(iw) + static_cast<size_t>(x1)];
                const float a00 = static_cast<float>((p00 >> 24) & 0xFFu);
                const float a10 = static_cast<float>((p10 >> 24) & 0xFFu);
                const float a01 = static_cast<float>((p01 >> 24) & 0xFFu);
                const float a11 = static_cast<float>((p11 >> 24) & 0xFFu);
                const float a0 = a00 + (a10 - a00) * fx;
                const float a1 = a01 + (a11 - a01) * fx;
                const float a = a0 + (a1 - a0) * fy;
                row[x] = static_cast<uint8_t>(a <= 0.f ? 0.f : (a >= 255.f ? 255.f : a + 0.5f));
            }
        }
    } else {
        for (int y = 0; y < r.h; ++y) {
            uint8_t* row = m.bits.data() + static_cast<size_t>(y) * static_cast<size_t>(r.w);
            const float cy = static_cast<float>(r.y + y) + 0.5f;
            for (int x = 0; x < r.w; ++x) {
                const Color c = sampleGradient(spec.brush, static_cast<float>(r.x + x) + 0.5f, cy);
                row[x] = c.a;
            }
        }
    }

    // Combine every ancestor in device space.  A parent outside the current
    // rectangle contributes zero; this is the required geometric intersection
    // rather than a resize of one mask into the other.
    if (spec.parent) {
        const Mask* pm = maskForSpec(*spec.parent);
        if (!pm) return nullptr;
        for (int y = 0; y < r.h; ++y) {
            uint8_t* row = m.bits.data() + static_cast<size_t>(y) * static_cast<size_t>(r.w);
            const int py = r.y + y - spec.parent->rect.y;
            for (int x = 0; x < r.w; ++x) {
                const int px = r.x + x - spec.parent->rect.x;
                const uint8_t pv = (px >= 0 && py >= 0 && px < pm->w && py < pm->h)
                    ? pm->bits[static_cast<size_t>(py) * static_cast<size_t>(pm->w) + static_cast<size_t>(px)]
                    : 0;
                row[x] = static_cast<uint8_t>((static_cast<unsigned>(row[x]) * pv + 127u) / 255u);
            }
        }
    }

    auto res = specMasks_.emplace(key, std::move(m));
    return &res.first->second;
}

// 将祖先轮廓在最终可见区域内分别光栅化，按覆盖率相乘后只用一个裁剪槽。
// 复合遮罩只存最终交集，工作线程不再遍历裁剪链。
const Renderer::Mask* Renderer::maskForPath(const PathClip& pc) {
    const Rect& b = pc.bounds;
    if (b.isEmpty()) return nullptr;
    const bool analytic = engineConfig().rasterAlgorithm == RasterAlgorithm::AreaCoverage;
    const uint64_t key = (pc.fingerprint ? pc.fingerprint : pc.computeFingerprint())
                       ^ (analytic ? 0xfb6745cdb5859a41ULL : 0);
    auto it = masks_.find(key);
    if (it != masks_.end()) {
        it->second.frame = frameNo_;
        return &it->second;
    }

    Mask m;
    m.w = b.w;
    m.h = b.h;
    m.radius = -1.f;
    m.frame = frameNo_;
    std::vector<uint8_t> tmp;
    for (const PathClip* layer = &pc; layer; layer = layer->parent.get()) {
        Contours cs(layer->path->counts.size());
        const float ox = static_cast<float>(layer->at.x) - b.x;
        const float oy = static_cast<float>(layer->at.y) - b.y;
        size_t at = 0;
        for (size_t i = 0; i < cs.size(); ++i) {
            auto& contour = cs[i];
            contour.resize(static_cast<size_t>(layer->path->counts[i]));
            for (auto& pt : contour) {
                const auto& src = layer->path->pts[at++];
                pt = PointF{src.x + ox, src.y + oy};
            }
        }
        auto& dest = layer == &pc ? m.bits : tmp;
        if (analytic) areaCoverage(cs, Rect(0,0,b.w,b.h), dest, layer->rule);
        else Rasterizer::coverage(cs, b.w, b.h, dest, layer->rule);
        if (layer != &pc) {
            for (size_t i = 0; i < m.bits.size(); ++i)
                m.bits[i] = static_cast<uint8_t>((m.bits[i] * tmp[i] + 127) / 255);
        }
    }
    // 全零遮罩也要保留。nullptr 表示没有裁剪，会让整块内容漏出。
    return &masks_.emplace(key, std::move(m)).first->second;
}

// 阴影遮罩缓存。键 = 尺寸 + 圆角 + 模糊 + 内阴影 + 偏移。
// 外阴影的偏移不进键：它只是落点平移，模糊结果与偏移无关（dx/dy 传 0 算一份就够）。
// 量化到 1/16 设备像素：动画中间帧的浮点抖动不该把缓存打散成几十份。
const ShadowMask* Renderer::shadowMaskFor(int w, int h, float radius, float blur, int dx, int dy, bool inset) {
    if (w <= 0 || h <= 0) return nullptr;
    const uint32_t rq = static_cast<uint32_t>(std::max(0.f, radius) * 16.f + 0.5f);
    const uint32_t bq = static_cast<uint32_t>(std::max(0.f, blur) * 16.f + 0.5f);
    // 字段加起来放不进 64 位（w/h 各 14 + 圆角/模糊各 16 + 偏移各 12 + 1），直接混哈希
    uint64_t key = 1469598103934665603ull;
    const uint32_t fields[6] = {static_cast<uint32_t>(w), static_cast<uint32_t>(h), rq, bq,
                                static_cast<uint32_t>(inset ? dx + 4096 : 0),
                                static_cast<uint32_t>(inset ? dy + 4096 : 0)};
    for (uint32_t f : fields) {
        key ^= f;
        key *= 1099511628211ull;
    }
    key ^= inset ? 1ull : 0ull;
    auto it = shadowMasks_.find(key);
    if (it != shadowMasks_.end()) {
        it->second.frame = frameNo_;
        return &it->second.mask;
    }
    ShadowEntry e;
    e.frame = frameNo_;
    e.mask = inset ? makeInnerShadowMask(w, h, radius, blur, dx, dy) : makeOuterShadowMask(w, h, radius, blur);
    auto res = shadowMasks_.emplace(key, std::move(e));
    return &res.first->second.mask;
}

void Renderer::pruneMasks() {
    // 遮罩只在"尺寸变了"时才需要新的一张；总量很小（一张 300×200 约 60 KB）。
    // 这里只做兜底：超过 16 MB 就按最久未用淘汰，正常界面永远走不到这一步。
    size_t bytes = 0;
    for (const auto& kv : masks_) bytes += kv.second.bits.size();
    lastMaskBytes_ = bytes;
    // 阴影遮罩单独记账消费：一张 200×200 的软影约 40 KB，比圆角遮罩大得多，
    // 尺寸/模糊一起变（拖拽缩放）时会积得快，同样按最久未用淘汰。
    size_t sbytes = 0;
    for (const auto& kv : shadowMasks_) sbytes += kv.second.mask.alpha.size();
    lastShadowBytes_ = sbytes;
    constexpr size_t kBudget = 16u * 1024u * 1024u;
    if (sbytes > kBudget) {
        std::vector<uint64_t> sorder;
        sorder.reserve(shadowMasks_.size());
        for (const auto& kv : shadowMasks_) sorder.push_back(kv.first);
        std::sort(sorder.begin(), sorder.end(), [&](uint64_t a, uint64_t b) {
            return shadowMasks_[a].frame < shadowMasks_[b].frame;
        });
        for (uint64_t k : sorder) {
            if (sbytes <= kBudget) break;
            auto it = shadowMasks_.find(k);
            if (it == shadowMasks_.end()) continue;
            if (it->second.frame >= frameNo_) continue;  // 本帧在用的绝不能删
            sbytes -= it->second.mask.alpha.size();
            shadowMasks_.erase(it);
        }
        lastShadowBytes_ = sbytes;
    }
    // 软遮罩（S5）：渐变遮罩铺满"控件那么大的一整张"，比圆角遮罩大 1~2 个数量级
    // （长列表整屏淡出 = 一张全屏图），单独记账、单独淘汰。
    size_t mbytes = 0;
    for (const auto& kv : specMasks_) mbytes += kv.second.bits.size();
    lastSoftMaskBytes_ = mbytes;
    if (mbytes > kBudget) {
        std::vector<uint64_t> morder;
        morder.reserve(specMasks_.size());
        for (const auto& kv : specMasks_) morder.push_back(kv.first);
        std::sort(morder.begin(), morder.end(), [&](uint64_t a, uint64_t b) {
            return specMasks_[a].frame < specMasks_[b].frame;
        });
        for (uint64_t k : morder) {
            if (mbytes <= kBudget) break;
            auto it = specMasks_.find(k);
            if (it == specMasks_.end()) continue;
            if (it->second.frame >= frameNo_) continue;  // 本帧在用的绝不能删
            mbytes -= it->second.bits.size();
            specMasks_.erase(it);
        }
        lastSoftMaskBytes_ = mbytes;
    }
    if (bytes <= kBudget) return;
    std::vector<uint64_t> order;
    order.reserve(masks_.size());
    for (const auto& kv : masks_) order.push_back(kv.first);
    std::sort(order.begin(), order.end(), [&](uint64_t a, uint64_t b) {
        return masks_[a].frame < masks_[b].frame;
    });
    for (uint64_t k : order) {
        if (bytes <= kBudget) break;
        auto it = masks_.find(k);
        if (it == masks_.end()) continue;
        if (it->second.frame >= frameNo_) continue;  // 本帧在用的绝不能删
        bytes -= it->second.bits.size();
        masks_.erase(it);
    }
    lastMaskBytes_ = bytes;
}

void Renderer::uniteGlyphInk(Prim& p) {
    // 文本的"上墨范围"：字形位图 / 位图字形 / 彩色图层 / 装饰线都可能伸到 cmd.rect 外面
    // （下伸部、右伸出、斜体右倾、下划线外移）。原先 p.bounds 直接取 cmd.rect，tile 级
    // 裁剪一旦按 rect 切，伸出去的那几行/那几列在"不含 rect 的 tile"里会被整条指令跳过，
    // 于是同一份内容换个 tileSize 就少像素（docs/CANVAS-GAP.md §10.20）。这里把真实
    // 上墨范围并进 bounds，只改裁剪判断，不动任何绘制数值。
    Rect box;
    auto add = [&box](const Rect& r) {
        if (r.isEmpty()) return;
        box = box.isEmpty() ? r : box.united(r);
    };
    for (const GlyphPlacement& g : p.glyphs) add(Rect(g.x, g.y, g.w, g.h));
    for (const GlyphImagePlacement& gi : p.glyphImages) add(gi.dst);
    for (const ColorLayerPlacement& cl : p.colorLayers) add(cl.bounds);
    for (const Prim::CovBlock& cb : p.covBlocks) add(cb.dst);
    for (const DecorPlacement& d : p.decor) add(d.r);
    if (box.isEmpty()) return;
    p.bounds = p.bounds.isEmpty() ? box : p.bounds.united(box);
}

void Renderer::emitText(const DrawCmd& cmd, Prim& p) {
    FontSpec spec;
    spec.family = cmd.family;
    spec.pointSize = cmd.pointSize;
    spec.bold = cmd.bold;
    spec.italic = cmd.italic;
    spec.axes = cmd.axes;

    const Font font(spec, cmd.scale);
    if (!font.valid()) return;

    // 文本的"上墨范围"：字形位图 / 位图字形 / 彩色图层 / 装饰线都可能伸到 cmd.rect 外面
    // （下伸部、右伸出、斜体右倾、下划线外移）。原先 p.bounds 直接取 cmd.rect，tile 级
    // 裁剪一旦按 rect 切，伸出去的那几行/几列在"不含 rect 的 tile"里会被整条指令跳过，
    // 于是同一份内容换个 tileSize 就少像素（docs/CANVAS-GAP.md §10.20）。这里把真实
    // 上墨范围并进 bounds，只改裁剪判断，不动任何绘制数值。

    const bool wrap = (cmd.textFlags & TextWordWrap) != 0;
    const bool vertical = (cmd.textFlags & TextVertical) != 0;
    const bool ellipsis = !wrap && !vertical && (cmd.textFlags & TextEllipsis) != 0;
    // 竖排：一次排版出一条（或多条）竖列，maxHeight 用的是矩形高度；
    // 竖排不做省略号（列高一般够，且"…"在竖排里本来就该走 vert 字形）。
    TextLayout layout = vertical ? layoutTextVertical(cmd.text, font, wrap ? cmd.rect.h : -1, wrap)
                                 : layoutText(cmd.text, font, wrap ? cmd.rect.w : -1, wrap);
    if (layout.lines.empty()) return;

    // 省略号：以前这个标志只是"标记"，字形照样画到矩形外面（用户看到的"表头字压漏斗"、
    // "窄列的字越过竖线"都是它）。现在按宽度真裁：先给 "…" 留位，再从尾部丢字形，末尾补省略号。
    if (ellipsis) {
        FontEngine* fe = fontEngine();
        const GlyphId dot = fe ? fe->glyph(font.id(), 0x2026) : 0;
        const int dotW = (fe && dot != 0) ? fe->advance(font.id(), dot) : 0;
        // 旋转 90° 时"可用长度"是矩形高度（块转过来以后沿竖直方向铺）
        const int limitAll = (cmd.textFlags & TextRotate90) != 0 ? cmd.rect.h : cmd.rect.w;
        for (TextLine& line : layout.lines) {
            if (line.width <= limitAll) continue;
            const int limit = std::max(0, limitAll - dotW);
            std::vector<PlacedGlyph> kept;
            kept.reserve(line.glyphs.size() + 1);
            int pen = 0;
            for (std::size_t i = 0; i < line.glyphs.size(); ++i) {
                const PlacedGlyph& g = line.glyphs[i];
                // 相邻字形的 x 差就是前一个字的步进；最后一个用行宽补
                const int adv = (i + 1 < line.glyphs.size())
                                    ? line.glyphs[i + 1].x - g.x
                                    : line.width - g.x;
                if (pen + adv > limit) break;
                kept.push_back(g);
                pen = g.x + adv;
            }
            if (dotW > 0) kept.push_back(PlacedGlyph{dot, pen});
            line.glyphs.swap(kept);
            line.width = pen + dotW;
        }
    }

    // ---- 整段逆时针转 90°（等价 PipeUI 的 painter.rotate(-90)）----
    // 单行才做：把这一行当成一个块，绕块中心转，再把块心对到矩形中心。
    // 字形用图集覆盖图做转置贴图（blitCoverageRot90），彩色字形/装饰线不参与，
    // 多行时整段退回正常方向 —— 宁可不转，也不画歪。
    if (!vertical && (cmd.textFlags & TextRotate90) != 0 && layout.lines.size() == 1) {
        if ((cmd.textFlags & TextClip) != 0) p.clip = p.clip.intersected(cmd.rect);
        const TextLine& line = layout.lines[0];
        const int T = line.width;                      // 文本长度 → 旋转后的竖直高度
        const int cx = cmd.rect.x + cmd.rect.w / 2;
        const int cy = cmd.rect.y + cmd.rect.h / 2;
        for (const PlacedGlyph& g : line.glyphs) {
            const GlyphAtlas::Entry* e = atlas_.get(font.id(), g.glyph, g.sp);
            if (!e || e->w <= 0 || e->h <= 0) continue;
            const int gx = g.x + e->offsetX;           // 文本空间：沿基线
            const int gy = g.y + e->offsetY;           // 文本空间：基线往下为正
            GlyphPlacement gp;
            gp.x = cx + gy;                            // (a,b) -> (b + cx, T/2 - a + cy)
            gp.y = cy + T / 2 - (gx + e->w);
            gp.sx = e->x;
            gp.sy = e->y;
            gp.w = e->w;
            gp.h = e->h;
            gp.rot90 = true;
            p.glyphs.push_back(gp);
        }
        uniteGlyphInk(p);
        return;   // 旋转路径不画装饰线，本条命令到此结束
    }

    int top = cmd.rect.y;
    int blockLeft = cmd.rect.x;
    if (vertical) {
        // 竖排的"对齐"换轴：左右对齐管整块竖栏，上下对齐管列内首尾
        if ((cmd.textFlags & AlignVCenter) != 0) {
            top = cmd.rect.y + (cmd.rect.h - layout.height) / 2;
        } else if ((cmd.textFlags & AlignBottom) != 0) {
            top = cmd.rect.bottom() - layout.height;
        }
        if ((cmd.textFlags & AlignHCenter) != 0) {
            blockLeft = cmd.rect.x + (cmd.rect.w - layout.width) / 2;
        } else if ((cmd.textFlags & AlignRight) != 0) {
            blockLeft = cmd.rect.right() - layout.width;
        }
    } else {
        if ((cmd.textFlags & AlignVCenter) != 0) {
            top = cmd.rect.y + (cmd.rect.h - layout.height) / 2;
        } else if ((cmd.textFlags & AlignBottom) != 0) {
            top = cmd.rect.bottom() - layout.height;
        }
    }

    // 竖排的 PlacedGlyph.y 已经含垂直原点，基线就是块顶；横排才是 top+ascent
    int baseline = vertical ? top : top + font.ascent();

    // ---- 任意角度：整块绕"文本基线左端"刚性旋转，逐字形取轮廓 → 旋转 → 当填充路径画 ----
    // 为什么不走图集：图集是"整像素覆盖图"，旋转位图必然出现锯齿 + 半透明重采样。
    // 这里按原始轮廓重新光栅化，任意角度都是全精度（代价是不走缓存，斜排文字逐帧算）。
    // 为什么不用矩形中心当轴：文字常常只占矩形左侧一小段（左对齐 + 宽容器），
    // 绕矩形中心转会把整行甩到矩形外面（30° 时直接飞出画面），跟"绕基线原点转"的直觉完全不符。
    // 所以轴取对齐之后首行的起点 + 基线，等价于 painter.translate(原点) + rotate(deg)。
    // 90° 也走这里（比图集转置慢，但任意角度精度一致）；老的 TextRotate90 标志仍走图集转置快路径。
    const bool anyAngle = std::fabs(cmd.angle) > 0.01f;
    if (anyAngle && !vertical) {
        FontEngine* fe = fontEngine();
        if (fe == nullptr) return;
        if ((cmd.textFlags & TextClip) != 0) p.clip = p.clip.intersected(cmd.rect);
        const float rad = cmd.angle * 3.14159265358979323846f / 180.f;
        const float cs = std::cos(rad);
        const float sn = std::sin(rad);
        // 对齐后的行起点（居中/右对齐/rtl/分散对齐都要参与，否则轴点会偏）
        auto lineStartX = [&](const TextLine& line) -> int {
            if ((cmd.textFlags & AlignHCenter) != 0) return cmd.rect.x + (cmd.rect.w - line.width) / 2;
            if ((cmd.textFlags & AlignRight) != 0) return cmd.rect.right() - line.width;
            if (layout.rtl) return cmd.rect.right() - line.width;
            return cmd.rect.x;
        };
        const float pivotX = layout.lines.empty() ? static_cast<float>(cmd.rect.x)
                                                  : static_cast<float>(lineStartX(layout.lines.front()));
        const float pivotY = static_cast<float>(baseline);
        // T3：缓存开关。关掉就退回老路径（每个 tile 每帧重建边表 + 扫描线），
        // 用于 A/B 对比与真出问题时的兜底。
        static const bool rotCacheOn = std::getenv("NAKEDUI_ROTATED_TEXT_CACHE") == nullptr;
        const uint32_t angleBits = std::bit_cast<uint32_t>(cmd.angle);
        Rasterizer rast;  // 无状态，栈上临时用
        // 旋转后字形会跑出原矩形：必须把图元包围盒扩到旋转后的范围，
        // 否则 tile 级裁剪会把这整条指令当成"不在可视区"直接跳过。
        float gMinX = 1e9f, gMinY = 1e9f, gMaxX = -1e9f, gMaxY = -1e9f;
        for (std::size_t li = 0; li < layout.lines.size(); ++li) {
            const TextLine& line = layout.lines[li];
            const int x = lineStartX(line);
            const int lineTop = top + static_cast<int>(li) * font.lineHeight();
            for (const PlacedGlyph& g : line.glyphs) {
                GlyphOutline go;
                if (!fe->outline(font.id(), g.glyph, go) || go.contours.empty()) continue;
                const float penX = static_cast<float>(x + g.x);
                const float penY = static_cast<float>(lineTop + font.ascent() + g.y);
                float minX = 1e9f, minY = 1e9f, maxX = -1e9f, maxY = -1e9f;
                for (std::vector<PointF>& c : go.contours) {
                    for (PointF& pt : c) {
                        const float dx = penX + pt.x - pivotX;
                        const float dy = penY + pt.y - pivotY;
                        pt.x = pivotX + dx * cs - dy * sn;
                        pt.y = pivotY + dx * sn + dy * cs;
                        minX = std::min(minX, pt.x);
                        minY = std::min(minY, pt.y);
                        maxX = std::max(maxX, pt.x);
                        maxY = std::max(maxY, pt.y);
                    }
                }
                if (maxX <= minX || maxY <= minY) continue;
                const int bx = static_cast<int>(std::floor(minX));
                const int by = static_cast<int>(std::floor(minY));
                const int bw = static_cast<int>(std::ceil(maxX - minX)) + 1;
                const int bh = static_cast<int>(std::ceil(maxY - minY)) + 1;
                gMinX = std::min(gMinX, minX);
                gMinY = std::min(gMinY, minY);
                gMaxX = std::max(gMaxX, maxX);
                gMaxY = std::max(gMaxY, maxY);

                if (!rotCacheOn) {
                    ColorLayerPlacement cl;
                    cl.contours = std::move(go.contours);
                    cl.brush = Brush::solid(cmd.color);
                    cl.bounds = Rect(bx, by, bw, bh);
                    p.colorLayers.push_back(std::move(cl));
                    continue;
                }
                // 块尺寸兜底：字形块正常在 8..96 px，超大就退回直绘而不是把内存吃光
                if (bw <= 0 || bh <= 0 || bw > 512 || bh > 512) {
                    ColorLayerPlacement cl;
                    cl.contours = std::move(go.contours);
                    cl.brush = Brush::solid(cmd.color);
                    cl.bounds = Rect(bx, by, bw, bh);
                    p.colorLayers.push_back(std::move(cl));
                    continue;
                }

                // 缓存键：块内容只由"这一块落在哪 + 字形 + 角度"决定。
                //
                // 位置必须进键。看起来"块内像素与绝对位置无关"，但栅格化是在世界坐标里做的
                // （只有这样才与直绘逐字节相同），而 minX + n 在 float 下并不保证相位不变：
                // 15.33 + 7 得到的尾数与 22.33 不一定同一位模式，键一样就会用旧相位画新位置，
                // 边缘差 1。所以键里放 bx/by，不接受跨位置复用 —— 滚动时每帧重建，
                // 但重建的是一块（每字形一次 fillToCoverage），仍然比改造前每 tile 一次 fill 快。
                const float fx = minX - static_cast<float>(bx);
                const float fy = minY - static_cast<float>(by);
                Hasher hk;
                hk.mixU32(static_cast<uint32_t>(font.id()));
                hk.mixU32(static_cast<uint32_t>(g.glyph));
                hk.mixU32(angleBits);
                hk.mixI32(bx);
                hk.mixI32(by);
                hk.mixF32(fx);
                hk.mixF32(fy);
                hk.mixI32(bw);
                hk.mixI32(bh);

                std::shared_ptr<RotBlock> blk;
                auto it = rotBlocks_.find(hk.h);
                if (it != rotBlocks_.end()) {
                    blk = it->second;
                    blk->frame = frameNo_;
                    ++lastRotHits_;
                } else {
                    auto nb = std::make_shared<RotBlock>();
                    nb->w = bw;
                    nb->h = bh;
                    nb->frame = frameNo_;
                    // 轮廓保持世界坐标、area 也用世界坐标：与 fill 的浮点运算序列完全一致。
                    // 绝不能改成"把轮廓平移到块坐标再栅格化"—— 105.00001 减 105 得
                    // 1.00001，尾数与原来的 1 不是同一个 float，扫描线交点差末位，
                    // 边缘像素就差 1（第一版就是这么错的，golden 报 1 px / 2x 报 17 px）。
                    // fillToCoverage 内部只在写缓冲区索引时减 area.x/area.y，就是为了保住这一点。
                    rast.fillToCoverage(go.contours, Rect(bx, by, bw, bh), nb->cov, FillRule::NonZero);
                    rotBlocks_.emplace(hk.h, nb);
                    blk = std::move(nb);
                    ++lastRotBuilds_;
                }
                Prim::CovBlock cb;
                cb.dst = Rect(bx, by, bw, bh);
                cb.brush = Brush::solid(cmd.color);
                cb.block = std::move(blk);
                p.covBlocks.push_back(std::move(cb));
            }
        }
        if (gMaxX > gMinX && gMaxY > gMinY) {
            const Rect rot(static_cast<int>(std::floor(gMinX)), static_cast<int>(std::floor(gMinY)),
                           static_cast<int>(std::ceil(gMaxX - gMinX)) + 1,
                           static_cast<int>(std::ceil(gMaxY - gMinY)) + 1);
            p.bounds = p.bounds.united(rot);
        }
        return; // 斜排不画装饰线：跟着转的线要另外算角度，收益不值这个复杂度
    }
    // TextClip：把字形严格裁在文本矩形内（换成图形包围盒的硬裁剪）。
    // 省略号算完可能还差半像素，这一层兜住，保证"字永远不会跑到隔壁列/图标上"。
    if ((cmd.textFlags & TextClip) != 0) p.clip = p.clip.intersected(cmd.rect);
    for (std::size_t li = 0; li < layout.lines.size(); ++li) {
        const TextLine& line = layout.lines[li];
        int x = cmd.rect.x;
        int spread = 0;   // 分散对齐时逐字追加的间距（设备像素）
        if (vertical) {
            // 竖排：一条 TextLine 就是一列，列从 blockLeft 往右排
            x = blockLeft + static_cast<int>(li) * line.width;
        } else if ((cmd.textFlags & AlignHCenter) != 0) {
            x = cmd.rect.x + (cmd.rect.w - line.width) / 2;
        } else if ((cmd.textFlags & AlignRight) != 0) {
            x = cmd.rect.right() - line.width;
        } else if (layout.rtl) {
            // 右起段落没有显式对齐要求时按右对齐（阿拉伯/希伯来文的自然排版方向）
            x = cmd.rect.right() - line.width;
        } else if ((cmd.textFlags & TextJustify) != 0 && line.glyphs.size() > 1 && line.width < cmd.rect.w) {
            // 分散对齐：多出来的宽度平均分给字间空隙，首字贴左、末字贴右
            spread = (cmd.rect.w - line.width) / static_cast<int>(line.glyphs.size() - 1);
        }
        for (std::size_t gi = 0; gi < line.glyphs.size(); ++gi) {
            const PlacedGlyph& g = line.glyphs[gi];
            const int penX = x + g.x + spread * static_cast<int>(gi);
            // g.y：整形给的基线偏移（附标贴合、上下标）。默认 0，普通文字不受影响
            const int penY = baseline + g.y;

            // 彩色字形优先：位图（emoji 位图字体）→ 矢量图层（COLR）→ 灰度覆盖
            FontEngine* fe = fontEngine();
            if (fe != nullptr) {
                if (GlyphImagePtr img = fe->image(font.id(), g.glyph, 0)) {
                    GlyphImagePlacement ip;
                    ip.image = img;
                    ip.dst = Rect(penX + img->bearingX, penY - img->bearingY, img->width, img->height);
                    p.glyphImages.push_back(ip);
                    continue;
                }
                std::vector<ColorLayer> layers = fe->colorLayers(font.id(), g.glyph);
                if (!layers.empty()) {
                    for (const ColorLayer& layer : layers) {
                        GlyphOutline go;
                        if (!fe->outline(font.id(), layer.glyph, go) || go.contours.empty()) continue;
                        ColorLayerPlacement cl;
                        cl.contours = go.contours;
                        const float* m = layer.m;
                        if (m[0] != 1.f || m[1] != 0.f || m[2] != 0.f || m[3] != 1.f || m[4] != 0.f ||
                            m[5] != 0.f) {
                            for (std::vector<PointF>& c : cl.contours) {
                                for (PointF& pt : c) {
                                    const float ox = pt.x;
                                    const float oy = pt.y;
                                    pt.x = m[0] * ox + m[2] * oy + m[4];
                                    pt.y = m[1] * ox + m[3] * oy + m[5];
                                }
                            }
                        }
                        float minX = 1e9f, minY = 1e9f, maxX = -1e9f, maxY = -1e9f;
                        for (std::vector<PointF>& c : cl.contours) {
                            for (PointF& pt : c) {
                                pt.x += static_cast<float>(penX);
                                pt.y += static_cast<float>(penY);
                                minX = std::min(minX, pt.x);
                                minY = std::min(minY, pt.y);
                                maxX = std::max(maxX, pt.x);
                                maxY = std::max(maxY, pt.y);
                            }
                        }
                        if (maxX <= minX || maxY <= minY) continue;
                        cl.bounds = Rect(static_cast<int>(std::floor(minX)), static_cast<int>(std::floor(minY)),
                                         static_cast<int>(std::ceil(maxX - minX)) + 1,
                                         static_cast<int>(std::ceil(maxY - minY)) + 1);
                        cl.brush = layer.brush;
                        if (cl.brush.isGradient()) {
                            // brush 几何是"字形原点、设备像素"，这里平移到落笔点
                            cl.brush.from.x += static_cast<float>(penX);
                            cl.brush.from.y += static_cast<float>(penY);
                            cl.brush.to.x += static_cast<float>(penX);
                            cl.brush.to.y += static_cast<float>(penY);
                            cl.brush.center.x += static_cast<float>(penX);
                            cl.brush.center.y += static_cast<float>(penY);
                        }
                        p.colorLayers.push_back(std::move(cl));
                    }
                    continue;
                }
            }

            const GlyphAtlas::Entry* e = atlas_.get(font.id(), g.glyph, g.sp);
            if (!e || e->w <= 0 || e->h <= 0) continue;
            GlyphPlacement gp;
            gp.x = penX + e->offsetX;
            gp.y = penY + e->offsetY;
            gp.sx = e->x;
            gp.sy = e->y;
            gp.w = e->w;
            gp.h = e->h;
            p.glyphs.push_back(gp);
        }

        // 下划线 / 删除线：位置与粗细取自字体自己的 post / OS/2，跟着这一行铺满
        // （分散对齐时要连拉开的那段间距一起盖住）。竖排时"线"是竖的：沿列铺，
        // 贴在列右侧（下划线）或列中部（删除线，多用于强调）。
        if ((cmd.textFlags & (TextUnderline | TextStrikeOut)) != 0) {
            FontEngine* fe = fontEngine();
            const TextDecoration dec = fe ? fe->decoration(font.id()) : TextDecoration{};
            if (vertical) {
                // 列底 = 本列最后一个插入点的 y（carets 里存的就是列内位置，列可能比整块矮）
                int colLen = 0;
                for (const TextCaret& c : line.carets) {
                    colLen = std::max(colLen, static_cast<int>(std::lround(c.y)));
                }
                if (colLen <= 0) colLen = layout.height;
                const int colW = line.width > 0 ? line.width : font.lineHeight();
                if (colLen > 0) {
                    if ((cmd.textFlags & TextUnderline) != 0) {
                        const int t = std::max(1, static_cast<int>(std::lround(dec.underlineThickness)));
                        p.decor.push_back(DecorPlacement{Rect(x + colW - t - 1, top, t, colLen), Color(), false});
                    }
                    if ((cmd.textFlags & TextStrikeOut) != 0) {
                        const int t = std::max(1, static_cast<int>(std::lround(dec.strikeoutSize)));
                        p.decor.push_back(DecorPlacement{Rect(x + colW / 2, top, t, colLen), Color(), false});
                    }
                }
            } else {
                int lineW = line.width;
                if (spread > 0 && line.glyphs.size() > 1) {
                    lineW += spread * static_cast<int>(line.glyphs.size() - 1);
                }
                if (lineW > 0) {
                    if ((cmd.textFlags & TextUnderline) != 0) {
                        const int t = std::max(1, static_cast<int>(std::lround(dec.underlineThickness)));
                        const int y = baseline + static_cast<int>(std::lround(dec.underlinePosition));
                        p.decor.push_back(DecorPlacement{Rect(x, y, lineW, t), Color(), false});
                    }
                    if ((cmd.textFlags & TextStrikeOut) != 0) {
                        const int t = std::max(1, static_cast<int>(std::lround(dec.strikeoutSize)));
                        const int y = baseline + static_cast<int>(std::lround(dec.strikeoutPosition));
                        p.decor.push_back(DecorPlacement{Rect(x, y, lineW, t), Color(), false});
                    }
                }
            }
        }
        // 竖排：每一列都从块顶重新开始（y 由 PlacedGlyph 自己带），基线不累加
        if (!vertical) baseline += font.lineHeight();
    }
    uniteGlyphInk(p);
}

// 富文本（S3b）：多字体共享基线。
//
// 与 emitText 的差别只有两点：字体是逐片段的（每个片段各自整形），基线是逐行的
// "本行最大 ascent"（混字号不会一行高一行低）。其余路径（位图字形 → COLR 图层 →
// 图集覆盖、逐字形颜色、逐片段装饰线）与 emitText 保持一致。
// 不支持竖排 / 任意角度旋转 / 分散对齐 / 省略号：这些标志在这里被忽略，不会画歪。
void Renderer::emitRichText(const DrawCmd& cmd, Prim& p) {
    if (cmd.spans.empty()) return;
    std::vector<TextSpan> spans;
    std::vector<Font> fonts;
    spans.reserve(cmd.spans.size());
    fonts.reserve(cmd.spans.size());
    for (const RichTextSpan& rs : cmd.spans) {
        FontSpec spec;
        spec.family = rs.family;
        spec.pointSize = rs.pointSize;
        spec.bold = rs.bold;
        spec.italic = rs.italic;
        spec.axes = rs.axes;
        TextSpan ts;
        ts.text = rs.text;
        ts.color = rs.color;
        ts.font = spec;
        spans.push_back(std::move(ts));
        fonts.emplace_back(spec, cmd.scale);
    }

    const bool wrap = (cmd.textFlags & TextWordWrap) != 0;
    const RichTextLayout layout = layoutRichText(spans, cmd.scale, wrap ? cmd.rect.w : -1, wrap);
    if (layout.lines.empty()) return;

    int top = cmd.rect.y;
    if ((cmd.textFlags & AlignVCenter) != 0) {
        top = cmd.rect.y + (cmd.rect.h - layout.height) / 2;
    } else if ((cmd.textFlags & AlignBottom) != 0) {
        top = cmd.rect.bottom() - layout.height;
    }
    if ((cmd.textFlags & TextClip) != 0) p.clip = p.clip.intersected(cmd.rect);

    const bool wantUnderline = (cmd.textFlags & TextUnderline) != 0;
    const bool wantStrike = (cmd.textFlags & TextStrikeOut) != 0;
    FontEngine* fe = fontEngine();

    int lineTop = top;
    for (const RichLine& line : layout.lines) {
        int x = cmd.rect.x;
        if ((cmd.textFlags & AlignHCenter) != 0) {
            x = cmd.rect.x + (cmd.rect.w - line.width) / 2;
        } else if ((cmd.textFlags & AlignRight) != 0) {
            x = cmd.rect.right() - line.width;
        }
        const int baseline = lineTop + line.ascent;

        for (const RichGlyph& g : line.glyphs) {
            const std::size_t si = static_cast<std::size_t>(g.span);
            const Font& font = fonts[si];
            const Color col = spans[si].color;
            const int penX = x + g.x;
            const int penY = baseline + g.y;
            // 彩色字形优先：位图（emoji）→ 矢量图层（COLR）→ 灰度覆盖，顺序与 emitText 一致
            if (fe != nullptr) {
                if (GlyphImagePtr img = fe->image(font.id(), g.glyph, 0)) {
                    GlyphImagePlacement ip;
                    ip.image = img;
                    ip.dst = Rect(penX + img->bearingX, penY - img->bearingY, img->width, img->height);
                    p.glyphImages.push_back(ip);
                    continue;
                }
                std::vector<ColorLayer> layers = fe->colorLayers(font.id(), g.glyph);
                if (!layers.empty()) {
                    for (const ColorLayer& layer : layers) {
                        GlyphOutline go;
                        if (!fe->outline(font.id(), layer.glyph, go) || go.contours.empty()) continue;
                        ColorLayerPlacement cl;
                        cl.contours = go.contours;
                        const float* m = layer.m;
                        if (m[0] != 1.f || m[1] != 0.f || m[2] != 0.f || m[3] != 1.f || m[4] != 0.f ||
                            m[5] != 0.f) {
                            for (std::vector<PointF>& c : cl.contours) {
                                for (PointF& pt : c) {
                                    const float ox = pt.x;
                                    const float oy = pt.y;
                                    pt.x = m[0] * ox + m[2] * oy + m[4];
                                    pt.y = m[1] * ox + m[3] * oy + m[5];
                                }
                            }
                        }
                        float minX = 1e9f, minY = 1e9f, maxX = -1e9f, maxY = -1e9f;
                        for (std::vector<PointF>& c : cl.contours) {
                            for (PointF& pt : c) {
                                pt.x += static_cast<float>(penX);
                                pt.y += static_cast<float>(penY);
                                minX = std::min(minX, pt.x);
                                minY = std::min(minY, pt.y);
                                maxX = std::max(maxX, pt.x);
                                maxY = std::max(maxY, pt.y);
                            }
                        }
                        if (maxX <= minX || maxY <= minY) continue;
                        cl.bounds = Rect(static_cast<int>(std::floor(minX)), static_cast<int>(std::floor(minY)),
                                         static_cast<int>(std::ceil(maxX - minX)) + 1,
                                         static_cast<int>(std::ceil(maxY - minY)) + 1);
                        cl.brush = layer.brush;
                        if (cl.brush.isGradient()) {
                            cl.brush.from.x += static_cast<float>(penX);
                            cl.brush.from.y += static_cast<float>(penY);
                            cl.brush.to.x += static_cast<float>(penX);
                            cl.brush.to.y += static_cast<float>(penY);
                            cl.brush.center.x += static_cast<float>(penX);
                            cl.brush.center.y += static_cast<float>(penY);
                        }
                        p.colorLayers.push_back(std::move(cl));
                    }
                    continue;
                }
            }
            const GlyphAtlas::Entry* e = atlas_.get(font.id(), g.glyph, g.sp);
            if (!e || e->w <= 0 || e->h <= 0) continue;
            GlyphPlacement gp;
            gp.x = penX + e->offsetX;
            gp.y = penY + e->offsetY;
            gp.sx = e->x;
            gp.sy = e->y;
            gp.w = e->w;
            gp.h = e->h;
            gp.color = col;
            gp.colored = true;
            p.glyphs.push_back(gp);
        }

        // 装饰线：逐片段（连续同 span 的字形算一段），位置与粗细取自该片段字体的 post / OS/2
        if ((wantUnderline || wantStrike) && !line.glyphs.empty()) {
            const std::size_t n = line.glyphs.size();
            std::size_t i0 = 0;
            while (i0 < n) {
                const std::size_t si = static_cast<std::size_t>(line.glyphs[i0].span);
                std::size_t i1 = i0 + 1;
                while (i1 < n && static_cast<std::size_t>(line.glyphs[i1].span) == si) ++i1;
                // 段的右端 = 下一个字形的笔位；段在行尾时用整行宽度
                const int x0 = line.glyphs[i0].x;
                const int x1 = (i1 < n) ? line.glyphs[i1].x : line.width;
                if (x1 > x0 && fe != nullptr) {
                    const TextDecoration dec = fe->decoration(fonts[si].id());
                    const Color col = spans[si].color;
                    if (wantUnderline) {
                        const int th = std::max(1, static_cast<int>(std::lround(dec.underlineThickness)));
                        const int y = baseline + static_cast<int>(std::lround(dec.underlinePosition));
                        p.decor.push_back(DecorPlacement{Rect(x + x0, y, x1 - x0, th), col, true});
                    }
                    if (wantStrike) {
                        const int th = std::max(1, static_cast<int>(std::lround(dec.strikeoutSize)));
                        const int y = baseline + static_cast<int>(std::lround(dec.strikeoutPosition));
                        p.decor.push_back(DecorPlacement{Rect(x + x0, y, x1 - x0, th), col, true});
                    }
                }
                i0 = i1;
            }
        }
        lineTop += line.lineHeight;
    }
    uniteGlyphInk(p);
}

// ---------------------------------------------------------------- 光栅阶段

bool Renderer::renderFlatBatch(Surface& target, const DisplayList& list) {
    // 独立同步渲染器，不与窗口的 submit / waitRender 共用。图集跨批复用。
    const bool gamma = engineConfig().gammaCorrectBlend;
    for (const auto& cmd : list.cmds) {
        if (renderStopRequested()) return false;
        if (cmd.type != CmdType::Text && cmd.type != CmdType::FillRect &&
            cmd.type != CmdType::FillRoundRect && cmd.type != CmdType::Line) return false;
        Surface s = target;
        s.clip = target.clip.intersected(cmd.clip);
        if (s.clip.isEmpty()) continue;
        Prim p;
        buildPrim(cmd, p);
        if (!p.bounds.intersected(s.clip).isEmpty()) drawPrimClipped(p, s, target.clip, gamma);
    }
    return true;
}

void Renderer::render(Surface& target, const DisplayList& list) {
    submit(target, list);
    waitRender();
}

void Renderer::render(Surface& target, const DisplayList& list, const std::vector<Rect>& regions) {
    submit(target, list, regions);
    waitRender();
}

void Renderer::submit(Surface& target, const DisplayList& list) {
    std::vector<Rect> all;
    all.reserve(1);
    all.push_back(Rect(0, 0, target.width, target.height));
    submit(target, list, all);
}

// M3：prepare + 派发，不等待。返回时 tile 可能还在 worker 手里跑。
// 调用方必须在同一线程调 waitRender() 才能拿 target 的像素。
void Renderer::submit(Surface& target, const DisplayList& list, const std::vector<Rect>& regions) {
    // 上一次 submit 没等就来了第二次：先收尾。合法用法（render）永远走不到这里，
    // 只有"连 submit 两帧"才会，代价是这一帧串行，但像素结果仍然正确。
    if (submitted_) waitRender();

    // 重入/跨线程：同一窗口的 paint 被同步再触发一次时，后一次会就地清 prims_，
    // 而 tile worker 正在读它。宁可少画一帧，也不要把半个序列交给线程池。
    // 用 compare_exchange 而不是读-改-写：两个线程同时进来只有一个能拿到。
    bool expected = false;
    if (!rendering_.compare_exchange_strong(expected, true, std::memory_order_acq_rel)) {
        droppedFrames_.fetch_add(1, std::memory_order_relaxed);
        return;
    }

    const double t0 = nui::nowMs();
    frameT0_ = t0;
    try {

    const EngineConfig& cfg = engineConfig();
    const bool gamma = cfg.gammaCorrectBlend;

    prepare(list, target.format, gamma);
    if (renderStopRequested()) {
        clearPathBins();
        pendingLayers_.clear();
        rendering_.store(false, std::memory_order_release);
        return;
    }
    // 层必须先落像素，后面的 tile 才可能 blit 到它
    flushPendingLayers(gamma);
    lastIndexMs_ = 0;
    lastPrepareMs_ = nui::nowMs() - t0 - lastLayerMs_;

    int tileSize = cfg.tileSize;
    if (tileSize < 64) tileSize = 64;

    const Rect targetRect(0, 0, target.width, target.height);
    tiles_.clear();
    for (const Rect& region : regions) {
        const Rect rc = region.intersected(targetRect);
        if (rc.isEmpty()) continue;
        for (int y = rc.top(); y < rc.bottom(); y += tileSize) {
            for (int x = rc.left(); x < rc.right(); x += tileSize) {
                tiles_.push_back(Rect(x, y, std::min(tileSize, rc.right() - x), std::min(tileSize, rc.bottom() - y)));
            }
        }
    }
    lastTiles_ = tiles_.size();
    bands_.clear();
    lastTasks_ = 0;

    if (tiles_.empty() || prims_.empty()) {
        clearPathBins();
        lastParallel_ = false;
        lastRasterMs_ = nui::nowMs() - t0 - lastPrepareMs_ - lastLayerMs_;
        rendering_.store(false, std::memory_order_release);
        return;
    }

    TaskScheduler* scheduler = effectiveScheduler();
    const int tileCount = static_cast<int>(tiles_.size());
    const int parallelFloor = cfg.minTilesForParallel > 1 ? cfg.minTilesForParallel : 2;

    // M1：tile 内命令分片。
    // 以前并行粒度固定是"一个 tile"，而真实场景（一张大图表、一个两万行的表）会出现
    // "整帧只有 1 个 tile、里面塞着几千条命令"——那时 N 条线程只有 1 条在干活。
    // 现在把每个 tile 再按行切成若干 band 交给线程池。band 之间像素不重叠、也从不相加，
    // 裁剪在 prepare 阶段已经烘进每条 Prim 的 p.clip，所以 band 只是"更小的 tileClip"，
    // 不需要重放裁剪栈；逐位结果与整块 tile 完全相同（--bands 1/2/4/8 全 0 px）。
    // 只在任务数喂不饱线程时才切：splits = ceil(workers / tiles)，上限 maxTileSplits。
    int splits = 1;
    if (scheduler && cfg.maxTileSplits > 1 && tileCount > 0) {
        const int workers = scheduler->workerCount();
        if (workers > tileCount) {
            splits = (workers + tileCount - 1) / tileCount;
            if (splits > cfg.maxTileSplits) splits = cfg.maxTileSplits;
        }
    }
    if (splits > 1) {
        // 再薄就只剩"遍历全部指令"的开销，没有并行收益
        constexpr int kMinBandHeight = 32;
        for (const Rect& t : tiles_) {
            int n = splits;
            const int cap = t.h / kMinBandHeight;
            if (cap < n) n = cap;
            if (n <= 1) {
                bands_.push_back(t);
                continue;
            }
            const int base = t.h / n;
            const int rem = t.h % n;
            int y = t.y;
            for (int k = 0; k < n; ++k) {
                const int hh = base + (k < rem ? 1 : 0);
                bands_.push_back(Rect(t.x, y, t.w, hh));
                y += hh;
            }
        }
    }

    const std::vector<Rect>& tasks = bands_.empty() ? tiles_ : bands_;
    taskOrder_.clear();
    if (!focus_.isEmpty() && tasks.size() > 1) {
        taskOrder_.resize(tasks.size());
        std::iota(taskOrder_.begin(), taskOrder_.end(), size_t{0});
        const Rect focus = focus_;
        std::stable_sort(taskOrder_.begin(), taskOrder_.end(), [&](size_t a, size_t b) {
            const bool ah = !tasks[a].intersected(focus).isEmpty();
            const bool bh = !tasks[b].intersected(focus).isEmpty();
            if (ah != bh) return ah;
            if (!ah) return a < b;
            const auto distance = [&](const Rect& r) {
                const long long dx = 2LL * r.x + r.w - (2LL * focus.x + focus.w);
                const long long dy = 2LL * r.y + r.h - (2LL * focus.y + focus.h);
                return dx * dx + dy * dy;
            };
            const auto da = distance(tasks[a]);
            const auto db = distance(tasks[b]);
            return da == db ? a < b : da < db;
        });
    }
    lastTasks_ = tasks.size();
    if (pathBinningEnabled_ && regions.size() == 1 && tasks.size() > 1) {
        const double start = nui::nowMs();
        preparePathBins(tasks, regions.front().intersected(targetRect), tileSize);
        lastIndexMs_ = nui::nowMs() - start;
        lastPrepareMs_ += lastIndexMs_;
    } else {
        clearPathBins();
    }
    if (renderStopRequested()) {
        clearPathBins();
        rendering_.store(false, std::memory_order_release);
        return;
    }

    // ---- S7 背景模糊：屏障型指令必须按段串行光栅化 ----
    // 它读的是"已经落盘的内容"，所以前面的指令必须先画完；同一 tile 内的并行、tile 之间的
    // 乱序都不成立。段内指令的像素仍然互不重叠，所以段内照旧多线程派发（收益不变）。
    bool hasBackdrop = false;
    for (const Prim& p : prims_) {
        if (p.type == CmdType::BackdropBlur && p.ready) {
            hasBackdrop = true;
            break;
        }
    }

    const bool canParallel = scheduler != nullptr && (tileCount >= parallelFloor || !bands_.empty());
    if (hasBackdrop) {
        // 段 = [开始, 下一条背景模糊)；每段画完立刻做一次模糊合成，再进下一段。
        lastParallel_ = canParallel;
        const int taskCount = static_cast<int>(tasks.size());
        size_t begin = 0;
        for (size_t i = 0; i < prims_.size(); ++i) {
            if (prims_[i].type != CmdType::BackdropBlur || !prims_[i].ready) continue;
            if (canParallel) {
                scheduler->parallelFor(taskCount, [this, &target, gamma, &tasks, begin, i](int t) {
                    const size_t original = taskOrder_.empty() ? static_cast<size_t>(t) :
                        taskOrder_[static_cast<size_t>(t)];
                    drawTileRange(target, tasks[original], begin, i, gamma);
                });
            } else {
                for (const Rect& t : tasks) drawTileRange(target, t, begin, i, gamma);
            }
            applyBackdrop(prims_[i], target, gamma);
            begin = i + 1;
        }
        if (canParallel) {
            scheduler->parallelFor(taskCount, [this, &target, gamma, &tasks, begin](int t) {
                const size_t original = taskOrder_.empty() ? static_cast<size_t>(t) :
                    taskOrder_[static_cast<size_t>(t)];
                drawTileRange(target, tasks[original], begin, prims_.size(), gamma);
            });
        } else {
            for (const Rect& t : tasks) drawTileRange(target, t, begin, prims_.size(), gamma);
        }
        lastRasterMs_ = nui::nowMs() - t0 - lastPrepareMs_ - lastLayerMs_;
        rendering_.store(false, std::memory_order_release);
        return;
    }

    // 只有 1 个 tile 时也要走并行：分片本身就是"把 1 个 tile 拆成 N 个任务"
    if (scheduler && (tileCount >= parallelFloor || !bands_.empty())) {
        lastParallel_ = true;
        // 交给线程池就返回：真正的等待在 waitRender() 里。
        // 引用捕获的 target / tasks 必须活到 waitRender —— tasks 指向成员（安全），
        // target 是调用方的 Surface（契约第 2 条）。
        scheduler->submit(static_cast<int>(tasks.size()), [this, &target, gamma, &tasks](int i) {
            const size_t original = taskOrder_.empty() ? static_cast<size_t>(i) :
                taskOrder_[static_cast<size_t>(i)];
            drawTask(target, tasks[original], original, gamma);
            if (tileCompleted_ && !renderStopRequested()) tileCompleted_(tasks[original]);
        });
        submitted_ = true;
        return;
    }

    lastParallel_ = false;
    for (size_t i = 0; i < tasks.size(); ++i) {
        if (renderStopRequested()) break;
        const size_t original = taskOrder_.empty() ? i : taskOrder_[i];
        drawTask(target, tasks[original], original, gamma);
        if (tileCompleted_ && !renderStopRequested()) tileCompleted_(tasks[original]);
    }
    lastRasterMs_ = nui::nowMs() - t0 - lastPrepareMs_ - lastLayerMs_;
    rendering_.store(false, std::memory_order_release);

    } catch (...) {
        clearPathBins();
        // prepare/派发途中抛了（bad_alloc 之类）：必须把门让出来，否则这个 Renderer
        // 永久卡在"渲染中"，之后每一帧都被当成重入丢掉 —— 那才是真·花屏。
        rendering_.store(false, std::memory_order_release);
        throw;
    }
}

void Renderer::waitRender() {
    if (!submitted_) return;
    if (TaskScheduler* scheduler = effectiveScheduler()) scheduler->wait();
    submitted_ = false;
    // 含等待的真实耗时：submit 与 wait 之间的时间也算进 raster，
    // 这样 lastRasterMs() 仍然等于"这一帧光栅化花了多久"
    lastRasterMs_ = nui::nowMs() - frameT0_ - lastPrepareMs_ - lastLayerMs_;
    rendering_.store(false, std::memory_order_release);
}

void Renderer::clearPathBins() {
    binnedTasks_.clear();
    pathBins_.clear();
    pathCandidates_ = 0;
    binnedPrimCount_ = 0;
}

void Renderer::preparePathBins(const std::vector<Rect>& tasks, const Rect& region, int tileSize) {
    // 准备阶段已核对过每条指令，只有全部复用且任务矩形逐项相同时才能复用旧下标。
    if (lastReused_ == prims_.size() && binnedPrimCount_ == prims_.size() && binnedTasks_ == tasks)
        return;
    clearPathBins();
    // 对组、图层、屏障等指令保留原始调度。跨块的大路径限制候选总数，避免索引膨胀。
    constexpr size_t maxEntries = 4u * 1024 * 1024;
    if (prims_.size() > maxEntries || region.isEmpty() ||
        std::any_of(prims_.begin(), prims_.end(), [](const Prim& p) {
            return !p.ready || (p.type != CmdType::FillPath && p.type != CmdType::Image &&
                                p.type != CmdType::Text && p.type != CmdType::RichText);
        })) return;
    const size_t budget = std::min(maxEntries, prims_.size() * 8);
    // 单个 region 的 tile 按行排列，同一块的水平分片在 tasks 中连续。
    const size_t cols = 1 + (region.w - 1) / tileSize;
    std::vector<size_t> first;
    first.reserve(tiles_.size() + 1);
    for (size_t i = 0; i < tasks.size(); ++i) {
        if (first.size() == tiles_.size()) break;
        const Rect& next = tiles_[first.size()];
        if (tasks[i].x == next.x && tasks[i].y == next.y) first.push_back(i);
    }
    if (first.size() != tiles_.size()) return;
    first.push_back(tasks.size());
    pathBins_.resize(tasks.size());
    for (size_t i = 0; i < prims_.size(); ++i) {
        if (renderStopRequested()) {
            clearPathBins();
            return;
        }
        const Prim& p = prims_[i];
        const Rect b = p.bounds.intersected(p.clip).intersected(region);
        if (b.isEmpty()) continue;
        const int right = (b.right() - 1 - region.x) / tileSize;
        const int bottom = (b.bottom() - 1 - region.y) / tileSize;
        for (int y = (b.y - region.y) / tileSize; y <= bottom; ++y) {
            for (int x = (b.x - region.x) / tileSize; x <= right; ++x) {
                const size_t cell = static_cast<size_t>(y) * cols + x;
                for (size_t t = first[cell]; t < first[cell + 1]; ++t) {
                    if (tasks[t].intersected(b).isEmpty()) continue;
                    if (pathCandidates_ == budget) {
                        clearPathBins();
                        return;
                    }
                    // 只写下标，跨任务共享 Prim。按源序追加，透明叠色次序不变。
                    pathBins_[t].push_back(static_cast<uint32_t>(i));
                    ++pathCandidates_;
                }
            }
        }
    }
    binnedTasks_ = tasks;
    binnedPrimCount_ = prims_.size();
}

void Renderer::drawTask(Surface& target, const Rect& tile, size_t index, bool gamma) const {
    if (pathBins_.empty()) {
        drawTileRange(target, tile, 0, prims_.size(), gamma);
        return;
    }
    const Rect tileClip = tile.intersected(target.clip);
    if (tileClip.isEmpty()) return;
    for (uint32_t i : pathBins_[index]) {
        const Prim& p = prims_[i];
        Surface s = target;
        s.clip = tileClip.intersected(p.clip);
        if (s.clip.isEmpty() || p.bounds.intersected(s.clip).isEmpty()) continue;
        drawPrimClipped(p, s, tileClip, gamma);
    }
}

void Renderer::drawTileRange(Surface& target, const Rect& tile, size_t begin, size_t end, bool gamma) const {
    const Rect tileClip = tile.intersected(target.clip);
    if (tileClip.isEmpty()) return;
    if (end > prims_.size()) end = prims_.size();

    for (size_t i = begin; i < end; ++i) {
        if (renderStopRequested()) return;
        const Prim& p = prims_[i];
        if (!p.ready) continue;

        // 组透明：整段先合成到离屏缓冲，再整体乘 alpha；画完直接跳过这段内容
        if (p.type == CmdType::PushOpacity) {
            if (p.opacity < 0.999f && p.pair > i) {
                // 整组的像素都不在这个 tile 里：直接跳过，连组派发都不做
                if (p.bounds.isEmpty() || p.bounds.intersected(tileClip).isEmpty()) {
                    i = p.pair;
                    continue;
                }
                drawGroup(target, tileClip, i + 1, p.pair, p.opacity, gamma, 0);
                i = p.pair;
            }
            continue;
        }
        if (p.type == CmdType::PopOpacity) continue;
        // 背景模糊是"屏障型"指令，由 applyBackdrop 单独做（不放 tile 内，因为它要读已落盘的内容）
        if (p.type == CmdType::BackdropBlur) continue;

        Surface s = target;
        s.clip = tileClip.intersected(p.clip);
        if (s.clip.isEmpty()) continue;
        if (p.bounds.intersected(s.clip).isEmpty() && !(p.type == CmdType::Layer && !p.layer)) continue;
        drawPrimClipped(p, s, tileClip, gamma);
    }
}

void Renderer::applyBackdrop(const Prim& p, Surface& target, bool gamma) const {
    const Rect surfaceRect(0, 0, target.width, target.height);
    Rect r = p.rect.intersected(p.clip).intersected(target.clip).intersected(surfaceRect);
    if (r.isEmpty()) return;
    const int w = r.w;
    const int h = r.h;
    if (w <= 0 || h <= 0) return;

    const int radius = blurRadiusFor(p.blurRadius);
    if (radius <= 0) return;

    // 抓取：按目标表面的 ox/oy 换算到缓冲坐标（离屏视图时不是从 0 开始）
    std::vector<uint32_t> buf(static_cast<size_t>(w) * static_cast<size_t>(h), 0);
    std::vector<uint32_t> tmp(buf.size(), 0);
    const size_t stride = static_cast<size_t>(target.stride);
    for (int y = 0; y < h; ++y) {
        const size_t src = static_cast<size_t>(r.y + y - target.oy) * stride + static_cast<size_t>(r.x - target.ox);
        std::memcpy(buf.data() + static_cast<size_t>(y) * static_cast<size_t>(w), target.pixels + src,
                    static_cast<size_t>(w) * sizeof(uint32_t));
    }

    blurPremul3(buf.data(), w, h, radius, tmp.data());

    // 覆盖率：圆角矩形（四角独立）。没有圆角就整块 255，省一次遮罩。
    std::vector<uint8_t> cov;
    const Corners cs = p.roundCount > 0 ? p.rounds[0].rect.isEmpty() ? Corners(p.radius) : p.rounds[0].effectiveCorners()
                                        : Corners(p.radius);
    if (!cs.empty()) {
        cov.assign(static_cast<size_t>(w) * static_cast<size_t>(h), 0);
        makeRoundRectMask(w, h, cs, cov);
    }

    const float alpha = p.imageAlpha <= 0.f ? 1.f : (p.imageAlpha > 1.f ? 1.f : p.imageAlpha);
    for (int y = 0; y < h; ++y) {
        const size_t srcRow = static_cast<size_t>(r.y + y - target.oy) * stride;
        uint32_t* drow = target.pixels + srcRow + static_cast<size_t>(r.x - target.ox);
        const uint32_t* brow = buf.data() + static_cast<size_t>(y) * static_cast<size_t>(w);
        const uint8_t* crow = cov.empty() ? nullptr : cov.data() + static_cast<size_t>(y) * static_cast<size_t>(w);
        for (int x = 0; x < w; ++x) {
            uint32_t k = crow ? crow[x] : 255u;
            if (k == 0) continue;
            k = static_cast<uint32_t>(static_cast<float>(k) * alpha + 0.5f);
            if (k >= 255u) {
                drow[x] = brow[x];
                continue;
            }
            drow[x] = gamma ? blendPremulLinear(drow[x], brow[x], k) : blendPremultiplied(drow[x], brow[x], k);
        }
    }
}

void Renderer::drawPrimClipped(const Prim& p, Surface& dst, const Rect& tileClip, bool gamma) const {
    // 混合模式（C2）：非 SourceOver 先隔离画到一张透明缓冲，再整片合成。
    // 这一步必须在"图层降级"之前：降级画的是同一批子指令，它们也得整片混一次。
    if (p.blend != BlendMode::SourceOver) {
        if (p.bounds.isEmpty()) return;
        drawPrimBlended(p, dst, tileClip, gamma);
        return;
    }
    drawPrimInner(p, dst, tileClip, gamma);
}

void Renderer::drawPrimInner(const Prim& p, Surface& dst, const Rect& tileClip, bool gamma) const {
    // 图层降级：本帧这层没建成，把层内子指令就地画。
    // 子指令是"层内局部坐标"，所以做一份把原点搬到 (rect.x, rect.y) 的表面视图，
    // 而不是给每条指令的轮廓/字形做平移（那样等于每帧重建全部几何）。
    if (p.type == CmdType::Layer && !p.layer) {
        if (p.fbCount == 0) return;
        const Rect inLayer = tileClip.translated(-p.rect.x, -p.rect.y);
        Rect clip =
            inLayer.intersected(Rect(0, 0, p.rect.w, p.rect.h)).intersected(p.clip.translated(-p.rect.x, -p.rect.y));
        if (clip.isEmpty()) return;

        Surface ls;
        ls.width = p.rect.w;
        ls.height = p.rect.h;
        ls.stride = dst.stride;
        ls.format = dst.format;
        // dst 的 (rect.x, rect.y) 在它自己的缓冲里是哪一格：允许 dst 是带 ox/oy 的离屏视图
        ls.pixels = dst.pixels + static_cast<size_t>(p.rect.y - dst.oy) * static_cast<size_t>(dst.stride) +
                    (p.rect.x - dst.ox);
        ls.clip = clip;  // 层内局部坐标

        for (size_t i = 0; i < p.fbCount; ++i) {
            const Prim& sp = fallbackPrims_[p.fbBegin + i];
            if (!sp.ready) continue;
            Surface ss = ls;
            ss.clip = ls.clip.intersected(sp.clip);
            if (ss.clip.isEmpty()) continue;
            if (sp.bounds.intersected(ss.clip).isEmpty()) continue;
            drawPrim(sp, ss, gamma);
        }
        return;
    }

    drawPrim(p, dst, gamma);
}

void Renderer::drawPrimBlended(const Prim& p, Surface& dst, const Rect& tileClip, bool gamma) const {
    // 隔离缓冲只覆盖"这条指令在本 tile 里画得到的像素"，所以它一定 ≤ tile 尺寸
    // （tile 默认 256×256 = 256 KB），一条全屏高亮也不会按整幅屏幕去分配。
    // 线程局部复用：稳态下一帧只做一次 assign(清零)，没有 new/delete。
    const Rect area = p.bounds.intersected(tileClip).intersected(dst.clip).intersected(dst.safeClip());
    if (area.isEmpty()) return;

    thread_local std::vector<uint32_t> scratch;
    const size_t need = static_cast<size_t>(area.w) * static_cast<size_t>(area.h);
    scratch.assign(need, 0u);

    Surface off;
    off.width = area.w;
    off.height = area.h;
    off.stride = area.w;
    off.format = dst.format;
    off.pixels = scratch.data();
    off.ox = area.x;
    off.oy = area.y;
    off.clip = area;

    // 隔离画：内部照常走 SourceOver（抗锯齿、渐变、字形都不受影响）
    drawPrimInner(p, off, area, gamma);

    // 整片合成：alpha 已经在 off 的每个像素里（含边缘覆盖率），这里 cov 恒为 255
    for (int y = 0; y < area.h; ++y) {
        uint32_t* drow = dst.row(area.y + y) + area.x;
        const uint32_t* srow = scratch.data() + static_cast<size_t>(y) * static_cast<size_t>(area.w);
        if (dst.format==PixelFormat::RGBA8 && p.blend>=BlendMode::Hue) {
            auto swapRB=[](uint32_t v) {
                return (v&0xff00ff00u)|((v&255u)<<16)|((v>>16)&255u);
            };
            for (int x=0;x<area.w;++x)
                drow[x]=swapRB(blendPremulMode(p.blend,swapRB(drow[x]),swapRB(srow[x])));
        } else blendRowMode(p.blend, drow, srow, area.w);
    }
}

void Renderer::drawGroup(Surface& target, const Rect& tileClip, size_t begin, size_t end, float alpha, bool gamma,
                         int depth) const {
    if (alpha >= 0.999f || begin >= end) {
        for (size_t i = begin; i < end; ++i) {
            const Prim& p = prims_[i];
            if (!p.ready) continue;
            if (p.type == CmdType::PushOpacity) {
                if (p.opacity < 0.999f && p.pair > i) {
                    if (!p.bounds.isEmpty() && !p.bounds.intersected(tileClip).isEmpty()) {
                        drawGroup(target, tileClip, i + 1, p.pair, p.opacity, gamma, depth);
                    }
                    i = p.pair;
                }
                continue;
            }
            if (p.type == CmdType::PopOpacity) continue;
            Surface s = target;
            s.clip = tileClip.intersected(p.clip);
            if (s.clip.isEmpty()) continue;
            drawPrimClipped(p, s, tileClip, gamma);
        }
        return;
    }

    // 嵌套超过 4 层就别再开离屏了：直接把透明度乘进每个像素的覆盖率里（近似，
    // 但只有"4 层组透明套在一起"这种极端写法才会走到）
    // 每个深度一条复用缓冲。**必须是定长数组，不能用 vector<vector>**：
    // 递归进去那一层会往"外层 vector"里加元素，一旦触发扩容，父层攥着的
    // `std::vector<uint32_t>& buf`（以及 sc.pixels）就悬垂了 —— 表现为嵌套组 +
    // 分块光栅时在 compositeAvx2 里读已释放内存。深度 0..3 由上面 depth>=4 分支保证。
    static thread_local std::vector<uint32_t> bufs[4];
    if (depth >= 4) {
        for (size_t i = begin; i < end; ++i) {
            const Prim& p = prims_[i];
            if (!p.ready) continue;
            if (p.type == CmdType::PushOpacity) {
                if (p.pair > i) i = p.pair;
                continue;
            }
            if (p.type == CmdType::PopOpacity) continue;
            Surface s = target;
            s.clip = tileClip.intersected(p.clip);
            if (s.clip.isEmpty()) continue;
            drawPrimClipped(p, s, tileClip, gamma);
        }
        return;
    }

    // 单图元 + 不透明纯色矩形：组 alpha 可以逐位无损地折进笔刷 alpha，
    // 从而整块省掉离屏缓冲（清零 + 绘制 + 读回 + 写回，四趟内存）。
    // 等价的依据：组路径 = buf 写入 premul(c,255)=c，再合成 scalePremul(c,a) 后 over；
    // 折叠路径 = 直接用 srgb=scalePremul(c,a)、cov=255 走 blendPremultiplied，
    // 两者在 cov==255 时展开是同一个式子（见 surface.h 注释），因此逐位相等。
    // 覆盖率遮罩（p.cm）、渐变、半透明源都会让"先乘覆盖率还是先乘组 alpha"的
    // 取整顺序不同，一律不走这条快路。
    if (!gamma) {
        size_t only = 0;
        int count = 0;
        for (size_t i = begin; i < end; ++i) {
            const Prim& p = prims_[i];
            if (!p.ready) continue;
            if (p.type == CmdType::PopOpacity) continue;
            if (p.type == CmdType::PushOpacity) { count = 2; break; }  // 有嵌套组，放弃
            if (++count > 1) break;
            only = i;
        }
        if (count == 1) {
            const Prim& p = prims_[only];
            if (p.type == CmdType::FillRect && p.cm.empty() && !p.brush.isGradient() &&
                p.color.a == 255) {
                const uint32_t a = static_cast<uint32_t>(alpha * 255.f + 0.5f);
                if (a == 0) return;
                Surface s = target;
                s.clip = tileClip.intersected(p.clip);
                if (s.clip.isEmpty()) return;
                RasterBrush b = makeBrush(p.color, s.format, false);
                b.srgb = scalePremul(packPremultiplied(p.color, s.format), a);
                b.alpha = static_cast<float>(a) / 255.f;
                static thread_local Rasterizer raster;
                raster.fillRectFast(s, p.rect, b, nullptr);
                return;
            }
        }
    }

    // 组内容的包围盒：只需清零、绘制、合成这一块。
    // 原来固定按整块 tile（256x256 = 256 KB）清零 + 全幅合成，一张 120x40 的半透明卡片
    // 也要付出整个 tile 的代价 —— 这是组透明比直绘慢 8 倍的主要来源之一。
    // 包围盒取"所有子图元 bounds ∩ clip"的并集，再和 tileClip 求交（多留 1 px 余量兜边界取整）。
    Rect g;
    for (size_t i = begin; i < end; ++i) {
        const Prim& p = prims_[i];
        if (!p.ready) continue;
        if (p.type == CmdType::PushOpacity || p.type == CmdType::PopOpacity) continue;
        const Rect r = p.bounds.intersected(p.clip);
        if (r.isEmpty()) continue;
        g = g.isEmpty() ? r : g.united(r);
    }
    if (g.isEmpty()) return;
    g = Rect(g.x - 1, g.y - 1, g.w + 2, g.h + 2).intersected(tileClip);
    if (g.isEmpty()) return;

    std::vector<uint32_t>& buf = bufs[static_cast<size_t>(depth)];
    const size_t need = static_cast<size_t>(g.w) * static_cast<size_t>(g.h);
    if (buf.size() < need) buf.resize(need);
    std::fill(buf.begin(), buf.begin() + static_cast<std::ptrdiff_t>(need), 0u);

    Surface sc;
    sc.width = g.w;
    sc.height = g.h;
    sc.stride = g.w;
    sc.format = target.format;
    sc.pixels = buf.data();
    sc.ox = g.x;  // 让设备坐标的指令可以直接画进这块缓冲
    sc.oy = g.y;
    sc.clip = g;

    for (size_t i = begin; i < end; ++i) {
        const Prim& p = prims_[i];
        if (!p.ready) continue;
        if (p.type == CmdType::PushOpacity) {
            if (p.opacity < 0.999f && p.pair > i) {
                drawGroup(sc, g, i + 1, p.pair, p.opacity, gamma, depth + 1);
                i = p.pair;
            }
            continue;
        }
        if (p.type == CmdType::PopOpacity) continue;
        Surface s = sc;
        s.clip = g.intersected(p.clip);
        if (s.clip.isEmpty()) continue;
        drawPrimClipped(p, s, g, gamma);
    }

    // 合成：预乘色整体乘 alpha，再 source-over 到目标
    const uint32_t a = static_cast<uint32_t>(alpha * 255.f + 0.5f);
    if (a == 0) return;
    if (!gamma) {
        // 走 SIMD 分发（AVX-512BW → AVX2 → 标量），逐位等价于下面的标量循环
        for (int y = g.top(); y < g.bottom(); ++y) {
            const uint32_t* src = buf.data() + static_cast<size_t>(y - g.y) * static_cast<size_t>(g.w);
            simd::compositePremulRow(target.row(y) + g.left(), src, g.w, a);
        }
        return;
    }
    for (int y = g.top(); y < g.bottom(); ++y) {
        const uint32_t* src = buf.data() + static_cast<size_t>(y - g.y) * static_cast<size_t>(g.w);
        uint32_t* drow = target.row(y);
        for (int x = g.left(); x < g.right(); ++x) {
            const uint32_t s = src[x - g.x];
            if ((s >> 24) == 0) continue;
            const uint32_t sp = scalePremul(s, a);
            drow[x] = blendPremulLinear(drow[x], sp, 255u);
        }
    }
}

// tile 是否整块落在圆角矩形的"直边内侧"——也就是碰不到四个圆角。
// 这种 tile 里轮廓扫描线给出的覆盖率恒为 255（内部整段直接常量覆写），
// 与 fillRectFast 的输出逐位相同，可以直接走矩形快路。
// 判据取"水平中带"或"垂直中带"，两侧再留 1 像素余量：圆弧末端那一个像素
// 的浮点端点可能落在 rx±eps，不能赌它恰好是 255。
static bool roundRectBodyContains(const Rect& r, float radius, const Rect& tile) {
    if (tile.w <= 0 || tile.h <= 0 || radius <= 0.f) return false;
    if (tile.x < r.x || tile.right() > r.right() || tile.y < r.y || tile.bottom() > r.bottom()) return false;
    const float m = radius + 1.f;
    const float fy0 = static_cast<float>(tile.y);
    const float fy1 = static_cast<float>(tile.bottom());
    const float fx0 = static_cast<float>(tile.x);
    const float fx1 = static_cast<float>(tile.right());
    const bool bandH = fy0 >= static_cast<float>(r.y) + m && fy1 <= static_cast<float>(r.bottom()) - m;
    const bool bandV = fx0 >= static_cast<float>(r.x) + m && fx1 <= static_cast<float>(r.right()) - m;
    return bandH || bandV;
}

// tile 是否整块落在椭圆"内接矩形"里 —— 也就是碰不到椭圆边界。
// 内接矩形的半宽/半高取 a/√2、b/√2（45° 方向最外侧的轴对齐矩形），再各缩 1.5 像素：
// 内接矩形的角点正好压在椭圆上，那个像素的覆盖率是 ~128 而不是 255，必须退开。
// 命中时 tile 内每个像素的覆盖率恒为 255，与 fillRectFast 逐位相同。
static bool ellipseBodyContains(const Rect& r, const Rect& tile) {
    if (tile.w <= 0 || tile.h <= 0 || r.w <= 0 || r.h <= 0) return false;
    if (tile.x < r.x || tile.right() > r.right() || tile.y < r.y || tile.bottom() > r.bottom()) return false;
    constexpr float kInvSqrt2 = 0.70710678f;
    const float cx = static_cast<float>(r.x) + static_cast<float>(r.w) * 0.5f;
    const float cy = static_cast<float>(r.y) + static_cast<float>(r.h) * 0.5f;
    const float hw = static_cast<float>(r.w) * 0.5f * kInvSqrt2 - 1.5f;
    const float hh = static_cast<float>(r.h) * 0.5f * kInvSqrt2 - 1.5f;
    if (hw <= 0.f || hh <= 0.f) return false;
    return static_cast<float>(tile.x) >= cx - hw && static_cast<float>(tile.right()) <= cx + hw &&
           static_cast<float>(tile.y) >= cy - hh && static_cast<float>(tile.bottom()) <= cy + hh;
}

void Renderer::drawPrim(const Prim& p, Surface& s, bool gamma) const {
    static thread_local Rasterizer raster;

    const RasterBrush brush = makeBrush(p.color, s.format, gamma);
    const ClipMask* cm = p.cm.empty() ? nullptr : &p.cm;
    // 遮罩层的账全在"逐像素查一次覆盖率表"：整块 tile 落在圆角直边带里时覆盖率恒 255，
    // 查表完全白花钱。这种 tile 占绝大多数（一整张卡片的内部），直接摘掉遮罩走无遮罩快路，
    // 输出与带遮罩逐位相同（255 乘什么都没变）。只摘单层圆角、且没有路径裁剪的情况。
    float bodyRad = p.rounds[0].radius;
    if (!p.rounds[0].corners.uniform()) {
        const Corners& k = p.rounds[0].corners;
        bodyRad = std::min(std::min(k.tl, k.tr), std::min(k.br, k.bl));
    }
    if (cm && p.cm.count == 1 && p.roundCount >= 1 && !p.pathClip.valid() &&
        roundRectBodyContains(p.rounds[0].rect, bodyRad, s.safeClip())) {
        cm = nullptr;
    }
    const bool grad = p.brush.isGradient();

    switch (p.type) {
    case CmdType::Shadow: {
        // 阴影的整张 alpha 图已经在准备阶段算好并缓存，这里只做一次"覆盖率贴图"。
        // 软影面积大（一张卡片的外扩区域），用现成 blitCoverage：它已经把
        // "覆盖率 × 阴影色 alpha" 合进一个 mulCoverage，不需要额外分支。
        if (!p.shadow || p.shadow->alpha.empty()) break;
        raster.blitCoverage(s, p.shadowAt.x, p.shadowAt.y, p.shadow->alpha.data(), p.shadow->w, p.shadow->h,
                            p.shadow->w, brush, cm);
        break;
    }

    case CmdType::FillRect:
        if (p.sub) {
            // 浮点矩形：走解析式亚像素填充（不是通用扫描线）—— 四条边的覆盖率可以直接乘出
            // 来，内部整段仍是 fillRectFast 的整行覆写，所以 PDF/125% 这种"全是浮点矩形"
            // 的帧不会掉进逐像素轮廓扫描。渐变仍走轮廓（色标要靠逐像素采样）。
            if (grad) {
                raster.fillGradient(s, p.contours, p.bounds, p.brush, s.format, gamma, cm);
            } else {
                raster.fillRectSub(s, p.rf, brush, cm);
            }
            break;
        }
        if (grad) {
            raster.fillRectGradient(s, p.rect, p.brush, s.format, gamma, cm);
        } else {
            raster.fillRectFast(s, p.rect, brush, cm);
        }
        break;

    case CmdType::FillRoundRect: {
        // 分块光栅下轮廓路径的账不在扫描线本身，而在"每 tile 每行都要重扫一遍轮廓"：        // 整屏圆角矩形 1 tile 是 0.23ms、40 tile 是 0.59ms，同样的像素量差 2.5 倍。
        // 但一块 tile 只要整块落在直边带里（碰不到任何圆角），覆盖率就恒为 255，
        // 与 fillRectFast 逐位相同 —— 这类 tile 占绝大多数，直接走矩形快路。
        // 亚像素指令不能走这条：p.rect 只是浮点几何的覆盖盒，比真实形状多出至多半像素，
        // 拿它当"内部"会让边缘那一条像素拿到 255（这正是要消灭的台阶）。
        if (!p.sub && roundRectBodyContains(p.rect, p.radius, s.safeClip())) {
            if (grad) {
                // 覆盖率恒 255 = 行内核的"整段 255"分支，与轮廓版逐位相同
                raster.fillRectGradient(s, p.rect, p.brush, s.format, gamma, cm);
            } else {
                raster.fillRectFast(s, p.rect, brush, cm);
            }
            break;
        }
        if (grad) {
            raster.fillGradient(s, p.contours, p.bounds, p.brush, s.format, gamma, cm);
        } else {
            raster.fill(s, p.contours, p.bounds, brush, cm);
        }
        break;
    }

    case CmdType::FillEllipse: {
        // 同圆角矩形：tile 整块落在内接矩形内时覆盖率恒 255，直接走矩形快路。
        // 铺满整屏的椭圆有 ~63% 面积落在这个内接矩形里，够把 3.19× 压到 1.5× 左右。
        // 亚像素同理被排除：判据吃的是覆盖盒，不是浮点椭圆本身。
        if (!p.sub && ellipseBodyContains(p.rect, s.safeClip())) {
            if (grad) {
                raster.fillRectGradient(s, p.rect, p.brush, s.format, gamma, cm);
            } else {
                raster.fillRectFast(s, p.rect, brush, cm);
            }
            break;
        }
        if (grad) {
            raster.fillGradient(s, p.contours, p.bounds, p.brush, s.format, gamma, cm);
        } else {
            raster.fill(s, p.contours, p.bounds, brush, cm);
        }
        break;
    }

    case CmdType::FillPath:
        // 唯一吃 FillRule 的分支：用户几何。描边/环形的轮廓是内部生成的，
        // 必须按非零环绕填（否则粗线自交处会被奇偶规则捅成洞）。
        if (grad) {
            raster.fillGradient(s, p.contours, p.bounds, p.brush, s.format, gamma, cm, p.fillRule);
        } else if (p.independentPaths) {
            raster.fillBatch(s,p.contours,brush,cm);
        } else {
            raster.fill(s, p.contours, p.bounds, brush, cm, p.fillRule);
        }
        break;

    case CmdType::StrokeRoundRect:
    case CmdType::StrokeEllipse:
        if (grad) {
            raster.fillGradient(s, p.contours, p.bounds, p.brush, s.format, gamma, cm);
        } else {
            raster.fill(s, p.contours, p.bounds, brush, cm);
        }
        break;

    case CmdType::StrokeRect: {
        if (p.sub) {
            // 浮点描边已经是环形轮廓了（buildPrim 里建好），直接填
            if (grad) {
                raster.fillGradient(s, p.contours, p.bounds, p.brush, s.format, gamma, cm);
            } else {
                raster.fill(s, p.contours, p.bounds, brush, cm);
            }
            break;
        }
        const int t = thicknessOf(p.thickness);
        const Rect& r = p.rect;
        if (grad) {
            raster.fillRectGradient(s, Rect(r.x, r.y, r.w, t), p.brush, s.format, gamma, cm);
            raster.fillRectGradient(s, Rect(r.x, r.bottom() - t, r.w, t), p.brush, s.format, gamma, cm);
            raster.fillRectGradient(s, Rect(r.x, r.y + t, t, r.h - 2 * t), p.brush, s.format, gamma, cm);
            raster.fillRectGradient(s, Rect(r.right() - t, r.y + t, t, r.h - 2 * t), p.brush, s.format, gamma, cm);
        } else {
            raster.fillRectFast(s, Rect(r.x, r.y, r.w, t), brush, cm);
            raster.fillRectFast(s, Rect(r.x, r.bottom() - t, r.w, t), brush, cm);
            raster.fillRectFast(s, Rect(r.x, r.y + t, t, r.h - 2 * t), brush, cm);
            raster.fillRectFast(s, Rect(r.right() - t, r.y + t, t, r.h - 2 * t), brush, cm);
        }
        break;
    }

    case CmdType::Line: {
        if (p.sub) {
            // 浮点端点：轴向也不再走矩形带 —— 10.5 的横线本来就该落成两行各半，
            // 这正是"125% 下细线不再忽有忽无"的那半个像素。
            if (grad) {
                raster.fillGradient(s, p.contours, p.bounds, p.brush, s.format, gamma, cm);
            } else {
                raster.fill(s, p.contours, p.bounds, brush, cm);
            }
            break;
        }
        const int t = thicknessOf(p.thickness);
        if (p.p0.y == p.p1.y) {
            const int x0 = std::min(p.p0.x, p.p1.x);
            const int x1 = std::max(p.p0.x, p.p1.x);
            if (grad) {
                raster.fillRectGradient(s, Rect(x0, p.p0.y, x1 - x0, t), p.brush, s.format, gamma, cm);
            } else {
                raster.fillRectFast(s, Rect(x0, p.p0.y, x1 - x0, t), brush, cm);
            }
        } else if (p.p0.x == p.p1.x) {
            const int y0 = std::min(p.p0.y, p.p1.y);
            const int y1 = std::max(p.p0.y, p.p1.y);
            if (grad) {
                raster.fillRectGradient(s, Rect(p.p0.x, y0, t, y1 - y0), p.brush, s.format, gamma, cm);
            } else {
                raster.fillRectFast(s, Rect(p.p0.x, y0, t, y1 - y0), brush, cm);
            }
        } else {
            // 斜线：整条笔画的轮廓已经在 buildPrim 里建好，渐变直接按轮廓填
            if (grad) {
                raster.fillGradient(s, p.contours, p.bounds, p.brush, s.format, gamma, cm);
            } else {
                raster.fill(s, p.contours, p.bounds, brush, cm);
            }
        }
        break;
    }

    case CmdType::Text:
    case CmdType::RichText: {
        const int atlasW = atlas_.width();
        const uint8_t* base = atlas_.pixels().data();
        for (const GlyphPlacement& g : p.glyphs) {
            const uint8_t* src = base + static_cast<size_t>(g.sy) * atlasW + g.sx;
            // 富文本逐字形带颜色：colored 为假时就是普通的整条指令颜色（老路径逐字节不变）
            const RasterBrush gb = g.colored ? makeBrush(g.color, s.format, gamma) : brush;
            if (g.rot90) raster.blitCoverageRot90(s, g.x, g.y, src, g.w, g.h, atlasW, gb, cm);
            else raster.blitCoverage(s, g.x, g.y, src, g.w, g.h, atlasW, gb, cm);
        }
        // 矢量彩色图层（COLR）：逐层填充，顺序即叠放顺序
        for (const ColorLayerPlacement& cl : p.colorLayers) {
            if (cl.brush.isGradient()) {
                raster.fillGradient(s, cl.contours, cl.bounds, cl.brush, s.format, gamma, cm);
            } else {
                raster.fill(s, cl.contours, cl.bounds, makeBrush(cl.brush.color, s.format, gamma), cm);
            }
        }
        // T3：斜排文字的预栅格化覆盖率块。这里只做一次 blit，不再重建边表。
        // 先和本 tile 求交，把 cov 指针偏移到可见区域，避免整块遍历后在 blitCoverage
        // 里再逐行丢弃（字形跨 tile 时能省掉大部分行）。
        for (const Prim::CovBlock& cb : p.covBlocks) {
            if (!cb.block || cb.block->cov.empty() || cb.dst.isEmpty()) continue;
            const Rect vis = cb.dst.intersected(s.safeClip());
            if (vis.isEmpty()) continue;
            const uint8_t* cptr = cb.block->cov.data() + static_cast<size_t>(vis.y - cb.dst.y) * cb.dst.w +
                                  static_cast<size_t>(vis.x - cb.dst.x);
            const RasterBrush rbr = makeBrush(cb.brush.color, s.format, gamma);
            raster.blitCoverage(s, vis.x, vis.y, cptr, vis.w, vis.h, cb.dst.w, rbr, cm);
        }
        // 位图字形（emoji）：像素已是预乘 BGRA，直接 over 上去
        for (const GlyphImagePlacement& gi : p.glyphImages) {
            if (!gi.image || gi.image->pixels.empty() || gi.dst.isEmpty()) continue;
            const Point at(gi.dst.x, gi.dst.y);
            if (cm) {
                blitPremulMasked(s, gi.image->pixels.data(), gi.image->width, gi.image->height, at, gamma, *cm);
            } else {
                blitPremul(s, gi.image->pixels.data(), gi.image->width, gi.image->height, at, gamma);
            }
        }
        // 下划线/删除线：矩形直接铺，跟字形同色（富文本每个片段可以是自己的颜色）
        for (const DecorPlacement& d : p.decor) {
            if (d.r.isEmpty()) continue;
            const RasterBrush db = d.colored ? makeBrush(d.color, s.format, gamma) : brush;
            raster.fillRectFast(s, d.r, db, cm);
        }
        break;
    }

    case CmdType::Image: {
        if (!p.image || p.image->empty()) break;
        // A serial render or a caller-supplied large tile can expose a full
        // scan. Bound the visible working set while preserving the original
        // source map, so every band samples at the same phase.
        if (s.clip.h>128 && engineConfig().rasterAlgorithm==RasterAlgorithm::AreaCoverage &&
            uint64_t(p.image->width)*p.image->height>=1024*1024) {
            const auto area=s.safeClip().intersected(p.bounds);
            for (int y=area.y;y<area.bottom();y+=128) {
                Surface band=s;
                band.clip=Rect(area.x,y,area.w,std::min(128,area.bottom()-y));
                drawPrim(p,band,gamma);
            }
            break;
        }
        if (p.hasXform) {
            if (p.quality == ImageQuality::Anisotropic && engineConfig().maxAnisotropy > 1) {
                // I2：带旋转/斜切时按椭圆足迹采样。4 邻点双线性在这里等于点抽样，
                // 斜着缩小的线条就是这样糊成一片的。
                // maxAnisotropy <= 1 表示"关掉各向异性"：此时椭圆比被夹到 1，
                // 新路径只会比双线性多花 3 倍时间做出一样的结果 —— 直接走双线性。
                resampleImageQuadAniso(s, *p.image, p.srcRect, p.localRect, p.xform, p.imageAlpha, cm, gamma,
                                       engineConfig().maxAnisotropy, engineConfig().mipmapDownscale);
            } else {
                // 其余档位：逆向映射 + 双线性。几何是仿射的，所以逐像素反算本地坐标
                // 再落到源像素上，边缘精度与轴对齐路径一致（都是 4 邻点双线性）。
                blitImageQuad(s, *p.image, p.srcRect, p.localRect, p.xform, p.imageAlpha, cm,
                              p.quality != ImageQuality::Nearest, gamma);
            }
        } else if (p.quality == ImageQuality::Box || p.quality == ImageQuality::CatmullRom ||
                   p.quality == ImageQuality::Lanczos3 || p.quality == ImageQuality::Anisotropic) {
            // 高质量档：核加权两遍可分离滤波（缩小时核自动加宽，真正抗锯齿）
            // 大比例缩小时先走 mip 链（I1），否则抽头数随缩放比平方增长
            // Anisotropic 在轴对齐时没有椭圆可言（足迹就是轴对齐矩形），直接走这条，与 Lanczos3 等价
            resampleImage(s, *p.image, p.srcRect, p.rect, p.imageAlpha, cm, p.quality, gamma,
                          engineConfig().mipmapDownscale);
        } else {
            blitImage(s, *p.image, p.srcRect, p.rect, p.imageAlpha, cm,
                      p.quality != ImageQuality::Nearest, gamma);
        }
        break;
    }

    case CmdType::NinePatch: {
        if (!p.image || p.image->empty()) break;
        // 九块与"目标矩形"的切分在 drawPrim 里做一次：prepare 阶段要把它烘进 Prim 的话
        // 每条指令得多背 18 个 int，而这里的整数运算比一次 blit 便宜得多。
        const Rect src = p.srcRect.isEmpty() ? Rect(0, 0, p.image->width, p.image->height) : p.srcRect;
        const NinePatchSlices sl = splitNinePatch(src, p.insets, p.rect);
        for (int i = 0; i < 3; ++i) {
            const int sw = sl.sx[i + 1] - sl.sx[i];
            const int dw = sl.dx[i + 1] - sl.dx[i];
            if (sw <= 0 || dw <= 0) continue;
            for (int j = 0; j < 3; ++j) {
                const int sh = sl.sy[j + 1] - sl.sy[j];
                const int dh = sl.dy[j + 1] - sl.dy[j];
                if (sh <= 0 || dh <= 0) continue;
                const Rect ssrc(sl.sx[i], sl.sy[j], sw, sh);
                const Rect sdst(sl.dx[i], sl.dy[j], dw, dh);
                if (p.quality == ImageQuality::Box || p.quality == ImageQuality::CatmullRom ||
                    p.quality == ImageQuality::Lanczos3) {
                    // 九宫格每块的源矩形都是整图子矩形，mip 的启用条件由 resampleImage 自己判
                    resampleImage(s, *p.image, ssrc, sdst, p.imageAlpha, cm, p.quality, gamma,
                                  engineConfig().mipmapDownscale);
                } else {
                    blitImage(s, *p.image, ssrc, sdst, p.imageAlpha, cm, p.quality != ImageQuality::Nearest,
                              gamma);
                }
            }
        }
        break;
    }

    case CmdType::Layer: {
        if (!p.layer) break;
        if (cm) {
            blitPremulMasked(s, p.layer->pixels.data(), p.layer->w, p.layer->h, Point(p.rect.x, p.rect.y), gamma, *cm);
        } else if (p.layer->opaque) {
            blitOpaque(s, p.layer->pixels.data(), p.layer->w, p.layer->h, Point(p.rect.x, p.rect.y));
        } else {
            blitPremul(s, p.layer->pixels.data(), p.layer->w, p.layer->h, Point(p.rect.x, p.rect.y), gamma);
        }
        break;
    }

    default:
        break;
    }
}

} // namespace nui
