# Canvas 能力欠账（NakedUI 视角）

> 标尺不是"能不能渲染 PDF"，而是**拿 NakedUI 写一个 2026 年的现代桌面应用够不够用**。
> 基线：`include/nakedui/graphics/canvas.h` + `src/graphics|raster|image|core` 当前代码。
>
> 图例：**P0** 使用者写不出来、只能丑绕；**P1** 能做但观感/性能不达标；**P2** 现代框架标配，晚补要返工；
> **P3** 可选。`[多核]` = 直接影响多核利用率。预估 = 我实现含单测的工作量（人日）。
>
> **2026-12-14 去重复核**：与代码逐条对照，**删掉 6 条"基础设施别的文件里已经实现"的**、
> 修正 4 条口径，合计从 101 人日降到 **89**。账目见第九节，别再重报这几条。

---

## 一、已经具备的（不要重复造）

变换栈（`save/translate/scale/rotate/setTransform`，录制期烘进几何）、描边样式（cap/join/miter/dash）、
`clipPath` 覆盖率裁剪、渐变跟随变换（`Brush::toDevice`）、`beginOpacity` 真组透明、`beginLayer` 图层缓存、
`drawImage` 双线性/最近邻、`Bitmap` + PNG/BMP 解码、可变字体 + COLR + 双向 + 竖排 + 下划线/删除线、
`TextLayout`（`font.h:203`）命中与选区、`Renderer::stats()` 观测。

**去重后补进本节的七项（原清单误记为缺）**：

| 能力 | 落在哪 | 说明 |
|---|---|---|
| 单行省略号 elide | `canvas.h:66 TextEllipsis` + `renderer.cpp:630` | 已在用 50 处（tableview / treeview / dockarea / colorpicker…），**控件早已不手切字符串** |
| 位图任意变换（旋转/镜像/斜切） | `display_list_canvas.cpp::drawImage` + `renderer.h Prim.hasXform` | 变换非轴对齐时自动写 `localRect/xform`，渲染端逆映射 + 双线性；另有 `Bitmap::rotated90/mirrored` |
| 九宫格拉伸 | `image.h` `ImageFit::NinePatch` / `setNinePatch` / `paintNinePatch(Canvas&, Rect)` | 作为 `Image` 控件能力存在，**不在 Canvas 基类**；用法见该头注释 |
| 亚像素文字落位 | `text_tuning.h subpixel`（默认 on）+ `font.cpp:350` | `textTuning().subpixel=false` 才是整像素退化档 |
| 图层容量策略 + 命中率回报 | `core/engine.h` 三个 layer 预算 + `Renderer::Stats{layerRebuilds,layerBlits,layerDeferredStale,layerFallback,layerMs}` | 含 `layerAdaptiveCap_` 按上帧耗时回灌 |
| 组透明离屏缓冲复用 | `renderer.cpp::drawGroup` 的 `static thread_local bufs` | 已经是按线程池化，不是每 tile 新分配 |
| tile 尺寸/并行粒度可调 | `EngineConfig{tileSize, minTilesPerTask, minTilesForParallel}` | 只是"不会自己按内容挑档"，不是没有 |

**"Canvas 缺什么"不要再往"PDF 需要什么"上靠**。下面只列**任何 UI 都会被卡住**的。

---

## 二、P0 —— 现代 UI 写不出来，合计 **17.5 人日**

### S1 阴影与发光（drop shadow / inner shadow / glow）—— 2.5 天 —— **已完成**（2026-12-14，见 §10.19）

**现状**：`Widget::shadowExtent()` 只是"告诉父层我要外扩多少"，**没有任何绘制支持**。
`filterpanel.cpp` 里是"底部硬阴影"（几条半透明矩形），菜单干脆没有投影（OVERVIEW 4.5 已记）。
**后果**：卡片、弹层、菜单、悬浮工具栏、焦点光晕全部要各控件自己画硬边。
**做什么**：`Canvas::drawShadow(Rect, radius, ShadowSpec{offset, blur, spread, color, inset})`；
内部用可分离盒式模糊（3 次 box ≈ 高斯）生成 8 位 alpha 遮罩并缓存（键 = 尺寸 ^ 圆角 ^ 模糊半径）。
**验收**：单测验"外扩不越界 / 内阴影只裁在形状内 / 同尺寸二次调用命中缓存"；bench 加一档 96 张卡片带阴影。
**落地**：`CmdType::Shadow` 单指令 + `src/raster/shadow.{h,cpp}` 纯函数遮罩 + 渲染器按尺寸缓存；
`shadow_test`（41 段）与 `blend_mask_test` 全绿，96 卡片 0.88 → 2.69 ms（软影，详见 §10.19）。

### S2 四角独立圆角 + 描边画在内部 —— 1.5 天 —— **已完成**（2026-12-15，见 §10.22）

**现状**：`fillRoundRect(r, radius, …)` 只有一个 `radius`；描边恒为"以边界为中心线"外扩。
**后果**：卡片"上圆下直"、页签"上圆下直"、气泡"三角角"，都得拼两个矩形 + 两个圆角。
**做什么**：`CornerRadius{tl, tr, br, bl}` 重载；`StrokeStyle` 加 `StrokeAlign{Inside, Center, Outside}`。
**验收**：四角各画一个不同半径的卡片，四角像素与解析解误差 ≤ 1；`Inside` 描边不越出矩形一像素。

### S3b 富文本片段 —— 2 天 —— **已完成**（2026-12-15，见 §10.25）

**现状**：一次 `drawText` 只能一个颜色、一个字号。`visuals` 里的"高亮关键字"是叠画两遍。
**后果**：代码高亮、搜索结果高亮、@昵称着色、单位混排（"12<small>px</small>"）都写不出来。
**做什么**：`TextRun{text, color, fontSpec}` + `drawRichText(Rect, spans, flags)`，内部仍走同一套排版，
保证 baseline 一致、换行按 run 边界。
**验收**：一行三个颜色 + 两种字号的文本，与"分开三次 drawText 手工定位"的像素差 ≤ 1；
`measureText` 版本与绘制版本宽度一致。

### S5 遮罩层 `beginMask` —— 2 天 —— **已完成**（2026-12-15，见 §10.24）

**现状**：只有 `clipRect` / `clipRoundRect` / `clipPath`，全是**硬裁剪**（`ClipMask` 三层都是几何）。
**后果**：渐变淡出（长列表上下边缘）、抗锯齿圆形头像、镂空图标、噪声边缘，全都做不出来。
**做什么**：`beginMask(ImageRef alphaMask)` / `beginMask(Brush 渐变)`，复用现有 `ClipMask` 结构，
把"几何遮罩"扩成"几何 + 图像"第三层。
**验收**：线性渐变遮罩下画纯色矩形，边缘 alpha 单调递减且与 stop 对齐；嵌套（遮罩 + 圆角裁剪）乘积正确。

### S6 后端能力查询 `caps()` —— 0.5 天 —— **已完成**（2026-12-15，见 §10.23）

**现状**：所有新能力都是"默认实现空转"，上层无法知道拿到的是真实现还是静默降级
（例如 `clipPath`、`drawTextRotated`、`beginLayer` 的默认实现就是空转）。
**做什么**：`struct CanvasCaps { bool clipPath, mask, blendModes, imageXform, shadow, mipmap, subpixel; int maxGradientStops; }` + `virtual CanvasCaps caps() const`。
**验收**：每个 `true` 都有对应单测能跑通；`false` 的降级路径也有测试。

### M1 `[多核]` tile 内命令分片 —— 4 天 —— **已完成**（2026-12-15，见 §10.27）

**现状**：并行粒度 = 一个 tile（`renderer.cpp:997 parallelFor(tileCount, …)`）；一条 tile 内的上千条命令仍单线程顺序光栅化。
**后果**：`nakedui_bench` 的 3840×2160 / 1041 cmd 看着很均匀，但真实场景（一张大图表、一个 2 万行的表）
是"1 个 tile 里塞满命令"，此时 20 线程只有 1 个在干活。
**做什么**：tile 内按"无重叠 + 无依赖"切 2–8 个 band，命令先按 band 裁剪剔除（现在只裁到 tile 级）。
**验收**：bench 新增"1 tile / 8000 cmd"档，1→8 线程 speedup ≥ 4x。

### M2 `[多核]` 显式 task graph —— 5 天 —— **已完成**（2026-12-15，见 §10.26）

**现状**：`TaskScheduler` 只有 `parallelFor(count, fn)`（`core/engine.h:10`）；`TaskQueue` 是"每线程一条队列"。
无 DAG、无优先级、无统一取消。
**后果**：所有调用方各写一套调度，无法共享核、无法统一取消（PDFWidget 的瓦片 + OCR + 缩略图就是三套）。
**做什么**：`nui::Tasks`：提交时带 `deps` / `priority` / `cancelToken`，按核数自动扩缩，
支持 `wait()` 与"提交即忘"；`TaskQueue` / `TaskScheduler` 作为底层实现保留。
**验收**：`tests/task_graph_test.cpp`：菱形依赖顺序、取消后不再启动新节点、优先级插队、10 万节点 < 20ms。

---

## 三、P1 —— 观感与性能，合计 **26.5 人日**

| 条目 | 现状（代码事实） | 使用者的痛 | 天 |
|---|---|---|---|
| S7 模糊（backdrop / 高斯） | 无（OVERVIEW 记 `BlurUtils` 缺） | 弹层"磨砂玻璃"、Mica 背景、模态遮罩虚化 | 3 | **已完成**（2026-12-15，见 §10.33） |
| G3 子像素坐标 | 几何是整数 `Rect`，`display_list_canvas` 用 `lround` 取整（`RectF/PointF` 已有，Canvas API 不收） | 125%/150% 缩放下细线闪、1px 边框忽有忽无 | 2 | **已完成**（2026-12-15，见 §10.28） |
| G8 浮点线宽 | `strokePath(..., int width)`、`drawLine(..., int width)` | 0.5px 分隔线画不出来，只能取整 | 1 | **已完成**（2026-12-15，见 §10.29） |
| G9 dash offset | `StrokeStyle.dashes` 有、`offset` 无（`stroke.cpp::splitByDash` 从 0 相位起） | 虚线动画（跑马灯边框）、PDF/图表里的相位都丢了 | 0.5 | **已完成**（2026-12-15，见 §10.29） |
| G7 even-odd 填充 | ~~`fillPath` 只有非零环绕~~ | ~~自交轮廓（星形、齿轮、镂空图标）留洞留错~~ | 1 | **已完成**（2026-12-15，见 §10.36） |
| C4 渐变多 stop + midpoint | `brush.h:45 GradientStop stops[4]` 定长 | 现代渐变（分层阴影、金属、玻璃）4 个 stop 不够；无 midpoint 出现灰带 | 1.5 |
| C2 混合模式 | ~~无 `BlendMode`，只有 source-over~~ | ~~高亮、荧光笔、正片叠底做不了~~ | 2 | **已完成**（2026-12-15，见 §10.34） |
| C6 渐变描边 | ~~`strokePath` 只吃 `Color`~~ | ~~霓虹描边、渐变边框只能拿两个形状差集模拟~~ | 1.5 | **已完成**（2026-12-15，见 §10.35） |
| I1 mipmap | `drawImage(smooth)` 只有双线性 | 缩略图、大图预览摩尔纹 | 3 | **已完成**（2026-12-15，见 §10.30） |
| I3 `[多核]` 缩放可调度 | `Bitmap::scaled` 同步跑完 | UI 线程缩 4000×3000 掉 3 帧 | 2 | **已完成**（2026-12-15，见 §10.32） |
| I4 采样档暴露 | `drawImage(..., bool smooth)` 只有两档；`Bitmap::Sampling{Nearest,Bilinear,Box}` 三档只在 `Bitmap::scaled` | `drawImage` 表达不了"图标锐、照片柔" | 0.5 | **已完成**（2026-12-15，见 §10.31） |
| I2 各向异性 | 无 | 斜看的表格线/图纸糊成一片 | 2 |
| I5 图像版本标识 | `ImageData` 无 id/version（只有 `ImageRef` 指针比较） | 换内容后图层哈希/缓存无法判定可复用 | 1 |
| T2 `[多核]` 字形缓存预热 | 首绘时同步栅格化（无预热路径） | 新字号首次显示卡一下 | 2 |
| T3 旋转文字缓存 | `drawTextRotated` 非 90° 每帧取轮廓→旋转→填充（`canvas.h:198` 注释已声明） | 旋转标题多时 CPU 明显 | 1.5 |
| M3 `[多核]` 录制/渲染无锁交接 | `Renderer::rendering_` 重入保护 + 调用方 `wait()` 靠同步 | 高刷屏偶发 UI 被渲染拖住 | 2 |

---

## 四、P2 —— 标配，晚补要返工，合计 **38.5 人日**

| 条目 | 天 |
|---|---|
| M6 `[多核]` SIMD 热点（blit/缩放/alpha/扫描线）—— 代码里**零** intrinsics | 6 |
| T5 复杂脚本整形（阿拉伯/印度语系） | 5 |
| G5 路径布尔运算（并/交/差）—— `path.h` 无任何 op | 4 |
| C3 颜色管理 sRGB → ICC —— 只有 `srgbToLinearChannel` 近似 | 4 |
| M4 `[多核]` 字形/路径/图像缓存并发 | 4 |
| R5 GPU / Direct2D 后端 | 10+ |
| C5 图案填充 `PatternBrush` —— `BrushKind` 只有 Solid/Linear/Radial/Sweep | 2 |
| R4 命令层优化（同色合并、裁剪剔除） | 2 |
| M5 `[多核]` tile→线程亲和 | 1 |
| M8 `[多核]` tile 尺寸自适应 —— `tileSize` 可配但不会按内容自选 | 0.5 |

---

## 五、P3 —— 可选，**6.5 人日**

高位深/浮点/CMYK 像素格式 3、HDR 标记 2、竖排文本装饰 0.5、噪声填充 1。

**明确不做**：JPEG 解码（保持零第三方）。

---

## 六、不属于 Canvas 但同属"地基欠账"的

指向 `docs/OVERVIEW.md` §4.3（`effects` 零实现、`WidgetAnimator` 控件动画编排、多色图标、
`ThemeEditor`、资源打包、i18n），以及 §4.5（菜单真投影、焦点链无障碍语义）。
滚动惯性/回弹、控件间拖放（现在只有 `WM_DROPFILES` 文件拖入）也在那一类里，不算 Canvas 的账。

---

## 七、建议顺序

1. **S1 + S2**（阴影、分角圆角）—— 4 天，视觉档次的一半在这两条。
2. **M2 → M1**（先调度再分片）—— 9 天（M2 **已完成**，见 §10.26），决定大页面/大表格是否丝滑。
3. **S5 + S6**（遮罩、caps）—— 2.5 天，把降级路径立规矩。
4. **I1 + I3 + I4 / G3 + G8 + G9**（图像缩放、几何精度）—— 10 天。
5. ~~**S7** 模糊~~、~~**C2** 混合模式~~、~~**C6** 渐变描边~~、~~**G7** even-odd 填充~~（已完成，见 §10.33 / §10.34 / §10.35 / §10.36），现代观感这条线到此闭环。
6. **S3b** 富文本 2 天（**已完成**，见 §10.25），然后 M4/M5/M6。

**总计约 89 人日**（P0 17.5 / P1 26.5 / P2 38.5 / P3 6.5）。P0 做完，"能不能写出一个像样的现代 UI"就过了。

---

## 八、验收（每条都要能跑）

- 视觉：`nakedui_bench --verify` 仍是 `0 / 8294400 px differ`；**视觉回归改用
  `nakedui_golden --check bench\golden\scene.bin`**（固定场景 + 分块指纹，见 `bench/golden/README.md`），
  gamma 走单独的 `scene-gamma` 基线。
- 几何精度：`nakedui_aa_report --scale 16`，看"均值 |Δ| / 最大 / ≥8 占比"，基准值见 `docs/AA-REPORT.md`。
- 性能：`nakedui_bench` 的 `scale:` 段（1/2/4/8/16 线程），且必须含两档"极端不均"场景。
- 一致性：每条都要有 `build/ut/*.exe` 单测；`-Wall -Wextra` 零告警。

---

## 九、2026-12-14 去重记录（原清单 → 代码事实）

| 原条目 | 原判 | 实际 | 代码位置 | 省下 |
|---|---|---|---|---|
| S3a 文字省略号 | 缺 1 天 | **已实现** | `canvas.h:66` / `renderer.cpp:630`，50 处在用 | 1 |
| S4a 图像变换 | 缺 3 天 | **已实现** | `display_list_canvas.cpp::drawImage` + `Prim.hasXform` | 3 |
| S4b 九宫格 | 缺 1.5 天 | **已实现**（在 `Image` 层） | `image.h::NinePatch/paintNinePatch` | 1.5 |
| T4 亚像素文字 | 缺 2 天 | **已实现** | `text_tuning.h subpixel` / `font.cpp:350` | 2 |
| R2 图层容量 + 命中回报 | 缺 1 天 | **已实现** | `engine.h` 三预算 + `Renderer::Stats` | 1 |
| R3 离屏缓冲池 | 缺 1.5 天 | **已实现** | `renderer.cpp::drawGroup` 的 thread_local 池 | 1.5 |
| G3 子像素坐标 | 3 天 | **已落地**（`RectF/PointF` 全套重载 + `fillRectSub` + 浮点轮廓，见 §10.28） | `geometry.h` / `canvas.h` / `rasterizer.cpp` | 1 |
| M8 tile 自适应 | 1.5 天 | 改 0.5 天（`tileSize` 已可配） | `core/engine.h` | 1 |
| I4 采样档暴露 | 0.5 天 | **已落地**：`ImageQuality` 五档（Nearest/Bilinear/Box/CatmullRom/Lanczos3），`bool smooth` 保留为兼容重载 | `image.h` / `canvas.h` / `raster/resample.cpp` | 0.5 |

净减 **12 人日**：101 → 89。

---

## 十、性能与正确性总纲（2026-12-14 定调，动手前先读这一节）

三条总纲，后续所有 Canvas 改动都必须服从，违反其一即为缺陷：

**① 坐标默认物理 1:1，DPI 是显式选择，不是隐式缩放。**
Canvas 收到的坐标**永远**是设备像素；库不做"逻辑像素 × 显示比例"的隐式换算。
UI 资源（图标、装饰位图）需要跟 DPI 时，由资源自己声明密度（`Image::setPixelRatio(dpr)`），
换算发生在**资源侧**，不污染 Canvas 契约。理由：OnePDF 一类"页面位图 = 设备像素"的负载
在 1:1 下命中 exact 快路（实测 9 倍于重采样路径），而隐式缩放会把这条快路整体废掉。

**② SIMD 三级分发，逐级回退，一份源码。**
`NAKEDUI_SIMD`（编译期强制档）→ 运行期 CPUID 探测 → SSE2 保底 / AVX2 主力 / AVX-512BW 顶档。
AVX-512 启用条件必须**同时**满足 CPUID 与 XCR0 的 bit5/6/7（否则 `zmm` 上跑出非法指令）。
内核用 `__attribute__((target(...)))` + `#pragma GCC target` 分 TU，不做全工程 `-march=native`；
编译加 `-mprefer-vector-width=256` 防 AVX-512 降频。NT store（`_mm256_stream_*`）只用于
最终上屏缓冲，不能用于会被重读的中间表面（绕过缓存反而变慢）。

**③ 0 像素差是硬指标，近似必须走显式开关。**
多线程/分片/SIMD 都必须与单线程标量参考**逐位一致**。为达成这点，扫描线覆盖率改为**定点**
（浮点加法重排会破坏逐位一致性）；重采样在预乘空间用固定顺序 float 累加（顺序固定即可复现）。
任何"更快但差 1 bit"的路径只允许挂在 `EngineConfig::fastApprox` 后面，默认关闭。

### 10.1 采样档位规格（`nui::ImageQuality`，已落地）

| 档 | 用途 | 缩小 | 放大 |
|---|---|---|---|
| `Nearest` | 像素画、1:1 精确位图 | 最近邻 | 最近邻 |
| `Bilinear` | 默认、UI 小图 | 双线性（有摩尔纹） | 双线性 |
| `Box` | UI 缩小首选 | 面积平均（核随 1/scale 加宽） | 退化为双线性 |
| `CatmullRom` | 高质量缩放、锐利 | 可分离核 + 负瓣 | 同上 |
| `Lanczos3` | "质量拉满" | 可分离核 a=3 | 同上 |

实现：`src/raster/resample.cpp`，两遍可分离、预乘空间 float 累加、权重归一化、clamp-to-edge、
负瓣后 RGB 压到 A 以内（防过冲黑边）；合成公式与 `rasterizer.cpp::blitImage` **完全一致**
（否则同一张图两条路径出不同像素）。`Image` 控件的 `quality()==Auto` 时按
"缩小超过 1.5× → CatmullRom，其余 Bilinear"自动选档。

### 10.2 UI 资源 DPI 口径（已落地）

- `Image::setPixelRatio(0)` = 物理 1:1（默认，老行为不变）；`>0` = 资源密度，
  设备尺寸 = 图像尺寸 × `scaleFactor / pixelRatio`。
- 九宫格边宽随密度折算（否则 150% 下边框会变细一半）。
- **SVG 图标强制按像素尺寸重渲染**：`iconGeometry(id, sizePx, strokeQ)` 的缓存键含 `sizePx`，
  DPI 变化 → `sizePx` 变化 → 必然重新展开路径，绝不缩放旧几何（缩放会糊边且线宽失真）。
  契约由 `tests/raster/icon_dpi_test.cpp` 钉住。

### 10.3 已修缺陷（本轮）

- `hashCmd` 对 `CmdType::Image` 只哈希 image/srcRect/alpha/smooth，**漏了 hasXform/localRect/xform**：
  方形图旋转 90°/180° 时 AABB 不变 → 哈希相同 → 复用旧 prim → 画面停在上一个方向。
  现已补全 xform 六分量与 `quality`。
- `bench --verify` 比的是"同进程单线程 vs 多线程"，**仓库没有 golden 参考图**，
  所以 0 px differ 只证明线程确定性，**挡不住视觉回归**。→ **已补**：`bench/golden.cpp`
  （`nakedui_golden`）固定 1280x720 场景 + 每 tile 一个 FNV-1a 指纹；已验证跨进程逐字节一致、
  `--mt 0/1` 与 `--tile 64/128/256` 全部逐字节一致。含文本的基线是同机同字体的（README 写明）。
- "`kSubSamples = 4` 只有 5 档灰"这句要限定成**轴对齐边**（4–5 档）；曲边因为横向精确累加有
  57–95 档。对超采样真值的误差：均值 **0.02 灰阶**、最大 25 灰阶。见 `docs/AA-REPORT.md`。

### 10.4 待办优先级（在 §七 之上，按"先算法后 SIMD"）

0. ~~单层遮罩快路径~~ **已落地**：`ClipMask::rowBase` 每行只算一次基址，多层遮罩先按精确 `/255` 合成到线程缓冲，内层按"255 连续段"批量覆写。

   实测（同一台机器、同一次运行）：圆角遮罩 + 单色 2.169 ms → **0.893 ms**，相对单色铺满的倍数 10.8x → **2.93x**，`--verify` 仍 0 px differ。
1. 组透明单图元降级：`beginOpacity` 只包一个图元时直接乘 alpha，不建离屏层（实测 54 倍差距的主因，仍是最大单笔）。

3. 图标覆盖缓存：同位置连续帧的图标区域直接 memcpy。
4. 上述三条做完再上 SIMD —— 否则是"给已经跑满内存带宽的循环加宽指令"，
   实测单色铺满 1080p 已达 41 GB/s（写带宽上限），SIMD 在该档**零收益**。
5. `CmdType::NinePatch` 单指令化（现在 `Image` 控件靠 9 条 `drawImage` 拼，见 §一 表）。

### 10.5 SIMD 分发底座（已落地）

`src/raster/simd.{h,cpp}` + `src/raster/blend_simd.cpp`：

- 档位：`Scalar / Sse2 / Avx2 / Avx512(AVX-512BW)`。`cpuLevel()` 走 CPUID + XCR0，
  AVX2 要 XCR0 bit1/2，AVX-512 还要 bit5/6/7；`NAKEDUI_SIMD=scalar|sse2|avx2|avx512`
  只能往下压，不能越级。
- 内核按 TU 用 `__attribute__((target(...)))` 单独编译，全局编译选项不动。
- **开机自检降档**：每个档位首次使用前，用 16 个人工挑选的像素跑一遍内核与标量参考比对，
  不一致就自动降到下一档。这样"本机没有 AVX-512、没法实测"不会变成"在 AVX-512 机器上花屏"。
- 关键算术：`floor(x/255)` 在 SIMD 里写成 `(x * 0x8081) >> 23`（x ∈ [0, 65025]），
  由 `tests/raster/simd_blend_test.cpp` 穷举 3.5 亿像素验证与整数除法逐位相等。

已接入：`drawGroup` 的组透明合成行（gamma=off 分支）。gamma=on 仍走标量（那条是浮点线性混合，
等覆盖率定点化一起做）。

**实测（同一台机器，单色铺满 0.210 ms ≈ 9.9 GPix/s 作为基准）**：

| 场景 | 改造前 | 改造后 | 相对单色 |
|---|---|---|---|
| 组透明 0.5 + 单色 | 11.02 ms | **1.72 ms** | 36.2x → **8.1x** |
| 其中纯 SIMD 贡献（NAKEDUI_SIMD=scalar 对比） | — | 7.79 ms → 1.72 ms | **4.5x** |

`--verify` 仍 0 px differ；bench 内已有的像素断言 `组透明 单圆=FF4B6BA7 重叠=FF4B6BA7` 不变。

### 10.6 SIMD 后续清单（按收益排序）

1. ~~`blitImage` 双线性/最近邻~~ → 已完成，见 §10.8。
2. ~~`fill`/`fillRectFast` 的半透明 `blendPixel` 行（半透明纯色、圆角半透明卡片）~~ → 已完成，见 §10.9。
3. ~~组透明的离屏缓冲按"组内容包围盒"裁剪~~ → 已完成，见 §10.9。
4. ~~覆盖率扫描线改定点~~ → 先测了，**证伪**：扫描线本身只占整屏填充的 3%，
   真正的账在"每 tile 每行重扫一遍"，见 §10.13。
5. ~~真 SSE2 内核（32 位乘法要拆 16 位，收益被拆解开销吃掉，暂缓）~~ → 已完成，见 §10.11。
   原先的"暂缓"判断是错的：拆成 16 位车道不是开销，反而比 32 位车道更快（少一半 `vpmulld`）。
6. ~~`CmdType::NinePatch` 单指令化（九宫格目前仍是 9 条 `drawImage`，属命令数/清晰度问题，
   不是像素吞吐问题）~~ → 已完成，见 §10.10。
7. ~~`fillGradient` 的半透明 + 渐变行（"渐变铺满已只有 1.33x 单色"是个假象）~~ → 已完成，见 §10.12。
   那条 1.33x 只说明**竖向**渐变退化成了逐行 `fill`；横向/对角/径向每像素一次除法或开方，
   实测 13~16x 单色，是这批里最贵的一处。

### 10.7 图片路径实测结论（2026-12-14，含一次被回退的改动）

```
1024² → 1024² 1:1        : 0.167~0.183 ms   ≈ 22 GB/s
1024² → 1920×1080 双线性 : 1.53~1.79 ms     ≈ 1.3 GPix/s
1024² → 1920×1080 最近邻 : 0.36~0.41 ms     ≈ 5 GPix/s
1024² → 480×270  缩小    : 0.45~0.49 ms
```

- **1:1 已经跑在内存带宽上**（4 MB 读 + 4 MB 写 / 0.18 ms ≈ 22 GB/s），对它做 SIMD 没有收益。
  我一度把 exact 路径改成"整行交给 compositePremulRow"，AVX2 档与原来打平，但标量档从
  0.18 ms 掉到 0.53 ms（函数指针挡住跨行内联与 GCC 自动向量化），**已回退**。
  教训写在这里：exact 路径不要再碰。
- 真正低效的是**双线性缩放**（1.3 GPix/s，不到 1:1 的 1/17）。它是 4 点插值，每像素要 4 次
  非连续取源像素；SIMD 化必须用 `vpgatherdd`，估收益 2x 左右（gather 吞吐是瓶颈）。
  另一条路是把放大档改成可分离两遍（连续访存，能到 3~4 GPix/s），但两遍会多一次取整，
  **像素会变**，只能在显式质量档（Box/CatmullRom/Lanczos3）下用，不能替换默认 Bilinear。

### 10.8 双线性缩放的 SIMD（已落地）

`simd::bilinearRowPremul()`：AVX2 内核用 4 次 `vpgatherdd` 取四个源点，32 位整数加权和
（权重 (256-fx)(256-fy) 等，和 ≤ 65536，通道和 ≤ 16.7M，不溢出），再走与 `overPremultiplied`
同式的合成。仅在 `无遮罩 && gamma off && 整体 alpha 满档 && sx16 不溢出 int32` 时启用，
其余仍走标量循环。AVX-512 版**没有单独写**：这台机器没有 AVX-512，写出来只能靠 16 像素自检兜底，
是纯风险；AVX-512 机器落到 AVX2 内核，gather 吞吐本来就吃满，差别很小。

| 场景 | 改造前 | 改造后 |
|---|---|---|
| 1024² → 1920×1080 双线性 | 1.53~1.79 ms | **0.54~0.62 ms**（2.8x） |
| 1024² → 480×270 双线性 | 0.45~0.49 ms | **0.17~0.26 ms**（2.4x） |
| 1024² → 1024² 1:1 | 0.17 ms | 不动（已在带宽上） |

**一个真 bug（已修）**：4 点插值的源像素若不是合法预乘（通道 > alpha，例如随机噪声图），
插值结果可能 `alpha == 0` 而通道非 0。标量路径靠 `composite()` 里的 `(c>>24)==0` 提前返回挡住，
SIMD 内核算出 `ia = 255` 会把它当"全透明源"合成，把颜色写进目标 —— 表现为噪点图放大后个别像素
变成饱和色。修法：`ca == 0` 的 lane 用 `blendv` 保留原目标。`bilinear_simd_test` 的
"放大 3x" 用例（故意用随机像素）就是照这条抓出来的，别把它改成"合法预乘"。

### 10.9 组透明的两刀（2026-12-14，已落地）

**第一刀：离屏缓冲按"组内容包围盒"裁剪。** 原来每个 group 在每个 tile 上都按整块
`tileClip`（256×256 = 256 KB）清零、绘制、合成，一张 120×40 的半透明卡片也要付整个 tile 的钱。
现在 `drawGroup` 先扫一遍组内图元的 `bounds ∩ clip` 求并集（外扩 1 px 兜边界取整），
只用 `g` 这一块当离屏坐标原点；`g` 为空直接返回。

**第二刀：单图元 + 不透明纯色矩形的"alpha 折叠"。** 组里只有一个"无遮罩、非渐变、
`color.a == 255` 的 `FillRect`"时，把组 alpha 折进笔刷 alpha 直接画进目标，整块省掉离屏缓冲
（清零 + 绘制 + 读回 + 写回四趟内存）。等价的依据：`cov == 255` 时
`blendPremultiplied(dst, src, 255)` 与 `overPremultiplied(dst, src)` 展开是同一个式子；
`floor(c*a/255)` 的取整顺序也与 `scalePremul` 一致，所以是**逐位相等**，不是"看起来一样"。
带遮罩 / 渐变 / 半透明源的组不走这条（先乘覆盖率还是先乘组 alpha，取整顺序不同）。

**第三刀：半透明纯色的行级 SIMD（`simd::fillRowPremul`）。**
`dst = overPremultiplied(dst, srgb)` 的常量色覆盖行，AVX2 内核用**16 位车道**
（一个 ymm 8 像素，`vpmulhuw(x,0x8081)>>7` 复用同一个 `floor(x/255)` 恒等式），
AVX-512BW 版 16 像素一组；两档都要过 16 像素自检，否则降档。接入点三处：
`fillRectFast` 无遮罩半透明行、`fillRectFast` 遮罩里的"255 连续段"、
`fill` 扫描线实心段。`sa == 0` 一律提前返回（哪怕通道非 0 这种非法预乘也不许写目标）。

**实测（同一台机器，单色铺满 0.21 ms ≈ 9.6 GPix/s 为基准）**：

| 场景 | 原始 | 第一刀后 | 全部三刀后 | 标量档对照 |
|---|---|---|---|---|
| 组透明 0.5 + 单色（铺满） | 11.02 ms | 1.72 ms | **0.41 ms** | 3.52 ms |
| 200 张 120×40 卡片 组透明 0.5 | ~52 ms | 0.95 ms | **0.42 ms** | 1.76 ms |
| 半透明单色 50%（铺满） | — | — | **0.40 ms** | 3.57 ms |
| 圆角半透明填充 | — | — | **0.91 ms** | 4.09 ms |
| 圆角遮罩 + 半透明 | — | — | **1.10 ms** | 4.20 ms |

> 那条 ~52 ms 不是笔误：整块 tile 语义下，200 个小组每个都要清零 + 合成 65536 像素，
> 实际工作量是组内容的 27 倍。包围盒裁剪把这一项直接抹掉，是这一轮最大的一刀。

**验收**：新增 `tests/raster/group_fold_test.cpp`（折叠路径 / 多图元离屏路径 / 嵌套组 / 空组，
共 397040 像素全部与手算参考逐位相等）；`simd_blend_test` 增加 [5] 常量覆盖行，
含 `sa=0/1/128/254/255` 与"sa=0 但通道非 0"的非法预乘探针。全部 57 个单测退出码 0，
`--verify` 0 / 8294400 px differ，`gamma off/on` 差异仍是 4.9970%（未受本轮改动扰动）。

**踩到的坑**：`sa == 0` 的非法预乘（通道非 0）在 `overPremultiplied` 里是"原样返回 dst"的
提前返回语义，SIMD 的 `dst + 0 = dst` 推导在这个输入下会把通道加进目标 —— 由 [5] 的
"sa=0 但通道非 0"用例当场抓住，修法是入口处 `(srgb >> 24) == 0` 直接返回。

### 10.10 九宫格单指令化（`CmdType::NinePatch`）

**原来是 9 条 `drawImage`**：`Image::paintNinePatch` 自己算切片、逐个调 `drawImage`。毛病不在
像素吞吐（9 块加起来还是一样的像素），而在：① 每次九宫格绘制都要 9 条指令、9 次 `prepare`
哈希、9 个 `Prim`；② 切缝由控件层算，别的调用方（Ribbon 按钮皮肤、聊天气泡）想用就得再抄
一遍取整规则，抄错就是一条颜色不对的接缝；③ 边宽折算（图像像素 → 设备像素）散落在控件里。

**现在的分层**：

- `include/nakedui/graphics/ninepatch.h`：`NinePatchSlices` + `splitNinePatch(src, insets, dst)`，
  唯一一份切片几何。两条钳制必须有：源侧边宽 ≤ 源图（否则源矩形反向），目标侧边宽 ≤ 目标一半
  （否则中间块负宽，画出反向拉伸的脏边）。
- `Canvas::drawNinePatch` 默认实现：`splitNinePatch` + 9 次 `drawImage` —— 任何 Canvas 实现
  不改也不会缺能力，同时它就是测试的参照实现。
- `DisplayListCanvas::drawNinePatch`：轴对齐时录**单条** `CmdType::NinePatch`（带 `Margins insets`，
  设备像素）；非轴对齐（旋转/斜切）退回基类 9 条 —— 斜切下"九宫格"没有定义，角块会被拉成
  平行四边形，宁可走 9 条各自逆映射，至少方向是对的。
- `Renderer::prepare` 只搬字段、`bounds = cmd.rect`；`drawPrim` 里现算 `splitNinePatch` 再对 9 块
  分发到 `blitImage` / `resampleImage`。**切片不进 `Prim`**：每条指令多背 18 个 int 只为了省
  18 次整数运算，不划算。
- `hashCmd` 把 type 扩成 `Image || NinePatch` 并混入 insets 四项 —— 不混的话，改了边宽会命中旧
  prim，画面停在上一版（这个坑由 `[4] insets 参与 hash` 钉住）。
- `Image::paintNinePatch` 改成一条 `drawNinePatch`，自身只剩"图像像素 → 设备像素"的折算：
  默认物理 1:1 直接照抄，给了 `pixelRatio` 才乘 `scaleFactor/pixelRatio`。

**坐标口径（重要，容易错）**：几何到 `DisplayListCanvas` 这一层**已经是设备像素**，`scale_`
只进字号与 `dp()`（`Canvas::dp` = logical × scaleFactor）。所以 insets 的换算只跟**变换**的
缩放走（`m_.scaleAvg()`），不能再乘 `scale_` —— 多乘一个就是 150% 下边框变粗，
这个错误我在第一版里写出来，被 `[6]` 当场抓住。

**验收**：`tests/raster/ninepatch_test.cpp`（六段）——切片几何（含超界钳制、目标不足两倍边宽）、
**单指令 vs 手写九块逐位相等**（Nearest/Bilinear/Box/CatmullRom/Lanczos3 五档 + 源矩形偏移，
全部 0 px differ）、insets 参与 hash、非轴对齐退回 9 条、坐标口径。全部 58 个单测退出码 0，
`--verify` 0 / 8294400 px differ，`gamma off/on` 4.9970% 未动。

**顺带发现（未改，待定）**：`DisplayListCanvas::fillRoundRect` 的 `cmd.radius` 写的是
`dp(radius) * m_.scaleAvg()`，而 `strokeRect` 的 `cmd.thickness` 是 `width * m_.scaleAvg()`
（没有 `dp`）。控件侧 `visualDp()` 已经把半径换成设备像素再传进来，所以半径在 DPI≠100% 时
被**多乘了一次 `scale_`**（150% 下圆角比设计值大 1.5 倍），线宽则是对的。这属于"改了会动像素"
的独立问题，不在九宫格范围内，先记在这里。

### 10.11 真 SSE2 内核（保底档，三级分发补齐）

**原来 SSE2 档是假的**：分发链里有这个档位，实现却是标量参考。当时的理由是"32 位整数乘法在
SSE2 下要拆成 16 位，拆解开销吃光收益"——这个判断错了。**16 位车道本来就更划算**：
一个通道值 8 位、系数 8 位，乘积 ≤ 65025 天生落在 16 位里，`vpmulhuw`（`_mm_mulhi_epu16`，
SSE2 就有）直接给出高位，比 32 位车道的 `vpmulld`（要 SSE4.1，且吞吐更差）快得多。
AVX2 的 `fillRowPremul` 早就是这么写的，SSE2 版照抄即可，只是车道数一半。

**`compositeSse2`**：一次 4 像素（解包后 16 个 16 位通道）。`floor(x/255)` 复用同一个恒等式
`(x*0x8081)>>23 == mulhi_epu16(x,0x8081)>>7`；`pa` 的 alpha 用
`shufflehi(shufflelo(pa, 0xFF), 0xFF)` 复制满该像素四条 lane（SSE2 没有 `pshufb` 的跨 lane 变体，
用这两条最便宜）；`pa==0 → 保留 dst` 用 `cmpeq` 出掩码再 `andnot/and` 混合（不依赖 SSE4.1 的
`blendv`）；整向量源 alpha 全 0 用 `movemask(cmpeq(and(s,0xFF000000),0))==0xFFFF` 直接跳过。

**内核隔离实测**（`build\nakedui_simd_bench.exe`，1080p，7 次最好值）：

| 档位 | composite（组透明合成） | fill（常量色覆盖） |
|---|---|---|
| scalar | 7.376 ms | 3.413 ms |
| sse2 | **1.718 ms**（4.3×） | **0.561 ms**（6.1×） |
| avx2 | 1.455 ms | 0.277 ms |
| avx512bw | 本机不支持，编得进、自检兜底 | 同左 |

composite 在 SSE2→AVX2 之间只差 18%：这条路径已经不是乘法瓶颈，是 load/store 与掩码，
车道翻倍吃不到两倍。fill 还差 2 倍，符合"纯乘加流"的预期。

**端到端（`nakedui_bench`，同一台机器）**：

| 场景 | scalar | sse2 | avx2 |
|---|---|---|---|
| 组透明 0.5 + 单色（铺满） | 3.598 ms | 0.803 ms | 0.402 ms |
| 半透明单色 50%（铺满） | 3.587 ms | 0.785 ms | 0.399 ms |
| 圆角半透明填充 | 4.267 ms | 1.336 ms | 0.908 ms |
| 200 小卡片 组透明 0.5 | 1.831 ms | 0.486 ms | 0.425 ms |

**踩到的两个坑（都是"测试绿了但其实没跑"型）**：

1. **自检失败会静默退回标量**。第一版 SSE2 内核写错，`verifyLevel` 判它不等 → `checkedLevel()`
   降档到标量 → 穷举测试全过（标量对标量）、bench 的 sse2 数字与 scalar 一模一样。
   破案靠两件事：内核隔离测速（两档数字一致到小数点后三位，不可能）＋ 加 `activeLevel()`
   把"真正在跑的档"暴露出来，`simd_blend_test` 新增 [6] 档位阶梯，请求哪档就必须是哪档。
2. **宏把组 alpha 焊死**。`NUI_SCALE16(v)` 里内嵌了 `va`（组 alpha），over 那一半要乘的是
   `(255 - pa)`，用它就变成"再乘一次 a"，`d*ia` 全错。宏拆成 `NUI_DIV255(v)` 与
   `NUI_SCALE16(v, mul)`，系数显式传入，并在注释里写明为什么不能焊死。

**验收**：`simd_blend_test` 穷举 3.5 亿像素在 scalar / sse2 / avx2 三档逐位相等（AVX-512 本机
跳过），新增 [6] 档位阶梯；`--verify` 0 / 8294400 px differ；新增 `bench/simd_bench.cpp`
（`nakedui_simd_bench`）用于单独看内核档位比值，不再需要临时脚手架。

### 10.12 渐变行 SIMD 化 + LUT 缓存（横向/对角/径向）

§10.6 第 ⑦ 项原写着"渐变铺满已只有 1.33x 单色，优先级低"——**那个 1.33x 是竖向渐变的假象**：
`Brush::linear(rect, true)` 的 from.x == to.x，t 只跟行号有关，退化成"每行一次 fill"。
换成横向/对角/径向（同一台机器、同一个 bench），实测是 **13~16x 单色**，比组透明还贵：

| 场景（1920×1080，多线程） | 改动前 | 改动后 | 倍数 |
|---|---|---|---|
| 竖向渐变铺满（一行一色） | 0.280 ms | 0.213 ms | 1.3× |
| 横向渐变铺满 | 2.917 ms | 0.575 ms | **5.1×** |
| 对角渐变铺满 | 2.812 ms | 0.568 ms | **5.0×** |
| 径向渐变铺满 | 3.508 ms | 0.714 ms | **4.9×** |
| 圆角 + 对角渐变 | 3.335 ms | 1.044 ms | **3.2×** |
| 200 小卡片 对角渐变 | 1.106 ms | 0.362 ms | **3.1×** |

（改动前/后同属一版二进制，用 `NAKEDUI_SIMD=scalar` 压到标量档做的 A/B，避免跨版本比数字。）

**内核**（`src/raster/blend_simd.cpp`，`simd::gradRow`）：一批 8/16 像素，三件事都在寄存器里：

1. **算 t**：`cvtepi32_ps → (x-ox)*dx + (cy-oy)*dy → divps`（径向是 `sqrt(ddx²+ddy²)` 再除）。
   运算顺序与 `gradientT` 一字不差；`(cy-oy)*dy` 是行不变量，提到循环外（同值同序，位精确）。
   **不许**把除法换成乘倒数、**不许**把 t 改成累加 —— 两者都会改像素。
2. **取色**：`cvttps(clamp(t*255+0.5, 0, 255))` → `vpgatherdd` 直接抓 256 项 LUT。
   夹取必须在转 int **之前**：`cvttps` 对超出 int 范围的值给 INT_MIN，`t=+inf` 会被截成 0 号色。
3. **落点**：LUT 全不透明且无遮罩 → 直写；否则 `over`（走 16 位车道，`vpmulhuw` 直接给高位）。
   半透明色标 / 遮罩边缘走同一条。

**浮点一致性靠编译选项兜底**：`target("avx512f,avx512bw")` 自带 FMA，GCC 默认
`-ffp-contract=fast` 会把 `a*b+c` 收缩成 `fma`（最低位变、像素差 1）。CMake 里给
`blend_simd.cpp` 单独加 `-ffp-contract=off`；AVX2 档本身没有 FMA，天然安全。

**三条顺带的路子**：

* **遮罩切段**：`simd::mask255Run` 把覆盖率行切成"整段 255"交给内核，边缘那圈零散像素
  仍逐像素（原代码一字未改）。圆角遮罩内部整行都是 255，所以这一步把"圆角卡片 + 渐变"
  从 5x 慢拖回到 3x 慢。
* **去掉横向渐变的 `t += dt` 增量快路**：它跟"每像素重算 t"的结果**不逐位相同**（增量会漂），
  而且已经打不过 SIMD 内核。删掉之后横向渐变既更快也更准（和通用式完全一致）。
* **LUT 缓存**（`gradLutFor`，thread_local 4 条，键 = 色标位模式 + 像素格式的 FNV-1a）：
  256 项 LUT 只跟色标有关，而 UI 里同一支主题渐变会被成百个控件反复画。
  一张 120×40 的卡片逐像素成本约 1.4 us，重建 LUT 又是差不多的时间 —— 小渐变上等于翻倍。

**SSE2 档故意没有渐变内核**（负结果，别再试）：

* 第一版用 `_mm_setr_epi32(4 次 LUT 读)` 拼像素：SSE2 目标下展开成一串移位/或
  （`pinsrd` 要 SSE4.1），线性 1.33 ms / 径向 3.24 ms（径向比标量 3.12 还慢）。
* 第二版改成"4 次标量查表写回栈 + 一次 16 字节载入"：4 个 4 字节写接一个 16 字节读
  是典型的存储转发停顿，线性退化到 2.69 ms，比标量还慢 27%。
* 结论：**没有 gather 的架构上这件事不划算**，SSE2 档直接落标量（`simd_bench` 里 sse2 的
  grad 列与 scalar 完全一致，可现场验证）。AVX2 起步才有 4.1×/2.0×（线性/径向）。

**内核隔离实测**（`nakedui_simd_bench`，1080p，7 次最好值）：

| 档位 | composite | fill | grad 线性 | grad 径向 |
|---|---|---|---|---|
| scalar | 7.373 ms | 3.448 ms | 2.110 ms | 3.164 ms |
| sse2 | 1.756 ms | 0.615 ms | 2.128 ms（=标量） | 3.163 ms（=标量） |
| avx2 | 1.509 ms | 0.327 ms | **0.515 ms**（4.1×） | **1.559 ms**（2.0×） |
| avx512bw | 本机不支持，编得进、自检兜底 | 同左 | 同左 | 同左 |

径向只拿到 2.0×：这条路径是 `sqrtps` + `divps` + gather 三段串行，gather 延迟藏不住，
AVX-512 的 16 车道能改善但本机测不了。

**踩到的坑：自检覆盖不到"没内核的档位"**。给 `verifyLevel` 加渐变探针时，SSE2 档没有对应
内核，探针拿"没动过的缓冲"和标量结果比 → 判不等 → **整档静默降级成标量**（composite 的
数字当场和 scalar 一模一样）。修法：探针只对真有内核的档位（AVX2/AVX-512）跑。教训与 §10.11
第 1 条同源：**任何"逐档比对"的测试，都必须先确认该档真的在跑**。

**验收**：新增 `tests/raster/gradient_simd_test.cpp`（`gradient_simd_test`）五段 ——
行内核逐档 vs 手算参考（线性对角/横向/近退化/径向 × 直写/over × 非对齐起点 × 202 像素含尾巴）、
`mask255Run` 切段必须恰好覆盖 255 像素、端到端 scalar vs sse2/avx2 各 0 px differ、
矩形渐变三条快路逐像素等于通用式、LUT 缓存挤掉后重画不串味。
`--verify --gamma`：`0 / 8294400 px differ (0.0000%)`、`gamma off/on` 仍是 `4.9970%`、
`组透明 单圆=FF4B6BA7 重叠=FF4B6BA7 OK`、`圆角裁剪 OK`、`8x8 逐像素校验 OK`。

### 10.13 圆角矩形的 tile 内部快路（原第 ④ 项的证伪 + 真正的账）

原计划下一步做"覆盖率扫描线定点化"，理由是怀疑逐行除法/浮点累加贵。**先测，结论是证伪的**。

**第一步：把扫描线单独拿出来量**（同一块 1920×1080 表面、同一支笔，直接调 `Rasterizer`，
绕开渲染器与分块）：

| 画法 | 时间 | 相对单色 |
|---|---|---|
| `fillRectFast`（快路） | 0.194 ms | 1.00× |
| 轮廓 `fill`（矩形轮廓） | 0.224 ms | 1.15× |
| 轮廓 `fill`（圆角轮廓 r=40） | 0.219 ms | 1.13× |

整块表面一次画完，扫描线只比 memset 贵 **25 µs（约 3%）**——一次除法 14 个周期、
每行 8 次，共 8640 次除法 ≈ 0.04 ms，还大多被写带宽掩盖。定点化最多值这 25 µs，
**不值得动 0 像素差的底线**。

**第二步：同样的像素，只改分块方式**（`Renderer` 默认 256×256 tile）：

| 分块 | 1 tile | 4 tile | 40 tile |
|---|---|---|---|
| 圆角轮廓填充 | 0.219 ms | 0.363 ms | **0.569 ms** |

同样的像素量，切得越碎越慢，2.6×。原因很直白：**同一行会被每一列 tile 各扫一遍**。
块越窄，能拿来掩盖那 ~50 ns/行 扫描开销的 memset 越短，这笔账就整个露出来。
也就是说：圆角的钱不在扫描线算法里，而在"每 tile 每行重扫一次轮廓"这个结构上。

**改法（纯优化、逐位等价）**：一块 tile 只要整块落在圆角矩形的**直边带**里（碰不到任何圆角），
覆盖率就恒为 255，与 `fillRectFast` / `fillRectGradient` 的输出**逐位相同** —— 这类 tile
在真实布局里占绝大多数，直接走矩形快路。判据取"水平中带"或"垂直中带"，两侧留 1 像素余量
（圆弧末端那一像素的浮点端点可能落在 rx±eps，不能赌它恰好是 255）。

**收益**（1080p，单线程 / 多线程）：

| 场景 | 改前 | 改后 |
|---|---|---|
| `FillRoundRect` 铺满 单色 | 0.587 ms（2.71× 单色） | **0.262 ms（1.23× 单色）** |
| 同上，渲染器口径 单线程 | 0.570 ms | **0.239 ms** |
| 同上，渲染器口径 多线程 | 0.182 ms | **0.095 ms**（比同面积 FillRect 的 0.104 还快） |

多线程那一栏快过纯矩形，是因为圆角 tile 里有一半直接是 `std::fill` 整块覆写，
少了 `fillRectFast` 的逐行循环头开销；差异在噪声量级，但至少说明这条路已经不再是瓶颈。

**一个被证伪的中间尝试（记下来别再试）**：先怀疑是竖边那次除法，加了
`x0 == x1 ? x0 : ...` 的竖边短路（逐位安全，因为 `t*0 == +0`）。实测 0.590 → 0.582 ms，
**基本没变**。所以那 ~50 ns/行 是"千刀万剐"（子采样循环、交点排序、winding、addSpan、
sink 的两次零填 + 边缘循环），不存在一刀砍掉的大头。

**验收**：新增 `tests/raster/roundrect_tile_test.cpp`（`roundrect_tile_test`）——
参考是"整块表面一次轮廓填充"（永远走慢路），实测是"渲染器多 tile"（内部命中快路），
两者逐字节比对。覆盖 铺满 r=40 / r=0 / r=400（被夹取，快路一次都不命中）/ r=-5 /
骑在 tile 边界的中等卡片 / 不贴边小卡片 × 单色 / 半透明 / 对角渐变 × gamma off·on ×
单线程·多线程 vs 单线程，共 48 段全部 `0 px differ`。
`--verify --gamma` 复跑仍是 `0 / 8294400 px differ`、`4.9970%`、`FF4B6BA7`。

**写这个测试时踩的坑**：多线程那条的第一版把"已经填好的参考缓冲"当成了初始画布，
于是半透明被叠了两遍、不透明在边缘像素上差出一档（`a*c` 再叠一次 `a*c`），
报出一堆假的 `多线程 ≠ 单线程`。教训：**A/B 两边必须各自从同一张空画布开始**。

全部 59 个单测只有 `ribbon_test` 失败（此前已确认与本轮无关）。

### 10.14 圆角裁剪的遮罩摘除（直边带 tile 免查表）

**起因**：§10.13 之后重新按单线程口径测「`clipRoundRect` + 填充」，发现它比
`FillRoundRect` 贵出一大截：

| 1080p 单线程 | 改前 |
|---|---|
| 单色铺满（无遮罩） | 0.201 ms（1.00×） |
| 单色铺满 + 圆角遮罩 | **0.694 ms（3.45×）** |
| 半透明 50%（无遮罩） | 0.372 ms（1.00×） |
| 半透明 50% + 圆角遮罩 | **1.038 ms（2.79×）** |

`prepare` 一直是 0.000 ms，所以钱不在遮罩生成/解析，全在 `fillRectFast` 里那句
"每个像素再乘一次覆盖率表"。而这块表在**直边带内恒为 255**——乘了等于没乘。

**改法**（`src/raster/renderer.cpp`，`drawPrim` 开头）：
`roundRectBodyContains()` 判据（§10.13 新增的那个函数）直接复用，只是这次判的是
**遮罩层的矩形**而非 prim 自己的矩形。命中就把 `cm` 置空，后面所有分支自动走无遮罩快路，
输出逐位相同（乘 255 是恒等）。前提三条，缺一不可：

1. `p.cm.count == 1` —— 只有单层遮罩。两层相乘时"某层恒 255"不足以摘掉整组。
2. `p.roundCount >= 1` —— 那一层必须来自圆角裁剪（`p.rounds[0]`），才有几何可判。
3. `!p.pathClip.valid()` —— 有路径裁剪时 `cm` 里还有一层任意形状的覆盖率，摘不得。

**收益**（1080p）：

| 场景 | 改前 | 改后 | |
|---|---|---|---|
| 圆角遮罩 + 单色 单线程 | 0.694 ms（3.45× 单色） | **0.233 ms（1.16×）** | 3.0× |
| 圆角遮罩 + 单色 多线程 | — | **0.117 ms** | |
| 圆角遮罩 + 半透明 单线程 | 1.038 ms（2.79×） | **0.411 ms（1.10×）** | 2.5× |
| 圆角遮罩 + 半透明 多线程 | — | **0.171 ms** | |

也就是说：圆角卡片内画东西，代价从"比不裁贵 3.5 倍"回到"比不裁贵一成"。
剩下那一成是边界 tile（碰得到圆角的那一圈）仍然老老实实查表，属正常开销。

**验收**：新增 `tests/raster/roundclip_mask_test.cpp`（`roundclip_mask_test`）。
参考侧**手工**造一张 `makeRoundRectMask` 覆盖率表交给 `Rasterizer::fillRectFast /
fillRectGradient` 整块铺（永远带遮罩，不经过 tile 判定）；实测侧走渲染器渲染
`clipRoundRect + fillRect`（内部绝大多数 tile 会摘掉遮罩）。12 个用例 × gamma off·on ×
（单线程 / 多线程 / 多线程 vs 单线程）共 72 段，全部 `0 px differ`：
铺满 r=40 ×（单色 / 半透明 / 渐变）、卡片(60,40,400×300) r=24 ×（单色 / 半透明 / 渐变）、
小卡片(101,83,262×181) r=16、r=0、r=400（全圆角，直边带为空 → 快路一次不命中）、r=-5、内缩填充。
`--verify --gamma` 复跑仍是 `0 / 8294400 px differ`、`4.9970%`、`FF4B6BA7`、`圆角裁剪 OK`。

**记一笔 bench 自己的 bug**：上一轮我在「渲染器口径」块末尾用**默认构造**的
`EngineConfig` 恢复配置，默认是**多线程**，于是该块之后的所有用例（`遮罩拆分`、`group`、
`scrim`、`cards` …）全跑在多线程下，而 `bench()` 口径的行还在单线程——两边混着比，
才得出"不透明+遮罩 0.736 = 3.5×、半透明+遮罩 0.216 = 1.0×"这种自相矛盾的账。
正确做法：`const EngineConfig before = engineConfig();` 开头读回，`EngineConfig back = before;`
结尾还原。**恢复配置只能还原"进入本块时的值"，不能回默认值。**

61 个单测只有 `ribbon_test` 失败（与本轮无关）。

### 10.15 扫描线的一个越界写（椭圆测试顺手挖出来的既有 bug）

写 §10.16 的椭圆验收时，`ellipse_tile_test` 一跑就崩，`0xC0000374`
堆校验失败，gdb 栈落在 `scanContours → fill → drawPrim → drawTile`（工作线程）。
第一反应是"刚加的快路写坏了"，但把快路整个关掉**照样崩**，且崩的位置随机
（有时 `[5] 多线程`、有时跑完全程、有时第一个 gamma 用例）——典型的"早就写坏了堆、
崩在后面某次 free"。

用最小越界哨兵把参数打出来：

```
SCAN OVF y=9 area=(0,0,256,256) base=254 endX=256 w=2 iS=259 iE=259 cov=700
```

`iStart = 259 > endX = 256`。原因在 `scanContours`：

```cpp
iStart = std::max(base, static_cast<int>(std::ceil(maxStart)));
iEnd   = std::min(endX, static_cast<int>(std::floor(minEnd)));
if (iEnd < iStart) iEnd = iStart;
```

`maxStart` / `minEnd` 是**交点坐标，不受 `area` 约束**。椭圆顶端那种行，整行的跨度
（比如 x∈[259, 441]）完全落在本 tile（x<256）右边，`maxStart` 就是 259，而这里只夹了
下界，于是 `iStart` 越过 `endX`。接着 `sink` 里：

* `leftTo = iStart - base = 5 > w = 2` —— `cov` 被多填 3 格、循环读到 `cov` 尾外；
* `row[base + i ..]` 一直写到 `x = 258` —— **写进右边相邻 tile 的像素**。

写进邻居时，如果邻居还没画（或画的是不透明），脏像素被盖掉、看不出来；半透明就在
邻居里留下扫不到的色斑。更糟的是这行要是压到行尾，直接踩坏堆 → 崩在若干步之后。
所以这个 bug 能潜伏这么久：**它只在"整行跨度全在本 tile 右侧"时触发，而且多数情况
被后续 tile 的不透明绘制覆盖掉**。

修法：`iStart` 上夹到 `endX`、`iEnd` 下夹到 `base`，老的 `iEnd < iStart` 兜底留着。
原本 `iStart <= endX` 的行全是恒等变换 → **0 像素变化**。

**记一笔排查教训**：崩溃栈指向"刚改的代码"时，先做一次"把新代码整个关掉还崩不崩"
的对照，比读代码快得多。这次关掉快路立刻证明是既有 bug，省掉一整轮误判。

### 10.16 椭圆的内接矩形 tile 快路（收益远小于预期，但账算清了）

沿用 §10.13/§10.14 的思路：tile 整块落在椭圆**内接矩形**里（半宽/半高 = a/√2、b/√2，
这是 45° 方向上能塞下的最大轴对齐矩形），覆盖率就恒 255，可以直接走 `fillRectFast`。
内接矩形的角点正好压在椭圆上，那个像素的覆盖率是 ~128 而不是 255，所以两个半轴
各再退 1.5 像素。

**收益只有 12%**，和预估的"3.19× → 1.5×"差得远。原因靠新加的两行基准看出来了：

| 1080p 单色，1080p 表面 | ms |
|---|---|
| 快路（`fillRectFast` 铺满） | 0.187 |
| 圆角轮廓 1 tile | 0.214 |
| 圆角轮廓 40 tile | 0.532 |
| **椭圆轮廓 1 tile** | **0.268** |
| **椭圆轮廓 40 tile** | **0.632** |

两个结论：

1. **椭圆单 tile 只要 0.268 ms**，只比矩形贵 0.08 —— 椭圆本身（含多边形化的上百条边）
   并不贵，之前 3.19× 的印象是分块放大出来的；
2. **分块把两件事一起放大**：同一行被每一列 tile 各扫一遍（圆角 2.49×、椭圆 2.36×），
   外加"整块落在图形外、却还要逐行扫一遍再输出空跨度"的角落 tile。内接矩形只能救
   "内部"那一块，全屏椭圆里它只占约 30% 的 tile（tile 是 256 对齐的，内接矩形边界
   几乎永远切在 tile 中间），所以只值 12%。

**留个明确的判断**：真 UI 里大椭圆很少（头像框、进度环、图表气泡，普遍 < 200px），
这种尺寸一个 tile 就装下了，`1 tile = 0.268ms` 才是它们的真实成本，分块那 2.4×
根本不会发生。所以"椭圆分块慢"是**铺满整屏的合成场景**才会遇到的问题，继续往里
投工时的性价比不高。真要治，方向是"每 prim 只扫一次、把跨度表给所有 tile 复用"
（顺带把圆角的 2.49× 也一起收掉），但那是个结构改动，不是快路。

**验收**：新增 `tests/raster/ellipse_tile_test.cpp`（`ellipse_tile_test`）——
参考是整块表面一次轮廓填充（永远走慢路），实测是渲染器多 tile（内部走快路），
逐字节比对。用例：铺满 × 单色/半透明/对角渐变、圆 400×400、**细长 600×60**
（内接矩形两个半轴差一个量级，退让不足会在长轴两端差像素）、小圆 48×48
（退让后为空，快路一次不命中）、骑 tile 边界的中等椭圆、零尺寸、负尺寸，
× gamma off·on × 单线程/多线程 共 54 段全部 `0 px differ`。
`--verify --gamma` 复跑仍是 `0 / 8294400 px differ`、`4.9970%`、`FF4B6BA7`、`圆角裁剪 OK`。

62 个单测只有 `ribbon_test` 失败（与本轮无关）。

### 10.17 横向渐变：算一行，其余行 memcpy（2.73× → 1.05×）

**不对称在哪**：`渐变铺满 0.214（1.01×）` 是竖向的 —— 每行的 t 是常量，一整行同色，
`std::fill` 铺就行；`横向渐变铺满 0.575（2.73×）` 每个像素颜色都不同，只能逐像素查 LUT。

**但横向渐变有一个竖向没有的性质：逐行完全相同**。同一列在每一行的 t 都一样
（`dy == 0` 时 `(cy - oy) * 0` 恒为 ±0，加到分子上逐位不变）。于是：

```cpp
// 第一行实跑一次现有内核 → 得到一行像素模板
if (cover && horizontal) {
    simd::gradRow(rowTpl.data(), d.left(), d.right() - d.left(), gr, lut.px, false);
}
// 其余行直接复制
std::memcpy(row + d.left(), rowTpl.data() + d.left(), sizeof(uint32_t) * n);
```

**刻意用 `simd::gradRow` 生成模板，而不是另写一套取色公式**：这样"模板 == 每行各跑一次"
是构造上成立的，不依赖任何浮点推导；`gradRow` 与标量逐位一致这件事已由
`gradient_simd_test` 覆盖。三个前提：`dy == 0 && dx != 0`（真横向）、`lut.opaque`
（否则每行还得跟 dst 合成，模板没有意义）、无遮罩。

**收益**（1080p，单线程）：

| | 改前 | 改后 |
|---|---|---|
| 横向渐变铺满 | 0.575 ms（2.73×） | **0.223 ms（1.05×）** |
| 对角渐变铺满 | 0.571 ms | 0.571 ms（不变） |
| 径向渐变铺满 | 0.715 ms（3.40×） | 0.715 ms（不变） |

对角/径向拿不到这个性质：对角是"每行错开一点"，错开量是浮点增量、逐行会漂，
不能复制；径向每行是不同半径的圆。要治它们得换算法（比如按行做解析求交 + 段常数色），
不是这条路的延伸。

**验收**：新增 `tests/raster/grad_hrow_test.cpp`（`grad_hrow_test`）。参考侧走**轮廓**
渐变填充（`fillGradient` → 每行各自算 `gradRow`，永远走老路），实测侧走
`fillRectGradient`（横向时模板 + memcpy），逐字节比对。用例：横向 2 停 / 3 停 / 反向 /
起止落在矩形外（模板里 t 大面积夹到 0 与 255）/ 半透明色标（`cover == false`，不该走模板）/
非零原点矩形（`d.left() != 0`，模板偏移最容易写错）/ 矩形伸出表面（`d` 被裁，模板宽度 ≠
矩形宽度）/ 1px 宽窄条（memcpy 长度 1）+ 竖向·对角·径向回归 × gamma off·on ×
直接调用 / 渲染器多线程，共 44 段全部 `0 px differ`。
`--verify --gamma` 复跑仍是 `0 / 8294400 px differ`、`4.9970%`、`FF4B6BA7`、`圆角裁剪 OK`。

63 个单测 `ribbon_test`、`sidebar_test` 失败（都是控件层的，与光栅无关：sidebar 的 4 条
是"点第 N 枚切页"的交互断言，随工作树里那批 ribbon/commandgroup 改动一起坏的）。

### 10.18 组透明固定开销：一个组不再被 40 个 tile 各派发一遍

**先把账拆开**（1080p，2000 个 2×2 半透明小组，单线程）。只改一个变量就够看：

| 用例 | 时间 | 摊到每组 |
|---|---|---|
| 2000 个 2×2 只铺、不套组 | 0.257 ms | 0.129 µs（这就是"每图元流水线"的本底） |
| 2000 个 2×2 套 `alpha=1` 的组 | 0.255 ms | 0.127 µs（Push/Pop 自身几乎不要钱） |
| 2000 个 2×2 真组透明 0.5 | 1.531 ms | 0.766 µs |

也就是说，"组"这件事本身给每组加了 **0.64 µs**，而它画的东西只有 4 个像素。
4 个像素不可能值 0.64 µs。**这笔钱不是画出来的，是"派发"出来的。**

**根因**：`drawGroup` 是从 `drawTile` 里发起的，于是**每个 tile 都会把每一个组完整走一遍**。
1080p 分 40 个 tile，一个 2×2 的小组即使只压在一个 tile 里，另外 39 个 tile 也要为它做一次
完整派发：遍历组内图元 → `makeBrush` → `packPremultiplied` → 跟 tileClip 求交 → 发现空、返回。
0.64 µs ÷ 40 ≈ 16 ns/次，正好是这几步的量。

**改法**：prepare 末尾给每个 `PushOpacity` 算出"整组内容包围盒"，`drawTile` 里盒子跟 tile
不相交就直接 `i = pair` 跳过去。算法是**反向扫一遍 + 一个栈**（O(n)，与嵌套深度无关）：

```
从后往前扫 prims：
  PopOpacity（且双向 pair 自洽）→ 压一个空盒子
  普通图元                       → 把 bounds∩clip 并进栈顶（栈空说明不在任何组里）
  PushOpacity                    → 弹出栈顶作为自己的 bounds；再并给外层栈顶
```

`drawGroup` 内部递归时的派发点也照样用这个盒子（那里 tileClip 已经是组的盒子，同样成立）。

**收益**：

| | 改前 | 改后 |
|---|---|---|
| 2000 个 2×2 组透明 | 1.531 ms（0.766 µs/组） | **0.494 ms（0.247 µs/组）** |
| 组带来的净开销 | 0.637 µs/组 | **0.124 µs/组** |
| 200 小卡片 组透明 0.5 | 0.364 ms（3.00× 直绘） | **0.280 ms（2.17× 直绘）** |
| 组透明 0.5 铺满整屏 | 0.399 ms | 0.361 ms（单组，本来就没有冗余） |

**顺带挖出并修掉一个既有崩溃（嵌套组 + 分块光栅必崩）**。写这条测试时一跑就是
`compositeAvx2` 里的 `SIGSEGV`，gdb 里 `src` 寄存器是 `0x280` 这种明显不是堆地址的值。
根因：离屏缓冲池原来是 `static thread_local std::vector<std::vector<uint32_t>> bufs`，
父层攥着 `std::vector<uint32_t>& buf = bufs[depth]`，**递归进子组时 `bufs.resize(depth+2)`
一扩容，这个引用和 `sc.pixels` 就一起悬垂**，子组画完回来再合成就是读已释放内存。
改成定长数组 `static thread_local std::vector<uint32_t> bufs[4]`（深度 0..3，`depth>=4`
本来就走降级分支），引用再也不会失效。这个 bug 之前一直"看着能用"：`group_fold_test`
的嵌套用例里子组是单图元、走折叠路，父层缓冲刚好还没被复用走，全凭运气。

**踩到的坑（第二条，值得记）**：第一版把 `pair == 0` 当成"没有配对"的哨兵，可索引 0 本身就是
合法的 Push —— 于是整屏一个组的场景里 Pop 被判成落单、组盒子算成空、**整屏什么都不画**。
`bench` 直接把 `组透明 0.5 + 单色` 打成 `0.000 ms`，`--verify` 同时报出差异，一眼就能定位。
**哨兵值不许和合法索引重叠**，配对是否成立要双向自洽地判：
`prims_[pair].type == PushOpacity && prims_[pair].pair == i`。

**验收**：新增 `tests/raster/group_tile_skip_test.cpp`。这类快路的风险是"盒子算小了 → 像素只在
分块光栅时消失、单 tile 渲染完全看不出来"，所以用**自证**的方式：同一张 DisplayList 渲两遍，
`tileSize=256`（跳过逻辑全面生效）vs `tileSize=4096`（整屏一个 tile，组一定被完整绘制），
逐字节相同；再跑一遍多线程。场景包含 120 个随机小组（其中一半刻意压在 256 边界上）、
跨 4 个 tile 的大组、完全在画面外的组、组内一半图元在画面外、以及嵌套组。
另外两条：`alpha=1` 的组必须等价于"把这些 Push/Pop 指令整段删掉"；画面外的组一个字节都不落。

**剩下的账**：200 小卡片还有 2.12×，来源已经不是组本身，而是**每条指令被 40 个 tile 各扫一遍**
（200 卡直绘 0.125 ms ≈ 0.131 µs/图元 全是这笔扫描费；套组后图元数 ×3，扫描量也 ×3）。
要再往下压得换成"每 prim 只扫一次、跨度表给所有 tile 复用"的结构（即第十八节的 M2 任务图），
不是组透明这一层的活。





### 10.19 S1 阴影：一条新指令 + 一张缓存的 8 位 alpha 图（外加"遮罩行合成"的 SIMD 底座）

**设计**：只加**一条指令类型** `CmdType::Shadow`，现有指令路径零改动。`Canvas::drawShadow(Rect, radius, ShadowSpec)`
里的 `rect` 是**卡片本身**的矩形，外扩量由 blur/spread/偏移自己算，调用方不用关心"要往外画多少"。

- `ShadowSpec{dx, dy, blur, spread, color, inset}` 放 `graphics/canvas.h`，`DrawCmd` 里**摊平**成
  `shDx/shDy/shBlur/shSpread/shInset` —— 否则 `display_list.h` 要反向依赖 canvas.h。
- 外阴影：形状 = `rect` 各边外扩 `spread`、半径 `radius+spread`，打成覆盖率后做三次盒式模糊，
  四周多出 `pad = 3r+1`（`r = lround(blur)`，`blur<=0` 时 `pad=0`，退化成硬阴影 = 形状本身）。
- 内阴影：输出与形状同尺寸，`alpha = mulCoverage(shape, 255 - blurred(x-dx, y-dy))` —— 暗边在 `-dx/-dy` 一侧。
- 缓存键 = `w,h,radius,blur,inset,dx,dy`（外阴影的 dx/dy 不进键，它只是落点平移），
  量化到 1/16 设备像素；`unordered_map` 节点地址稳定，所以 `Prim` 里直接存 `const ShadowMask*`，
  按 `frameNo_` 剪枝，跟圆角遮罩同一套模式。一张卡片跑动画 = 第一帧算一次、之后每帧一次 blit。
- 旋转/斜切下退化成**硬阴影**（把形状本体按偏移落一遍）：宁可丢模糊，也不画方向错的软影。
- 可见性判定用**整个阴影范围**，不是卡片矩形 —— 卡片在视口上沿之外、`dy` 往下时，阴影照样会落进画面
  （`shadow_test` 里有一条"卡片在视口外、阴影落进视口"的用例盯着它）。

**性能账（1080p，96 张 140×90 卡片，r=10，单线程）**：

| 用例 | 第一版 | 加 SIMD 底座后 |
|---|---|---|
| 无阴影（对照） | 0.884 ms | 0.894 ms |
| + 硬阴影 `blur=0` | 5.714 ms（+4.83 ms / 6.46×） | **1.922 ms（+1.03 ms / 2.15×）** |
| + 软阴影 `blur=8` | 9.778 ms（+8.89 ms / 11.06×） | **2.727 ms（+1.83 ms / 3.05×）** |

第一版慢得离谱，原因不在模糊（模糊是离屏一次性的），而在 `blitCoverage`：它是**逐像素标量**
`blendPixel`，一张卡片的软影要铺 190×140 像素，摊下来 3.5 ns/像素 —— 相当于 `fillRectFast` 的 1/40。

**所以顺手补了一个公共底座**：`simd::blendMaskRow(dst, cov, n, srgb)` = 一行"覆盖率 × 常量预乘色"。
这不是阴影专用的 —— **字形贴图、圆角遮罩填充、阴影软边**都落在同一条公式上，
`blitCoverage` 里 `!cm && !gamma` 的整段现在直接走 SIMD（8/16 像素一批）。

两个分支**必须分开写**，因为取整位置不同，混用会差 ±1：

```
sa == 255：先加后除   r = (sr*cov + dr*(255-cov)) / 255
sa <  255：先除后加   a = sa*cov/255;  r = sr*cov/255 + dr*(255-a)/255
```

所有被 /255 的乘积上界是 `255*255 = 65025`，magic `0x8081` 的误差（k ≤ 255 时 ≤ 0.00386 < 1/255）
正好落在安全区内 —— 这是**逐位等价**的前提，写成注释钉在代码里，别再"顺手优化"成别的形式。
SSE2 档没有 `pmulld`（32 位 lane 乘法），用 16 位 lane 又过不了"一个 u16 塞两个通道"的进位问题，
**故意留标量**（硬做反而更慢）；AVX-512 有内核，并且进了开机自检 —— 真机没验证过的档位一旦算错就当场降档。

**踩到的三个坑**：

1. **自检探针越界，把 avx2 悄悄降成了 scalar**。往 `verifyLevel` 里加探针时，复用了函数顶部那组
   `uint32_t dst[16]` 却按 64 项写 → 栈越界 → 自检失败 → `activeLevel()` 返回 `scalar`。
   而"逐位比对"在 scalar 下当然全过。**测试里必须断言 `activeLevel() == 请求的档位`**，
   否则测的是标量、还以为跑的是 SIMD（第二次踩这个坑了）。
2. **非法预乘色（通道 > alpha）暴露了 `a == 0` 的语义**。标量里 `a == 0` 直接 `return dst`；
   SIMD 版先算 `sr*cov/255` 再叠，非法预乘色下那一项不为 0，于是"什么都没写"变成了"多写了一点"。
   修法是显式 `blendv(res, dst, a == 0)`。合法预乘色下两者等价，但**逐位一致的定义不能挑输入**。
3. **测试底色用了黑，阴影也是黑** —— 第一版 `shadow_test` 全部 "0 px differ" 是假 PASS（画在黑底上等于没画）。
   改成白底后才看到真正的差异面（`15630 px lit`）。"全绿"有时候只说明"两边都是空的"。

**冷启动成本**（拖拽缩放时每帧尺寸都在变，这条才是真账）：96 张不同尺寸的遮罩 31.1 ms → **10.8 ms**
（形状 2.1 + 模糊 8.7）。只改了一处：盒式模糊里除数是运行时才知道的 `2r+1`，把整数除法换成
`m = floor(2^40/d)+1; q = (sum*m) >> 40`。这个替换**逐位精确**（`sum < 2^17`、`d ≤ 511`，误差项 < 2^26），
不是近似。模糊现在已经是"每像素一次 64 位乘法"的吞吐极限；再快就得上 SIMD 的 `mul_epu32`，
而真实界面里不同尺寸的卡片通常只有两三种，这笔钱一次性付完就没了 —— 留作记录，暂不动。

**验收**：
- `tests/raster/shadow_test.cpp`（41 段）：遮罩性质（对称 / 中心 255 / 四角 0 / 模糊守恒总面积 0.0003% /
  `blur=0` 时遮罩 == 形状覆盖率 / 内阴影不出形状）+ 与手工参考**逐位相同**（单线程 / 多线程 / gamma 开关）+
  `blur=0` 硬阴影 == "圆角矩形平移填充"+ 平移 40px 后像素逐位平移 + 缓存（同尺寸两张卡片只算一份、
  二次渲染零新增、尺寸变了才新增）+ 越界（卡片在视口外但阴影落进来 / 完全在外面 / 空矩形）。
- `tests/raster/blend_mask_test.cpp`：**全部 256 个覆盖率 × 全部 256 个通道值**（4 个通道轮流）× 8 组颜色，
  再把 `n = 1..37` 的尾巴长度全压一遍；逐档跑并断言"真的在那一档"。
- 全量 66 个单测只有 `ribbon_test` / `sidebar_test` 失败（既有，属用户并行改控件）；
  `nakedui_bench --verify --gamma`：`0 / 8294400 px differ`、`4.9970%`、`组透明 FF4B6BA7`、`圆角裁剪 OK`、`8x8 OK`。

**剩下的账**：软影的每像素成本现在约 0.7 ns（`fillRectFast` 是 0.1 ns），差在"遮罩里有 0"
（角上大片全 0 仍然被逐像素走一遍）。真要继续压，得把遮罩裁到"非零包围盒"再 blit，或者上 16 位 lane 的
双子像素内核 —— 两者都会让代码复杂一档，等有真实场景卡住再说。



---

### 10.20 `dpi != 1` 时**文本输出与 tile 尺寸有关**（已修，根因与修法见 §10.21）

**现象**（`nakedui_golden` 抓到的，2 倍基线）：

```
nakedui_golden --check bench\golden\scene@2x.bin --dpi 2              -> 0 px differ
nakedui_golden --check bench\golden\scene@2x.bin --dpi 2 --tile 128   -> 9864 px differ (0.2676%), max delta 212
nakedui_golden --check bench\golden\scene@2x.bin --dpi 2 --tile 64    -> 30136 px differ (0.8175%)
nakedui_golden --check bench\golden\scene@2x.bin --dpi 2 --tile 512   -> 1544 px differ (0.0419%)
```

- **1 倍下 tile 64/128/256 逐字节相同**（这也是仓库一直以来的口径），**2 倍下不一样**。
- 差异全部落在文本行：bbox `(56,892)-(1023,1145)`（= 逻辑 y 446..573 的三行字）；
  `tile=512` 时只剩 `(48,1280)-(433,1283)`，正好是下划线那一行。
- 与线程数无关：`--mt 0` 与 `--mt 1` 的差异像素数、bbox、最大差值完全一样 → 不是竞态，是
  "同一个绘制在 tile 边界不同时被算成了不同结果"。

**是不是整体位移？** 不是。把 `tile=128` 与 `tile=256` 的两张图在 dx = -2..2 上逐个错位比对：
dx=0 差异最小（9864），±1 就到 3.7 万，±2 到 4.7 万。字形位置没动，动的是**边缘覆盖值**。

**当时的推测（错的）**：以为跟字形缓存的亚像素相位有关。实测否掉了 —— 差异是"某几个字形整块或
某几行根本没画"，不是覆盖值不同（`NUI_DUMP=1` 打出来一侧是墨色 `FF202832`、另一侧是背景
`FFF5F6F8`）。真根因见 §10.21。

**为什么必须修**：`nakedui_bench --verify` 和各处验收都依赖"tile 尺寸不影响输出"这个前提；
PDF 路线（docs/PDF-RENDER-PLAN.md §9）要把 tile 位图做 L1 缓存、并且要在换倍率时保持视觉一致，
一旦文本随 tile 变，缓存与倍率切换都会出"同一个字两块不一样"的接缝。

**复现**（不需要看代码）：

```powershell
cmake --build build --target nakedui_golden
build\nakedui_golden.exe --store bench\golden\scene@2x.bin --dpi 2
build\nakedui_golden.exe --check bench\golden\scene@2x.bin --dpi 2 --tile 128 --diff %TEMP%\d.bin
```

### 10.21 §10.20 的根因与修法（已修，`renderer.cpp`）

**根因**：文本图元的裁剪包围盒取的是**文本框**（`p.bounds = cmd.rect`），不是**实际上墨范围**。
字形会伸出文本框：下伸部（j/q/y/g/p）、右伸出、斜体右倾、下划线（`underlinePosition` 常在基线下方
3~5px 处，也常在 rect 外）。tile 循环里有一条硬裁剪：

```cpp
if (p.bounds.intersected(s.clip).isEmpty() && !(p.type == CmdType::Layer && !p.layer)) continue;  // renderer.cpp drawTile
```

`p.bounds` 不含伸出部分 → **整条文本指令**在不含 rect 的 tile 里被跳过。tile 网格切在哪里，
被丢掉的就是"伸到 rect 外、且落在别的 tile 里"的那些行/列：

- `tile=256` 时一行字整体落在一个 tile 里 → 什么都不丢（所以基线、`--verify`、1 倍一切正常）；
- `tile=128/64` 时下伸部跨到下一行 tile → 那一行 tile 里"rect 根本没进来" → 整条跳过 → 下伸部丢光；
- `tile=512` 反而只剩"整行都在 rect 外"的下划线，因为此时字都在同一块 tile 里。

为什么 1 倍基本看不出来：1 倍下 ascent/descent 取整后，字形恰好被 rect 兜住（rect 高 40 时
15pt 行高≈20，剩下 20px 余量）；2/3 倍下按 `round(ascent*scale)` 逐项放大，下伸部就越过 rect 了。
**这不是倍率 bug，是"文字内容超出文本框"这个一直允许的行为与 tile 裁剪的冲突**——1 倍下
把 rect 缩到刚好卡住文字也能复现（`nakedui_bench` 场景里就有一处，所以 `gamma off/on` 的
差异像素数从 414472 变成 417956，多出来的正是以前被误裁的字）。

**修法**（`src/raster/renderer.cpp::emitText`，新增局部 lambda `uniteTextInk`）：把真实上墨范围
并进 `p.bounds`——字形位图矩形、emoji/位图字形 dst、COLR 彩色图层 bounds、下划线/删除线矩形，
三处出口（图集 90° 转置路径、任意角路径、常规路径）都调一次。只改裁剪判断，不动任何绘制数值
（不碰位置、覆盖值、混合），所以"默认路径 0 像素差"这条硬指标不受影响。

代价：每条文本指令多一次 O(字形数) 的并集（几十个矩形求交/并），相对光栅化可忽略；
换来的是 tile 尺寸真正与输出无关，tile 位图缓存（PDF 路线 L1）与倍率切换才敢做。

**验收**（新增 `tests/raster/text_tile_invariance_test.cpp`，已入 CMake）：

```
1x/2x/3x × {位图字形, 下划线+删除线, 任意角旋转, 自动换行, 圆角底+文本} × tile{256 vs 64/128/512}
-> 15/15 全部 0 px differ（修前 7 项失败，最多 39104 px）
nakedui_golden --check scene.bin            -> 0 px differ（1 倍基线未动）
nakedui_golden --check scene-gamma.bin --gamma 1 -> 0 px differ
nakedui_golden --store scene@2x.bin --dpi 2 重新生成后：
  --tile 64/128/512 / --mt 0 全部 0 px differ（修前 1544 ~ 30136 px）
nakedui_bench --verify --gamma : 0 / 8294400 px differ，gamma 417956 px（5.0390%），
  组透明 FF4B6BA7、圆角裁剪 OK、8x8 OK
```

注意 `bench/golden/scene@2x.hash` 随基线重建而变（旧指纹记的是"丢掉下伸部"的错图）。

### 10.22 S2：四角独立圆角 + `StrokeAlign`（已落地，提交 `141b942` / `0251798` / `433b170`）

**为什么必须先有它**：现代 UI 里"只有一个角是圆的"是常态——聊天气泡尾巴、Tab 首尾、卡片顶角、
列表分组首末行、面包屑分隔、PDF 批注框（批注锚点那一侧通常要方角）。以前只能整圈同半径，
控件只能拿 `clipRect + 两层 clipRoundRect` 拼，拼出来的角上必然多一圈硬边。

**分层改动**（三层都通，缺一层就等于没做）：

1. **几何层**（`geometry.h` / `shapes.*` / `stroke.*` / `rasterizer.*`）
   `struct Corners { float tl, tr, br, bl; }`（`uniform/maxRadius/empty/shrunk`）。
   半径用 float 而不是 int：描边内缩是 `radius − width/2`，1.5 倍屏下取整两次会把角"跳"一像素。
   `makeRoundRectContour(rect, Corners)`：每角独立夹到 `min(w,h)*0.5`，每角自己算弧段数
   （`ceil(rad*0.5)`，夹 4..16；`rad ≤ 0.01` 时只出一个点 = 方角），遍历顺序与老路径一致
   （TL→BL→BR→TR），**uniform 时直接转调老的 float 重载** —— 这是"默认路径逐位不变"的地基。
   `makeRoundRectMask(w,h,Corners)`：uniform 转调老的解析式 SDF 版；非 uniform 走
   `coverage(轮廓)`。两侧 AA 特性略有差异，但非 uniform 是**新**行为，没有历史像素要对齐。

2. **录制层**（`display_list.h` / `display_list_canvas.*`）
   `DrawCmd::corners`、`RoundClip::corners` + `effectiveCorners()`（只给了 radius 的老数据
   自动补齐，读侧只认 `effectiveCorners()` 也够）。`DisplayListCanvas` 新增 4 个 Corners 重载，
   **uniform 一律转调老的 int 接口**；4 个老 recorder 顺带写 `corners = Corners(radius)`。
   `clipRoundRect(Corners)` 沿用老口径：两层上限、旋转退化矩形（宁可少切不多切）。

3. **渲染层**（`renderer.cpp/.h`）
   - `hashCmd`：非 uniform 时逐角进哈希。否则"只差一个角"的两条指令会撞哈希，
     prim 跨帧复用会把上一个角的形状用到下一个角上（这是最隐蔽的一类错图）。
   - `buildPrim`：`FillRoundRect` / `StrokeRoundRect` 用 `effectiveCorners()`；描边内圈逐角
     `shrunk(t)`，不再"半径减 t 后四角同值"。
   - `maskFor(Rect, Corners)`：缓存键 = 尺寸 | 四角各自量化到 0.25 设备像素 | 一个高位标记，
     uniform 直接转调单半径版（键与像素都不变）。
   - 摘遮罩快路（tile 整块落在直边带）取**四角最小半径**，保守判定，不会误摘。
   - 阴影按**最大半径**近似（阴影本身要过模糊，角上差一两像素看不出来）。

**`StrokeAlign`**（`stroke.h`）：`Center`（历史行为，中心线压在边界上）/ `Inner`（整体在框内，
外沿贴边界）/ `Outer`（整体在框外）。`strokeCenterInset(width, align)` 是唯一口径来源
（`w/2` / `w` / `-w/2`）。`strokeRectOutline`、`strokeRoundRectPath`（含 Corners 版）都带
`align` 参数且**默认 Center**，默认参数下的输出与历史逐位相同。
`Canvas::strokeRect/strokeRoundRect` 的 align 重载：`Center`（以及 `strokeRect` 的 `Inner`）
直接转调老接口走快路，其余组合走轮廓路径 —— 像素正确，代价是每条指令多一次 `PathData` 构造。

**明确不做的事**（避免以后有人"顺手修"）：

- 不动 `fillRoundRect` 的 DPI 半径口径（`dp(radius) * scaleAvg()` 比 `strokeRect` 的
  `width * scaleAvg()` 多乘一次 `scale_`）。修它会改 125%/150% 下的所有圆角像素，
  属于"独立像素口径"问题，要在 §10.2 里统一谈，不在 S2 里夹带。
- 不把 `align` 塞进 `StrokeRect` 的渲染快路（那条快路是"四条内带"，只有 Inner 语义）。
- 不给非 uniform 圆角做解析式 SDF 遮罩：现在只在"尺寸 × 四角组合"变化时建一次，
  `coverage(轮廓)` 的代价被缓存吃掉。

**验收**（`tests/raster/roundrect_corners_test.cpp`，已入 CMake，42 段全 PASS）：

```
[1] Corners(rad) 与老的 int radius 逐字节相同（rad = 0/1/4/12/40/400）
[2] 四角独立 == 直接 makeRoundRectContour(rect,corners) 整块填充（单线程/20 线程各一遍）
    覆盖：单角 32、对角 36/0/36/0、0/24/0/24、8/16/24/32、铺满、全 0、500 夹取
[3] 0 角真的方、40 角真的被切（四个角逐像素取样）
[4] 半径 400 == 半径 min(w,h)/2
[5] clipRoundRect(Corners) uniform == int；非 uniform 时 0 角放行 / 40 角挡住 / 中心放行 / 框外挡住
[6] strokeRectOutline 默认 == 显式 Center；Inner/Outer 与 Center 严格由内到外递进
[7] 圆角描边 Corners(16) 与老 float 接口逐点相同；四角描边 Inner 严格在 Center 之内
```

回归口径（与 §10.21 同一套，全部 0）：

```
golden --check scene.bin / scene-gamma.bin --gamma 1 / scene@2x.bin --dpi 2 -> 0 px differ
golden --check scene@2x.bin --dpi 2 --tile 64 | --tile 512 | scene.bin --mt 0 -> 0 px differ
golden --selfcheck -> 23/23
nakedui_bench --verify --gamma -> verify 0 / 8294400, gamma 417956 px (5.0390%),
  组透明 FF4B6BA7、圆角裁剪 OK、8x8 OK
ut: 全绿，仅 commandgroup_test / ribbon_test / sidebar_test 失败（同事并行改控件，与渲染无关）
```

**给 PDF / 控件的用法**：`Corners(tl, tr, br, bl)` 直接进 `fillRoundRect` / `strokeRoundRect` /
`clipRoundRect`；`StrokeAlign::Inner` 是"边框不吃控件尺寸"的标准写法（以前只能靠 `rect.adjusted`
手算，宽 1px 奇数宽度时还会差半像素）。

### 10.23 S6：后端能力查询 `Canvas::caps()`（已落地）

**为什么要有**：这个库所有"高级能力"都是**非纯虚 + 默认实现**（`clipPath`/`drawTextRotated`/
`beginLayer`/`drawShadow`/四角圆角/`StrokeAlign` 全是这样）。好处是外部后端不会被新接口打破，
坏处是上层**无法知道**自己拿到的到底是真实现还是"静默不画"。没有这个查询，上层只能靠"跑起来
看效果"来猜，做降级就只能凭感觉。

**接口**（`include/nakedui/graphics/canvas.h`）：

```cpp
struct CanvasCaps {
    bool clipPath, clipRoundCorners, corners, strokeAlign, shadow, ninePatch;
    bool imageXform, imageQuality, mask, blendModes, mipmap, subpixel, gradientStroke, rotatedText;
    int  maxGradientStops = 4;
};
virtual CanvasCaps caps() const { return CanvasCaps(); }   // 基类默认：全部 false，最保守也最诚实
```

口径（写进头文件注释，别当性能档位看）：

- `true` = 本后端**真的按语义实现**了，且有单测兜着；
- `false` = 基类默认实现会给出"不画错、只是不做"的降级，调用方要非它不可的效果就自己做替代。

**`DisplayListCanvas::caps()`**：`clipPath / clipRoundCorners / corners / strokeAlign / shadow /
ninePatch / imageXform / imageQuality / backdropBlur / rotatedText / richText / mask / blendModes /
subpixel / gradientStroke` **全部 `true`**——到 C6 为止，只剩 `mipmap` 一个 `false`。
`mipmap` 这个字段是个历史误登记：mip 链由 `Bitmap` + `EngineConfig::mipmapDownscale` 控制
（§10.30），`drawImage` 没有"要不要 mip"这个语义开关，所以它不该靠 caps 表达；
真要翻就得先给 `ImageQuality` 补一个"允许换级"的语义，不在 C6 的账上。
新增字段仍然照老规矩：**先给 `false`，真实现 + 单测落地再翻 `true`**，反过来做就等于撒谎。

**踩到的坑（写代码的人一定会踩）**：派生类重载了 `fillRoundRect(int, ...)` 会把基类的
`fillRoundRect(Corners, ...)` **隐藏**（C++ 名字隐藏，不是重载失败）。所以 `DisplayListCanvas`
里显式写了 `using Canvas::clipRoundRect; using Canvas::fillRoundRect; using Canvas::strokeRect;
using Canvas::strokeRoundRect;`。自己写后端的人也得照抄这四行，否则
`cv.strokeRoundRect(r, 8, c, 2, StrokeAlign::Inner)` 直接编不过。

**验收**（`tests/raster/canvas_caps_test.cpp`，15 段全 PASS，已入 CMake）：

```
[1] 最小后端（只实现纯虚）caps 全 false、maxGradientStops == 4
[2] false 项的安全降级：drawShadow 不画任何东西 / drawTextRotated 退回 drawText /
    clipRoundRect(Corners) 不退化成轮廓路径 / 四角填充与落位描边退化成 fillPath
[3] true 项用录制结果验：shadow -> Shadow 1 条；corners -> 单条 FillRoundRect 且 corners 非 uniform；
    clipRoundCorners -> RoundClip.corners 非 uniform；strokeAlign(Outer) -> 轮廓 FillPath 1 条
    mask -> beginMask 之间的 fillRect 带上 mask，caps().mask 为 true
[4] 未实现的 mipmap 保持 false（blendModes / gradientStroke 已随 C2 / C6 翻 true）
```

回归：golden 三份基线 0 px differ、`--selfcheck` 23/23、`--verify` 0/8294400、
gamma 417956 px (5.0390%)、组透明 FF4B6BA7；`ut` 只剩 `ribbon_test` / `sidebar_test`
（同事正在改控件，与渲染无关）。
### 10.24 S5：软遮罩 `beginMask` / `endMask`（已落地）

**为什么需要它**：圆角裁剪只能"全留或全切"，做不了淡出蒙版（图片渐隐、滚动边缘羽化、
PDF 软掩码 `/SMask`、局部高亮压暗）。硬做的话调用方只能把整块内容拆成几十条半透明绘制，
既慢又对不上原图。

**API**（`include/nakedui/graphics/canvas.h`，三个全是非纯虚默认空转，老后端不实现也不炸）

```cpp
virtual void beginMask(const Rect& dst, const Brush& gradient);                          // 渐变 alpha
virtual void beginMask(const ImageRef& alpha, const Rect& src, const Rect& dst);         // 图像 alpha
virtual void endMask();
```

语义照抄 CSS/SVG `mask` 的 alpha 版：**覆盖率 = 遮罩的 alpha 通道**，`1` 全留、`0` 全透，
逐像素可变。渐变取插值后颜色的 alpha，图像取预乘 BGRA 的 alpha、`src → dst` 双线性取样。
遮罩与已有裁剪是**相乘**关系（先按矩形/圆角/路径裁，再乘遮罩）。

**改了哪些文件**

| 文件 | 改动 |
| --- | --- |
| `include/nakedui/graphics/mask.h`（新） | `MaskSpec { rect, brush, image, src, isImage }` + `valid()` / `sameAs()`，是"遮罩描述"而非位图，可安全进 DisplayList |
| `include/nakedui/graphics/canvas.h` | `beginMask` × 2 + `endMask` |
| `include/nakedui/graphics/display_list.h` | `DrawCmd::mask`；`display_list.h` 引 `mask.h` |
| `src/raster/display_list_canvas.{h,cpp}` | `State::mask` + 成员 `mask_`（只一层），`save/restore` 带上；`push()` 里 `if (mask_.valid()) c.mask = mask_`；两个 `beginMask` 做 `toDevice` + `brush.toDevice`；`caps().mask = true` |
| `src/raster/rasterizer.h` | `ClipMask` 层数 `3 → 4`（层 3 = 软遮罩，`radius = -2` 作标记） |
| `src/raster/renderer.{h,cpp}` | `Prim::mask`；`hashCmd` 把遮罩全部参数并入哈希（含图片指针）；`maskForSpec()` 按 spec 生成覆盖率位图并缓存（`specMasks_`）；`resolveMasks()` 把遮罩挂成第 4 层；`pruneMasks()` 对 `specMasks_` 单独记账（16 MB 预算，跳过本帧在用的） |

**性能口径**：遮罩位图**按 spec 缓存**，同一渐变/同一图片在同一档 DPI 下只生成一次覆盖率，
后续帧零成本；`drawTile` 的热路径不变——`ClipMask::at()` 只是多乘一层，且
`count == 1`（无任何裁剪/遮罩）的快路仍是最常见情形。全白遮罩（`alpha=255` 通篇）不会
被特殊短路，属可选优化，本轮不做（保持"一条路径一个行为"，免得出现两种像素口径）。

**验收**

`tests/raster/mask_test.cpp`，16 段全 PASS（已入 CMake）：

```
[1] 竖直淡出：顶部 255 / 底部 0 / 中点 127（解析解 128）/ 覆盖率自上而下单调不增
[2] 遮罩前的绘制 255、遮罩后的绘制 255（只作用于 beginMask..endMask 之间）
[3] 图像遮罩 2x1（左 alpha=0、右 255）铺满 800 宽：左 0、右 255、中间 128 过渡
[4] 圆角裁剪 + 遮罩 = 乘积：圆角外 0、圆角内 128、矩形外 0
[5] caps().mask == true；遮罩跟着指令录下来；endMask 之后指令不再带遮罩
```

`tests/raster/canvas_caps_test.cpp`：15 段全 PASS（`mask` 从 false 项移到 true 项）。

回归（同一套口径）：

```
nakedui_golden --check bench\golden\scene.bin                  -> 0 px
             --check bench\golden\scene-gamma.bin --gamma 1    -> 0 px
             --check bench\golden\scene@2x.bin --dpi 2         -> 0 px
             --selfcheck                                       -> 23/23
nakedui_bench --verify --gamma   -> verify 0 / 8294400 px (0.0000%)、gamma 417956 px (5.0390%) max 56、组透明 FF4B6BA7
ut\*.exe -> 只剩 ribbon_test / sidebar_test 失败（同事并行改控件，与渲染无关）
```

**刻意不做（写清楚，别以后当 bug 报）**

1. **只支持一层遮罩**：`mask_` 是单值，嵌套 `beginMask` 内层直接覆盖外层，不是叠乘。
   CSS 允许嵌套，但实际用途极少，叠乘要引入 mask 栈 + `MaskSpec` 数组，收益不抵复杂度。
2. **`ClipMask` 四层满时放弃遮罩**：`count == kMaxLayers` 时不再挂层（宁可少一层遮罩，
   也不扩结构体——`ClipMask` 在每 tile 的 `DrawCtx` 里，加宽会拖全部 tile）。
3. **`maskForSpec` 逐像素生成，不做 SIMD 特化**：只在 spec 首次出现时跑一次、结果缓存，
   属于"一次性成本"，SIMD 化收益进不了稳态帧；渐变版本已经复用 `sampleGradient` 的 SIMD 内核。
4. **图像遮罩只做双线性**：不做 mipmap / 高质量重采样。遮罩是 alpha 通道，且通常与内容同尺寸
   1:1 使用，`ImageQuality` 那五档留给 `drawImage`。
5. **`alpha` 全 1 不短路**：见上面"性能口径"。

### 10.25 S3b：富文本 `drawRichText`（已落地）

**为什么需要它**：一次 `drawText` 只能一个颜色、一个字号。`visuals` 里的"高亮关键字"是叠画两遍，
代码高亮、搜索命中着色、`12px` 单位混排（"12<small>px</small>"）这些全都写不出来；
手工拆成多次 `drawText` 时，不同字号的基线还得自己按 ascent 算，算错就是"一行高一行低"。

**API**

```cpp
struct TextSpan {                 // 一段连续文字 + 自己的颜色/字体
    std::string text;
    Color color;
    FontSpec font;                // 可以只填关心的字段，见下面继承规则
};
FontSpec resolveTextSpanFont(const FontSpec& spanFont, const FontSpec& baseFont);

virtual void drawRichText(const Rect& r, const std::vector<TextSpan>& spans, int flags);
virtual Size measureRichText(const std::vector<TextSpan>& spans, int maxWidth = -1, int flags = 0);
```

**字体继承规则**（三条实现必须一致，所以规则提成一个自由函数 `resolveTextSpanFont`）：

- `font` 全默认（family 空、pointSize <= 0、bold/italic 假、axes/features/script/language 空）
  → **整份继承**画布当前字体。只换颜色的场景就写 `{text, color, {}}`，连粗体都不丢；
- 否则 family 空就继承 family、pointSize <= 0 就继承字号；其余字段没有"未填"状态，按本片段给的算。

**排版口径**（`layoutRichText`，`src/text/font.cpp`）

- 每个片段**各自整形**（连字、字距、双向都在片段内完成，与单次 `drawText` 逐位一致）；
- 每个片段按"**整行宽**"排一次，再把首行接到当前行尾：接得下就续排，接不下就整段换到下一行。
  这是"单词级折行"。反过来按"剩余宽度"排会把拉丁单词拆成一行一个字，接完第一个字就成竖条
  （试过，8 个字符排成 8 行）；
- 行高与基线逐行取**本行最大** ascent / lineHeight，所以 12pt + 18pt 混排共享一条基线，
  不会一行高一行低；
- 顺带的好处：每个片段的排版缓存键恒定（同字体同文本同宽度），比"逐片段算剩余宽度"更省，
  而且不会把缓存打满（剩余宽度几乎每次都不一样）。

**支持的 flags**：`AlignLeft/AlignHCenter/AlignRight`、`AlignTop/AlignVCenter/AlignBottom`、
`TextWordWrap`、`TextClip`、`TextUnderline`、`TextStrikeOut`。
**明确不支持（忽略，不画错位的东西）**：`TextVertical` 竖排、`TextRotate90` 与任意角度旋转、
`TextJustify` 分散对齐、`TextEllipsis` 省略号 —— 要这些效果就用同字体的单次 `drawText`。
录制端遇到旋转/斜切变换时也退回"逐片段 drawText"，因为每个片段的落点要各自烘进设备坐标，
硬拼进一条指令会让基线与字距全对不上。

**改了哪些文件**

| 文件 | 改动 |
| --- | --- |
| `include/nakedui/graphics/canvas.h` | `TextSpan`、`resolveTextSpanFont`、`drawRichText` / `measureRichText`（默认实现，非纯虚）、`CanvasCaps::richText` |
| `src/graphics/canvas.cpp` | 默认实现退化成"逐片段 drawText + 手工推进 x"（单行等价，多行不对齐——所以要有 caps 标志） |
| `include/nakedui/graphics/font.h` | `RichGlyph` / `RichLine` / `RichTextLayout` + `layoutRichText` |
| `src/text/font.cpp` | `layoutRichText` 实现（上面那套口径） |
| `include/nakedui/graphics/display_list.h` | `CmdType::RichText`、`RichTextSpan`（字体已解析完）、`DrawCmd::spans` |
| `src/raster/display_list_canvas.{h,cpp}` | 录制（`push(CmdType::RichText)`）+ `resolveSpans` + `measureRichText`；`caps().richText = true` |
| `src/raster/renderer.{h,cpp}` | `emitRichText`；`GlyphPlacement` / `DecorPlacement` 加可选逐项颜色；`emitText` 的上墨范围并集抽成 `uniteGlyphInk` 复用；`hashCmd` 把每段文字/颜色/字体全并入哈希 |
| `tests/raster/rich_text_test.cpp`（新） | 12 段验收 |
| `tests/raster/canvas_caps_test.cpp` | `richText` 进 true 项 + 一条 RichText 指令带两段 |

**性能口径**：`RichText` 是**一条指令**，不是"每个片段一条"。prepare 阶段一次排版出一张
字形放置表（`Prim::glyphs`），后续帧哈希不变就整段复用，跨 tile 复用同一份放置表；
每条 tile 只是按图集坐标 blit，与普通 `drawText` 走完全相同的路径，没有额外开销。
逐字形颜色只多一个 `Color` + 一个 `bool`（`GlyphPlacement` 从 40 字节涨到 48 字节，
但只在文本指令的放置表里，且 16 字节对齐仍是一次写）。

**验收**（`tests/raster/rich_text_test.cpp`，12 段全 PASS）

```
[1] 一行三个颜色两档字号 == 三次 drawText 手工对齐基线：differ=0 max=0（口径要求 <= 1）
[2] measureRichText 宽度 == 三次 measureText 之和（143 == 143）、高度 == 单行最大行高（30）
[3] 跨片段换行：三段按剩余宽度折成 2 行、每行不超宽、第三段整段落第二行、高度累加 40
[4] 逐片段颜色：第一段红、第二段蓝（redX=11 blueX=105）
[5] TextUnderline 多画 252 px，且下划线用片段自己的颜色
```

回归（同一套口径）：golden 三基线 + `--tile 64` / `--tile 512` / `--mt 0` 全 **0 px**、
`--selfcheck` 23/23、`--verify` 0/8294400、gamma 417956 px (5.0390%)、组透明 FF4B6BA7；
`ut` 只剩 `ribbon_test`（同事并行改控件）。

**刻意不做**

1. **不支持竖排/旋转/分散对齐/省略号**：这四样都要在"一个片段流"上重做 emitText 那一整套
   （列排版、逐字形轮廓旋转、逐行拉伸、尾字裁剪），而它们的真实用法都是"整段同一字体"，
   单次 `drawText` 已经够；塞进来只会让两边都变得不敢动。要就加，但那是独立一项。
2. **不做"片段内混色"**（一条 span 里再分色）：span 就是最小单位，再细下去就是 attribute run，
   属于富文本编辑器的事，Canvas 不该背。
3. **emoji 不吃片段颜色**：彩色位图字形自带像素，染色没有意义（与 `drawText` 的取舍一致）。
4. **`measureRichText` 照抄 `measureText` 的口径**（排版在设备像素上做、结果再乘一次变换缩放）。
   这个"乘两次"的老行为本身可疑，但改它就是全库测量口径变更，属于 G3 那一类统一谈的事，
   不在 S3b 里捎带。

### 10.26 M2：显式 task graph（已落地）

**为什么需要它**：库里原来只有两级并发原语 —— `TaskQueue`（一条线程上的串行队列）和
`ThreadPool::parallelFor`（一次 fork-join）。真正的 DAG 一条都描述不了："A 必须在 B 之后、
B 和 C 可以并行、D 要等两个都完"。硬用 `parallelFor` 嵌套是不行的：`ThreadPool` 里
`running_` 那个标志就是为防踩堆，一旦重入就**整个降级成串行**。PDF 的"页 → 瓦片 → 合成"、
缩略图流水、多阶段图像处理，全是这种形状。

**API**（`include/nakedui/concurrency/task_graph.h`）

```cpp
nui::TaskGraph g;                                  // 自带线程池，默认 hardware-1（夹 [1,32]）
auto a = g.add([]{ load(); });                                  // 无依赖
auto b = g.add([]{ rasterTop(); },    {a}, TaskPriority::High);
auto c = g.add([]{ rasterBottom(); }, {a});
auto d = g.add([]{ compose(); },      {b, c});
d.wait();                                          // 或者 g.waitIdle() / TaskGraph::waitAll(v)
auto all = g.addFor(64, [](int tile){ ... });      // 便捷式：64 个互不依赖的节点
```

`TaskHandle`：`done()` / `cancelled()` / `failed()` / `wait()` / `cancel()` / `id()`。

**写死的六条语义**

1. 依赖只能引用**已经添加**的节点 → 图天然无环，不需要运行时环检测；跨图句柄在 `add` 时被忽略。
2. `add` 之后立刻可能开始执行，不等"提交完"。要"先建整图再一起跑"，就挂同一个根依赖，最后 add 根。
3. `cancel` 只对**未开始**的节点生效，已在跑的会跑完（不用 pthread_cancel，也不往用户代码里抛异常打断）；
   它的下游一律取消 —— 下游的输入永远不齐了。
4. 依赖被取消的节点，新加进来时**直接是取消态**，不是"跑一遍空输入"。
5. 在 worker 线程里 `wait()` 不干等：先去跑就绪任务（help pump），所以"任务里等另一个任务"
   在单线程图上也不会死锁。
6. 任务抛异常 = 该节点 `failed`，下游一律取消（不让下游拿着坏数据继续画），图本身继续推进。
   句柄持有的是图的共享状态，图对象析构后仍然安全（析构时取消所有未开始的、等已开始的跑完）。

**实现口径**

- 四个优先级桶（`Low/Normal/High/Critical`），一个互斥量 + 一个条件变量；取用时高桶优先，
  同桶 FIFO。已经在跑的不抢占。
- `Node` 里**没有原子量**：状态只在锁内读写，`wait()` 的谓词本来就在锁里求值。加原子量会把
  `Node` 变成不可移动类型，逼着用 `deque<unique_ptr<Node>>` 多一次堆分配（10 万节点就是 10 万次）。
- 取消用**显式栈**而不是递归：10 万节点的一条链递归会爆栈。
- 一次 `add` = 一次互斥量 + 一次 vector 尾插；一次完成 = 一次互斥量 + 递减下游计数。
  空闲 worker 全部睡在条件变量上，没有轮询。

**踩到的坑（重要）**：`wake()` 一开始带了个"没人等就不 notify"的优化（`waiters > 0 || unfinished == 0`），
结果**空闲 worker 也睡在同一个条件变量上，但它们不计入 `waiters`** —— 主线程 `add` 完四个节点，
四个 worker 一个都没醒，`hd.wait()` 直接挂死。更要命的是它不立刻复现：上一次刚干完活的 worker
还没回睡，会顺手接走新任务，所以测试跑了 5 轮才挂在第 5 轮。修法是把"这次调用有没有产生新就绪
任务"显式传进去（`wake(newWork)`）：有新活必唤，没新活且没人等、图也没空就一次都不唤 ——
100k 个互不依赖的空任务跑完，全程只在最后 `unfinished` 归零时唤一次。

**验收**（`tests/core/task_graph_test.cpp`，21 段全 PASS，连跑 5 次全绿）

```
[1] 线性链 A->B->C 严格按序 / pending 归零
[2] 菱形依赖 200 轮：合成节点总能看到两个上游（bad=0）
[3] 取消连坐全部下游 / 依赖已取消节点的新节点直接取消 / 被取消的一条都没跑 / pending 不残留
[4] 优先级顺序实测 "35412"：Critical > High > Normal > Low，同档 FIFO
[5] 单线程图里任务内 wait 另一个任务：help pump 不死锁
[6] 10 万节点提交实测 6.6 / 6.7 / 6.6 / 6.8 / 6.6 ms（≈66 ns/节点），全部执行
[7] 图析构后句柄 done() 安全 / 未开始的被取消 / wait() 立即返回
[9] pending 统计 / waitIdle 后归零
[10] 抛异常的任务记为完成 + failed / 下游一律取消
[11] addFor 32 个并行节点结果正确
[12] 默认线程数夹在 [1, 32]
```

**刻意不做**

1. **不做抢占**：已经在跑的节点不能被停。要停只能有协作式的 `cancelToken` 传进任务体自己查，
   那是另一层 API（M1 做瓦片分片时会需要，届时一起加）。
2. **不做超时/重试/限速**：任务图不是 RPC 框架。超时该由任务自己在体内判断。
3. **不做跨图依赖**：两个图互相依赖就是隐藏的死锁源，静默忽略比支持更安全。
4. **不做动态扩缩容**：线程数在构造时定死（与 `ThreadPool` 一致）。渲染的线程数由引擎统一决定，
   这里再插一套伸缩策略只会互相打架。
5. **暂不替换 `ThreadPool::parallelFor`**：渲染路径现在仍是 `parallelFor`，golden 基线因此
   一个像素都没动。M1（tile 内命令分片）需要两级并发时才把渲染器迁过来 —— 那是 M1 的改动面，
   不是 M2 的。

### 10.27 M1：tile 内命令分片（已落地）

**问题**：并行粒度原来是"一个 tile = 一个任务"。1920×1080 / tile 256 有 35 个 tile，
20 核能吃满；但真实帧的形状恰恰相反 —— 一张大图表、一个 2 万行的表、一页 PDF,
整屏可能只有 1–4 个 tile，命令全塞在里面，20 核只有 1 个在干活。
`nakedui_bench` 里那个 3840×2160 / 1041 cmd 的用例把每个 tile 都填满了，看着很均匀，
所以这个问题在 bench 上一直是隐形的。

**做法**：把一个 tile 按**行**切成若干条 band，每条 band 独立成一个任务。

```cpp
// include/nakedui/core/engine.h
struct EngineConfig {
    ...
    int maxTileSplits = 8;   // 0/1 = 关；N = 一个 tile 最多切 N 条
};
```

- **切不切由核数决定**：`splits = ceil(workers / tiles)`，再夹到 `maxTileSplits`。
  35 个 tile / 20 核 → `splits = 1`，行为与改动前逐位相同（golden 一个像素没动）。
  1 个 tile / 20 核 → `splits = 8`。
- **最小 band 高度 32 行**（`kMinBandHeight`）：band 太薄时每条的固定开销（清遮罩、
  建 brush、进函数）比干活还贵。200 行的 tile 因此最多切 6 条，不是 8 条。
- **余数分给前几条**：`h = tileH / splits`、前 `tileH % splits` 条各多 1 行，
  保证所有 band 高度差 ≤ 1，负载均衡不靠运气。
- **并行门槛放宽**：原来是 `tileCount >= minTilesForParallel`，单 tile 永远走串行；
  现在是 `tileCount >= minTilesForParallel || !bands_.empty()`。

**为什么不需要重放裁剪栈** —— 这是这条改动能这么小的原因。裁剪在 `prepare` 阶段
就已经烘进每条 `Prim::clip` 里了（`p.clip` 是这条图元自己的最终裁剪矩形），
band 只是"更小的 tileClip"。所以 `drawTile(target, bandRect, gamma)` 原样可用，
`drawGroup` 的离屏缓冲按 `tileClip` 求交、按 `ox/oy` 定位，band 化后自然变小、
反而更省。整个改动没碰任何绘制内核。

**逐位一致性的两个前提**（都成立，也都被测试钉住了）：

1. band 之间**像素区间不重叠**（`[y0, y1)` 半开），没有任何跨 band 的累加/归约。
2. 所有内部快路的判据（`roundRectBodyContains` / `ellipseBodyContains` 等）都是
   "tile 整块落在形状内部"这种**单调**判据 —— band 变小只会让命中更容易，
   而命中路径的输出本来就与慢路径逐位相同（覆盖率恒 255）。

**验收数字**（本机 20 线程，仅作参考；用户已明确"不能以这台机器为基准"）：

| 项 | 结果 |
|---|---|
| `golden --check scene.bin --bands 1/2/4/8/64` | 全部 0 px differ |
| `--bands 8` + `--tile 64 / 256 / 512 / 1024` | 全部 0 px differ |
| `scene-gamma.bin --gamma 1` / `scene@2x.bin --dpi 2` | 全部 0 px differ |
| `--mt 0`（关多线程） | 0 px differ |
| `--selfcheck` | 23/23 |
| 1 tile / 8000 cmd，串行 → 6 band | 9.63 ms → 2.26 ms，**x4.15** |
| 真实 golden 场景 `--bench` | `--bands 1` 3.06 ms vs `--bands 8` 2.97 ms（无回归） |
| `nakedui_bench --verify` | `0 / 8294400 px differ`，gamma 对比 5.04% / 最大 56（与改动前一致） |

**踩的坑：测试自己错了**。`tile_band_test` 的 [B1] 一开始报"splits=8 与串行差 368 个像素"，
差异还都集中在 (0,0) 附近、最大通道差 105。查下来是计时循环里**没有复位缓冲区**：
参考帧是"1 帧"，被测帧是"21 帧半透明内容叠加"，两者本来就不该相同。
分片在这里是无辜的（splits=1 的并行跑也差同样的 368 个像素）。
改成"单次渲染比对 + 每帧先 `fill` 再只计时 `render()`"之后 0 差异。
教训：**凡是拿"跑了 N 次的结果"去比"跑 1 次的参考"，先看帧间状态干不干净**。

**刻意不做**

1. **不按列切**：tile 是行主序的连续内存，垂直切会让每条 band 的 stride 变复杂、
   缓存局部性变差；而且真实帧里"命令集中在上半屏"的情况比"集中在左半屏"常见得多，
   按行切正好对上。
2. **不做"按命令数动态切"**：要判断一条 band 里有多少命令，就得先按 band 筛一遍命令，
   那一遍本身是 O(命令数 × band 数)，反而把小帧拖慢。现在只按**几何**切，
   筛命令这一步在 `drawTile` 里顺带做了（`p.bounds ∩ band` 空就跳过）。
3. **不动 `parallelFor` 换 `TaskGraph`**：M2 的 `TaskGraph` 是为"页 → 瓦片 → 合成"
   那种跨阶段依赖准备的。band 之间零依赖，`parallelFor` 一次 fork-join 就够，
   换过去只会多一层调度开销。等 M4（PDF 流水）再迁。
4. **不给 band 加重试/迁移**：一条 band 的耗时不均（比如某条正好压在一堆文字上）时，
   由"余数分给前几条"和"最小 32 行"两条规则兜住，不做 work-stealing ——
   那需要把 `parallelFor` 换成任务队列，属于另一个量级的改动，收益只在长尾帧上。

### 10.28 G3：子像素几何（已落地）

**问题**：`Canvas` 的几何接口全是整数 `Rect/Point`，`DisplayListCanvas` 再 `lround` 一遍。
125% / 150% 缩放下 1 个设计像素 = 1.25 / 1.5 设备像素，取整的结果就是同样的分隔线
在某些位置 2 设备像素、挪一像素变 1 像素 —— 界面"I跳一下就粗了"。PDF 那边更糟：
页面坐标是 `double`，先取整再画等于把所有路径对齐到整数网格。

**关键发现（决定了工作量）**：光栅内核 `Rasterizer::fill(Surface&, const Contours&, ...)`
**本来就吃浮点轮廓**（`Contours = vector<vector<PointF>>`），`PathData` 也是浮点。
所以"保留小数"不需要重写光栅内核，只需要：

1. `DisplayListCanvas` 别再把小数 `lround` 掉；
2. 给矩形/圆角/椭圆/直线这种"解析形状"开一条走小数的快路（否则每条细线都退化成
   轮廓填充，慢一个数量级）；
3. `DrawCmd` 能录下小数（原来只有一个整数 `Rect`）。

**三条统一规则**（写进 `display_list_canvas.cpp` 的注释，所有浮点重载都照它）：

| 情形 | 处理 | 结果 |
|---|---|---|
| 四条边**都在整像素上** | 一律转调**整数重载** | 逐位不变、不付浮点代价 |
| 有旋转/斜切（`hasRotation()`） | 烘成路径（与整数版同一策略） | 复用既有路径通路 |
| 轴对齐**且带小数** | 录 `rf` + 覆盖盒，`subpixel = true` | 走 `fillRectSub` / 浮点轮廓 |

第一条是"整数进整数出"的保险丝：DPI=1 的整数版面**一个像素都不许动**，golden 基线
因此不用重刷（否则每次几何改动都要重拍基准图，"0 像素差"这条硬指标就废了）。

**`RectF` 变成一等公民**（`include/nakedui/graphics/geometry.h`）：补齐
`left/top/right/bottom/width/height/isEmpty/topLeft/center/translated/adjusted/inflated/
intersected(RectF|Rect)`、`operator==/!=`；新增三个自由函数
`coveringRect(RectF)`（floor/ceil 覆盖盒）、`isIntegralRect/isIntegralPoint`（容差 1e-4）、
`roundedRect()`（**唯一**显式抹小数的入口）。

**`RectF(const Rect&)` 必须是 `explicit`**。隐式的时候 `fillRoundRect(rect, 8.f, c)` 会在
`(Rect,int,Color)` 与 `(RectF,float,Color)` 之间二义：GCC 只给一句
"ISO C++ says that these are ambiguous" 的 **warning**，然后静默挑一个。
"这条命令算不算亚像素"不该由重载解析猜。加 `explicit` 之后全库 0 warning。

**录制端**：`DrawCmd` 尾部加

```cpp
RectF   rf;                    // 精确几何（rect 恒为覆盖盒语义，剔除只读 rect）
PointF  p0f, p1f;              // Line 的精确端点
bool    subpixel = false;      // true 才会去看 rf/p0f/p1f
```

`Canvas` 新增 14 个虚函数（`fillRect/fillRoundRect/strokeRect/strokeRoundRect/fillEllipse/
strokeEllipse` 的 `RectF` 版、`drawLine(PointF,PointF,Color,float)`、`fillPath/strokePath` 的
`PointF` 落点版），**默认实现一律"抹成覆盖盒再转整数重载"** —— 自写后端的人不实现也不会
画错，只是没精度。

**光栅端**：`Rasterizer::fillRectSub(Surface&, const RectF&, ...)`。矩形与像素的相交面积
有闭式解，比子采样更准：覆盖率可分离 `cov = cx·cy`，内部整块
`[ceil(x0),floor(x1))×[ceil(y0),floor(y1))` 直接复用 `fillRectFast`；上下两条残行、
左右两条残列各算一次一维重叠走 `blitCoverage`；宽/高 < 1 时用 `yBot == yTop` / `xR == xL`
去重防叠两遍；四个角已含在残行那一段里，不重复计。

**渲染端**（`renderer.cpp`）：`Prim` 加 `sub / rf / p0f / p1f`。三处容易错：

1. `hashCmd` 必须把 `rf/p0f/p1f` 混进哈希 —— 否则"只把 y 从 10.0 挪到 10.5"会命中上帧
   哈希，直接复用旧像素（画面冻结在一个亚像素位置）。
2. `roundRectBodyContains` / `ellipseBodyContains` 这两个"整块在形状内部 → 覆盖率恒 255"
   的快路，必须加 `!p.sub` 前置条件 —— 覆盖盒比真实形状多半像素，拿覆盖盒当"内部"
   会让边缘像素拿到 255，正好是这次要消灭的台阶。
3. 浮点椭圆的弧段数 = `arcSegmentsFor(rmax) * 4` 夹到 `12..96`，按弦高 < 0.25px 定。

**已知取舍**（都不是 bug，是账）：

- 浮点 + 虚线 / 非 Butt 线帽 / 非 Miter 拐角 → 录制期就烘成真轮廓（G9 已补齐，见 §10.29）；
- 浮点 + 旋转下的渐变 → 退化成代表色（与整数版同一条降级）；
- 相邻两个亚像素形状的公共边**仍会出接缝**（各自 AA 一半，不是解析上的可加），
  这与 Qt / AGG / pdfium 同病，不是本库特有；要根治得整片合成，不在 G3 范围。

**验收**（`tests/raster/subpixel_geom_test.cpp`，14 段全 PASS，已入 CMake）：

```
[A1] 整数几何：RectF/PointF 接口与 Rect/Point 接口逐字节相同（8 种形状一批比）
[A2] 同上 + 组透明 + 半透明 + 64px tile + 多线程
[B1] 矩形左右半像素沿 = 191、内部 255、外侧 0（解析解 0.75×255）
[B2] 上下半像素沿 = 191
[B3] 角像素 = 0.75×0.75 → 143（±1）
[B4] 浮点圆角矩形：直角处 0、弧上 0<v<255、上沿 ~127、内部 255
[C1] 线心 10.3：9 行 64、10 行 191、11 行 0（4 级子扫描线的量化值，不是误差）
[C2] 1px 线总量守恒 = 1.000
[C3] 线心 10.5：正好压满第 10 行（不该被劈成 50/50）
[D1] 亚像素输出与 tile 尺寸/线程数无关
[E1] 浮点矩形面积守恒 < 0.1%
[E2] 浮点椭圆面积 = πab（±1%，折线本来就略小）
[F1] caps().subpixel = true；只有带小数的指令才置 subpixel
[F2] rect 是 rf 的覆盖盒（floor/ceil）
```

回归（全部 0 差异，说明"整数进整数出"这条保险丝真的通着）：golden `scene / scene-gamma /
scene@2x(dpi2) / --tile 64` 四份基线 0 px differ、`--selfcheck` 23/23、
`nakedui_bench --verify` `0 / 8294400 px differ`、组透明 `FF4B6BA7` 无二次衰减；
`ut` 76 个可执行只剩 `ribbon_test`(6) / `sidebar_test`(4) —— 同事并行改控件，与光栅无关。
`canvas_caps_test` 的 [4] 随之从"subpixel 仍为 false"改成"subpixel 已为 true"。

### 10.29 G8 + G9：浮点线宽与虚线相位（已落地）

**G8（浮点线宽）**：要的是"0.5px 的分隔线真的画成半覆盖"。查下来有三处钳位把细线
抬粗了，且都只在 width < 1 时生效（所以整数调用方和 golden 完全没被影响）：

| 位置 | 原值 | 现值 | 后果 |
|---|---|---|---|
| `stroke.cpp::strokeOutline` 半宽 | `max(0.5f, w*0.5)` | `max(0.125f, w*0.5)` | 0.5px 描边以前其实是 1px |
| `shapes.cpp::makeLineContour` 半宽（整数/浮点两版） | `max(0.35f, t*0.5)` | `max(0.125f, t*0.5)` | 0.5px 线以前是 0.7px |
| `renderer.cpp` Line 浮点分支 | `max(0.35f, thickness)` | `max(0.25f, thickness)` | 同上一行 |

下限取 0.125（总宽 0.25px）：再细就只剩不到 1/4 覆盖率，视觉上等于"不画"，
而且会把轮廓撑成退化四边形。0.25px 现在实测 64/255（25%），0.5px 实测 128/255（50%），
覆盖面积 50.2px vs 期望 50.0px。

**顺手修掉的浮点描边对齐**（G3 遗留的坑）：`StrokeRect / StrokeRoundRect / StrokeEllipse`
的浮点分支（`buildPrim`）原来按"从边界往里画"建环，并且环厚是 `t` 而不是 `t/2` —— 于是
1px 浮点描边会把 0.5px 的边画成 1px 宽、还整体偏里半像素。现在浮点分支改成
**中心线口径**：环外扩 `hw = max(0.125, t*0.5)`、内缩同量，与 SVG / PDF / AGG 一致，
`p.bounds` 也随之扩到外环（否则最外一列会被剔除）。

整数字段（`rect` + `thicknessOf`）一分没动 —— 那是 golden 基线锁住的历史"往里画"语义，
两者各自自洽：整数网格上往里画可以保证边框不糊到相邻像素，浮点几何上必须跨边界才对称。

**G9（虚线相位）**：`StrokeStyle` 加 `float offset`（设备像素），语义同
SVG `stroke-dashoffset` / `CGContextSetLineDash` 的 phase：**正值 = 图案沿路径回退
offset，线头从图案中间开始**；负值按图案总长取模，等价于 `total + offset`。
`splitByDash` 在走线前先把图案"预走" phase，之后照旧逐段切。

两个必须处理的退化情形（都在 `splitByDash` 里一次挡掉）：

1. 表项 ≤ 0：先把整张表夹到 `≥ 1e-3`。否则 `{0,4}` 这种表在"remaining 恰好为 0"时
   会原地打转（`segLen` 不减、`remaining` 也不减）。相位推进更容易把 remaining 推到 0，
   所以这条从"潜在坑"变成了"必然踩到"。
2. `offset` 落在空段中间 / 恰好落在分界上：相位推进用整除式的 while 逐个减，
   只用一次浮点取模 + 循环，不做"从 0 起跑到 offset"那种 O(offset/dash) 的模拟。

**G9 的第二件事：浮点形状上的虚线不再退化成"实心环"**。G3 时为了不画错，
`strokeRect / strokeRoundRect / strokeEllipse` 的浮点版本一遇 `dashed() / cap != Butt /
join != Miter` 就直接退成内外两个同形轮廓的环（等于实线）。现在这三条路改成
**把形状边界当中心线做真描边**：

```cpp
const Contours bd = makeRectContour(r);        // 边界 = 描边中心线（圆角/椭圆同理）
strokeOutline(bd.front().data(), n, w, stroke_, /*closed=*/true, outline);
emitPath(outline, c, /*deviceCoords=*/false, Point(0, 0));
```

口径与整数版逐字对齐：中心线在画布空间、线宽在设备空间、`emitPath(false)` 负责过矩阵。
纯旋转（没有虚线/圆头）仍走原来的"外环"快路 —— 那是 golden 基线过的像素，
没理由为了统一而改它。浮点 `drawLine` 同样补上了这条烘焙（G3 时它只录 `Line` 指令，
虚线会被静默忽略）。

**验收**（`tests/raster/dash_width_test.cpp`，15 段全 PASS，已入 CMake）：

```
[A1] 0.5px 横线：单行 128（50%）、上下无溢出
[A2] 0.5px 线面积 = 50.2px vs 期望 50.0px（旧钳位会是 70）
[A3] 1px 横线仍为满覆盖（钳位改动不影响常规线宽）
[A4] 0.25px 横线 = 64（25%，下限生效）
[B1] 0.5px 矩形描边：上下边各 128、中间透明
[B2] 1px 矩形描边：上边满覆盖（修掉"往里画 + 双倍厚"）
[C1] offset=0：可见 [10,14)、空 [14,18)
[C2] offset=2：可见 [10,12)、空 [12,16)
[C3] 不同相位确实画出不同像素（40px）
[C4] offset=8(=总长) 与 offset=0 逐字节相同
[C5] offset=-2 与 offset=6 逐字节相同（负值取模）
[C6] 相位不改变实虚比例（各 40px）
[C7] 虚线相位与线程数无关
[C8] 闭合矩形描边的相位也生效（320px 差异）
[D1] 浮点矩形虚线：上边 43 on / 40 off（不再整圈填满）
[D2] 浮点圆角矩形虚线同样有实有虚
[E1] {0,4} + offset=3.5：正常返回不死循环，实段长度≈0
[E2] offset 落在空段中间也能正常出图
```

回归：golden `scene / scene-gamma / scene@2x(dpi2) / --tile 64 / --bands 1 / --mt 0` 六种
组合全部 0 px differ、`--selfcheck` 23/23、`--verify` `0 / 8294400 px differ`、组透明
`FF4B6BA7` 无二次衰减；`ut` 77 个可执行只剩 `ribbon_test`(6) / `sidebar_test`(4)。

### 10.30 I1 mip 链：把大比例缩小的抽头数从 O(1/scale²) 拉回常数（已落地）

**先说清楚这一项真正治的是什么。** 文档早期把 I1 的理由写成"治摩尔纹"，这句话已经过时：
`resample.cpp` 的 `Box / CatmullRom / Lanczos3` 在缩小时会把核按 `widen = 1/scale` 加宽，
核宽本身就是正确的面积平均/低通，摩尔纹早就没有了（`resample_test` 的棋盘格断言钉着这一点）。
真正的痛是**代价**：核加宽是按"轴"平方增长的。

| 缩放比 | Lanczos3 每轴抽头 | 每像素乘加 |
|---|---|---|
| 1/2 | 13 | 169 |
| 1/4 | 25 | 625 |
| 1/16 | 96 | **9216** |

一张 4000×3000 的样张在 240px 缩略图里预览（≈1/16）就是每像素 9 千次乘加 —— 2.4 万像素算完
要 2 亿次乘加，这才是"UI 线程缩大图掉帧"的来源，也是 I1 和 I3 必须一起看的原因。

**做法：懒建 mip 链 + 只换级不改核。**

1. `ImageData` 加两个字段：`mutable std::shared_ptr<const ImageData> mipNext` 与 `int mipLevel`。
   链是**懒建**的 —— 只有真的被大比例缩小时才生成一级；生成后挂在父级上，父级活着它就活着。
2. 一级 = 2×2 四通道各 `(+2)>>2`。**在预乘空间取平均**：预乘值的平均就是面积平均，
   不需要解预乘再平均（后者会把透明边缘拉向黑色，正是 `resample_test [4]` 钉住的那个坑）。
   奇数边长用 clamp 复用末列末行（等价于 clamp-to-edge 外延），不会把边缘像素权重砍半变暗。
3. 线程安全：一把函数内 `static std::mutex` 只保护"还没建"的那一次；已建好的一级是只读的，
   多线程按 tile 并行渲染时随便读。实测争用只在首帧一次，量级 ~20ns。
4. 级选择（`resampleImage` 里）：**只沿"当前这一级剩余比例仍 < 0.5"的方向降**，
   降完剩余比例落在 `[0.5, 1)`，核只需加宽 ≤2 倍 → 每轴抽头恒定 ≤13。
5. 启用条件三条同时成立才换级：源矩形**就是整张图**、`min(dw/w, dh/h) < 0.5`、链还没到底。
   阈值严格 `< 0.5`（比例正好 1/2 时宽核本身就是精确面积平均，换级只会白丢精度）；
   子矩形（九宫格切片、图集取子图）**永远不走 mip** —— 边界要么落在半像素上、要么得重算映射，
   收益不抵风险，走原路径保证逐位不变。
6. 开关：`EngineConfig::mipmapDownscale`（默认 `true`）。关掉 = 完全回到"一级超宽低通"，
   用于逐位复现历史基准图。只影响 `Box / CatmullRom / Lanczos3` 三档；
   `Nearest / Bilinear` 走 `blitImage`，与 mip 无关。

**内存代价**：完整链总和 = 原图 × (1 + 1/4 + 1/16 + …) ≈ **1.33×**，即额外 1/3。
而且是懒建的：一张图从没被大比例缩过，一个字节都不多占。4MB 的图最坏 +1.3MB，可接受。

**验收**（`tests/raster/mipmap_test.cpp`，18 段全 PASS，已入 CMake）：

```
[1] 链结构：256×128 → 128×64 → 64×32 …；重复调用返回同一级（幂等）；level 0 原样返回；
    越界 level 返回 1×1；1×1 再求下一级返回 nullptr（自然终止）
[2] 纯色 64×64 逐级 4 级后每像素仍等于原色（预乘平均不漂）
[3] 3×3→2×2：上半 (A+B)/2=50、下半 clamp 复用末行 = C（不越界、不变暗）
[4] 2×2 三角全透明 + 一角不透明红：alpha=64 且 R==A（预乘守恒，无暗红渗色）
[5] 0.6× 缩小：Box/CatmullRom/Lanczos3 开/关 mip 逐位相同（换级条件不成立）
    —— 且此时连一级 mip 都没建（不浪费内存）
[6] 8× 缩小但源是子矩形：开/关 mip 逐位相同，也不建链
[7] 16× 缩小：开关两态逐像素平均偏差 1.11/1.16/1.26 灰阶（换算法不改色）；
    1px 棋盘格缩 16× 后处处 128（min=max=128，无摩尔纹）
```

`[7]` 那 1 个多灰阶的偏差就是"两级 2×2 面积平均 + 轻低通"与"一级超宽低通"的正常差别，
换来的代价差是每像素 9216 → ≤169 次乘加（约 55×）。

回归：golden `scene / scene-gamma / scene@2x(dpi2) / --tile 64|512|1024 / --mt 0 /
--bands 1|2|4|8|64` 全部 0 px differ、`--selfcheck` 23/23、`--verify` `0 / 8294400 px differ`
（最大通道差 0）、组透明 `FF4B6BA7` 无二次衰减；`ut` 78 个可执行只剩 `ribbon_test`(6) /
`sidebar_test`(4)（同事并行改控件，非光栅）。

### 10.31 I4 采样档统一：CPU 造图与渲染器共用一套重采样（已落地）

**问题**：`drawImage` 早就有 `ImageQuality` 五档（`canvas.h:430`），但 CPU 侧的
`Bitmap::scaled` 只有 `Sampling{Nearest,Bilinear,Box}` 三档，而且是**另一份实现**
（`areaAverage` 解析面积平均 + 手写双线性）。两套滤波各自演化，结果必然漂移：
"先 CPU 缩好再 1:1 贴"和"直接缩着贴"出来的像素不一样，用的人没法预期。

**做法：加五档重载，高质量三档直接落到 `raster/resample.cpp`。**

```cpp
Bitmap scaled(int w, int h, Sampling s = Sampling::Box) const;   // 历史三档，行为冻结
Bitmap scaled(int w, int h, ImageQuality q) const;               // 五档（新代码用这条）
```

- `Nearest / Bilinear`：**转调历史循环**，与旧档逐位相同（不引入第二份双线性）。
- `Box / CatmullRom / Lanczos3`：目标缓冲包成 `Surface`，调 `resampleImage`（`useMip` 取
  `engineConfig().mipmapDownscale`）。渲染器画图走的是同一个函数，所以两条路的像素级行为一致。
- 同尺寸仍然直接共享像素（`ref()` 相同，不拷贝）。
- `Sampling` 不删：既有调用点（`image_test`、宿主代码）不用改；`Sampling::Box` 与
  `ImageQuality::Box` 的差别是"解析积分 vs 离散抽头"，实测 0 灰阶差（四位色图恰好
  128 对 128），一般图 ≤1 灰阶，已在注释里写明。

**验收**（`tests/raster/image_test.cpp` 新增 `[6]`，8 段全 PASS）：

```
Nearest  两版逐位相同          Bilinear 两版逐位相同
同尺寸 Lanczos3 直接共享像素    ImageQuality::Box 1x1 = 128
与解析面积平均差 ≤1 灰阶（new=128 old=128）
Lanczos3 缩 8× 后 1px 棋盘格处处同灰（min=max=128）→ 确实建了 mip 链
全透明图 Lanczos3 放大后仍全透明（预乘不破）
```

回归：golden 12 种组合 0 px differ、`--selfcheck` 23/23、`--verify` `0 / 8294400 px differ`；
`image_test` 全 PASS（其余段未改）。

### 10.32 I3 重采样分带并行：缩大图不再独占 UI 线程（已落地）

**问题**：`Bitmap::scaled` 是同步单线程跑完的。4000×3000 缩到缩略图，即使有 mip 降级，
也还是几十毫秒量级 —— UI 线程上一按就掉 3 帧。而缩图这件事**天然可并行**：
`resampleImage` 每个目标像素独立算、只写自己的目标行，行与行无依赖、无累加。

**做法：目标行分带，交给引擎线程池。**

```cpp
void resampleImage(..., bool useMip = true, bool parallel = false);
```

- 只在 `parallel == true` 且 `EngineConfig::multithreaded` 且拿到调度器时才并行；
- **一条 band 至少 8 行**、目标少于 32 行直接单线程（线程池唤醒比几行滤波贵）；
- band 边界按 `yTop + totalRows*i/bands` 整数切，首尾行都归自己的 band，不重不漏；
- `Bitmap::scaled(…, ImageQuality)` 传 `parallel = true`（它在 UI 线程调用，外面没有并行上下文）；
- **渲染器那两处 `resampleImage` 传 `parallel = false`**：那里已经在 tile 级并行，
  再嵌套一层会把线程池压满、反而变慢（线程池不是可重入的抢占式调度）。

正确性要点（都已被测试钉住）：分带结果**与单线程逐位相同**；被裁剪的目标矩形
（`area.top() != dstIn.y`，比如图被画到画布外）也一致；抽头越界 clamp 会读到邻居 band
的源行，但那是**只读**，不影响写。

**验收**（`tests/raster/resample_mt_test.cpp`，8 段全 PASS）：

```
[1] 512→128 Lanczos3 / CatmullRom、512→300 Box 非整数比、
    目标矩形左上越界(-40,-40)、右下越界：并行 vs 串行 全部 0 px differ
[2] 6 次并行结果与串行基线一致（无数据竞争残留）
[3] 16×20 目标（< 32 行阈值）退回单线程，结果仍一致
[4] 2048×2048 → 256×256 Lanczos3：串行 20.61 ms / 并行 3.39 ms（6.1×，20 线程机器）
```

`[4]` 只打印不作门槛 —— 机器差异太大，组内以"并行 == 串行逐位相同"为硬指标，
吞吐看 `nakedui_bench` 的 `scale:` 段。

回归：golden `scene / scene-gamma / scene@2x(dpi2) / --tile 64 / --bands 1 / --mt 0` 全 0 px、
`--verify` `0 / 8294400 px differ`；`ut` 79 个可执行只剩 `ribbon_test`(6) / `sidebar_test`(4)。

### 10.33 S7 背景模糊（磨砂玻璃）：三次盒式 + u16 平面 SIMD + 屏障分段（已落地）

**做了什么**：`Canvas::drawBackdropBlur(rect, blur, corners, alpha)` → `CmdType::BackdropBlur`
→ 渲染端"抓已落盘内容 → 三次盒式模糊 → 按圆角覆盖率预乘 over 合成回去"。

**为什么是三次盒式**：与 S1 阴影同源（`toBoxBlur` 的半径口径、`(sum + n/2)/n` 取整一致），
一套实现两处用（`src/raster/blur.{h,cpp}`，`shadow.cpp` 改成调它，golden 逐位不变）。
真高斯要 exp 表 + 更宽的核，视觉收益在 UI 尺寸上肉眼无差。

**性能（A/B，同机单线程，1200×800）**：
| 版本 | r=4 | r=12 |
|---|---|---|
| 32 位标量滑窗（首版） | 12.3 ns/px（11.9 ms） | 12.3 ns/px |
| u16 平面 + V 向 SIMD | 15.9 ns/px（更慢：平面化开销 > 省下的除法） | 17.4 ns/px |
| **u16 平面 + H/V 双向 SIMD + 4 通道并行** | **6.6 ns/px** | **7.1 ns/px** |

三条关键结论（都不是"再调调参数"能绕过的）：

1. **横向不能照搬滑窗递推**。纵向量子化是天然的（sums 一个 lane 一个 x），
   但横向 `S[x+1] = S[x] - p[x] + p[x+n]` 一次只前进 1 个像素，
   想"一次前进 L 个像素"就得每个 lane 各减 L 项、加 L 项 —— 不是一次 load 能表达的。
   所以横向改成**前缀和之差** `S[x] = P[x+n] - P[x]`（P 存 u16 回绕、窗口和 ≤ 65025 仍精确），
   8 lane 块内 shift-add 扫描 + 跨块标量 carry，再向量化除以 n。这是 H 向能快起来的唯一路径。
2. **除法魔数不能写死 2^24**。`m = floor(2^(16+e)/n)+1`，e 必须从 0 往上找第一个同时满足
   "m ≤ 65535" 与 "2^s/ρ > sum 上界(255n+n/2)" 的解（n=3 → e=0，n=129 → e=7）。
   一开始写死 2^24，n 小时 m ≈ 5.6e6 被截断成垃圾，整幅输出全 0 —— 而 0 是一种"看着像画完了"的错误。
   快路上限因此收在 r ≤ 64（n ≤ 129），更大半径退回 32 位标量（对任意半径正确）。
3. **分带的钳边必须作用在每一遍的真实边界上**。带的两侧各带 3r 行光晕，但光晕行是**真实数据**；
   只有图像边界才钳边。早期版本"先把源行复制到光晕区"是错的：第二遍 V 拿到的不是钳边值，
   边界几个像素整体偏移（`r=1` 时最明显）。现在 `blurColU16(..., imgLo, imgHi)` 显式传图像行区间。
   同理，分带必须先把源拷一份（带的光晕会伸进"已经写回结果"的行）。

**为什么还必须"分段串行"**：`BackdropBlur` 读的是已经落盘的内容，这与 tile 乱序/并行、
脏区渲染天然冲突。渲染端检测到它就按"段"走：段内 tile 照旧多线程（像素不重叠），
段与段之间串行 + 插一次 `applyBackdrop`。语义决定，不是实现偷懒。

**已知边界（刻意不做，写在这里免得后人当成 bug）**：
- 含背景模糊的帧**不走脏区渲染**（要整面按段重画），也**暂时不做跨帧缓存**
  （缓存键得是"前缀 prim 哈希 + 区域 + 半径 + 圆角"，等有真实用例再上，避免猜错键导致残影）。
- 旋转/斜切下退化成半透明蒙层（几何不再有意义，但绝不静默不画 —— 否则浮层会露出清晰底图）。
- 模糊全分辨率做，不降采样：按"图像质量拉满、吃不消再降档"的口径；
  半分辨率快路若要做，必须是显式开关。

测试：`tests/raster/backdrop_test.cpp`（13 断言）+ `tests/raster/blur_test.cpp`（三档 SIMD 与
朴素三重循环逐位对照）。验收：golden 三变体 0 px、自检 23/23、`--verify` `0 / 8294400`、ut 全绿。

---

## 10.34 C2 混合模式（BlendMode）

**完成日期**：2026-12-15。**验收**：golden 三变体（默认 / gamma / @2x）+ `--tile 64|512|1024` + `--mt 0` + `--bands 1|2|4|64` 全部 **0 px differ**；`--selfcheck` 23/23；`--verify 0 / 8294400 px differ`；`blend_mode_test` 全 PASS（含 SSE2 / AVX2 与标量逐位对照）；`ut` 79 个测试里仅 `ribbon_test` / `sidebar_test` 失败（同事正在改的控件，与本项无关）。

### 10.34.1 语义：图层隔离，不是逐像素混

一条设置了混合模式的指令**先在自己的透明缓冲里照常画完**（抗锯齿、渐变、字形、描边全部走 SourceOver），**再整片按 B(Cb,Cs) 合到背景**。理由是必须的，不是图省事：

- 逐像素混的话，圆角矩形边缘的半覆盖像素会被混两次（一次覆盖率、一次模式），边缘出现一圈深一档的暗边；
- 同一指令内部的多个子形状重叠处（描边拐角、字形交叠）也会互相污染；
- 隔离后边缘只有一个 `alpha = 覆盖率` 的整片合成 —— 这才是 Photoshop / PDF / CSS 的语义。

代价：每条带混合模式的指令多一次 tile 级离屏 + 一次合成。**默认路径（SourceOver）多走的只有一个比较**：`if (p.blend != BlendMode::SourceOver)`。

### 10.34.2 合成公式（W3C Compositing Level 1）

```
as = src.a/255, ab = dst.a/255
Cs = src/as, Cb = dst/ab                    （直通色；alpha 0 一侧记 0）
Co = as(1-ab)·Cs + as·ab·B(Cb,Cs) + (1-as)·ab·Cb      ← 已经是预乘量
ao = as + ab - as·ab
```

三项各有职责：① 底透明的地方源原地留下（**漏了这一项，透明底上做正片叠底会整片涂黑**）；② 底与源都盖住的地方按 B 混；③ 源没盖住的地方保留底。SourceOver 时 B(Cb,Cs)=Cs，三式合并即普通 over，所以这套式子对 SourceOver 也成立（`blend_mode_test` 里有逐位断言）。

**踩过的坑**：`Co` 本身已经含 `as` 因子，不能再乘一次 `ao`。首版乘了，结果透明底上 a=128 的源输出正好掉一半亮度（`0x80C08040 → 0x80402010` 这种形态）。测试里"透明底乘法叠上：源原样保留"这条就是为它留的。

### 10.34.3 不透明底的代数化简（性能的绝大部分来自这一步）

上面那个式子要先反预乘（`Cs = src/as`）——每通道一次运行期除法。实测 **6.3 ns/px**（4K 单线程全屏 Multiply 53 ms），换成 255/x 倒数表也只到 6.3，因为查表本身就是 3 次相关加载。

UI 里 99% 的合成发生在**不透明底**（窗口表面 alpha=255）。此时 `ab=1`：

```
Co = as·B(Cb,Cs) + (1-as)·Cb       且 Cb 就是 dst 的直通值（不用反预乘）
```

再把 `as·Cs = 255·sc`（sc 是源的分量原值）代进去，**B 里的 Cs 全部消失**：

| 模式 | 化简后（sc/sa 来自源，cb 来自底） |
|---|---|
| Multiply | `Cb·(sc + 255 - sa)/255` |
| Screen | `[255·sa + inv·Cb - (255-Cb)(sa-sc)]/255` |
| Add | `[min(255·sa, sa·Cb + 255·sc) + inv·Cb]/255` |
| Darken | `255·sc <= sa·Cb` 判据，两支都是整数式 |
| Lighten | 同上取反 |
| Overlay | 下支 `[2·Cb·sc + inv·Cb]/255`，上支见源码 |
| HardLight | 判据换成 `255·sc <= 127·sa` |
| Difference | 两支都是整数式（**这一支中间量会超 65025，故不在 SIMD 内核里**） |

于是**一次除法、一次反预乘都不需要**，只剩 mul/shift：6.3 → **2.0 ns/px**（3.1×）。非不透明底（离屏图层、组透明内部）仍走原始通用式子。

### 10.34.4 SIMD（C2 专用内核）

`src/raster/blend_mode_simd.cpp` + `blend_mode_simd_body.inc`：SSE2 / AVX2 / AVX-512F 三档，覆盖 Multiply / Screen / Add / Darken / Lighten / Overlay / HardLight（Difference 与半透明底回退标量）。

- **逐位一致**的保证：向量表达式与 `channelOpaque` **一字不差**，只有 `/255` 换成魔数 `(x*0x8081)>>23`（在 0..65025 上与整除逐值相等，组透明内核已穷举验证过）。每个中间量的上界都单独核过 ≤ 65025 才敢用这个魔数。
- **整段 `#pragma GCC target` 分区编译**，不用 per-function `__attribute__((target))`：向量类型作返回值/形参时，只要有一个函数没在对应 ISA 下编译，GCC 就会报 `-Wpsabi`，而那个档位就真的可能算错（首版就是这么踩到的）。
- 触发条件：`activeLevel()` 有内核 **且** 整行 dst alpha 全 255 **且** 行长是 lane 数整数倍；否则标量。半透明行不做 SIMD —— 那不是热路径，而且要先反预乘，收益小、边界多。
- `blend_mode_test` 里对每个模式逐档与标量做 1024 px 逐位对照（本机 avx2 通过，avx512 档 SKIP 并打印原因，不静默算过）。

### 10.34.5 实测（`_ab/blend_probe.cpp`）

| 场景 | SourceOver 基线 | + Multiply | 增量 |
|---|---|---|---|
| 4K 全屏 单线程 | 3.06 ms | 9.17 ms | **+6.12 ms**（0.73 ns/px） |
| FHD 全屏 单线程 | 0.40 ms | 2.19 ms | **+1.79 ms**（0.86 ns/px） |
| 4K 全屏 多线程(20) | 1.61 ms | 2.13 ms | **+0.52 ms**（0.06 ns/px） |
| 4K 20 条高亮条(1600×24) 多线程 | 0.12 ms | 0.24 ms | **+0.13 ms** |

演进：6.3 ns/px（首版，每通道 idiv）→ 6.3（倒数表，没用）→ 2.0（代数化简）→ **0.73**（AVX2 内核）。增量里还包含"隔离缓冲的那一次重绘"，所以纯合成部分比表里的数字更小。

### 10.34.6 刻意不做（别当 bug）

1. **不改变指令内部的任何像素算法**。隔离缓冲里画的内容与自己直接画到画布上逐位相同（这也是 golden 0 px 的原因）。
2. **组透明 / 图层内部按"当前合成目标"混**。`beginOpacity` 组内的一条 Multiply 混的是组缓冲，不是背景；`beginLayer` 缓存的图层同理。这是标准隔离语义（CSS `isolation: isolate`），不是实现缺陷。
3. **组/图层的合成本身始终走 SourceOver**（`BlendMode` 只作用于指令，不作用于组）。
4. **含混合模式的帧照常走脏区渲染**：每个 tile 自己隔离、自己合成，tile 之间零依赖（与 S7 的屏障型指令不同）。
5. **gamma 开关不影响 B()**：B 定义在 8 位编码值上（与 Photoshop / PDF 常规实现一致），gamma 只影响指令内部原有的线性混合。同一个模式在两种 gamma 设置下观感一致，这是有意的。
6. **旋转/斜切、阴影、九宫格、背景模糊** 都能带混合模式（它们只是一条普通指令，走同一个隔离出口），但没有专门优化。

### 10.34.7 未决

- `Difference` 没进 SIMD（中间量 130050 超出魔数有效区间，要么上 64 位 lane，要么接受不一致）——用户量极少，先不做。
- 混合模式与 `DrawCmd` 体积：新增 1 字节 `BlendMode` 字段，落在原有对齐填充里，结构体没变大。早前记录的"用 union 压掉 16 B（712→752 B）"仍未做，用户未表态。


### 10.35 C6 渐变描边（顺带把"画刷进路径世界"补齐，已落地）

**问题的真实形状**：P1 表里写的是"`strokePath` 只吃 `Color`"，听起来只是少一个重载。
读代码才发现是三件事，前两件是**真 bug**，不是缺功能：

1. 渲染端其实**早就支持**了。`drawPrim` 里 `FillPath / StrokeRoundRect / StrokeEllipse / StrokeRect`
   都有 `if (grad) raster.fillGradient(...)` 分支，`buildPrim` 也无条件 `p.brush = cmd.brush`。
   缺的**只是录制入口**：`DisplayListCanvas` 没有任何一条把 `Brush` 送进描边或 `FillPath` 的路。
2. **整数版渐变填充在旋转下按 AABB 涂**：`fillRect(Rect, Brush)` / `fillRoundRect` / `fillEllipse`
   三条重载都没有 `m_.hasRotation()` 分支，于是 `toDevice(r)` 给出的外接盒被当成矩形本身，
   转 45° 的卡片会多出四块角。
3. **浮点版渐变填充在旋转下直接涂黑**：那三条 `RectF` 重载的兜底写的是 `emitContoursTransformed(cs, b.color)`，
   而渐变画刷的 `color` 字段**从未被赋值**——默认值是 `(0,0,0,255)`，不透明黑。

所以 C6 的正确口径不是"加渐变描边"，而是"**让 `Brush` 能进路径世界**"：描边是路径的一种，
旋转填充也是。三件事一次修完，`caps().gradientStroke` 才敢翻 `true`。

**API（`canvas.h`）**

```cpp
virtual void strokeRect(const Rect& r, const Brush& b, int width = 1);
virtual void strokeRoundRect(const Rect& r, int radius, const Brush& b, int width = 1);
virtual void strokeRoundRect(const Rect& r, const Corners& corners, const Brush& b, int width = 1);
virtual void strokeEllipse(const Rect& r, const Brush& b, int width = 1);
virtual void drawLine(const Point& a, const Point& b, const Brush& b, int width = 1);
virtual void drawPolyline(const Point* pts, int count, const Brush& b, int width = 1);
virtual void strokePath(const PathRef& path, const Point& at, const Brush& b, int width);          // 整数落点
virtual void strokePath(const PathRef& path, const PointF& at, const Brush& b, float width);        // 浮点落点
virtual void fillPath(const PathRef& path, const Point& at, const Brush& b);                        // 新能力
virtual void fillPath(const PathRef& path, const PointF& at, const Brush& b);                       // 新能力
```

画刷坐标与 `fillRect(r, Brush)` **完全同口径**（当前画布局部坐标，录制时过当前变换），
所以同一块矩形上的渐变填充与渐变描边用的是同一个 `t`，接缝天然对齐，调用方不需要自己加偏移。
`fillPath(brush)` 是这条线带来的额外收益：任意几何的渐变填充以前只能拆成矩形，现在一条指令。

**默认实现一律退化成"代表色纯色"**，新增 `Brush::representativeColor()`：纯色返回自身，
渐变返回**跨越 t=0.5** 那一点的颜色（与 `sampleGradient` 同一套 sRGB 直通插值）。
这里刻意**不用 `b.color`** —— 那是上面第 3 条 bug 的根源；宁可少一层渐变，不要整块涂黑。

**录制端（`display_list_canvas.cpp`）**，每个新接口都是同一套三段判定，和纯色版的形状分支一一对应：

1. `b.kind == Solid` → **直接转调纯色重载**（逐位、逐字节不变，这是 0 px 的前提）；
2. 旋转 / 虚线 / 线帽 / 拐角 → 先算轮廓，再落一条带 `brush` 的 `FillPath`（`emitPath(geometry, Brush, ...)`）；
3. 都没有 → 录带 `brush` 的 `StrokeRect / StrokeRoundRect / StrokeEllipse / Line` 快路。

`emitPath` 增加 `Brush` 重载，`emitContoursDevice/Transformed` 各加一个 `Brush` 版本；
旋转下的三条整数填充重载改为走 `emitPath(..., brush)`，浮点版把 `b.color` 换成 `brush`。
`cmd.color` 一律写 `b.representativeColor()`——纯色路径读不到它，但任何降级链一旦读到它，
拿到的是中点色而不是黑。

**渲染端**只补了一处：`CmdType::Line` 的渐变分支（轴向 → `fillRectGradient` 画带，斜线/浮点 → `fillGradient` 轮廓）。
其余四种形状原本就有 `grad` 分支，一行没动。

**实测**（`_ab/grad_probe.cpp`，单线程，描边面积约 0.15 Mpx）

| 场景 | 纯色 | 渐变 | 增量 |
|---|---|---|---|
| 4K `strokeRect` w=40 | 0.066 ms | 0.073 ms | **+0.007 ms（1.11×）** |
| 4K `strokeRoundRect` r=60 w=40 | 7.286 ms | 7.693 ms | +0.407 ms（1.06×） |
| 4K `strokeEllipse` w=40 | 6.916 ms | 7.799 ms | +0.883 ms（1.13×） |
| 4K 斜线 w=24 | 1.665 ms | 1.620 ms | −0.045 ms（噪声内） |
| FHD `strokeRect` / `strokeRoundRect` | 0.019 / 1.765 ms | 0.024 / 2.239 ms | 1.27× / 1.27× |

**典型的 UI 账**（200 个 110×60、w=2 的圆角边框，1200×800 一帧）：

| 线程 | 纯色 | 渐变 | 增量 |
|---|---|---|---|
| 单线程 | 1.427 ms | 1.490 ms | **+0.063 ms（+0.315 µs/条）** |
| 多线程 | 0.315 ms | 0.298 ms | −0.017 ms（噪声内） |

也就是说"整屏控件边框全换成渐变"一帧多不到 0.1 ms —— 因为渐变采样本来就有 256 级 LUT 缓存
（§10.12）和 SIMD 行内核，而描边覆盖的像素只有面积的百分之几。

反过来看：`strokeRoundRect` 单条 4K 要 7.3 ms，这不是渐变的问题（纯色也一样），而是
**环状轮廓在每块 tile 上都要重扫一遍轮廓点**——大圆角、粗描边的固有成本，已记在 §10.23
的 `roundRectBodyContains` 快路里，但那条快路只对"填充"生效（描边是环，内部不是全覆盖）。
真要优化得上"描边专用扫描线"或"环的 tile 内接判据"，属于 P2 的 M6 范畴。

**验收**（`tests/raster/gradient_stroke_test.cpp`，9 组 32 项全 PASS，已入 CMake）

```
[1] 纯色经新接口与老接口逐位相同：strokeRect / strokeRoundRect / strokeEllipse /
    drawLine / fillPath / strokePath —— 6 项全 0 px
[2] 渐变矩形描边：左端偏红、右端偏蓝、上边中点 r≈b、内部是背景
[3] 渐变圆角/椭圆描边：弧段被画到、内部是背景、两端颜色随 t 变
[4] 渐变斜线 / 折线 / strokePath
[5] fillPath(brush) 与同参数 fillRect(brush) **逐位相同**（0 px）—— 同一 t 口径的硬证据
[6] 旋转：中心是中点色（不是黑）、AABB 角没被涂（填充与描边各一组）
[7] tile 64/128/512/1024 与 256 逐位相同；多线程与单线程逐位相同
[8] caps().gradientStroke == true、maxGradientStops == 4
[9] representativeColor：两 stop 取中点、三 stop 落在中间色标、纯色返回自身
```

回归：golden `scene / scene-gamma / scene@2x(dpi2) / --tile 64|512|1024 / --mt 0 / --bands 1|2|4|64`
全部 **0 px differ**、`--selfcheck` 23/23、`--verify` **0 / 8294400 px differ**（最大通道差 0）、
组透明 `FF4B6BA7` 无二次衰减。

**踩到的坑**

1. **参数重名**：`drawLine(const Point& a, const Point& b, const Brush& b, int)` —— 第二个参数就叫 `b`，
   于是 `Brush& b` 变成"conflicting declaration"，编译器还顺手报"不 override"，很容易误判成签名不匹配。
2. **BGRA8 的解包序**：测试里 `v & 0xFF` 是 **B** 不是 R（Windows DIB 内存序 B,G,R,A）。首版测试
   把左右两端的红蓝判反了，9 项假失败——错的是测试，不是代码。
3. **`b.color` 是陷阱**：渐变画刷的 `color` 从未被赋值，任何"取个代表色凑合"的降级都会拿到不透明黑。
   这是浮点旋转填充涂黑的真凶，也是 `representativeColor()` 存在的唯一理由。

**刻意不做**

- **不做"描边专用扫描线"**：现在所有描边都变成"轮廓填充"，语义统一、虚线/线帽/任意变换全免费；
  代价是粗描边的轮廓重扫（见上面的 7.3 ms）。要提速应先把 `scanContours` 的 tile 内接判据做成通用快路，
  而不是给描边单开一条内核。
- **不给 `drawShadow` 加渐变**：阴影是 alpha 遮罩 × 单色，渐变阴影在视觉上没有诉求。
- **`maxGradientStops` 仍为 4**：多 stop 是 C4 的账（`stops[4]` 定长 + 无 midpoint）。

---

### 10.36 G7 填充规则（EvenOdd）：把"规则"变成数据，而不是给热循环加分支

**问题真实形状**

文档原写"`fillPath` 只有非零环绕"，代码里确认属实，而且**只有一处缺口**：

- `Rasterizer::scanContours` 里 span 配对写死 `wind += dirs[i]`（绕组数），没有第二条路；
- `PathData` 不带规则，`DrawCmd` 也没有这个字段，所以"录制端说了不算、渲染端压根没有"。

对照 SVG（`fill-rule` / `clip-rule`）与 PDF（`f` 与 `f*`、`W n` 与 `W* n`），规则是**绘制属性**，
不是几何属性：它随 Canvas 状态走、随 save/restore 回滚、跟着每条指令一起录进 DisplayList。

**API**

| 位置 | 新增 |
|---|---|
| `nakedui/graphics/path.h` | `enum class FillRule : uint8_t { NonZero = 0, EvenOdd = 1 }` + `fillRuleName()` |
| `Canvas` | `setFillRule(FillRule)` / `fillRule() const`（默认 `NonZero`） |
| `Canvas` | 便捷重载 `fillPath(path, at, Color, FillRule)` 与 `fillPath(path, at, Brush, FillRule)`：内部 set/画/复位，免得调用方漏 `restore` |
| `CanvasCaps` | `fillRule`（能自报家门，降级路径才有依据） |
| `DrawCmd` | `FillRule fillRule`；`PathClip` 加 `FillRule rule` |

**关键取舍：内部生成的轮廓恒 NonZero**

描边外扩轮廓、旋转矩形、`makeRing` 的环，都是"内部生成的几何"，**必须按非零环绕填**。
所以 `emitPath` 的规则形参默认 `NonZero`，只有用户几何那条路（六个 `FillPath` 录制点）传 `fillRule_`。
这也正是 SVG 的口径：`fill-rule` 不作用于 `stroke`。粗线尖角自交处若按奇偶填会被捅成洞。

**实现：不写第二份配对循环**

朴素做法是在 `scanContours` 的配对循环里加 `if (evenOdd)`。这层循环是"每条扫描行 × 每个子采样"
都要跑的，实测让 **NonZero 默认路径慢 3.4%**（12 环场景，单线程）——多一个恒假分支挤掉了寄存器、
改变了循环布局。默认路径不许让步，所以改成**把规则变成数据**：

```
奇偶 = 每穿过一个交点就翻转内外
     ⇒ 让方向按 +1/-1 交替
     ⇒ 同一个"绕组归零出、非零入"的配对逻辑自动退化成按交点个数的奇偶配对
```

排序之后一行预处理：`if (evenOdd) for (i) dirs[i] = (i & 1) ? -1 : 1;`，配对循环**一个字都没改**。
代价是每子采样一次 O(m) 的 int 写（只在本就 O(m log m) 的排序之后），换来 NonZero 的指令流
与 G7 之前逐字节相同。

两条规则共享同一套**稳定**排序：相等 x 的边必须保持入表次序，否则配对出的 span 会抖（像素差）。

**路径裁剪同样吃规则**

`clipPath` 录制时把 `fillRule_` 写进 `PathClip::rule`，`maskForPath` 的缓存键**必须**带上它——
NonZero 与 EvenOdd 对同一条自交路径给出完全不同的遮罩，漏掉这一位两种规则会互相命中。

**实测**（`_ab/fr_probe.cpp`，3840×2160，best-of-30 × 10 轮取最小；对照 HEAD `8864735` 工作树）

| 场景 | HEAD NonZero | 现在 NonZero | 现在 EvenOdd |
|---|---|---|---|
| 64 点自交星形 单线程 | 9.910 ms | 9.920 ms（+0.1%） | 10.26 ms |
| 64 点自交星形 多线程 | 1.336 ms | 1.336 ms | 1.30 ms（**更快**：span 更少） |
| 同心 12 环 单线程 | 15.78 ms | 15.45 ms（−2.1%） | 26.07 ms |
| 40 个 24px 五角星图标 单线程 | 0.100 ms | 0.100 ms | 0.103 ms |
| 40 个 24px 五角星图标 多线程 | 0.055 ms | 0.055 ms | 0.055 ms |

**默认路径（NonZero）无回退**，差异在噪声内。EvenOdd 那两列慢的地方都不是实现问题：
- 星形多线程反而更快，因为奇偶把"绕两圈的中心"变成洞，span 少了；
- 同心 12 环 26.07 ms 看似 1.6×，其实是**语义**：非零把 12 层同向环填成一整块（1 个 span/行），
  奇偶填出 6 个环（12 个 span/行），面积与跨度都更多。工作量本就不同。

**验收**（`tests/raster/fill_rule_test.cpp`，28 项全 PASS，已入 CMake）

```
[1] 默认规则 == 显式 NonZero 逐位相同；caps().fillRule = true
[2] 同心双轮廓：同向时 NonZero 填满、EvenOdd 挖洞（差异面积恰为洞面积 7000 px）；
    内轮廓反向时两规则逐位相同
[3] 自交五角星：NonZero 中心实（环绕数 2）、EvenOdd 中心空（与 SVG fill-rule=evenodd 一致）；
    星尖两规则都实
[4] 粗描边不吃规则：setFillRule(EvenOdd) 之后 strokeRoundRect + 星形粗线与非零**逐位相同**
[5] save/restore 回滚；便捷重载不泄漏规则；fillRule() 读回一致
[6] 路径裁剪吃规则：EvenOdd 裁出环、NonZero 裁出实心块；缓存不串味；反向几何两规则逐位相同
[7] tile 64/128/256/512/1024 × 单线程/多线程 逐位相同
```

回归：golden `scene / scene-gamma / scene@2x(dpi2) / --tile 64|512|1024 / --mt 0 / --bands 1|2|4|64`
全部 **0 px differ**、`--selfcheck` 23/23、`--verify` **0 / 8294400 px differ**（最大通道差 0）、
组透明 `FF4B6BA7` 无二次衰减。ut 84 个只剩 `ribbon_test`（同事在改 Ribbon）。

**踩到的坑**

1. **A/B 基线选错会得出错误结论**：`NakedUI-base`（`0f1b594`）是"改造 Canvas 之前"，拿它比 NonZero
   会看到 +7~12%，那里面混着 S1..C6 的全部历史。要比"这一项的开销"，必须另开 HEAD 工作树
   （`git worktree add --detach ../NakedUI-head <parent>`）现场编一份。
2. **拆成两份配对循环反而更糟**：以为"拆开就没有分支了"，实测 64 点星形 +2.5%（跑 10 轮稳定复现），
   因为函数体变大后循环布局/对齐变了。最终方案（改数据不改代码）才把差异压回噪声。
3. **`rasterizer.h` 漏 include**：`FillRule` 在 `path.h`，`rasterizer.h` 只 include 了 `brush/image/surface/transform`，
   `shapes.cpp` 立刻报 "`FillRule` has not been declared"——加一行 include 即可，但报错点看起来像别处坏了。

**刻意不做**

- **不做"偶数子采样点数"的特殊处理**：G3 的亚像素子采样与规则正交，奇偶只是配对逻辑，不碰覆盖率。
- **不在 `fillRect` / `fillRoundRect` 上加 `FillRule` 重载**：矩形/圆角矩形只有一个轮廓，两种规则结果恒等，
  多一个重载只会让人以为"矩形也能自交"。
- **不做"填充规则作用于描边"**：见上，SVG/PDF 都不这么做。
