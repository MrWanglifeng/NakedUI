// NakedUI - 引擎配置（内核）
// 渲染策略全部走这里，可由上层在运行时调整。
#pragma once

#include <functional>

namespace nui {

enum class RasterAlgorithm : unsigned char {
    NativeScanline = 0,
    AreaCoverage = 1,
};

// 任务调度器抽象：内核只依赖这个接口，线程池可替换成外部实现
class TaskScheduler {
public:
    virtual ~TaskScheduler() = default;
    virtual int workerCount() const = 0;
    // 把 [0, count) 分派给多个线程；fn 必须线程安全
    virtual void parallelFor(int count, const std::function<void(int)>& fn) = 0;

    // ---- M3：派发与等待两段式 ----
    // 默认实现 = 立刻做完，这样任何外部 scheduler 不改一行代码也仍然正确。
    // 真分离的意义在于：调用方在 submit() 之后、wait() 之前可以去做别的事
    // （窗口消息泵、开始录下一帧），UI 线程不必被光栅化堵死。
    //
    // 契约（Renderer::submit/waitRender 与这里一致）：
    //   1. submit() 与 wait() 必须**同一个线程**配对调用；
    //   2. submit() 之后、wait() 之前，fn 捕获的任何引用都必须保持有效；
    //   3. 未 wait() 就再次 submit() 是非法用法（会退化为串行，结果仍正确）。
    virtual void submit(int count, const std::function<void(int)>& fn) { parallelFor(count, fn); }
    virtual void wait() {}
    // 有没有 submit 了还没 wait 的活（默认实现永远 false：它已经同步做完了）
    virtual bool busy() const { return false; }
};

struct EngineConfig {
    // PDF evaluation can select a deterministic fixed-point area-coverage path.
    // NativeScanline remains the default for existing UI rendering.
    RasterAlgorithm rasterAlgorithm = RasterAlgorithm::NativeScanline;
    // 混合是否在线性空间做：sRGB 解码 -> 混合 -> 编码
    // 关：8 位 sRGB 直接混合，最快；开：半透明叠加与抗锯齿边缘过渡正确，边缘/文字慢一些
    // 注意：不透明整段填充两条路径结果相同，只有部分覆盖率像素有差异
    bool gammaCorrectBlend = false;

    // 动画时钟跟随显示器刷新率（用 DwmFlush 与合成器对齐）
    bool followRefreshRate = true;

    // tile 并行（多线程光栅化）
    bool multithreaded = true;
    // 工作线程数；0 = 自动（硬件线程数 - 1，至少 1）
    int threadCount = 0;
    // 单个任务至少包含的 tile 数，用来控制调度粒度
    int minTilesPerTask = 2;
    // 少于这么多 tile 就直接单线程做完：
    // 唤醒线程池的代价（每个线程一次 park/unpark）在局部重绘时远大于收益
    int minTilesForParallel = 4;
    // tile 边长（设备像素）
    int tileSize = 256;
    // tile 内再切成几条水平 band 当独立任务（M1：tile 内命令分片）。
    //   0 或 1 = 关；N = 至多切 N 条。
    // 只在"任务数喂不饱线程"时自动启用：splits = ceil(workers / tiles)，上限本值。
    // 每个 band 的像素互不重叠、也从不相加（AA、遮罩、渐变全在 band 内各自算），
    // 所以与整块 tile 逐位相同 —— 只是换了更小的 tileClip，不需要重放裁剪栈
    // （裁剪在 prepare 阶段已烘进每条 Prim 的 p.clip）。
    int maxTileSplits = 8;

    // ---- 抗锯齿质量档 ----
    // 形状/遮罩光栅化的垂直子采样数（每像素打几条子扫描线）。水平方向是解析积分
    // （逐段算面积），所以实际覆盖率档位 ≈ 该值 × 边缘跨度，不是 1/aaSamples 的硬量化。
    // 4 = 历史默认值（与之前任何一次基线逐位相同，UI 场景够用）；
    // 8/16 = 曲边更细腻，代价是填充时间线性增长（PDF 离线渲染建议 16）。
    // 字形蒙版固定 16 档（不进这个开关：图集按字形缓存，档位变了缓存会失效）。
    // 只在启动时设定：圆角/阴影遮罩按尺寸缓存，运行期改档对已缓存的遮罩不生效。
    int aaSamples = 4;
    // ---- 图层缓存预算（0 = 不限制）----
    // 一帧里最多重建几层。冷启动时 96 层同时失效会把 150 ms 压进一帧，
    // 限成 N 层之后：超出的层本帧降级（有旧内容就 blit 旧的，没有就当场直绘），
    // 后续帧继续在预算内补建，画面始终正确，只是缓存晚几帧补齐。
    int layerRebuildMaxPerFrame = 0;
    // 一帧里建层允许花的时间（毫秒）。比"按个数"更贴合机器差异，两者可同时生效。
    double layerRebuildBudgetMs = 0.0;
    // 所有图层像素总和上限（字节）。新层放不下时本帧不建、走直绘。
    // 注意：这是"防爆"阀门，别设得比整页图层总和还小，否则会退化成每帧直绘。
    size_t layerMemoryBudgetBytes = 0;

    // ---- mip 链降级（I1）----
    // 大比例缩小时先把源图沿 mip 链降到"剩余比例 ∈ [0.5,1)"，再让 Box/Lanczos3 等
    // 核加权档去采样。缩 1/16 时 Lanczos3 的抽头从 96×96 降到 ≤13×13，均值差 < 1 灰阶。
    // 关掉 = 回到"一级超宽低通"（老行为，可用于逐位复现基准图）。
    // 只影响 ImageQuality 的 Box / CatmullRom / Lanczos3 三档、比例严格 < 1/2、
    // 且源矩形是整张图的情况；Nearest/Bilinear 与九宫格切片永远不走 mip。
    bool mipmapDownscale = true;

    // ---- 各向异性采样上限（I2）----
    // ImageQuality::Anisotropic 时，一个设备像素在源空间里的椭圆足迹被切成多少个主轴样本。
    // 椭圆长短轴比 = 斜切/透视的"压缩比"，比值多大就需要多少个样本才能不糊。
    //   1  = 关（退化成"1 个样本 × 次轴一维核"，相当于各向同性）
    //   4  = 轻度斜切够用
    //   8  = 默认，覆盖到 1:8 的压缩
    //   16 = 上限，极端透视；成本同样是 16 倍（内存带宽受限）
    // 只在显式用了 Anisotropic 档时才生效，默认路径一像素都不碰。
    int maxAnisotropy = 8;

    // 注入外部调度器；为空则使用内建线程池
    TaskScheduler* scheduler = nullptr;
};

EngineConfig& engineConfig();
void setEngineConfig(const EngineConfig& cfg);

int hardwareThreadCount();

// 按当前配置解析出实际使用的调度器；返回 nullptr 表示单线程
TaskScheduler* effectiveScheduler();

} // namespace nui
