# PDF 渲染路线：pdfium 解析 + NakedUI 光栅化

> 状态：方案已定，待实施
> 日期：2026-12-15
> 适用：OnePDF / NakedUI
> 前置阅读：`docs/CANVAS-GAP.md` §十（三条总纲）、§10.19（S1 阴影）

---

## 0. 一句话

**pdfium 负责"PDF 语义"（解析、解释器、字体、透明度组、混合模式），NakedUI 负责"光栅"（路径填充、字形 blit、图像采样、并行分块）。切面在 `IFX_RenderDeviceDriver`，录制产物是一份页面空间的结构化显示列表，渲染时按倍率摊平成现有的 `DrawCmd` 喂给 `Renderer`。**

不重写解释器、不改 `Rasterizer`、不改 `Canvas` 的 int 接口。

---

## 1. 目标与非目标

### 目标

| 编号 | 目标 | 验收口径 |
|---|---|---|
| G1 | 一页只录一次，滚动/平移/重绘不重解析 | `FPDF_ClosePage` 之后仍能完整重绘该页 |
| G2 | 任意倍率渲染（屏幕、150/300/600dpi 打印、缩略图） | 同一份记录，4 档倍率出图，与"该倍率下直接录制"逐像素差 ≤ 0.1% |
| G3 | 真并行光栅 | 8 线程相对单线程 ≥ 2.5×（文本页）、≥ 3×（图形页） |
| G4 | 图形级编辑（移动/缩放/旋转/删除/插入/改色/改顶点） | 编辑后不重解析，只重 flatten + 重光栅脏区 |
| G5 | 与 pdfium 版式一致 | 同页对照 AGG 版渲染，肉眼无差异（AA 灰阶差异见 §11 前置项） |
| G6 | 任何阶段可回退 | 单页开关：走 NakedUI 或走 `FPDF_RenderPageBitmap`，结果可对比 |

### 非目标（明确不做）

- **不重写 PDF 解释器**。不碰 `core/fpdfapi/*` 的解析与解释逻辑。
- **不做参数化 CAD**。PDF 里"圆"是 4 段贝塞尔、"尺寸线"是 4 条线，没有语义可恢复。编辑上限是"图形级"。
- **不做内容流自建序列化器**（第一版）。回写走 pdfium 的 page-object API。
- **不改 `Rasterizer` / `simd/*` / `Canvas` 的 int 接口**。
- **不做 CMYK/ICC/专色/叠印/半调**。屏幕与 RGB 输出级 PDF 够用；印刷分色不在本期。

---

## 2. 事实前提（实施前先确认，别凭记忆）

1. **pdfium 默认后端仍是 AGG**。`public/fpdfview.h`：`FPDF_RENDERERTYPE_AGG = 0`（默认）、`FPDF_RENDERERTYPE_SKIA = 1`；`FPDF_RenderPageSkia()` 存在但被 `#if defined(PDF_USE_SKIA)` 包着，注释是 "Experimental API"。→ 我们有一个**可对照、可回退的 AGG 基线**，这是验收的关键资产。
2. **pdfium 公开 API 非线程安全**，`fpdfview.h` 头部明确要求串行调用。→ 现在的"瓦片更新"里光栅是串行的，并行上限被这把锁钉死。这正是本方案要解的问题。
3. **AGG 在 pdfium 里只干 6 件事**：路径填充栅格化（1/256 面积法）、覆盖率→像素混合、裁剪（矩形表 + 蒙版）、渐变采样、整块填色、像素级杂活。
   **不归 AGG 的**：字形位图（FreeType + `CFX_FaceCache`，已 hint）、图像重采样（`CStretchEngine`）、16 种混合模式与组透明合成（`CFX_ScanlineCompositor`）。
   → 接管 AGG 不会碰到 PDF 语义里最脏的三块。
4. **描边几何由 pdfium 自己展开**（`CFX_Path::GetStrokedPath`），驱动收到的是已展开的轮廓。→ 我方**不要重复展开**。
5. **`FPDF_ClosePage` 之后**，字体句柄、字形位图、图像 DIB 全部失效。→ 记录**绝不能持有** `FPDF_*` 句柄，见 §8。

---

## 3. 总体架构

```
PDF 文件
  │
  ├─ pdfium：解析 + 解释器（CTM、颜色空间、字体、Form XObject、透明度组、混合模式）
  │
  ▼  IFX_RenderDeviceDriver（我方实现 NuiRenderDevice）
结构化页面记录  StructPage（页面空间，float，保留 CTM/裁剪链/出处）
  │
  ├─ flatten(base)  ── 纯几何，不碰 pdfium ──▶  flat DrawCmd[]（设备空间）
  │                                              │
  │                                              ▼  Renderer::prepare → Prim → 256/512 tile 并行光栅
  │
  └─ 编辑：直接改节点 → 标脏 → 只重 flatten 这一页
                                              │
                                              ▼
                                        回写 pdfium（保存时）
```

**为什么是两层记录而不是一层：**

| | StructPage（结构化） | flat DrawCmd（摊平） |
|---|---|---|
| 坐标 | 页面空间 float | 设备空间 int/float |
| 变换 | 保留（可编辑） | 已烘焙 |
| 裁剪 | 保留链（可重新求交） | 已求交 |
| 用途 | 跨倍率复用、编辑 | 渲染 |
| 谁生成 | `NuiRenderDevice` | `flatten()` |
| 生命周期 | 页面级缓存（L3） | 倍率级缓存（L2） |

**摊平记录不能兼任编辑模型**：录制是摊平的（变换已烘焙、裁剪已展开、文字已排成字形），编辑需要结构化的（这个矩形属于哪个对象）。两者混用会造成"编辑后不知道信谁"。

---

## 4. 坐标与单位（最容易出错的一条）

- **页面空间单位 = PDF user space 的 pt（1/72 英寸）**，float。
- **y 轴统一翻成向下**：录制入口处一次性做 `y' = pageHeight - y`，之后全链路 y-down。理由：`Canvas`/`Renderer`/`Rect` 全是 y-down，翻两次必错。
- **`flatten(base)` 的 `base`** 是 `Mat2x3`：页面空间 → 设备空间，包含 zoom、页面旋转、CropBox 偏移。不包含 y 翻转（已在上一步做掉）。
- **`StructPage::pageSize`** 记录 `(w, h)`（页面空间，pt），用于判定 CropBox 变化导致记录失效。

**失败案例（写进注释）**：如果在 `flatten` 里既翻 y 又过矩阵，页面会上下颠倒且缩放以中心为原点，排查成本极高。

---

## 5. 数据结构规范

### 5.1 节点

```cpp
namespace nui::pdf {

enum class NodeKind : uint8_t { Path, Text, Image, Group, ClipGroup };

struct Node {
    NodeKind kind;
    uint32_t flags;          // bit0 dirty, bit1 selected, bit2 locked
    Mat2x3   ctm;            // 页面空间 ← 本地（录制时的 CTM）
    RectF    localBounds;    // 本地坐标包围盒
    uint32_t srcIndex;       // 内容流出现顺序（身份匹配兜底）
    int32_t  firstChild;     // arena 下标，-1 = 无子节点
    int32_t  childCount;     // 0 = 叶子
    // 以下按 kind 复用（union 或并列字段，实现自选，推荐并列以求可读）
    // Path:  const PathData* localPath; uint8_t fillRule; uint32_t fillColor; uint32_t strokeColor; float strokeW;
    // Text:  const FontKey* font; const uint16_t* gids; const float* xs; int glyphCount; float sizePage; uint32_t color;
    // Image: const ImageRef* image; RectF srcRect; ImageQuality q;
    // Group/ClipGroup: float opacity; const PathData* clipPath;  // ClipGroup 的裁剪轮廓（页面空间）
};

} // namespace nui::pdf
```

**存储约定（重要）**：

- 节点用 **arena + 下标**（`std::vector<Node>` + `firstChild/childCount`），**不要 `vector<unique_ptr<Node>>`**。理由：连续内存是 `flatten` 线性扫描快的前提；指针树每帧多一次跳转 + 分配器碎片。
- 几何（`PathData`/`gids`/`xs`）与节点分离存放，节点只存指针/下标，便于编辑时整块替换与快照。
- **节点内不得出现 `FPDF_*` 类型**。出处只留 `srcIndex` 与（录制期临时用的）`void*`，录制结束即清空。

### 5.2 页面记录

```cpp
struct StructPage {
    SizeF pageSize;                 // 页面空间 pt
    float pageRotate;               // 0/90/180/270
    std::vector<Node> nodes;        // 根层（隐含一个根 Group）
    std::vector<PathData> paths;    // 几何池
    std::vector<GlyphRun> glyphs;   // 字形池
    // 统计与预算
    size_t bytes() const;           // 用于 L3 按字节淘汰
    uint32_t gen;                   // 编辑代数，脏标记
};
```

### 5.3 渲染侧新增指令（对 NakedUI 的**唯一**结构性改动）

```cpp
enum class CmdType : uint8_t {
    ... 现有 ...,
    PathF,      // 任意轮廓，点是设备空间 float（避免 1pt 量化）
    GlyphRun,   // 字形 ID + 位置 + 字体键 + 设备字号
};
```

- `PathF`：`const PathData* path; uint8_t fillRule; Brush brush;` —— 复用现有 `FillPath` 的渲染路径，只是点精度从 int 提到 float。
- `GlyphRun`：`const FontKey* font; const uint16_t* gids; const float* xs; int count; float sizeDev; Color color;` —— 渲染端走"按 sizeDev 取字形位图 → `blitCoverage`"，**不做 shaping**。

> 为什么必须有 `GlyphRun`：现有 `CmdType::Text` 存的是 `std::string text` + `family` + `pointSize`，让渲染端自己排版。PDF 给的是"字形 ID + 每个字形的位置"（`TJ` 数组有任意字距调整），无法用字符串表达。

---

## 6. 录制器 `NuiRenderDevice`

### 6.1 实现方式

在 pdfium fork 中新增 `NuiRenderDevice : public IFX_RenderDeviceDriver`（约 25 个虚函数），**只实现下列回调**，其余返回"未支持"并触发整页回退（§6.4）。

| 驱动回调 | 写入 StructPage | 关键约束 |
|---|---|---|
| `DrawPath(path, graphState, color, fillMode)` 填充 | `Path` 节点 | 轮廓已是设备/页面空间 float；**不要再展开描边** |
| 同上、描边 | `Path` 节点 | pdfium 已展开，直接当填充 |
| `DrawDeviceText(...)` | `Text` 节点 | 只存 gid + x 偏移 + size，**不做 hint** |
| `StartDIBits / ContinueDIBits` | `Image` 节点 | 分带要累积成一条，不能一条一节点 |
| `SetClip_Rect` / `SetClip_PathFill` | 更新当前 `ClipGroup` | **是增量，不是求交结果**，交集自己累积 |
| `FillRect` | `Path` 节点（4 点矩形） | 也可特化为一条 `FillRect` |
| `DrawShading` | **不支持，整页回退** | 见 §6.4 |
| `SetDIBitsWithBlend(..., blendType)` | **不支持，整页回退**（第一版） | 混合模式在 §10 排期 |

### 6.2 出处（provenance）补丁

在 fork 里给 driver 的 draw 回调加一个参数，指向当前的 `CPDF_PageObject`：

```cpp
// core/fxge/renderdevicedriver_iface.h（示意）
virtual bool DrawPath(const CFX_Path& path, const CFX_GraphStateData* gs,
                      FXDIB_Color color, const CFX_Matrix* m, int fill_mode,
                      const void* provenance = nullptr) = 0;
```

- 解释器正好知道当前在画哪个对象，塞进去即可。**改动 20–50 行**。
- 有了它，编辑时的"身份匹配"一次性解决；没有它，只能靠 `srcIndex` 顺序猜，会成为后续绝大多数 bug 的来源。
- **只在录制期间有效**，`FPDF_ClosePage` 后必须清空。

### 6.3 不做什么（防跑偏）

- 不维护矩阵栈（CTM 由 pdfium 算好）。
- 不做 DPI 缩放（`dp()` / `scaleAvg()` 一律不调用）。
- 不做文字排版、换行、省略号、对齐。
- 不做描边展开、虚线切分。
- 不做颜色空间转换（pdfium 给的是已转好的 RGB）。

### 6.4 回退策略（保证任何阶段可出货）

单页级开关 `PageRenderMode { NakedUI, PdfiumBitmap, ForceBitmap }`：

- driver 遇到未支持的回调 → 置位该页 `fallbackReason`。
- 该页立即改用 `FPDF_RenderPageBitmap` 出一条整页 `Image` 指令，塞进同一个 DisplayList。
- 用户可见行为：这一页仍然正确显示，只是没有并行与增量收益。
- 统计上报：`fallbackReason` 直方图是**下一阶段排期的唯一依据**。

---

## 7. `flatten(base)` 规范

输入：`StructPage` + `Mat2x3 base` + 目标设备尺寸。
输出：`std::vector<DrawCmd>`（复用现有结构）。

### 7.1 处理顺序

```
遍历节点树（先序）
  ├─ Group:     记录 opacity，压栈（→ PushOpacity）
  ├─ ClipGroup: 变换裁剪轮廓 → 与父链求交 → 生成/复用 mask
  ├─ Path:      轮廓过 base → PathF
  ├─ Text:      sizeDev = sizePage * scaleY(base) → GlyphRun
  └─ Image:     目标矩形过 base → Image（轴对齐走快路，否则 hasXform）
```

### 7.2 必须在页面空间完成、之后再变换的量（**顺序不能反**）

| 量 | 正确做法 | 错误做法（会导致非均匀缩放下变形） |
|---|---|---|
| 描边宽度 | 页面空间按 `strokeW` 扩成轮廓，再整体过 `base` | 过 `base` 后按"平均缩放 × 宽度"重画 |
| 虚线 | 页面空间沿中心线切分，再扩轮廓 | 设备空间按缩放后的长度切分 |
| 圆角半径 | 页面空间生成圆弧点集，随几何变换 | 设备空间按缩放后的半径重算（椭圆角会变方） |

一句话：**所有"由宽度/半径派生的几何"都在页面空间生成，`base` 只作用于点的最终位置。**

### 7.3 必须在设备空间求值的量

| 量 | 公式 |
|---|---|
| 九宫格 `insets` | `insetDev = round(insetPage * scaleX(base))`（唯一必须取整的） |
| 阴影 `blur` | `blurDev = blurPage * avgScale(base)`，遮罩按设备尺寸生成 |
| 阴影 `offset/spread` | 同上，`round` 到设备像素 |
| 字形字号 | `sizeDev = sizePage * scaleY(base)`（y 向，因为 hint 是垂直像素网格） |

### 7.4 裁剪

- 节点携带的是"生效裁剪链"（页面空间轮廓 + even-odd 标志）。
- `flatten` 把链过 `base` 后求交，生成 `DrawCmd::pathClip` / `rounds[]`（复用现有字段）。
- **优化**：连续节点裁剪链指针相同 → 只生成一次 mask。这是 PDF 里的常见形态（一个大 `W n` 包住整段内容），命中率很高。
- 裁剪链深度 > 2 时，超出部分退化成最后一层的包围盒（与现有 `rounds[2]` 的设计一致）。

### 7.5 性能预算

| 页型 | 节点数 | flatten 目标 |
|---|---|---|
| 文本页 | 300–800 | ≤ 0.5 ms |
| 图文混排 | 1,000–3,000 | ≤ 1.5 ms |
| 复杂页 | 10,000–20,000 | ≤ 8 ms |

超出预算时不要优化 `flatten` 本身，而是**扩大 L2 缓存档数**（缩放停手后只 flatten 一次）。

---

## 8. 字体与图像的所有权（`FPDF_ClosePage` 的坑）

**硬约束：`StructPage` 里不得出现任何 `FPDF_*` 指针。**

### 字体

录制时从 pdfium 提取成自有 `FontKey`：

- 字体名 / PostScript 名
- 嵌入字体数据（若是子集，原样保存）
- CID → GID 映射、宽度表
- 一个"自己的字形缓存"键：`(FontKey, gid, sizeDev)`，走现有字形位图机制

**已知限制**：子集字体缺字。录制时按"页面实际用到的 gid 集合"校验，缺字则该文本节点回退为 pdfium 位图。

### 图像

- `StartDIBits/ContinueDIBits` 得到的解码数据 → 转成 `ImageRef`（预乘 BGRA），**自己持有**。
- 大图必须分带累积，不能一次性分配整图（A0@300dpi 单图可达数百 MB）。
- 保留原始压缩流（可选）：用于"另存为不改图"的场景，避免重编码损失。

---

## 9. 缓存设计

三级，命中顺序由上到下：

| 级 | 内容 | 键 | 预算 | 淘汰 |
|---|---|---|---|---|
| L1 | tile 位图 | `(page, scale, tileIdx)` | 现有 | 现有 |
| L2 | flat `DrawCmd[]` | `(pageGen, scale 精确值, 设备尺寸)` | 3 档/页 | LRU |
| L3 | `StructPage` | `(pageIndex, pageGen)` | **64 MB 起**，按 `bytes()` | 按字节 LRU |

**量化原则**：L2 的键用**精确 scale**（float 位模式），不做量化。理由：量化会让相邻两档复用同一份 flat，造成轻微错位；而重 flatten 只要 0.5–8 ms，不值得为省这点时间去牺牲精度。L3 不量化（页面空间与倍率无关）。

**记录 vs 位图的内存账**（决策依据）：

| | 单页大小 | 64 MB 能装 |
|---|---|---|
| StructPage（记录） | 0.3–1.5 MB | 40–200 页 |
| 位图 @150dpi A4 | 8.7 MB | 7 页 |
| 位图 @300dpi A4 | 34.8 MB | 1.8 页 |

→ **记录优先缓存，位图可以更激进地淘汰。** 这是本方案最大的一笔内存红利。

---

## 10. 编辑模型

### 10.1 能力边界（先和产品对齐，别超卖）

| 操作 | 可行 | 回写路径 | 备注 |
|---|---|---|---|
| 移动 / 缩放 / 旋转整个对象 | ✅ | `FPDFPageObj_SetMatrix` | 现成 |
| 删除对象 | ✅ | `FPDFPage_RemoveObject` | 现成 |
| 插入新对象（线/矩形/文字/图） | ✅ | `FPDFPageObj_CreateNewPath / NewTextObj / NewImgeObj` | 现成 |
| 改颜色 / 描边 / 不透明度 | ✅ | `FPDFPageObj_SetFillColor / SetStrokeColor`、ExtGState | 现成 |
| 改路径顶点 | ⚠️ | 上游无 setter，**fork 补 20–50 行** | `CPDF_PathObject` 直接改点 |
| 改文字字符串 | ⚠️ | `FPDFText_SetText` | 限"同字体、子集内有字形"，否则失败 |
| 改文字字体 / 字号 | ❌ | 子集字体无字形 | 只能删旧插新 |
| 改共享 XObject 内对象 | ⚠️ | 需 COW：展开成本页私有 | 或先 `FPDFPage_Flatten` |

**对外的产品表述**：图形级编辑（像 PDF 编辑器），不是参数化 CAD（圆是 4 段贝塞尔，不是圆）。

### 10.2 脏标记与撤销

- **页级脏标记就够**（`StructPage::gen++` → L2 缓存失效 → 重 flatten）。不要做节点级增量 flatten，收益极小、复杂度极高。
- **撤销用快照式**：每步深拷贝整页 `StructPage`（0.3–1.5 MB），50 步上限 ≈ 15–75 MB，可接受。命令模式在这个数据结构上是负收益。

### 10.3 身份匹配

优先级：

1. `provenance`（§6.2 补丁）——最稳。
2. `srcIndex` + 类型 + bbox 容差 —— 兜底。
3. 匹配失败 → 该页转入"接管模式"（见 10.4）。

### 10.4 "接管页"（可选能力，不是默认）

首次保存时整页重新序列化（`FPDFPage_GenerateContent` 本来就会这么做），此后该页归我方模型所有，可做语义提升：

- 形状识别（4 段贝塞尔 → 圆/弧/矩形）：几何可判定，几天工作量，准确率高。
- 标注/图层识别：无标准可依，**不要一开始就做**。

建议做成显式入口"转换为可编辑图形"，默认保持原文件保真。

---

## 11. 前置依赖：AA 精度（**先看数据，再定档**）

实测数据见 `docs/AA-REPORT.md`（工具 `bench/aa_report.cpp`，S=8/16/24 三档一致）。三条结论修正了
原来的判断：

1. **当前精度已经接近真值**：对超采样真值平均差 **0.02 灰阶**，最大 25 灰阶，且最大误差只落在
   椭圆曲率突变处约 0.2% 的像素上。不存在"精度不够所以画不对"的问题。
2. **"只有 5 档灰"只对轴对齐边成立**：横向是精确累加，量化只在垂直方向 —— 轴对齐边 4–5 档，
   曲边 57–95 档。
3. **与 AGG 逐位相同，靠加档数做不到**：AGG 是 1/256 面积法，扫描顺序与舍入都不同。把 N 提到
   16/64 只让双方都更接近真值，不会让两边相等。

所以 M2 之前要做的不是"升精度"，而是：

- **验收口径改成 99.9% 边缘像素 ≤1 灰阶、最大 ≤2 灰阶**（不做 0 像素差）。
- **`EngineConfig::aaSamples` 已实现**（默认 4，PDF 侧显式 16）：形状/遮罩的垂直子采样数，运行期
  可调，默认路径一个像素不动（golden 三份基线仍是 0 px differ）。
  实测（docs/AA-REPORT.md「档位对照」）：aa=16 把"≥8 灰阶"的可见台阶压到 0.00%、最大 6 灰阶；
  aa=64 最大 1 灰阶，场景耗时只多 7%。**建议 PDF 默认 16，要不要 64 看验收是否要求"最大 ≤2"**。
- AGG 式面积法（`scanContours` 重写约 200 行 + 全量回归）只在 `aaSamples = 64` 仍不满足验收时才做。

同期仍需补的 Canvas 侧开关：`EngineConfig::fastApprox`（近似路径的显式开关，目前不存在）。

## 12. 性能目标与度量

| 场景 | 目标 | 备注 |
|---|---|---|
| 录制一页（文本页） | ≤ 8 ms | 不含解析（pdfium 解析另计） |
| 录制一页（复杂页） | ≤ 40 ms | |
| `flatten` 1,000 节点 | ≤ 1.5 ms | |
| 视口重光栅（停手后首帧，1080p，8 线程） | ≤ 12 ms | 含 flatten + prepare + 字形 miss |
| 视口重光栅（稳态每帧） | 1–3 ms | |
| 缩放停手 → 清晰 | ≤ 150 ms | 手势期用位图缩放，不阻塞 |
| 打印 300dpi 单页 | ≤ 20 ms | 8 线程 |
| 内存 | StructPage 平均 ≤ 1 MB/页 | 复杂页 ≤ 10 MB |

**度量方法**：`nakedui_bench` 新增四档（录制、flatten、单页视口重绘、打印一页），必须给出 1/2/4/8 线程的 `scale:` 段。

**缓存的三个前提**（不做则"体感无延迟"不成立）：

1. 字形分档缓存（100% / 150% / 200% / 300%），中间倍率取最近档位位图再缩放。
2. L2 flat 缓存（2–3 档/页）。
3. tile 尺寸按倍率自适应（低倍率 256、高倍率 512），把 tile 数控制在 100–200。

---

## 13. 里程碑

| 阶段 | 内容 | 工期 | 出口条件 |
|---|---|---|---|
| **M0** | AA 精度升级（§11） | 1–2 d | `--verify` 仍 0 px differ；bench 回退 ≤ 2× |
| **M1** | `NuiRenderDevice` 骨架：只支持 `FillPath`/`FillRect`/`Image`/`GlyphRun`，无 clip 嵌套、无 shading；字体/图像自有化 | 5 d | 单页文本 PDF 与 AGG 版像素差 ≤ 0.1% |
| **M2** | `flatten` + `PathF`/`GlyphRun` 两条指令 + L2 缓存 | 4 d | 同页 150/300dpi 两档出图，与"该倍率直接录制"逐像素一致 |
| **M3** | 裁剪链 + 整页回退开关 + `fallbackReason` 直方图 | 4 d | 20 份真实 PDF 全部可显示，回退率可度量 |
| **M4** | 编辑模型 + 页级脏标记 + 快照 undo | 5 d | 移动/删除/插入/改色四项可交互，不重解析 |
| **M5** | 回写 pdfium + 保存 | 6 d | 保存后 Acrobat/pdfium 双方可正常打开且视觉一致 |

**约 25–26 人日**（不含 §11 的 AA 升级；不含 fork 的环境搭建）。

**Go/No-Go 闸门**：M3 结束时若"逐像素差异 > 0.1% 且每处差异无法解释"，停止投入，退回 OnePDF 现有方案（位图 + 叠加层），已获得的 tile 增量与叠加层 Canvas 仍有效。

---

## 14. 风险

| 风险 | 概率 | 影响 | 缓解 |
|---|---|---|---|
| fork 血统漂移（rebase 成本） | 高 | 中 | 只碰两个文件：新增目录 + `CFX_RenderDevice` 一处工厂钩子；绝不进 `core/fpdfapi` |
| 裁剪链累积错误（画出去/画没了） | 中 | 高 | 专项测试：嵌套 1/2/3 层、even-odd、与组透明组合 |
| 字体子集缺字 | 高 | 低 | 录制时校验，缺字回退位图 |
| 畸形文件导致录制崩 | 中 | 中 | 整页回退开关 + 录制期总预算（节点数/字节数上限） |
| 内存超预算 | 中 | 中 | L3 按字节淘汰；复杂页记录做"精简记录"（`DrawCmd` 504 B → ~200 B） |
| `GenerateContent` 改写导致文件兼容问题 | 中 | 中 | 默认"另存为新文件"，不做原地增量保存 |

---

## 15. 待拍板（实施前必须定）

1. **编辑档位**：先做"移动/删除/插入/改色"四项，还是连"改顶点"一起（需 fork 补 setter）？
2. **文字编辑**：碰不碰？碰就接受"同字体、子集内有字形"的限制，并在 UI 上显式禁用其余情况。
3. **回写方式**：走 pdfium page-object API（省事、能力受限），还是自己序列化这一页内容流（能力最强、2–3 周，需自管字体编码）？

建议：**1 先四项；2 先不碰；3 走 pdfium API，把自建序列化留作后手。**

---

## 16. 给实施者的"不要做"清单

1. 不要把 `base` 矩阵下沉到 `Renderer`。烘焙在 `flatten`，`Renderer` 一行不改。
2. 不要让 `DrawCmd` 变成多态对象。`vector<DrawCmd>` 的连续内存是 `prepare` 快的前提。
3. 不要让 `StructPage` 持有 `FPDF_*` 句柄。
4. 不要为 PDF 改 `Canvas` 的 int 接口（UI 侧 1:1 物理像素是硬契约，见 CANVAS-GAP §十①）。
5. 不要重写解释器，不要碰 `core/fpdfapi` 的解析逻辑。
6. 不要在驱动里重复做 pdfium 已做的事（矩阵、描边展开、文字排版、DPI 缩放）。
7. 不要先做 shading 与混合模式。先回退成位图，用 `fallbackReason` 直方图决定要不要做。