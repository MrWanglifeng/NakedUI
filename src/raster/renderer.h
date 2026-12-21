// NakedUI 内核：渲染器（DisplayList -> 逐 tile 光栅化，可多线程）
//
// 缓存策略（"图层缓存"）：
//   渲染器持有上一帧的 Prim 序列，指令内容哈希一致就直接复用——
//   包括已展开的轮廓、已定位的字形、已算好的包围盒。
//   于是"整棵控件树重录一遍指令"变得很便宜：paint() 只写指令，
//   真正的排版/建轮廓/查图集只在内容真的变了时才做。
#pragma once
#include "nakedui/core/engine.h"
#include "render_control.h"

#include "nakedui/graphics/display_list.h"
#include "nakedui/graphics/surface.h"
#include "rasterizer.h"
#include "shadow.h"
#include "text/glyph_atlas.h"

#include <cstdint>
#include <memory>
#include <unordered_map>
#include <vector>

namespace nui {

// 已定位好的字形实例：目标位置 + 图集源矩形
struct GlyphPlacement {
    int x = 0;
    int y = 0;
    int sx = 0;
    int sy = 0;
    int w = 0;
    int h = 0;
    bool rot90 = false;   // 落笔时逆时针转 90°（此时目标宽高 = h,w）
    // 富文本专用：逐字形颜色。colored == false 时沿用整条指令的 p.color（普通 drawText
    // 的唯一路径，逐字节不变）；只有 RichText 会把它置 true。
    Color color;
    bool colored = false;
};

// 文本装饰线（下划线/删除线）：矩形 + 自己的颜色（富文本每个片段一种颜色）
struct DecorPlacement {
    Rect r;
    Color color;
    bool colored = false;
};

// 文字里的彩色位图字形（emoji）：dst 已算好落点与尺寸
struct GlyphImagePlacement {
    Rect dst;
    GlyphImagePtr image;
};

// 文字里的矢量彩色图层：轮廓已是设备坐标（含落笔点平移）
struct ColorLayerPlacement {
    Contours contours;
    Rect bounds;
    Brush brush;
};

class Renderer {
public:
    // 全量重绘
    void render(Surface& target, const DisplayList& list);
    // 局部重绘：只光栅化 regions 覆盖的 tile（矩形应是 tile 对齐的，可来自 TileGrid）
    void render(Surface& target, const DisplayList& list, const std::vector<Rect>& regions);

    // 仅供离屏图元批次。按绘制顺序直接消费基础几何与文字，不保留逐项帧缓存。
    bool renderFlatBatch(Surface& target, const DisplayList& list);

    // ---- M3：派发与等待两段式 ----
    // render() == submit() + waitRender()，行为完全不变。
    // 拆开的意义：submit() 做完 prepare 与派发就返回，调用方可以在这段时间里
    // 泵一次 Windows 消息（PeekMessage）、开始录下一帧，而不是在 WM_PAINT 里干等
    // 光栅化结束 —— 高刷屏（144/240Hz）每帧只有 4~7 ms 预算，干等就是掉输入响应。
    //
    // 契约（违反会得到错误结果，不会崩）：
    //   1. submit() 与 waitRender() 必须**同一线程**配对；未配对就再次 submit()
    //      会先内部 waitRender() 收尾，代价是这一帧没有并行收益但结果正确。
    //   2. submit() 之后、waitRender() 之前，target 必须存活且不得被外部改写像素
    //      —— tile worker 正在往里写。
    //   3. 同一个 Renderer 被**两个线程**同时 submit() 是非法用法：第二次直接丢掉
    //      并计入 droppedFrames()（旧实现是一个裸 bool，那是数据竞争）。
    void submit(Surface& target, const DisplayList& list);
    void submit(Surface& target, const DisplayList& list, const std::vector<Rect>& regions);
    void waitRender();
    // 有没有"派发了还没等"的帧
    bool isRendering() const { return rendering_.load(std::memory_order_acquire); }
    // 累计因重入/跨线程并发被丢掉的帧数。以前这一帧是静默消失的，
    // "偶尔画面不刷新"根本无从定位；现在它是个能读的数字。
    size_t droppedFrames() const { return droppedFrames_.load(std::memory_order_relaxed); }

    GlyphAtlas& atlas() { return atlas_; }
    size_t lastPrimitiveCount() const { return prims_.size(); }
    size_t lastTileCount() const { return lastTiles_; }
    // 实际派发的任务数（开了 tile 内分片时 = tile 数 x 每 tile 切出的 band 数）
    size_t lastTaskCount() const { return lastTasks_; }
    // 评估用。仅对路径、图像及字形混合命令、单个重绘区域、多个任务启用，默认保持 UI 旧路径。
    void setPathBinningEnabled(bool enabled) { pathBinningEnabled_ = enabled; }
    // Prioritize tasks intersecting this page-device rectangle for the next frame.
    // Task geometry and path-bin indices remain unchanged.
    void setFocus(Rect focus) { focus_ = focus; }
    // Final, non-overlapping task rectangles only. May be called concurrently.
    // Backdrop passes have a global barrier and are published only as a full frame.
    void setTileCompleted(std::function<void(const Rect&)> callback) {
        tileCompleted_ = std::move(callback);
    }
    bool lastPathBinning() const { return !pathBins_.empty(); }
    size_t lastPathCandidates() const { return pathCandidates_; }
    bool lastParallel() const { return lastParallel_; }
    size_t lastReusedPrimitives() const { return lastReused_; }
    size_t lastRebuiltPrimitives() const { return lastRebuilt_; }
    // 帧内耗时拆解（毫秒）：prepare 是单线程排版/图集，raster 是 tile 光栅化
    double lastIndexMs() const { return lastIndexMs_; }
    double lastPrepareMs() const { return lastPrepareMs_; }
    double lastRasterMs() const { return lastRasterMs_; }
    // 图层缓存：本帧有几层是"重新光栅化"、几层是"直接 blit 命中"
    size_t lastLayerRebuilds() const { return lastLayerRebuilds_; }
    size_t lastLayerBlits() const { return lastLayerBlits_; }
    // 超预算被推迟的层：其中"有旧内容、先 blit 旧的"与"冷的、本帧直接画"分别计数
    size_t lastLayerDeferredStale() const { return lastLayerDeferredStale_; }
    size_t lastLayerFallback() const { return lastLayerFallback_; }
    // 本帧建层累计耗时（毫秒），用来验证预算是否生效
    double lastLayerMs() const { return lastLayerMs_; }
    int layerCount() const { return static_cast<int>(layers_.size()); }
    size_t lastLayerBytes() const { return lastLayerBytes_; }
    size_t lastMaskBytes() const { return lastMaskBytes_; }
    size_t maskCount() const { return masks_.size(); }
    // 阴影遮罩的缓存命中率（回归测试要看"同尺寸二次调用不再重算"）
    size_t shadowMaskCount() const { return shadowMasks_.size(); }
    size_t lastShadowBytes() const { return lastShadowBytes_; }

    // 一帧的观测快照（M7）：把散落的 lastXxx_ 收成一个结构，便于打点/导出/回归比对。
    // 刻意是"纯值、无分配"的 POD：UI 线程每帧取一次不会额外付钱。
    struct Stats {
        size_t prims = 0;        // 本帧指令数
        size_t tiles = 0;        // 本次光栅化的 tile 数
        size_t reused = 0;       // 跨帧复用的 prim
        size_t rebuilt = 0;      // 重新准备的 prim
        size_t layers = 0;       // 存活的图层数
        size_t layerRebuilds = 0;
        size_t layerBlits = 0;
        size_t layerDeferredStale = 0;
        size_t layerFallback = 0;
        size_t layerBytes = 0;
        size_t maskBytes = 0;
        size_t maskCount = 0;
        size_t shadowMasks = 0;   // 阴影遮罩缓存条目
        size_t shadowBytes = 0;
        double prepareMs = 0.0;  // 录制后到可派发（单线程）
        double rasterMs = 0.0;   // tile 光栅化
        double layerMs = 0.0;    // 建层累计
        bool parallel = false;   // 本次是否走了多线程 tile
        // T3：旋转文字覆盖率缓存
        size_t rotHits = 0;      // 本帧复用已有块的字形数
        size_t rotBuilds = 0;    // 本帧新建块的字形数
        size_t rotBlocks = 0;    // 缓存里现有块数
        size_t rotBytes = 0;     // 缓存占用（字节）
        size_t dropped = 0;      // 累计因重入/跨线程并发被丢掉的帧（M3）
    };
    Stats stats() const {
        Stats s;
        s.prims = prims_.size();
        s.tiles = lastTiles_;
        s.reused = lastReused_;
        s.rebuilt = lastRebuilt_;
        s.layers = layers_.size();
        s.layerRebuilds = lastLayerRebuilds_;
        s.layerBlits = lastLayerBlits_;
        s.layerDeferredStale = lastLayerDeferredStale_;
        s.layerFallback = lastLayerFallback_;
        s.layerBytes = lastLayerBytes_;
        s.maskBytes = lastMaskBytes_;
        s.maskCount = masks_.size();
        s.shadowMasks = shadowMasks_.size();
        s.shadowBytes = lastShadowBytes_;
        s.prepareMs = lastPrepareMs_;
        s.rasterMs = lastRasterMs_;
        s.layerMs = lastLayerMs_;
        s.parallel = lastParallel_;
        s.rotHits = lastRotHits_;
        s.rotBuilds = lastRotBuilds_;
        s.rotBlocks = rotBlocks_.size();
        s.rotBytes = lastRotBytes_;
        s.dropped = droppedFrames();
        return s;
    }

private:
    std::function<void(const Rect&)> tileCompleted_;
    struct Layer;

    // 圆角裁剪遮罩（按尺寸缓存，8 位覆盖率）
    struct Mask {
        int w = 0;
        int h = 0;
        float radius = 0.f;
        uint64_t frame = 0;
        std::vector<uint8_t> bits;
    };

    // T3：旋转字形的 8 位覆盖率块。轮廓在入缓存前已平移到"块左上角为原点"，
    // 于是块内容只由（字形, 角度, 亚像素相位）决定，与文字落在屏幕何处无关 ——
    // 平移、滚动、换位置都不会失效。用 shared_ptr 让 Prim 与缓存表共享生命周期：
    // 缓存剪枝只删"引用计数 == 1（仅缓存表持有）"的块，不会把正在用的块抽走。
    struct RotBlock {
        int w = 0;
        int h = 0;
        std::vector<uint8_t> cov;
        uint64_t frame = 0;
    };

    struct Prim {
        bool ready = false;
        CmdType type = CmdType::FillRect;
        Rect bounds;
        Rect rect;
        Rect clip;
        // ---- 亚像素几何（G3）----
        // sub == true 时 geometry 一律来自 rf/p0f/p1f（精确设备坐标），
        // 绘制走浮点轮廓；rect/bounds 仍是它们的覆盖盒，只用于剔除。
        bool sub = false;
        RectF rf;
        PointF p0f;
        PointF p1f;
        Color color;
        float radius = 0.f;
        float thickness = 1.f;
        Point p0;
        Point p1;
        // 渐变（brush.kind != Solid 时用）
        Brush brush;
        // 圆角裁剪：原始形状 + 解析好的遮罩指针（prepare 阶段一次性解析）
        RoundClip rounds[2];
        int roundCount = 0;
        // 任意路径裁剪：几何 + 落点（解析成遮罩后进 cm 的第三层）
        PathClip pathClip;
        // 软遮罩（S5）：解析好的覆盖率图进 cm 的第四层
        MaskSpec mask;
        ClipMask cm;
        // 组透明：PushOpacity 的配对位置（PopOpacity 的下标），以及 alpha
        size_t pair = 0;
        float opacity = 1.f;
        // 轮廓在准备阶段建一次，tile 光栅化时只读复用
        Contours contours;
        // 位图（type == Image）：像素共享、源矩形、不透明度、采样档位
        ImageRef image;
        Rect srcRect;
        float imageAlpha = 1.f;
        ImageQuality quality = ImageQuality::Bilinear;
        // 带任意变换的位图（旋转/斜切）：localRect + xform 做逆向映射采样
        Rect localRect;
        Mat2x3 xform;
        bool hasXform = false;
        // 九宫格（type == NinePatch）：四边固定宽度，设备像素
        Margins insets;
        // 文字：每条指令自带字形放置表，哈希命中时整段复用
        std::vector<GlyphPlacement> glyphs;
        // 文字里的彩色字形：位图（emoji 位图字体）与矢量图层（COLR）分开存
        std::vector<GlyphImagePlacement> glyphImages;
        std::vector<ColorLayerPlacement> colorLayers;
        // T3：任意角度文字。每个字形一块预栅格化的 8 位覆盖率 + 落点，
        // 每个 tile 只做一次 blitCoverage，不再重建边表/排序/扫描线。
        struct CovBlock {
            Rect dst;
            Brush brush;
            std::shared_ptr<const RotBlock> block;
        };
        std::vector<CovBlock> covBlocks;
        // 文本装饰线（下划线/删除线）：设备像素矩形；colored 为假时用本条指令的颜色画
        std::vector<DecorPlacement> decor;
        // 图层（type == Layer）：指向缓存的离屏位图
        const Layer* layer = nullptr;
        // 图层降级：本帧没建成层，改画 fallbackPrims_ 里 [fbBegin, fbBegin+fbCount) 这段
        // （这些 Prim 是层内子指令，坐标是"层内局部坐标"）
        size_t fbBegin = 0;
        size_t fbCount = 0;
        // 阴影（type == Shadow）：解析好的 8 位 alpha 遮罩 + 落点。
        // 落点已经包含了 spread/blur 的外扩和偏移，直接按遮罩尺寸 blit。
        const ShadowMask* shadow = nullptr;
        Point shadowAt;
        // 背景模糊（type == BackdropBlur）：模糊量（设备像素，>0 才生效）+ 不透明度在 imageAlpha
        float blurRadius = 0.f;
        // 混合模式（C2）：非 SourceOver 时这条指令先画进 tile 级离屏缓冲，再整片合成
        BlendMode blend = BlendMode::SourceOver;
        // 填充规则（G7）：只有 FillPath 读它（内部生成的轮廓恒 NonZero）
        FillRule fillRule = FillRule::NonZero;
        bool independentPaths = false;
    };

    // 一层离屏位图 + 它自己的 Prim 序列（与子列表同索引）
    struct Layer {
        int w = 0;
        int h = 0;
        PixelFormat format = PixelFormat::BGRA8;
        uint64_t hash = 0;
        bool valid = false;
        bool opaque = false;  // 全像素 alpha==255：blit 可以用逐行 memcpy
        uint64_t seenFrame = 0;
        std::vector<uint32_t> pixels;  // 预乘
        std::vector<Prim> prims;
        // 本帧排队待光栅化：Prim 已在 prepare 里建好，像素还没画。
        // 拆成两段是为了让"画像素"进线程池——建 prim 便宜且碰图集，必须单线程。
        bool pending = false;
    };

    void prepare(const DisplayList& list, PixelFormat format, bool gamma);
    void buildPrim(const DrawCmd& cmd, Prim& p);
    void emitText(const DrawCmd& cmd, Prim& p);

    // ---- T2：字形缓存预热 ----
    // 一个待栅格化的字形实例（相位来自排版结果，不能靠猜）
    struct GlyphKey {
        FontId font = 0;
        GlyphId glyph = 0;
        int phase = 0;
        bool operator==(const GlyphKey& o) const {
            return font == o.font && glyph == o.glyph && phase == o.phase;
        }
        bool operator<(const GlyphKey& o) const {
            if (font != o.font) return font < o.font;
            if (glyph != o.glyph) return glyph < o.glyph;
            return phase < o.phase;
        }
    };
    // 本帧要重建的文字指令里，图集缺的那些字形先并行栅格化，正常循环里就全命中了。
    // 只处理"会重建"的指令（与 prepare 的哈希复用判定一致），复用的帧不付这份成本。
    void prewarmGlyphs(const DisplayList& list);
    void collectTextGlyphKeys(const DrawCmd& cmd, std::vector<GlyphKey>& out);
    void collectRichTextGlyphKeys(const DrawCmd& cmd, std::vector<GlyphKey>& out);
    // 富文本（S3b）：多字体共享基线排版，逐片段颜色/装饰线
    void emitRichText(const DrawCmd& cmd, Prim& p);
    // 把字形/彩色字形/装饰线的真实上墨范围并进 p.bounds（tile 裁剪按它判，见 §10.20）
    static void uniteGlyphInk(Prim& p);
    void resolveMasks(Prim& p);
    const Mask* maskFor(const Rect& r, float radius);
    // 四角独立圆角遮罩：uniform 时走上面那个（缓存键与像素都逐位相同）
    const Mask* maskFor(const Rect& r, const Corners& corners);
    const Mask* maskForPath(const PathClip& pc);
    const Mask* maskForSpec(const MaskSpec& m);
    // 阴影遮罩（按 尺寸/圆角/模糊/内阴影/偏移 缓存，跨帧复用；frame 用于剪枝）
    const ShadowMask* shadowMaskFor(int w, int h, float radius, float blur, int dx, int dy, bool inset);
    void preparePathBins(const std::vector<Rect>& tasks, const Rect& region, int tileSize);
    void clearPathBins();
    void drawTask(Surface& target, const Rect& tile, size_t index, bool gamma) const;
    // 只画 [begin,end) 这段指令（背景模糊的分段渲染用；段内像素仍互不重叠，可并行）
    void drawTileRange(Surface& target, const Rect& tile, size_t begin, size_t end, bool gamma) const;
    // 背景模糊：抓已画内容 -> 三次盒式模糊 -> 按圆角覆盖率合成回 target
    void applyBackdrop(const Prim& p, Surface& target, bool gamma) const;
    void drawPrim(const Prim& p, Surface& target, bool gamma) const;
    // 一条指令在给定 tile 内的绘制（含图层降级的就地直绘）；组透明内部也复用它
    void drawPrimClipped(const Prim& p, Surface& dst, const Rect& tileClip, bool gamma) const;
    // 混合模式（C2）：把 p 画进 tile 级透明缓冲，再按 p.blend 整片合成到 dst
    void drawPrimBlended(const Prim& p, Surface& dst, const Rect& tileClip, bool gamma) const;
    // 不含 blend 分派的实际绘制（图层降级 + drawPrim）。隔离缓冲里复用同一套逻辑。
    void drawPrimInner(const Prim& p, Surface& dst, const Rect& tileClip, bool gamma) const;
    // 组透明：把 [begin,end) 这段指令画进离屏缓冲，再整块乘 alpha 叠上去
    void drawGroup(Surface& target, const Rect& tileClip, size_t begin, size_t end, float alpha, bool gamma,
                   int depth) const;
    void pruneMasks();
    // 给每个 PushOpacity 图元算出"整组内容包围盒"，让 tile 能整组跳过
    void computeGroupBounds();
    // 图层：内容哈希一致就只 blit，否则重新光栅化一次
    const Layer* prepareLayer(const DrawCmd& cmd, PixelFormat format, bool gamma);
    // 只画像素（prims 已就绪）：这一半写 pixels，不碰图集，可多线程并行
    void rasterizeLayerPixels(Layer& layer, bool gamma) const;
    // 本帧排队的层：并行光栅化后清空
    void flushPendingLayers(bool gamma);
    void pruneLayers();

    std::vector<Prim> prims_;      // 与 cmds 同索引，跨帧复用
    // 本帧"降级直绘"的层内子指令（每帧重建；只在超预算的帧里有内容）
    std::vector<Prim> fallbackPrims_;
    std::vector<uint64_t> hashes_;  // 本帧每条指令的内容哈希
    std::vector<uint64_t> prevHashes_;
    std::vector<Rect> tiles_;
    // M1：本帧实际派发的任务（tile，或 tile 内切出的水平 band）。tiles_ 只做计数/回归用。
    std::vector<Rect> bands_;
    std::vector<size_t> taskOrder_;
    Rect focus_{};
    RasterAlgorithm lastAA_ = RasterAlgorithm::NativeScanline;
    // 上一帧烘焙 Prim 时用的图集代际：不一致说明字形坐标被搬过，跨帧复用必须作废。
    std::uint64_t atlasGeneration_ = ~std::uint64_t{0};
    bool pathBinningEnabled_ = false;
    size_t pathCandidates_ = 0;
    size_t binnedPrimCount_ = 0;
    std::vector<Rect> binnedTasks_;
    std::vector<std::vector<uint32_t>> pathBins_;
    std::unordered_map<int, Layer> layers_;
    std::unordered_map<uint64_t, Mask> masks_;
    std::unordered_map<uint64_t, Mask> specMasks_;  // 软遮罩（S5）：按 spec 缓存
    // T3：旋转字形覆盖率缓存。键 = 字形 + 角度位模式 + 亚像素相位（不含位置）
    std::unordered_map<uint64_t, std::shared_ptr<RotBlock>> rotBlocks_;
    size_t lastRotBytes_ = 0;
    size_t lastRotHits_ = 0;
    size_t lastRotBuilds_ = 0;
    void pruneRotBlocks();
    // 阴影遮罩：值里带 std::vector，unordered_map 的节点地址稳定，
    // 所以 Prim 里存裸指针是安全的（rehash 只重链，不搬元素）
    struct ShadowEntry {
        ShadowMask mask;
        uint64_t frame = 0;
    };
    std::unordered_map<uint64_t, ShadowEntry> shadowMasks_;
    size_t lastMaskBytes_ = 0;
    size_t lastSoftMaskBytes_ = 0;  // 软遮罩（S5）单独记账
    size_t lastShadowBytes_ = 0;
    uint64_t frameNo_ = 0;
    size_t lastLayerRebuilds_ = 0;
    size_t lastLayerBlits_ = 0;
    size_t lastLayerDeferredStale_ = 0;
    size_t lastLayerFallback_ = 0;
    double lastLayerMs_ = 0.0;
    // 本帧建层预算的记账
    int layerBudgetUsed_ = 0;
    double layerBudgetSpentMs_ = 0.0;
    // 自适应层数上限：layerRebuildBudgetMs > 0 时，按上一帧实测耗时回灌这个值（初值≈不限）
    int layerAdaptiveCap_ = 256;
    std::vector<Layer*> pendingLayers_;
    size_t lastLayerBytes_ = 0;
    GlyphAtlas atlas_;
    size_t lastTiles_ = 0;
    size_t lastTasks_ = 0;
    size_t lastReused_ = 0;
    size_t lastRebuilt_ = 0;
    bool lastParallel_ = false;
    double lastIndexMs_ = 0.0;
    double lastPrepareMs_ = 0.0;
    double lastRasterMs_ = 0.0;
    // 重入保护：render() 会 prepare 进 prims_ 再派发 tile 任务。若绘制过程中又被
    // 同步触发一次 render（同一窗口的第二条 paint 路径），后一次会就地清掉 prims_，
    // 而 worker 正在读它 —— 直接跳过后一次，等这一帧画完。
    //
    // M3 起：这是**原子**。以前是裸 bool，而 paint 路径（win32_backend）与 docking
    // 路径（dockmanager）可能落在不同线程上 —— 对同一窗口并发 paint 时那是未定义行为，
    // 表面上"偶尔花屏"，实际是编译器有权把 flag 读到寄存器里而永远看不到变化。
    // 现在改成 compare_exchange，抢不到的那一方明确丢帧并计数。
    std::atomic<bool> rendering_{false};
    // 已 submit 但还没 waitRender（同一线程语义，不需要原子）
    bool submitted_ = false;
    // submit() 的起点，用来在 waitRender() 里算出包含等待的真实耗时
    double frameT0_ = 0.0;
    std::atomic<size_t> droppedFrames_{0};
};

} // namespace nui
