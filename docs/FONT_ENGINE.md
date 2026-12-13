# 字体引擎：GDI 与自研 TTF 双路径

内核只认 `nui::FontEngine`（`include/nakedui/font.h`），只拿"设备像素、y 向下、基线原点"的
折线轮廓与度量，栅格化全部由内核 `Rasterizer` 完成。所以字体来源是可替换的，现在有两套：

| 引擎 | 源文件 | 说明 |
| --- | --- | --- |
| `win32::Win32FontEngine` | `src/backend/win32/win32_font.cpp` | 原有路径：GDI `GetGlyphOutlineW` 取网格拟合后的轮廓 |
| `nui::TtfFontEngine` | `src/text/ttf_font_engine.cpp` | 自研路径：`nkfont` 直接解析 TTF/TTC |

## 切换方式

**默认走自研 TTF 引擎**，不需要任何环境变量。设 `NAKEDUI_FONT_ENGINE=gdi`（也接受 `win32` / `gdi32`）
启动才会注入 GDI 引擎：

```powershell
$env:NAKEDUI_FONT_ENGINE = 'gdi'; .\build\gallery.exe   # 回退到 GDI 做 A/B 对比
```

两个引擎同时留在树里，便于随时回退和对比。

## 依赖方向（不要让内核反向依赖平台）

```
widgets / renderer / glyph_atlas          内核
        │
        ├── FontEngine（纯接口，不含 windows.h）
        │        ├── TtfFontEngine ──► nkfont（只依赖标准库）
        │        │        └── FontFileResolver：族名 → 字体文件（注入）
        │        └── Win32FontEngine ──► GDI
        └── 注入点：src/platform/win32/win32_backend.cpp（平台层，允许 windows.h）
                     └── win32::resolveFontFiles（读注册表 Fonts 键）
```

族名 → 文件这一步故意放在平台层：换平台只要换 resolver，内核和 nfont 都不动。

## 度量口径

`em = round(pt * scale * 96 / 72)`，与 GDI 的 `lfHeight = -px` 等价（GDI 的 lfHeight 对
TrueType 就是 em 高度，不是字符格高度）：

```
ascent      = round(px * usWinAscent / unitsPerEm)
lineHeight  = round(px * (usWinAscent + usWinDescent) / unitsPerEm)
advance     = round(advanceWidth * px / unitsPerEm)
```

GDI 会在整像素网格上再拟合一次（同一字号下 tmHeight 可能比公式多 1~2px），公式化引擎
无法逐字号复现，`tests/font_engine_test.cpp` 对度量放 2px、对 advance 放 3%（超差比例 ≤1%）。

## 一致性验收

```powershell
.\build\ut\font_engine_test.exe
```

对比 4 个族 × 3 个字号 × 4 种字重/斜体组合、每个组合 110 个码位：
度量、advance、轮廓包围盒。当前结果：4848 个字形，advance 超差 9 个（最大 3px），
断言 1030 条全通过（2026-12-13 实测；此前记的 97 条是更早一轮的子集）。

## 模块归属：`nkfont/`（自研，不是第三方）

`nkfont/` 是**主工程里的独立子模块**，不是别人的代码，也不是外部同步副本：

- 源码只有这一份，仓库即真源。历史上它曾放在 `nkfont` 并靠手工 `Copy-Item`
  从外部工程 `D:\QtProject\NakedFont` 同步，结果漏同步过一个 `hint.cpp`；现在外部目录只作为
  历史工作区，仓库里的 `nkfont/` 才是唯一真源。
- 两种构建方式共用同一份源码：
  - 主工程 `add_subdirectory(nkfont)`：只编静态库 `nkfont`，测试与工具默认不编；
  - 单独构建：`cmake -S nkfont -B build-nfont`，默认把单测和 probe/sweep 等工具一起编出来。

```powershell
# 单独跑模块自测（不碰主库）
cmake -S nkfont -B build-nfont -G Ninja
cmake --build build-nfont
.\build-nfont\nfont_test.exe    # 226 条断言
.\build-nfont\nfont_hint.exe    # 30 条断言
```

主库改过 `nkfont` 之后必须重跑 `font_engine_test`：`advanceWidth`/`glyphIndex`/`outline`
的语义一变，这里立刻会红。

### 目录归属（已定）

- `nkfont` **保持独立静态库目标** `nkfont`，不合并进 `nakedui`，每个 `.cpp` 在
  `nkfont/CMakeLists.txt` 里逐条列出。理由：它是可以单独 `cmake` 起来跑单测的模块，
  合并后就只能靠主库构建验证；主库这一侧只通过 `nfont/*.h` 公开头依赖它
  （`target_link_libraries(nakedui PRIVATE nkfont)`）。
- 目录名是 `nkfont`，头文件前缀仍是 `<nfont/...>`、命名空间仍是 `nfont`：改的是工程归属，
  不是 API。
- 与主库共用的解码器不进 nkfont：`bitmap_decode.cpp` 只留 `setPngDecoder()` 钩子，
  真正解码仍是内核的 `png::decodePng`（避免同一份 PNG 代码存在两个版本）。
- 平台相关的东西按"内核不碰平台"分布：注册表查字体在 `src/backend/win32/`，
  目录扫描（mac/Linux，也顺手覆盖 Windows 用户字体目录）在 `src/backend/`，二者都只产出路径。

## v0.3：字体子系统的八项加强（nfont 侧全部有单测）

| # | 能力 | 位置 | 说明 |
|---|------|------|------|
| 1 | 字形轮廓缓存 + 折线容差 | `nfont/cache.h` | `OutlineCache` 以 (Face, gid, 轴坐标哈希) 为键做 LRU；`suggestFlattenTolerance()` / `adaptiveFlattenTolerance()` 按字号给 0.45px→0.12px 的容差 |
| 2 | 按码位回退链 | `nfont/fallback.h` | `FontStack` 维护有序 Face 列表，逐级查码位并缓存；跨字体不返回字距 |
| 3 | GPOS 字距 | `src/gpos.cpp` | ScriptList→latn/DFLT→`kern` feature→PairPos fmt1/2 + Extension |
| 4 | CFF / OTTO 轮廓 | `src/cff.cpp` | 保留三次曲线（`GlyphOutline::segments`），Type2 解释器支持 flex/hflex 与取值型子程序 |
| 5 | 可变字体 | `src/var.cpp` | fvar/avar/gvar/HVAR，含 IUP 补齐与复合字形部件偏移增量；与 fontTools 交叉验证 570 项 advance 全等 |
| 6 | 彩色字形 | `nfont/color.h` | COLR v0 图层 + CPAL 调色板；v1 Paint / CBDT / sbix 只报可用性 |
| 7 | 子集化 | `nfont/subset.h` | TrueType 子集，重建 head/hhea/maxp/hmtx/loca/glyf/cmap/post，复合字形依赖递归保留 |
| 8 | 图集扩容 + LRU | `src/text/glyph_atlas.cpp` | 1024²→2048²，淘汰最久未用字形并重打包（repack），不再整体清空 |

引擎侧接线（`src/text/ttf_font_engine.cpp`）：

- `outline()` 走 `nfont::OutlineCache`，缓存的是**字体单位**轮廓，不同字号共享解析结果；
- `glyph()` 主字体缺字时按 `Microsoft YaHei UI → Segoe UI → Arial` 回退，
  字形号高 8 位编码回退槽位（`gid | slot<<24`），`advance()`/`outline()` 按槽位取对应 face 与 upem；
- 诊断接口：`fallbackHits()`、`outlineCacheHits()/Misses()`、`clearOutlineCache()`。

## 小字灰度微调（v0.4）

内核侧不实现字体字节码 hinting，改用两层轻量替代，入口在 `src/raster/text_tuning.h`：

- **覆盖率 gamma**：`TextTuning::coverageGamma`，字形覆盖率量化到 0..255 后过 256 项查找表。
  默认 `0.85`（半覆盖像素抬高，小字不发灰）；`1.0` 为恒等，`>1` 变细。
- **竖笔吸附**：`TextTuning::stemAlign`（默认开）。在 `glyph_atlas` 拿到像素坐标轮廓后、
  算掩码包围盒之前调用 `alignVerticalStems()`：找方向相反、y 区间重叠、间距 ≤2px 的竖边配对成笔画，
  把左右两条边**一起**平移到最近整数像素（位移上限 `stemSnapLimit`，默认 0.35px），宽度精确不变。
  只移动边的两个端点，相邻横笔靠共享顶点自然跟随。
- **横笔吸附**（v0.4 补）：`TextTuning::hStemAlign`（默认开），同一套逻辑换轴：横画按 y 吸附。
  小字"发糊"主要来自横画压在两行像素之间——中文的横、拉丁 `e/a/s` 的横都在这条线上。
- **笔画宽度量化**：`TextTuning::stemWidthQuantize`（默认关）。把 1.3px 这类非整数笔画压成 1/2px
  再两侧对齐，最锐利，但小字明显变细，按需打开。
- **亚像素开关**：`TextTuning::subpixel`（默认开）。关掉后 `layoutText` 直接整数落笔，
  边缘最干净，代价是字距在 0.5px 内抖动（125%/150% 缩放时不划算）。

实测（Calibri 13px，gamma 关闭、只看吸附）：`H` 满覆盖像素 8→16，`m` 5→9，
`l` 墨量不变（2350→2350）但 1px 竖笔从"跨三列"收敛到一列满覆盖。
单测：`ut/text_tuning_test.exe`（12 条，覆盖 LUT 单调/端点、宽度保持、粗笔画不动、位移上限、端到端掩码）。

## 亚像素定位（v0.5）

步进不再逐字取整，而是用 `FontEngine::advanceF()`（默认退化成 `advance()`，TTF 引擎返回未取整值），
`layoutText` 里的笔位用 float 累加，落笔拆成 `x`（向下取整）+ `sp`（0..3 四分之一像素）：

- 需要的场景：DPI 缩放非整数（125% / 150%）时，`Calibri 13pt @1.25` 的实际步进是 12.75/13.1 之类，
  逐字取整会让字距在 12/13 之间抖，一行下来累积偏差。
- 图集按相位缓存：`GlyphAtlas::get(font, glyph, phase)`，key 低位塞 2 bit 相位，同一字形最多 4 份；
  栅格化时轮廓整体右移 `phase/4`，落笔仍用整数 `x`，偏差由 `Entry.offsetX` 吸收。
- 与竖笔吸附叠加顺序：先按相位平移轮廓，再做吸附 —— 吸附目标是"绝对整数像素"，两者正好对齐。
- 实测（Calibri 13pt @1.25，文本 `AVAWAmmn`）：相位序列 `0,3,1,0,2,1,3,2`，字距保留 12.75/13.5 这类小数。
- 单测：`ut/subpixel_test.exe`（15 条，含相位拆分、字距恒等、图集双相位不同像素）。

## 位图字形解码（v0.6）

`nfont` 只解析 `sbix` / `CBDT` 的二进制结构并交出原始字节，**不做 PNG 解码**（库零依赖的底线）。
解码器由使用方注入，内核这一侧直接复用已有的 `nui::png::decodePng`：

```cpp
// nfont 侧（nkfont/include/nfont/color.h）
using PngDecodeFn = bool (*)(const uint8_t*, size_t, int& w, int& h, std::vector<uint32_t>&, std::string*);
void setPngDecoder(PngDecodeFn);
bool Face::bitmapImage(gid, preferPpem, BitmapImage&, std::string* detail) const;

// 内核侧（src/text/ttf_font_engine.cpp）：TtfFontEngine 构造时注册，进程内一份即可
nfont::setPngDecoder(&decodePngForGlyph);   // 内部调 png::decodePng

// 对外（include/nakedui/font.h，不放 nfont 类型）—— 渲染层按"位图 → COLR 图层 → 灰度图集"三级取字形
virtual GlyphImagePtr FontEngine::image(FontId, GlyphId, int pixelSize);            // 默认 nullptr
virtual std::vector<ColorLayer> FontEngine::colorLayers(FontId, GlyphId);           // 默认空
```

要点：

- 像素统一 **0xAARRGGBB 预乘**，与 `Surface`/`ImageData` 同一套表示，渲染阶段只做混合。
- `BitmapFormat` 新增 `Bgra`：`CBDT` 的 imageFormat 19 是裸 BGRA，不是 PNG，以前被误标成 Png，这轮修掉；
  这条路径不需要解码器，直接读像素后预乘。
- `sbix` 不带像素度量，`advance` 置 0（hmtx 是设计单位，不能当像素用），由 `TtfFontEngine` 按 `px/upem` 换算。
- JPEG / TIFF 位图（`sbix` 允许）明确拒绝：内核只有 PNG 解码器，宁可报错也不出坏像素。
- 单测：nfont `[28]`（钩子未注入/成功/失败/裸 BGRA/数据不足/JPEG/真 sbix 字体）+ `font_engine_test`
  （手搓 2×2 PNG 验证预乘值与尺寸、坏 PNG 失败、无位图字体安全返回）。

## 内核侧的集成（v0.7，A 组 1–4）

### A1 默认引擎换成自研 TTF

`win32_backend.cpp` 的 `useTtfFontEngine()` 已反转：**不设环境变量就走 `TtfFontEngine`**，
设 `NAKEDUI_FONT_ENGINE=gdi`（或 `win32`/`gdi32`）才回退 GDI 引擎做 A/B 对比。

### A2 彩色 / 位图字形进绘制链路

渲染层取字形按三级优先，全在 `Renderer::emitText` 里一次决定：

1. `FontEngine::image()` —— `sbix`/`CBDT` 位图字形，按 `(face, gid, ppem)` 缓存，PNG 走内核解码器；
2. `FontEngine::colorLayers()` —— `COLR v0/v1` 扁平图层（`gid` + `Brush`），逐层取轮廓填充；
3. 灰度图集 —— 普通文字的老路径。

落点：位图 `dst = (penX + bearingX, penY - bearingY, w, h)`；COLR 图层轮廓平移到 `(penX, penY)`，
渐变 brush 的 `from/to/center` 同步平移（漏了 `center` 就会看到圆形色块偏一半）。
`Prim` 上新增 `glyphImages` / `colorLayers` 两个 vector，不新增 DisplayList 指令。
验收：`ut/color_glyph_test.exe`（COLR 1875 个彩色像素、sbix 精确 4×5=20 个像素、普通文本仍是纯灰阶）。

### A3 shaping / 字距接进 layoutText

`FontEngine` 新增 `shapeRun()`（默认返回 false）：

```cpp
struct ShapedGlyph { GlyphId glyph; float x; float y; float advance; };
virtual bool shapeRun(FontId, const uint32_t* codepoints, size_t count, std::vector<ShapedGlyph>& out);
```

- `TtfFontEngine` 用 `nfont::shape()`（GSUB：liga/clig/calt）+ `nfont::position()`（GPOS：kern/mark/mkmk/curs），
  结果按 `px/upem` 换成设备像素，`y` 取负号（字体 y 向上、内核 y 向下）；
- `layoutText` 对每个"非空白非 CJK 的词串"先试整形，失败才逐字 `advanceF` 累加；
  逐字那条路才走回退字体链，所以整形时遇到缺字（gid==0）必须返回 false 交给它；
- `PlacedGlyph` 新增 `y`（基线偏移），附标贴合与上下标才画得对；渲染层用 `penY = baseline + g.y`；
- 注意：`PositionedGlyph.x` 是**相对串首的绝对落点**，不是增量，再叠推进量会把每个字推两遍
  （页面上表现为"字母之间巨大空隙"，这一轮踩过）。
- 验收：`font_engine_test` 里 `AV` 有负字距、`AVAVA` 行宽小于逐字相加、Calibri 的 `fi` 合成一个连字字形。

### A4 没有真粗体时用 embolden 合成

`createFont` 里判 `spec.bold && !metrics.bold` 时算 `nfont::suggestEmboldenStrength(px, upem)`，
`outline()` 把缓存里的原始轮廓**拷一份**再 `nfont::emboldenOutline()`（共享缓存绝不能被写胖），
然后才 flatten。验收：同一 regular 文件下 bold 实例的 `A` 左右都外扩、再取 regular 尺寸不变。

## 跨平台与应用字体（v0.8，B 组 5–7）

### B5 目录扫描型字体目录（macOS / Linux 用）

Windows 走注册表（`win32::resolveFontFiles`）。其它平台没有 fontconfig 可用，新增
`src/backend/directory_font_catalog.cpp`（**平台无关、各平台都编**，所以能在 Windows 上单测）：

- 一级：只递归列目录（深度 ≤6），按"文件名去空格/连字符后前缀命中"（`Calibri` → `calibrib.ttf`）；
- 二级：一级没命中才解析 `name` 表做精确匹配，每个文件只解析一次，结果进 `byFamily_`；
- 默认根目录：macOS `/System/Library/Fonts`、`/System/Library/Fonts/Supplemental`、`/Library/Fonts`、
  `~/Library/Fonts`；Linux `/usr/share/fonts`、`/usr/local/share/fonts`、`~/.local/share/fonts`、`~/.fonts`；
- 非 Windows 后端起引擎时直接传 `&nui::directoryResolveFontFiles`（进程级单例）。
- 验收：`ut/font_catalog_test.exe`（550 个系统字体文件、改名后靠 name 表仍能找到 Calibri、不存在的族返回空）。

### B6 应用自带字体（打包字体）

```cpp
FontEngine::addFontFile(path);                 // 真文件
FontEngine::addFontMemory(tag, bytes);         // 内存字体（内存由引擎持有，Face 只引用）
nui::registerFontFile(path);                   // 便捷入口，走当前全局引擎
```

注册后**同族名优先于系统字体**命中（`Resolved.path` 记为 `<app-font>`，`describe()` 里能看到），
并清掉该族的 `resolved` 与实例缓存，避免还返回旧系统字体。发布时把字体打进包里就靠这条路径。

### B7 子集化出口

```cpp
std::vector<uint8_t> FontEngine::subsetFont(FontId, const std::vector<uint32_t>& cps, std::string* error);
std::vector<uint8_t> nui::subsetFontForText(FontId, const std::string& utf8, std::string* error);  // 自动补 ASCII 可见字符并去重
```

只处理主字体（回退槽位里的字形号属于别的文件，混进来会指错）。验收：Calibri 子集 < 40KB 且能被
`nfont::Face::loadMemory` 重新解析、`H` 在、`Z` 被裁掉；微软雅黑子集里 `世/界` 在、`上` 不在。

## CID-keyed CFF 与 CFF2 的处理决定

- **CID-keyed CFF 子集：不做。** 需要重建 FDArray/FDSelect/charset 与子程序重映射，成本远高于收益，
  且这类字体多半本来就该原样分发。`nfont::subsetFont` 对它明确报错（信息里带 `CID`），不会产出坏字体。
- **CFF2（可变 CFF）：不解析。** 等价于再实现一遍带 blend 的 charstring 解释器。
  正确做法是用已有的**可变字体静态实例导出**（`nfont::instance`）先落地成静态 TTF/CFF 再用。
- 为了不再让"文字为什么不显示"变成猜谜，新增格式探测：

```cpp
FaceFormat f = TtfFontEngine::format(id);   // 只读表目录，几十微秒
// truetype / cff / cff2 / colr / sbix / cbdt / gsub / gpos / glyfMissing
```

## 已知边界

- WOFF / WOFF2 容器不认（只吃裸 sfnt：TTF / OTF / TTC）；
- 子集化：TrueType/glyf 与非 CID 的 CFF 1.0 都支持；CID-keyed CFF 与 CFF2 明确拒绝；
- 彩色字形：COLR v0/v1 Paint 图、`CPAL` 调色板、`CBDT`/`sbix` 位图都能解析；位图 PNG 解码靠注入的
  `png::decodePng`，JPEG/TIFF 位图不解析；COLR v1 的几何变换（`Transform/Scale/Rotate/Skew`）已精确
  作用到轮廓与渐变几何上，`SweepGradient` 也是真角度采样；仍属近似的只剩 `Composite` 的混合模式
  （统一按 source-over 叠放，`srcIn`/`plus` 等按普通叠画处理）；
- shaping 覆盖 GSUB Type 1–6（Context / ChainContext 的 format 1/2/3 都做了），GDEF 的
  base / ligature / mark / component 分类与 `MarkGlyphSets`，`lookupFlag` 的
  `IgnoreBaseGlyphs / IgnoreLigatures / IgnoreMarks / UseMarkFilteringSet / MarkAttachmentType`
  在匹配时按"跳过"处理；默认特征链是 `ccmp → liga/clig/rlig/calt`。仍未做：双向文本（Bidi）、
  UAX#14 断行，以及阿拉伯文的 `init/medi/fina/isol` 连写特征（没有连接类型表，做了也会接错）；
- 合成斜体是几何倾斜（tan≈0.20）；合成粗体走 `nfont::emboldenOutline`（真粗体存在时不用它）；
- 首次加载 `msyh.ttc`（约 20MB）有一次性解析成本，face 已按 `路径#序号` 缓存，不再重复读；
- 目录扫描型目录在系统字体极多的机器上首次"内容索引"要一两秒，只在对不上文件名时才触发。

## v0.9：COLR v1 精确化（含三个解析缺陷修正）

之前 v1 Paint 树其实**从来没真正跑起来**：`nkfont/src/color.cpp` 里只解析了 COLR 的 v0
前半段，`paintIndex` 一直是空的，所以所有 emoji 都在走 v0 图层表（纯色叠层）。把解析补齐之后又暴露出
两个读字段的错位，一并修掉：

| 位置 | 原实现 | 正确做法 |
| --- | --- | --- |
| `color.cpp` | 只读 v0 头，`colrV1=false` | 读 v1 头（`baseGlyphList/layerList/clipList/varStore`）并建 gid→Paint 偏移表 |
| `colrv1.cpp` PaintColrLayers | `firstLayerIndex` 按 `uint8` 读 | 它是 `uint32`，读错会让每层都指到 LayerList 开头（渲染成一堆相同方块） |
| `colrv1.cpp` PaintTransform | 从 `Affine2x2` 后面多读了 `e/f` | `Affine2x2` 只有 `xx/yx/xy/yy` 四个 Fixed，平移由 `PaintTranslate` 单独表达 |

引擎侧的改动：

- **几何变换精确化**：`appendPaint` 现在带两条变换链——`A`（作用于 brush 几何）与 `shape`（作用于
  字形轮廓）。COLR v1 里 `PaintGlyph` 之后的 `Transform` 只该影响 paint（渐变方向/中心），不该再动
  轮廓；混成一条链会把 emoji 转飞。叶子处 `ColorLayer::m` 取 `shape × 基础变换⁻¹`，`renderer` 再把它
  乘到轮廓点上。
- **SweepGradient 真采样**：`Brush` 新增 `BrushKind::SweepGradient` 与 `startAngle/endAngle`，
  `Rasterizer::gradientT` 按 `atan2` 求角占比；镜像（`det<0`）时色标顺序自动反转，颜色不会绕反。
- **Composite 不再压 0.85 alpha**：alpha 完全交给节点自身，叠放顺序仍是背景→前景。

验收（`color_glyph_test`，11 条断言）：`®` 彩色像素 1859、COLR 图层里 30 层带仿射（其中 18 层含
旋转/斜切）、sweep 右侧取首色标而左侧走到中间色、`😀` 墨迹高度 42px ≈ 30pt 的字身。渲染样例见
`docs/images/font_engine_demo.png`。

## v1.0：GSUB format 1/2 + GDEF mark 过滤（含 ccmp）

之前只做 Context/ChainContext 的 **format 3**（coverage 序列），按字形/按类两种格式一律丢掉；
`lookupFlag` 里的 `IgnoreMarks` 之类也完全没落地。这在拉丁文里看不出问题，一旦碰到希腊文、
泰文、蒙古文就会明显出事：字距/字形该换的不换，符号该跳过的没跳过。

### 解析侧（`nfont`）

- `gsub_data.cpp` 补齐 Type 5 / Type 6 的 **format 1（逐字形）** 与 **format 2（按类）**：
  RuleSet 偏移数组、`ChainRule` 的 backtrack / input / lookahead、ClassDef 三件套全部读进来，
  存成 `ruleSets[规则集下标] → rules[]`，格式 3 仍走原来的 coverage 集合路径。
- 新增 `gdef_data.h/.cpp`：`GlyphClassDef`（1 base / 2 ligature / 3 mark / 4 component）、
  `MarkAttachClassDef`、`MarkGlyphSets`（v1.2 起）。`Coverage`/`ClassDef` 的字节解析与 GSUB 复用
  （`parseCoverageAt` / `parseClassDefAt` 暴露出来）。
- `LookupTable` 增加 `markFilteringSet`（`lookupFlag & 0x0010` 时 lookup 末尾那个 u16）。

### 匹配侧（`shape.cpp`）

- `IgnoreRules::ignores(gid)`：按 GDEF 分类 + `MarkAttachmentType` + mark 集判断"这个 lookup 管不管它"。
  主循环、上下文前后置匹配、连字部件匹配都先跳过被忽略的字形；`ShapeResult::usedMarkFilter` 记录是否发生过跳过。
- **format 2 的规则集下标是"首字形所属的类号"，不是 coverage 下标**——这两个值经常不等，用错就一条规则都命中不了
  （希腊文 `ΆΙ` 一开始 subs=0 就是这个原因）。
- 连字命中后按**从后往前**删掉真正匹配上的部件，夹在中间的 mark 原样留在连字之后，不会被一起吃掉。
- 默认特征加 `ccmp`（泰文/阿拉伯文的符号重排与组合都在这里，属"必开"），`rlig` 跟 `liga` 一起。
- 顺手修掉一个老问题：笔画吸附里"同一顶点只认第一票"原来只写在注释里，实现会重复位移，现在真的去了重。

### 验收（`nfont_gsub2`，16 条断言，全用系统真字体）

| 字体 | 考察点 | 结果 |
| --- | --- | --- |
| `SitkaVF.ttf` | ChainContextFormat2 解析 + 希腊文 `ΆΙ` 的 calt | 认出 3 条 fmt2 lookup / 81 条规则；`subs=2`，开/关 calt 字形不同 `[704 732]` vs `[728 712]` |
| `monbaiti.ttf` | ContextFormat2 + ChainContextFormat1 + `UseMarkFilteringSet` | fmt1 5 条 / fmt2 13 条 / 带 mark 集的 lookup 184 条；GDEF 5 个 mark 集、分出 16 个 mark |
| `LeelawUI.ttf` | ContextFormat1 + ccmp 链 + mark 过滤 | 认出 6 条 fmt1；泰文 `กำ` 的 SARA AM 被拆成 2 字形（2 码位→3 字形），`usedMarkFilter=1` |

回归：`nfont_test` 246 / `nfont_robust` 10 / `nfont_gsub2` 16 全绿；`nfont_sweep` 扫 549 个系统字体，
`face 失败 0`。主项目 18 个单测全绿，零 error、零 warning。

## 小字清晰度：四档对比

同一个 13px/12px 段落用四组参数各渲一遍（`text_render_demo sharpness`），软边（中间灰）像素占比：

| 档位 | 实心像素 | 中间灰 | 说明 |
| --- | --- | --- | --- |
| A 竖笔吸附 + 1/4px 亚像素（旧默认） | 1847 | 5882 | 竖笔锐、横画糊 |
| B 加横笔吸附（新默认） | 2278 | 5561 | 实心像素 +23%，中间灰 −5.5% |
| C 再关亚像素 | 2244 | 5681 | 锐度没继续涨，字距精度反而丢了 |
| D 再开宽度量化 | 1730 | 5550 | 更锐但明显变细，默认不开 |

结论：**"有点模糊"主要来自横画没对齐像素行**，所以 B 档（横笔吸附）进默认；亚像素与宽度量化留成开关。
对比图：`docs/images/text_sharpness.png`（四档叠放）与 `text_sharpness_zoom.png`（3 倍放大）。

## v1.1：竖排（vhea/vmtx/VORG + vert/vrt2）

### 字体侧（nfont）

- `reader.h` 新增 `TAG_vhea` / `TAG_vmtx` / `TAG_VORG`。
- `FaceData` 新增 `hasVhea`、`vertAscender/vertDescender/vertLineGap`、`numberOfVMetrics`、
  `advHeight[]`、`tsb[]`，以及 `VORG` 的 `vorgDefault` + 按 gid 升序的 `vorgRecords`；
  `sfnt.cpp` 新增 `parseVmtx()`（vmtx 与 hmtx 同构：前 N 个 4 字节、其余只留 tsb）与 `parseVorg()`。
- 公共 API：`Face::advanceHeight(gid)`、`topSideBearing(gid)`、`verticalOriginY(gid)`、`hasVerticalMetrics()`；
  `Metrics` 增加 `vertAscender/vertDescender/vertLineGap/hasVerticalMetrics`。
- 兜底口径（缺表字体必须也能竖排，不能字压字）：
  - 没有 `vmtx`：字高 = `vertAscender - vertDescender`（即字身），再退 `unitsPerEm`；
  - 没有 `VORG`：垂直原点 = `hhea.ascender`（TrueType 的约定）；有 `VORG` 时按 gid 二分查表，未命中取默认值。
- `vert` + `vrt2` 复用已有的 GSUB 通道（`ShapeOptions::vertical`），标点/括号换成竖排字形。

### 内核侧（NakedUI）

- `FontEngine` 新增三个虚函数：`advanceHeight` / `verticalOrigin` / `shapeRunVertical`（默认返回 0/false，
  引擎不支持时排版层用 `lineHeight/ascent` 兜底）；`TtfFontEngine` 直接转发 nfont，并按字形缓存（`advHeightCache`/`vOrgCache`）。
- `Canvas` 新增文本标志 `TextVertical = 0x1000`，渲染器按它切到 `layoutTextVertical()`。
- 排版口径（`layoutTextVertical`）：**一条 `TextLine` 就是一列**，列宽 = 行高；`PlacedGlyph.x` 是列内水平居中量，
  `PlacedGlyph.y` 是"相对列顶"的整像素偏移（已含垂直原点），渲染时基线取块顶而不是 `top + ascent`。
- 换列：`maxHeight` 是列高上限；拉丁/数字/半角标点连成的串当一个"不可拆单元"先量高再换列，
  所以竖排不会把 `DN100`、`6.02` 断在列尾（CJK 仍是一字一格）。
- 拉丁字母保持正立，不做 90° 旋转（竖排中文 UI 的通行做法）；`measureTextStandalone` 带 `TextVertical` 时
  `maxWidth` 参数按"列高"解释，返回的宽高即整块竖排的包围盒。

### 验收

- `nfont_vertical`（11 条断言，msyh/arial 真字体）：`中` 的 `advH=2048`（= em）、`vorgY=2167`、`tsb=34`；
  「、。，（）《」五种标点 **5/5** 换成竖排字形；arial 无 vhea/vmtx 时推进 = 2288（= ascender − descender）、
  垂直原点 = ascender。
- `vertical_text_test`（15 条断言）：列宽 = 行高、逐格 `y` 差 = 引擎字高、水平居中、按列高换列（2 列）、
  「，」竖排字形与横排不同、拉丁字形不变、`\n` 开新列、`measureTextStandalone` 与排版权威口径一致。
- 出图：`text_render_demo vertical docs/images/text_vertical.png`（左横排对照 / 右竖排四列 + 拉丁竖列），
  放大图 `text_vertical_zoom.png`。主项目 19 个单测全绿，零 error、零 warning。

### 已知边界

- 竖排列序是左→右（RL 列序未做，等 Bidi 那一步一起处理）。
- 竖排不做省略号（`TextEllipsis` 在 `TextVertical` 下被忽略），超长内容请用 `TextClip` + 换列。
- 竖排标点的"半角化"位置（，。落在格子上/右下角）完全交给字体的 `vert` 字形，本库不自己挪。

## v1.2：双向文本（UAX#9 子集）+ 断行（UAX#14 子集）

### 字体侧（nfont）

两个新增模块，都不依赖字体表，纯码位计算：

- `include/nfont/bidi.h` + `src/bidi.cpp`
  - `bidiClassOf()`：手写区间表，覆盖 L / R（希伯来 0x0590–0x05FF）/ AL（阿拉伯 0x0600–0x07BF、0x0860–0x08FF、FB50/FE70）/
    AN（0x0660–0x0669、0x06F0–0x06F9）/ EN / ES / ET / CS / NSM / BN / WS / S / B / ON；
  - `bidiResolve(cps, baseLevel = -1)`：P2/P3 段方向 → W1–W7 → N1/N2 → I1/I2 → L1（段尾空白与分隔符归段级），
    返回每码位级别、`rtl`；
  - `bidiVisualOrder(levels)`：L2，从最高级降到最低奇级逐段反转。
- `include/nfont/linebreak.h` + `src/linebreak.cpp`
  - `lineBreakClassOf()`：UAX#14 类（BK/CR/LF/SP/ZW/WJ/GL/CM/BA/HY/CL/CP/EX/OP/QU/IS/NU/PR/SY/AL/ID/H2/H3/JL/JV/JT/RI…），
    CJK 标点落到 CL/CP/EX/OP/NS（`，。、）」` → CL/CP，`（《「` → OP）；
  - `lineBreakOpportunities(cps)` 返回 `cps.size() + 1` 的 `breakBefore` 数组，`canBreakBetween(a, b)` 单点查询；
  - 规则覆盖 LB4–LB31 的实用子集：LB13 行首禁则（`× CL/CP/EX/IS/SY`）、LB14 行尾禁则（`OP ×`）、
    LB18（空格后可断）、LB25（数字串与小数点）、LB26/27（韩文）。
- 两个模块都是纯函数，可被主库直接复用，不需要 `Face`。

### 内核侧（NakedUI）

- `TextLayout` 新增 `bool rtl`（基段落方向）；`layoutText` 的整体结构换成三段：
  1. **切单元**：`nfont::lineBreakOpportunities` 给出断点，两个断点之间是一个断行单元；
  2. **切子段**：单元内部按 bidi 级别再切成同级别的子段（`"2026 "` 里数字是 2 级、空格是 1 级，
     不切开的话空格会被排到错误的一边）；
  3. **落行**：`settle()` 把一行的所有子段用 `bidiVisualOrder` 排成视觉顺序，奇数级子段内部字形反序并重算 `x`，
     `PlacedGlyph.x` 始终单调递增（下游渲染器不用关心方向）。
- 换行时行尾空格子段被丢弃（不计入 `line.width`），否则右对齐会凭空多出半格；`\n` 仍走 `hardBreak`。
- 一个单元比整行还宽（`DN150×100`、长编号、URL）时退化成逐字形断行，窄列里也不会溢出格子。
- 渲染器：没有显式 `AlignH*` 且 `layout.rtl` 为真时按右对齐落笔；`TextVertical` 分支不受影响。

### 验收

- `nfont_bidi`（33 条断言）：「，」之前不断、`（` 之后不断、`）` 之前不断；拉丁单词内部不断、空格后可断、
  `-` 之前不断 `-` 之后可断、数字与小数点不断；`\n` 之后强制断；阿拉伯文后数字升到 2 级（AN）、
  拉丁文后数字保持 0 级（W7）；**RTL 段里的 `DN100` 全部是 2 级且在视觉顺序里连续同向**（I2）。
- `bidi_text_test`（21 条断言，Tahoma + msyh 真字体）：希伯来/阿拉伯段 `rtl=true`、4/5 个字形、
  视觉顺序 `x` 单调、行首从 0 起笔；混排 `abc مرحبا` 基方向 L、`مرحبا abc` 基方向 R；
  `中文，测试` 在 3 字宽下切成两行且第一行是「中文，」（3 字形，不把「，」推到行首）；
  `中（文` 在 2 字宽下第一行只有「中」（「（」不留行尾）。
- 出图：`text_render_demo bidi docs/images/text_bidi.png`（希伯来/阿拉伯两行 RTL 右对齐 + 窄列/宽列避头尾对照），
  放大图 `text_bidi_zoom.png`。主项目 21 个单测、NakedFont 13 个单测全绿，零 error、零 warning。

### 修过的坑

- `layoutText` 最初按「单元首字符级别」整段处理，RTL 段里的 `DN100` 被当 RTL 逐字反序成 `001ND`；
  两个原因都要改：I2 里偶数级缺失（`L` 在奇级基段要 `+1`），以及单元内部必须按级别切子段。
- 单元宽度原来用「最后一个字形 `x` + 自己的推进」，附标（零推进）会把行宽算小；现在子段宽度按整段推进求和。

### 已知边界

- 不做显式嵌入控制符（LRE/RLE/PDF/LRI/RLI/FSI/PDI 一律当 BN）、不做括号对 N0、不做镜像字形（`( )` 在 RTL 里不翻面）。
- 阿拉伯文没有 `init/medi/fina` 连写（GSUB 只做通用单/多替换与连字），所以阿拉伯字母显示为孤立形；
  bidi 只解决顺序，不解决连写。
- 断行不做 RI 配对计数（旗帜 emoji）与泰文/老挝文词典断词；竖排列序仍固定左→右，RL 列序未做。

## v1.3：命中测试、光标与选区

### 内核侧（NakedUI）

插入点表在**排版阶段**就生成，不在查询时反算——这样连字、字距、RTL 反序、亚像素都不会让光标跟字形对不上。

- `TextCaret { float x; int index; }`：`x` 是行内位置（含亚像素），`index` 是**逻辑码位下标**（整串口径）。
- `TextLine` 新增 `carets`（x 升序）与 `start`（本行首字符下标）；`TextLayout` 新增 `lineHeight`。
- 排版内部每个字形多带一个 `index`（`Slot{PlacedGlyph g; int index;}`）。整形段不能按「第几个字形」对下标
  （`fi→ﬁ` 会合并、附标会多形），用**逐字符推进的累计位置**反查：字形起点离哪个字符的起点最近就归哪个字符。
- `settle()` 落字时同时记插入点：LTR 子段记「字形左边界 = index、右边界 = index+1」；
  RTL 子段反过来（视觉左边界 = index+1）。落完按 x 排序，0.02px 内的重合点合并。
- 硬换行：换行符不属于任何一行，结算当前行后才把下一行起点推到 `\n` 之后，所以 `"ab\n\ncd"`
  的第二行 `start=3`、空行也有一个插入点。

四个查询接口（坐标都相对排版原点，和 `TextLine::glyphs` 同一口径）：

| 接口 | 作用 | 关键口径 |
| --- | --- | --- |
| `textLineAt(layout, y)` | y → 行号 | 越界夹到首/末行，空排版返回 -1 |
| `hitTestText(layout, x, y)` | (x, y) → 逻辑下标 | 行内取**最近的插入点**，点字符中间会靠向近的一侧 |
| `caretX(layout, index)` / `caretRect(layout, index)` | 下标 → 位置 / 竖线矩形 | 矩形宽 1px、高 = `lineHeight`、`y` 为行顶 |
| `selectionRects(layout, begin, end)` | 选区 → 逐行矩形 | 整行被选中时给满宽（`line.width`），空选区返回空 |

RTL 下 `index` 随 `x` **递减**：点最右边得到该行最小的逻辑下标，`caretRect(0)` 落在右端。
下游不能假设 `carets[i].index` 单调，只能按 `x` 二分。

### 验收

- `text_caret_test`（44 条断言）：

  - 单行 LTR `Hello 世界`：9 个插入点、首点在 `x=0`、末点在行尾；点最左 → 0、点最右 → 8；
    `caretX(3)` 等于第 4 个字形左边界；`caretRect` 宽 1 高 = `lineHeight`；
    点字符左半边靠左边界、右半边靠右边界；
  - 两字宽换行 8 字 → 4 行，`start` 依次 0/2/4/6；下标 4 的光标落在第 3 行且 `x=0`；
    选区 `[1,5)` 给 3 个矩形（行 0 尾 1 字、行 1 整行、行 2 首 1 字），中间整行选满满宽；
  - 整行选区宽 = 行宽，反序选区（`begin > end`）同样成立，空选区无矩形；
  - RTL 希伯来：插入点 x 升序但 index 从 4 降到 0，点最左 → 4、点最右 → 0，
    `caretX(0)` 在右端、`caretX(4)` 在左端，选区从右侧起算；
  - `"ab\n\ncd"`：3 行、空行 `start=3` 且有插入点、y 负值夹首行、y 越界夹末行。
- 出图：`text_render_demo caret docs/images/text_caret.png`（单行选区 + 光标 / 多行跨行选区 / RTL 选区），
  放大图 `text_caret_zoom.png`。主项目 22 个单测全绿，零 error、零 warning。

### 已知边界

- 插入点按**码位**计，不是 UTF-16 或字节；调用方（如 `LineEdit`）要自己做下标换算。
  目前 `LineEdit` 仍走自家那套按字形量的逻辑，尚未切到这套接口。
- 竖排（`layoutTextVertical`）只给了 `lineHeight`，命中测试/光标仍是横排口径，竖排光标待做。
- 选区矩形按行给整块，不做「行内不连续选区」；也不含行尾换行符那一格（编辑器常见做法）。

## v1.4：排版缓存与整形缓存

两处热点，两层缓存，都是「只记成功结果、按 LRU 淘汰、可一键关掉」。

### 布局缓存（`src/text/font.cpp`）

- 键 = 引擎代号 + `FontId` + `maxWidth` + 换行标志 + 横/竖排 + `textTuning().subpixel` + 文字原文。
  - 引擎代号：`setFontEngine()` 换引擎时自增，并顺手 `clearLayoutCache()`——否则新旧引擎的 `FontId` 会撞车。
  - 亚像素开关必须进键：它决定落笔是整数还是 1/4 像素相位，布局坐标会变。
- 值 = `shared_ptr<const TextLayout>`，命中时**拷一份**返回（调用方可以随便改，不怕污染缓存）；
  插入点表（`carets`/`start`）随布局一起缓存，所以命中后 `caretX`/`hitTestText` 与现算完全一致。
- 容量默认 256 条、上限 16MB（按 `lines × 字形 + 插入点` 估算字节），双约束都满足才停止淘汰。
- 接口：`setLayoutCacheCapacity(n)`（0 = 关闭并清空）、`layoutCacheSize()`、`layoutCacheHits()`、`layoutCacheMisses()`、`clearLayoutCache()`。
- 获取/回收都在一把 `std::mutex` 下做（只为容器操作，不把排版放锁里），多线程安全；
  未命中时先放锁再算，两个线程同时算同一段文字最多重复一次计算，不会互相覆盖。

### 整形缓存（`TtfFontEngine`）

- 键 = `FontId` + 横/竖排 + 码位序列（二进制拼接，不转字符串）。
- 只缓存成功结果：缺字（`gid == 0`）要走回退字体链，缓存「失败」会把回退路径废掉；单码位本来就走逐字路径，直接返回 false 不占条目。
- 横排（`shapeRun`：GSUB liga/clig/calt + GPOS kern/mark）与竖排（`shapeRunVertical`：vert/vrt2）是两条独立键，
  互不挤占：字体对竖排只换字形，结果结构也不同。
- 容量默认 512 条，`setShapeCacheCapacity(0)` 关闭；`shapeCacheHits()/shapeCacheMisses()/clearShapeCache()` 供诊断。

### 验收

- `text_cache_test`（31 条断言）：

  - 布局：关闭缓存现算一份作对照，打开后第一次 miss、第二次 hit，**缓存结果与现算逐字段相等**
    （字形 id / x / 亚像素相位 / y / 插入点 x 与 index）；命中后 `caretX` 一致；
  - 键的区分度：宽度差 1px、`wrap` 不同、竖排、文字多一个字，各占一条；同参数第二次命中不新增；
  - 亚像素开关翻转 → 新条目，改回去 → 命中旧条目（说明键用的是值而不是指针）；
  - LRU：容量 2 时插入 3 条只留 2 条，最近用过的命中，被淘汰的重新 miss；
  - 关闭：`capacity = 0` 后命中/未命中都不再增长、条目清空；
  - 整形：`AVfi` 两次结果字形数/`glyph`/`x`/`advance` 完全一致；竖排单独一条且不挤掉横排条目；
    单码位不进缓存；容量 0 时不再命中。
- 实测收益（`msyh` 16px，`管道设计手册 PipeDraw 2026：DN100，壁厚 6.02mm。` 宽 280 换行，3000 次）：

  | | 总耗时 | 单次 |
  | --- | --- | --- |
  | 无缓存 | 18872 µs | 6.29 µs |
  | 命中缓存 | 1005 µs | 0.34 µs |

  约 **18.8×**；一帧里「量尺寸 + 画」两遍排同一段文字的常见场景，第二遍基本免费。
- 主项目 23 个单测全绿，零 error、零 warning。

### 已知边界

- 缓存键含整段文字，长文本的键本身要拷贝一份字符串；只对「同一段文字被反复排」有收益，
  对每帧全新文字（如实时日志）无收益也无明显损耗（多一次字符串拼接）。
- 布局缓存只按参数与文字判等，不感知字体文件在进程内被替换；`addFontFile`/`addFontMemory` 后
  如需生效请调 `clearLayoutCache()`（注册字体一般不改变已排好的结果，暂不自动清）。
- 整形缓存按实例缓存最终设备像素结果（`x`/`advance` 已乘 `pxPerUnit`），所以不同字号各存一份；
  字号种数多时靠容量上限兜住。

## v1.5 下划线 / 删除线取自字体度量（#36）

以前没有文本装饰线；`ribbon` / `tabwidget` 里那些「下划线」是控件自己画的悬停条，和文本无关。
这一版把文本下划线与删除线补进 `Canvas::TextFlag`，位置与粗细都由字体自己说了算。

### 度量来源与口径

| 项目 | 表 | 字段 | 单位 → 设备像素 |
| --- | --- | --- | --- |
| 下划线位置 | `post` | `underlinePosition`（负 = 基线下方） | `× pxPerUnit` |
| 下划线粗细 | `post` | `underlineThickness` | `× pxPerUnit` |
| 删除线位置 | `OS/2` | `yStrikeoutPosition`（正 = 基线上方） | `× pxPerUnit`，取负 |
| 删除线粗细 | `OS/2` | `yStrikeoutSize` | `× pxPerUnit` |

统一口径：**设备像素、y 向下、基线为 0**。所以下划线是正数（基线下方），删除线是负数
（xHeight 一半附近，穿在字腰上）。这两个表 nfont 早就在解析（`FaceData::parsePost` /
`parseOS2`），这一项只是把它接到渲染层。

兜底：`post` 3.0 的 CFF 字体没有下划线数据、缺 `OS/2` 的老字体没有删除线数据，这时按 em 推：
下划线在基线下方 `0.11em`、粗 `0.055em`；删除线在 `xHeight × 0.5`（没有 xHeight 就用 `0.25em`），
粗细与下划线一致。**最终粗细一律 `max(1, round(...))`** —— 12pt 下 `0.055em` 只有 0.4px，
不保底会被亚像素覆盖直接抹掉。`TextDecoration::fromFont` 告诉调用方这组值是字体给的还是推的。

### 接口

- `nui::TextDecoration{ underlinePosition, underlineThickness, strikeoutPosition, strikeoutSize, fromFont }`；
- `FontEngine::decoration(FontId)`，默认实现按 `ascent()` 推（下划线 `-0.14 ascent`、粗 6%），
  没有字体度量的后端（GDI 等）也不会画成贴死基线的 1px 线；`TtfFontEngine` 覆盖它读 `post`/`OS/2`；
- `Canvas::TextFlag` 新增 `TextUnderline = 0x2000`、`TextStrikeOut = 0x4000`。

### 渲染

- 每条 `TextLine` 落完字形后，按该行**实际起点 x** 铺一条 `line.width` 宽的矩形；
  分散对齐（`TextJustify`）时宽度要加上逐字追加的间距，否则线只盖到第一个空隙；
- 线的颜色 = 文本颜色（同一 `Prim`，同一 brush），透明度 / 裁剪 / 组透明都跟着走；
- 位置用 `baseline + position`，所以多行文本每行各一条，居中/右对齐时线跟着行起点，不会从矩形左边拉；
- 竖排暂时不画：竖排的装饰线是竖着走的，等竖排光标一起做。

### 验收

- `text_decoration_test`（28 条断言）：
  - 度量：msyh 16pt（em 21px）下划线 `+2px / 1px`、删除线 `-7px / 1px`，48pt（em 64px）下
    `+6px / 4px`，与 `post`/`OS/2` 原值折算逐项相等；Arial（-217 / 150）另成一套，证明不是常数冒充；
    兜底路径（只实现 `ascent` 的假引擎）也有线且 >= 1px；
  - 像素：下划线铺满整行、厚度等于度量值、再往下 1px 干净；删除线在基线上方且铺满；
    两标志同开两条都在；不给标志就没有线；居中对齐时线跟着行起点、矩形左侧留白无线；竖排忽略该标志。
- 出图 `docs/images/text_decoration.png`（760×540）：无装饰对照 / 下划线 / 删除线 / 两者同开 /
  12pt 小字 / 40pt 大字 / Arial / 分散对齐八行。
- 主项目 24 个单测全绿，零 error、零 warning。

## v1.6 可变字体轴进 FontSpec（#37）

nfont 早就有 `fvar/avar/gvar/HVAR/MVAR` 的解析与 `Face::setVariations()`，主库一直没用上：
可变字体只能拿默认实例，想粗一点就走"选粗体字面 + 轮廓外扩"的老路。这一版把轴接进 `FontSpec`。

### 接口

- `nui::FontAxis{ std::string tag; float value; }` —— **用户值**（不是归一化值），tag 固定 4 字符
  （`wght` / `wdth` / `opsz` / `ital` / `slnt` …）；
- `FontSpec::axes`（默认空 = 字体自带默认实例）+ `operator==` 参与比较；
- `DrawCmd::axes`：`Canvas::setFont()` 之后轴值随绘制指令进显示列表，`Canvas::font()` 也带得回来；
- 用法：`FontSpec{.family = "Sitka", .pointSize = 26, .axes = {{"wght", 650.f}}}`。

### 引擎实现要点

- **坐标是 Face 级状态**，设在共享 Face 上会把同族的默认实例一起改掉。所以按
  `(path#index@轴配置)` 另开一份独立 Face，缓存在 `Impl::varFaces` 里，读一次文件之后复用；
  应用自带字体通过 `appPaths`（face → 原始路径）找回路径再重开，内存字体没路径就跳过；
- 轴配置先**规范化**：按 tag 排序、同 tag 后者覆盖先者，`wght=600`+`opsz=20` 换个顺序写仍是同一个实例；
- 实例 key 里带轴配置，所以不同轴值是不同的 `FontId`，字形/轮廓/整形缓存天然分开
  （nfont 的 `OutlineCache` 键里还有 `variationHash()`，双保险）；
- 兜底：字体不是可变字体、或没有这个轴，`setVariations` 失败就退回默认实例——不报错，
  因为同一个 `FontSpec` 常被用在"有的字体有轴、有的没有"的场合（中文回退字体基本都没轴）。

### 注意

- `bold` 和 `wght` 是两条路：`bold` 走"选粗体字面 + 没有真粗体就外扩轮廓"，`wght` 走 gvar 插值。
  可变字体上**别同时开这两个**，否则笔画会叠两层加粗；
- MVAR 的字体级度量变化（`hasc`/`hdsc`/`undo`…）暂未参与行高与 ascent 计算，
  行高仍按静态 `hhea/OS/2` 取——只有极端 `opsz` 下才有可见差异；
- 回退字体（缺字时的替补）不套轴值，仍按各自默认实例取字形。

### 验收

- `variable_axis_test`（16 条断言）：SitkaVF 的 `wght 400–700`、`opsz 6–27.5` 两个轴识别；
  `wght 700` 的 `H` 轮廓右边界 23.05px → 24.59px、32px 渲染墨量 2704 → 3874 像素；
  **默认实例的 H 宽度仍是 400 的 23.05px（没被轴实例串味）**；轴换序 / 同 tag 覆盖共用一个实例；
  非可变字体（msyh）与不存在的轴（`ZZZZ`）都退回默认实例且结果逐项相等；
  `Canvas::font()` 能把轴配置带回来。
- 出图 `docs/images/text_variable.png`（760×620）：默认 / wght 300 / 400 / 550 / 700、
  opsz 8 与 opsz 27 七行对照。
- 主项目 26 个单测全绿，零 error、零 warning。

---

## v1.7 可变轴与粗体分工、MVAR 度量、竖排光标/装饰线（#38–#40、#46）

### bold × wght：轴优先

可变字体同时开 `bold` 和 `wght` 会叠两层加粗（字面粗体 + 轮廓外扩），这是上一版的已知问题。
现在的口径是 **轴优先**：

- `FontSpec::axes` 里有 `wght` 且该字体真的接受这组坐标（`faceWithAxes` 成功）时，
  `bold` 只参与"挑字面"（`resolve()` 的打分），**不再触发 `emboldenOutline`**；
- 非可变字体写 `wght` 是无效轴（`faceWithAxes` 返回空），`bold` 照旧合成——不会因为多写了一个轴就丢掉加粗；
- GDI 后端没有可变字体，`wght` 退化成 `lfWeight`（就近取 100 的整数倍并夹在 100–900），
  别的轴直接忽略；缓存键里带上实际 weight，400/700 不会共用同一个 `HFONT`。

### MVAR：度量跟着轴走

`nfont::Face::layoutMetrics(bool vertical = false)` 返回 `LayoutMetrics`：
`ascender / descender / lineGap / xHeight / capHeight / underlinePosition / underlineThickness /
strikeoutPosition / strikeoutSize`，全部是 float（字体单位），并且已经叠上 MVAR 增量
（`hasc/hdsc/hlgp`、`vasc/vdsc/vlgp`、`xhgt`、`cpht`、`undo/unds`、`stro/strs`）。
没有 MVAR、或坐标还在默认实例时，逐项等于 `metrics()` 的静态值——不会改变现有字体的行为。

主项目两处切过去：

- `createFont()`：字体有 MVAR 时，ascent / lineHeight 走 `hhea + MVAR`，不再用 `usWinAscent`；
  没 MVAR 的字体仍按原公式（与 GDI 对齐）；
- `decoration()`：改成读 `layoutMetrics()`，所以 `wght 700` 的下划线是"更细、更靠上"
  （Sitka `-154/102` 单位 → `-75/50`），而不是永远取默认实例那套。

### 竖排：光标、选区、装饰线

- `TextCaret` 增加 `y`：横排恒为 0，竖排是列内纵向位置；`layoutTextVertical` 每个字压两个插入点；
- `hitTestText(layout, x, y)` 竖排时按 `x` 选列（列宽 = `lineHeight`）、按 `y` 在列内取最近边界；
- `caretRect` 竖排返回**横杠**（宽 = 列宽、高 2px），`caretX` 返回列左，新增 `caretY` 返回列内 y；
- `selectionRects` 竖排按列给竖条（宽 = 列宽），整列选中时铺满该列实际高度；
- 装饰线：竖排的下划线贴在列右侧、删除线在列中部，沿整列铺开（以前是直接跳过不画）。

### 量高预留装饰线

`measureTextStandalone` 带 `TextUnderline` 时：横排高度取 `max(原高, ascent + 下划线底边)`，
竖排宽度加一个线宽。这样布局按量高给矩形时，下划线不会被裁掉。

### 验收

- `nfont_mvar`（NakedFont，29 条）：SitkaVF MVAR 记录 `cpht/undo/unds/xhgt`；
  默认实例逐项等于静态值；`opsz 6` → xHeight 1133 / capHeight 1484 / 下划线 -158、104；
  `opsz 27.5` → xHeight 969 / capHeight 1378；`wght 700` → 下划线 -75、50；
  `clearVariations()` 后全部复位；msyh 无 MVAR，`layoutMetrics` 等于 `metrics()`。
- `variable_axis_test`（25 条）：新增"wght400+bold 与 wght400 墨量相同（2704）"、
  "仍比 wght700 细（2704 < 3874）"、"非可变字体 + 无效 wght 仍走合成粗体（1485 → 2151）"、
  "opsz 不改变 ascent/行高"、"96pt 下 wght700 下划线 6px → 3px、位置 9 → 4"。
- `vertical_text_test`（28 条）：4 字 8 个插入点、列内命中（下标 2 / 4）、
  光标横杠 27×2、`caretY(3)=63`、选区 27×42、第二列命中与光标 x=27。
- `text_decoration_test`（37 条）：竖排下划线/删除线不再是空操作，下划线落在列右边缘、
  删除线在列中部；量高 = `max(原高, 下划线底边)`；竖排量宽 +3。
## v1.8 LineEdit 接入排版内核（#41）

### 问题

`LineEdit` 原来自己维护一张度量表：`byteOf / x / line / lineStart / lineWidth`，用
`engine->advance()` 逐字累加算宽度、自己判 CJK 断行、自己找鼠标落点。
两个后果：

1. **光标和字对不上**：宽度用未整形的推进量，渲染走 `drawText`（整形后含 kern/连字），
   于是 `AV`、`fi`、阿拉伯文这类文本上，光标会偏离真实字形边界；
2. **口径分裂**：`measure()` 用 `theme().fontNormal`，`paint()` 用 `style().fontPt`，
   字号不一致时"量的位置"和"画的位置"根本不是同一套坐标系。

### 做法

把排版内核当唯一权威，编辑框只保留"字节 ↔ 排版下标"的换算：

- `Metrics` 改成 `{ mutable TextLayout layout; std::vector<size_t> cpByte; bool valid; }`，
  `cpByte[i]` = 第 i 个码点在显示串里的字节偏移（`utf8Len` 扫一遍边界）；
- `measure()` 只做三件事：建 `cpByte`、`layoutText(displayText(), font, layoutMaxWidth(), wrap_)`、
  置 `valid`。换行、整形、插入点表全部由内核给；
- `editFontSpec()` 统一字号口径：`fontSize_ > 0 ? fontSize_ : style().fontPt`，
  度量与 `paint()` 的 `setFont` 用同一个函数（顺手修掉上面的口径分裂）；
- `layoutMaxWidth()`：换行模式 `max(1, textArea().w)`，单行 `-1`（不折行）；
- 字节 API（`caret()` / `setCaret()` / 选区 / 鼠标）保持不变，内部一律
  `cpOfByte()` → 走 `caretX/caretY/caretRect/selectionRects/hitTestText` → `byteOfCp()` 换回来；
- `paint()` 归一成一条路径：整串 `drawText`（换行时带 `TextWordWrap`）+ `selectionRects` 画选区
  + `caretRect` 画光标 + IME 组合串单独画下划线。`paintWrapped()` 删除
  （它原本是"再算一遍断行"的第二套实现，正是要被消灭的分裂源）。

### 顺带修掉的两个真 bug

- **鼠标 y 没换算**：`byteAtPoint()` 收到的是控件坐标 y，却直接当排版坐标喂给 `hitTestText`。
  内容比框矮（竖直居中）或换行后向下滚动时，点到的行会偏。新增
  `contentY(widgetY, area) = widgetY - textTop(area) + (wrap_ ? scrollY_ : 0)`，
  三处鼠标事件统一走它。
- **`setText` 不改光标**：保持原语义（程序化赋值不抢光标），但测试里要显式 `setCaret()`。

### 验收（`lineedit_test`，12 条）

用真实 TTF 引擎 + `Microsoft YaHei UI 16pt`，与 `layoutText` 同参数对比：

- 单行 `Hello 世界 AV`：**逐个插入点**按内核算出的 x 点一下，光标全部回到同一字节偏移；
- `中文abd`：在每个字形宽度的 34% 处点，只可能落在该字的前后两个边界之一（不会停在半个汉字里）；
- 换行 `工厂管道设计软件 PipeDraw 的单据编号 DN150×100 要能换行`（框宽 120）：
  `lineCount() == layoutText(...).lines.size()`（7 == 7），点末行行首 → `caret=67` = 该行起点；
- 上键从串尾（caret=67）上移一行 → caret=59，落点仍是码点边界；
- `selectAll` 有选区、内容正确，点击后清选区。

主项目 27 个单测全绿，零 error 零 warning。


## v1.9 复杂脚本收口：bidi 全量、断行补强、阿拉伯连写（#42–#45）

这一版不再动"取字形/画像素"，只补**文本序列规则**：双向算法、断行规则、阿拉伯连接形式。
四处改动都在 `nfont`，NakedUI 侧只负责"把结论用上"。

### 1) bidi 重写（#42 / #43，`bidi.cpp` 235 → 约 700 行）

原实现只覆盖"强字符 + 数字"，遇到嵌入/隔离就整段跑偏。现在按 UAX#9 完整实现：

- **X1–X8**：显式方向压栈（RLE/LRE/RLO/LRO/PDF），深度上限 125，溢出计数后忽略新嵌入；
- **X9/X10**：隔离发起符（LRI/RLI/FSI/PDI）单独成"隔离运行序列"，PDI 只弹到配对的发起符，
  PDF 不越过隔离边界；
- **W1–W7**（按运行序列做）：NSM 跟随前一个强类型（前面是隔离符/PDI 则按 ON）、
  EN 在 AL 后变 AN、AL/EN 相邻互换；
- **N0**：括号对按 BD16 栈配对，方向取"嵌入方向 + 括号内首个强类型 + 括号前强类型"三者规则；
- **N1/N2、I1/I2、L1**：中性符按序列级别收敛，L1 复位段尾空白与隔离符；
- **L4**：新增 `bidiMirror()`（约 65 对符号：`()[]{}`、`〈〉`、`《》`、`≤≥`、`∈∉`、箭头等）
  与 `bidiBracketType()`（open/close/none）。

踩到的一个顺序坑：**BD9 配对必须先于 P2/P3**。FSI 要"跳过隔离内容"才能判段方向，
如果把配对放在后面，`FSI + 希伯来` 会被内容带成 RTL 段，内容级别多算一级。

### 2) 断行补强（#44，`linebreak.cpp`）

- 新增 `LineBreakClass::HL`（希伯来字母），除 LB21a 外一律按 AL 处理，LB23/LB28/LB30 自动复用；
- **LB21a**：`HL (HY|BA) ×` —— 希伯来字母后的连字符不许断，避免 `-` 落到下一行行首；
- **LB30a**：区域指示符（U+1F1E6–1F1FF，国旗 emoji）按"连续个数奇偶"决定能否断，
  只在偶数个之后断，每面国旗内部不断；
- **SA（泰/老/高棉）从 `→ AL` 改成 `→ ID`**：原来整段不可断，长句只能溢出；现在按字断，
  再用两条"粘连规则"近似音节：前置元音（`เ แ โ ใ ไ`、老挝 `ເ` 等）不许与后一个辅音分开，
  高棉 COENG（U+17D2）不许与后一个辅音分开；
- 泰文后续元音/声调（`ะ ่ ้ ๊ ๋ ็ ์`、老挝同类）并入组合标记集，按 LB9 粘住前一个辅音，
  不会出现在行首。

### 3) 阿拉伯连写（#45，`shape.cpp`）

字体里 `isol / init / medi / fina` 四个 feature 给的是"同一个字母的四种写法"，
引擎负责按连接上下文选一个——等价于 HarfBuzz 的 per-glyph mask：

- `joiningTypeOf()`：U（不参与）/ R（只连前一个，如 `ا د ذ ر ز و`）/ D（双连接）/ C（ZWJ、tatweel）/
  T（透明附标，不占位）；
- `arabicForms()`：对每个字母向前/向后找最近的非透明字符，算出 joinPrev / joinNext，
  再落到 Isol / Init / Medi / Fina；呈现形式区（FB50–FDFF、FE70–FEFF）不重复成形；
- 应用位置在 **ccmp 之前**：这四个 feature 实践上都是 1:1 单字形替换，位置不移位，
  按"逐位置掩码"套用是安全的，之后的 `rlig` 负责 lam-alef 合成。

**Arial 是个坑**：它的 U+0628 基础字形本身画成词尾形，`fina` 是恒等映射、`medi` 也回落到
`U+FE91`，拿它做回归会误判成"没生效"。测试改用 Tahoma/Times，并用
`cmap(FE90/FE91/FE92)` 作为真值——`بب` 必须正好得到 `[cmap(FE91), cmap(FE90)]`。

### 4) NakedUI 接线（`src/text/font.cpp`）

- **L4 镜像**：奇数级别的字符先过 `nfont::bidiMirror()` 再取字形，`(` 在 RTL 语境里画成 `)`；
- **跳过不可见控制符**：`202A–202E`、`2066–2069`、`200E/200F/061C`、`200B`、`00AD`、
  `2060–2064`、`FEFF` 没有字形，原来会画成一排 `.notdef` 方块，现在排版阶段直接剔除；
- 实现方式：段内先建 `keep`（可渲染下标）与 `run`（镜像后的码位），整形用 `run`，
  字形回填逻辑下标时用 `keep[best]`，插入点/光标仍按原串码位计，不受剔除影响。

竖排路径暂不接 bidi/镜像：竖排的 `shapeRunVertical` 要求"字形数 == 码位数"，
剔除控制符会打破这个等式，先保持逐字映射（竖排混排 RTL 仍是已知边界）。

### 验收

- `nfont_bidi` 33 → **73 条**（新增显式嵌入/隔离 5 组、括号+镜像 2 组、断行补强 6 组）；
- `nfont_arabic` **22 条**（新建，真值对齐 U+FE8F–FE92）；
- NakedFont 八个测试程序全绿（246 + 16 + 11 + 73 + 13 + 29 + 10 + 22 = 420 条断言）；
- NakedUI 27 个单测全绿，零 error 零 warning；
- 出图 `docs/images/text_script.png`（`text_render_demo script`）：
  阿拉伯整句连写、同字母词首/词中/词尾对照、RTL 括号镜像、希伯来连字符、
  泰文窄框换行（`ประ` / `เทศไทย` 断在音节边界）、彩色 emoji。

### 仍然不做的（明确边界）

- 不做泰文/老挝文/高棉文的**词典断词**：只按"元音粘连 + 逐字断"近似，专有名词可能断在音节中间；
- 不做 lam-alef 的专门规则：交给字体的 `rlig`，字体没有就保持两个字形；
- 不做逐行 L1（每行行尾空白单独复位）：目前按整段处理；
- 不认 `B`/`S` 分段：CR/LF 只当强制断点，不切 bidi 段。

---

## v2.0 族名匹配 / 缓存键 / UTF-16 下标（#47–#49）

### #47 族名评分与 family fallback

原来族名是逐字节比较：请求 `Microsoft YaHei` 却装着 `Microsoft YaHei UI` 就永远命不中，
`微软雅黑` 这种 name 表里的本地化写法更是完全查不到。现在分三层解决。

**第一层：nfont 侧评分（`nfont::familyMatchScore`）**

| 分 | 命中情形 |
| --- | --- |
| 100 | 完全一致（忽略大小写） |
| 90 | 归一化一致（去掉空格 / 连字符 / 下划线 / 全角空格） |
| 80 | UI 变体（`X` ↔ `X UI`） |
| 75 | 同族不同字重/斜体（`Arial` ↔ `Arial Bold`，样式分交给字重打分） |
| 60 | 前缀族（`Microsoft YaHei` ↔ `Microsoft YaHei Light` 之类） |
| 45 | 宽窄变体（`Narrow` / `Condensed` / `Extended` / `Wide`，字形宽度明显不同） |
| 40 | 子串包含 |

`Face::familyAliases()` 返回 name 表里 nameID 1/16 的**全部**记录（各语言去重），
所以 `msyh.ttc` 的第 0 个 face 同时认 `Microsoft YaHei` 与 `微软雅黑`。

**第二层：引擎按分选 face**

`Impl::resolve()` 不再要求族名相等：`familyMatchScore × 10 + 字重分`，族名分低于 40 直接跳过。
应用自带字体也走同一套评分（不再是精确键查找）。同分时先到先得，
所以 `Arial bold` 不会掉进 `Arial Narrow`（45 分压不过 100 分）。

**第三层：按码位挑回退族**

回退链从 3 个族扩到 6 个：

`Microsoft YaHei UI` → `Segoe UI` → `Arial` → `Segoe UI Symbol` → `Segoe UI Emoji` → `Tahoma`

主字体缺字时先按码位找"最该画它的族"再扫其余：
emoji（`1F000–1FAFF`、`2600–27BF`、变体选择符、区域旗帜、ZWJ）→ Emoji 族；
箭头/几何/制表符（`2190–21FF`、`25A0–25FF`、`2500–257F`、`2B00–2BFF`）→ Symbol 族；
CJK（含扩展 B）→ 中文族。字形槽位编号仍与 `extraFaces` 位置绑定，只改搜索顺序。

**注册表只有英文名的问题**：Windows 的 Fonts 键里 `msyh` 登记为
`Microsoft YaHei & Microsoft YaHei UI`，没有中文名，请求 `微软雅黑` 会拿到空候选。
现在 `resolveFontFiles()` 在注册表完全没命中时退回目录扫描 + name 表索引
（`DirectoryFontCatalog` 现在也收 `familyAliases`），一次性代价，常见路径不受影响。

**递归保护**：回退族之间会互相回退，`resolve()` 里用 `thread_local` 标记只允许退一层。

验收：`nfont_family` **25 条**、NakedUI `font_match_test` **19 条**
（中文名命中同一 face、大小写/空格不敏感、`Arial Bold` 不被 Narrow 抢走、
拼错族名退到真实字体、Arial 下汉字/emoji/箭头都取到字形、显式 Emoji 族不被正文族抢）。

### #48 布局缓存键瘦身

键原来是 `"引擎代号|字体|宽度|wrap|0|亚像素|" + 整段 UTF-8`：一篇 10KB 正文做一次
排版就往缓存里塞一份 10KB 的键，256 条上限下光键就 2.5MB，而且每次查找都要比一遍长串。

现在键是定长结构体：

```
hi, lo（两组不同种子的 FNV-1a 64 位哈希，合起来 128 位）
gen（引擎代号）、fontId、textLen、measure（宽/高）、flags（wrap|subpixel|vertical）
```

- 键体积与文本长度无关，10KB 正文和 10 字节文本占同样多的内存；
- 碰撞概率按生日界算要到 2^64 条量级才有意义，实际用量下不可能撞；
- 横排与竖排共用同一个 `LayoutKey`，靠 `flags` 的 bit2 区分（原来是拼不同的 head 字符串）。

验收：`text_cache_test` 36 条（新增 4 条：11KB 长文本命中、结果一致、末尾改一字符必 miss、
长文本只占两条）。命中路径 0.40 µs/次，比无缓存快 **22.8×**。

### #49 caret 下标 UTF-16

内核全链路用码点下标，Win32 的插入符、IME 组合串、编辑控件消息全按 UTF-16 码元计：
一个 emoji 在内核是 1 个下标，到 Win32 是 2 个，混排时插入符会整体偏位。

`nakedui/font.h` 新增 5 个换算函数，越界夹紧、落在代理对中间时统一归到码点起点：

```
utf16Length(utf8)                      UTF-16 码元数
utf8ByteToUtf16(utf8, byte)            字节 ↔ 码元
utf16ToUtf8Byte(utf8, unit)
utf16ToCodepoint(utf8, unit)           码元 ↔ 码点
codepointToUtf16(utf8, cpIndex)
```

`LineEdit` 增加平台层视图：`caretUtf16()` / `setCaretUtf16()`。
取得的都是**显示位置**——组合期间插入符在 preedit 之后，所以要加上 preedit 占的码元；
写回时先减掉这段。这样 IMM32 摆候选窗（`COMPOSITIONFORM` / `CANDIDATEFORM`）时
拿到的就是 Win32 口径的位置。

验收：`text_caret_test` 44 → **67 条**（`a😀中Ж`：1/2/1/1 码元、代理对中间回落、
码点↔UTF-16 往返一致、换算后 `caretX`/`caretRect` 与码点口径一致）。

### 这一版的边界

- 族名评分的"前缀/子串"两档是启发式，极少数把族名写进样式位（如 `X Text`）的字体可能误判；
- 回退链是 Windows 视角的六个族名，换平台要换表（macOS/Linux 走目录 resolver，逻辑同构）；
- 布局缓存不存原文，所以命中后无法反查"这条缓存属于哪段文字"（诊断不复原文本，属有意取舍）；
- UTF-16 换算不做 BOM/非法字节修复：非法 UTF-8 按 1 字节吞，仍保证不卡死。

## v2.1 输入法光标 / 回退基线 / 特性开关（#50–#52）

这一版补的是"引擎层已经能做、但上层没接上"的三处断点：IME 组合串里插入符不知道自己在
preedit 的第几位、回退字形按主字体基线摆、字体里的语言变体与可选特性没入口。三项都不改
解析内核，改的是接口、键和一层转发。

### #50 IME 组合串插入符闭环

IMM32 的 `WM_IME_COMPOSITION` 带 `GCS_CURSORPOS`，给的是**组合串内部的 UTF-16 偏移**：
用户在一串拼音中间插字时，候选窗与会话插入符要落在组合串中间，而不是串尾。之前平台层
只拿 preedit 文本、顺手把组合框摆在串尾，光标读不回来。

现在链路是：

```
WM_IME_COMPOSITION
  └─ GCS_CURSORPOS（DWORD 低 16 位）→ frameComposition(preedit, false, cursorUtf16)
       ├─ Widget::compositionEvent(preedit)
       └─ Widget::compositionCursorEvent(cursorUtf16)      ← 新增虚函数，默认空实现
            └─ LineEdit::setCompositionCursor(size_t)
```

`LineEdit` 里 `compositionCursor_` 是"preedit 内的 UTF-16 偏移"，显示用的插入符位置是
`caret_ + utf16ToUtf8Byte(composition_, compositionCursor_)`；反过来
`caretUtf16()` 返回 `utf8ByteToUtf16(text_, caret_) + compositionCursor_`。
`setCaretUtf16()` 的语义升级成"显示位置"：落在正文范围内动正文插入符，越过正文基点的
部分只动组合内光标。组合期间插入符照画（`blink_ || composing`），不闪也可见。

平台层的顺序也正过来了：原来先摆 `COMPOSITIONFORM` / `CANDIDATEFORM` 再更新内核，
组合框永远慢一眼；现在先更新内核，再按 `imeCaretRect()` 摆窗。

验收：`lineedit_test` 27 条（正文 "ab" + preedit "nihao"：默认串尾=5、`GCS_CURSORPOS=2`
生效、正文插入符不动、emoji preedit 的代理对中间偏移不崩、上屏后 `caretUtf16()==3`）。

### #51 回退字形基线补偿

主字体缺字时字形来自回退族，而两族的 ascent 差得很远：Arial 32px 的 ascent 是 28.97px，
微软雅黑是 33.86px。按主字体基线摆，混排里汉字就比英文高出一截，读起来"一跳一跳"。

`FontEngine` 加了一个默认实现为空、只在需要时覆盖的量：

```cpp
virtual int baselineShift(FontId id, GlyphId glyph) { return 0; }
```

`TtfFontEngine` 的实现是"回退族 ascent − 主族 ascent"，两者都按 `createFont` 的同一把尺子
折算（`usWinAscent / upem * px`，可变字体且有 MVAR 时改用 `layoutMetrics().ascender`），
四舍五入到整像素。补偿的落点是排版层的 `PlacedGlyph::y`——灰度、位图、彩色三条绘制路径
本来都用同一个 `penY = baseline + g.y`，所以一处加法三处受益，不必进字形缓存键。

竖排故意不接：竖排的 `y` 是沿列方向的推进，不是相对基线的高度。

验收：`font_engine_test` 1019 条断言，其中新增用 nfont 直接读 `arial.ttf` 与 `msyh.ttc`
的真值，断言 Arial 32px 下"中"的补偿为 +5px，并断言排版层把 5 加到了该字形的 `y` 上。

### #52 script / language / features 上抛

字体里的 GSUB 不是只有"连字 + calt"：语言系统（langsys）决定 `locl` 选哪套字形，
可选特性（`smcp` 小型大写、`pnum` 比例数字、`ss01` 风格集…）默认是关的。这些入口原来
只到 `nfont::ShapeOptions` 就断了。

`FontSpec` 新增四个字段，`operator==` 同步：

```cpp
std::string script;                   // 空 = 自动判断（先 latn，再 DFLT）
std::string language;                 // "ZHS" / "ZHT" / "JAN" / "TRK"…（不足 4 字符自动补空格）
std::vector<std::string> features;         // 额外点开："smcp" "pnum" "ss01"
std::vector<std::string> disabledFeatures; // 明确关掉："liga" "calt"
```

整形侧对应 `ShapeOptions::extraFeatures / disabledFeatures`；特征链的改动是：

- `locl` 排到链首——语言相关的字形变体必须在连字/calt 之前定下来，否则后续替换是在
  "错的基础字形"上做的；
- 默认链仍是 `ccmp → liga/clig/rlig → calt → vert/vrt2`，`locl` 之后接 `ccmp`；
- `extraFeatures` 按给定顺序追加、重复的不加；`disabledFeatures` 从链里剔除；
- `ccmp` 与 `locl` 不允许关（它们是整形前置）；
- `tagFromString` 现在把不足 4 字符的 tag 补空格，所以语言系统可以直接写 `"TRK"`，
  不必写成 `"TRK "`。

另外两处必要配套：

- **实例去重键**（`keyOf` + 新增 `shapeStyleKeyOf`）纳入 script/language/features，
  否则只有特性不同的两个 `FontSpec` 会共用同一个 `FontId`，排版缓存也跟着串味；
  键仍以 `族名|` 开头，`addFontFile` 的"按族前缀清缓存"约定不受影响。
- **单字也过 GSUB**：`shapeRun` 原来遇到 `count == 1` 直接返回 false 走逐字路径。
  但只要指定了 script/language/features，单字也要整形——`locl` 与 `smcp` 就是 1:1 替换。
  单字整形后若既没替换也没连字，仍然退回逐字路径，不额外收费。

验收：新增 `tests/font_feature_test.cpp`（23 条），跑的是本机真字体：

| 断言 | 真值 |
| --- | --- |
| Arial + `language=TRK` 的 locl | `i` → gid 3464（无点 i），不带 language 时是常规 76 |
| Calibri + `features={"smcp"}` | `hello` 的字形换成小型大写，步进 42.19 → 47.88 |
| Calibri + `disabledFeatures={"liga"}` | `fi` 从 1 个连字字形退回 2 个字形 |
| `layoutText` 吃不吃得到 | `hello world` 行宽 197 → 226 |
| 缓存不串 | 同一字符串在两份 Font 下交替排版，宽度各自稳定 |
| 实例去重 | 只有 features/language 不同 → 不同 `FontId`；同配置 → 同 `FontId` |

### 这一版新增的边界

- `locl` 只在字体真的把 `locl` 挂在该 langsys 下才生效：微软雅黑有 `hani` 的 `ZHS/ZHP`
  与 `kana` 的 `JAN` 语言系统，但**没有 `locl` 特性**，所以对它指定 language 只会影响
  `ccmp`/`vert` 的可用性，字形不变（这不是 bug，是字体没提供变体）；
- `features` 的顺序参与实例去重键：`{"smcp","pnum"}` 与 `{"pnum","smcp"}` 会各建一个实例
  （OpenType 的 feature 应用顺序本就有语义，不做归一化）；
- 小型大写通常比小写更宽，开启后行宽会变大，不能拿它当"压缩排版"用；
- `alt`/`aalt` 这类"需要用户选择第几个替代字形"的特性不接：`ShapeOptions` 没有字形序号入口；
- 竖排路径的脚本默认仍是 `hani`，只有调用方显式指定 `script` 时才覆盖。

---

## 53. 小字 hinting（v2.3）：nfont 轻量 auto-hint

### 为什么之前"不发虚但偏灰糊"

字形边缘落在像素中间时，一列边缘被拆成两列半覆盖像素：结构没错，但每个像素只有 40–60%
的墨量，整行看上去就是"灰、糊、不精神"。gamma 只能把灰调深，不能把一条边变成两条整数边。

这一版在 `nfont` 里加了一个轻量 auto-hinter（`nfont/hint.h`、`nfont/src/hint.cpp`），
思路是 FreeType light auto-hinter 的极小版，**不执行 TrueType 字节码、不引第三方库**：

1. 只认「相邻两个 on-curve 顶点组成的直线段」为候选边，曲线段一个顶点都不碰；
2. 每个轴上把同位置的边聚成一条**侧线**（一根笔被横梁切成两段时，两段一起动）；
3. 从低到高**单调整像素归整**：每条侧线取最近整数，并保证与上一条至少差 1px；
4. 相邻侧线原本会粘连（间距 < 0.8px）时，把上面那条往外推，保证笔画之间留出空隙；
5. 位移一律夹在 ±0.5px（稠密汉字横排放宽到 ±0.8px），推不动就不推，宁可欠 hint。

坐标改动发生在**字体单位**里（px 位移 ÷ scale 回写），所以下游的 `Transform`、倾斜、
合成粗体、缓存都不受影响；`advance` 与顶点数完全不变。

### 接入方式

```cpp
// 主库侧：TtfFontEngine
engine.setHintingEnabled(true);   // 默认开
engine.setHintingMaxPx(16.f);     // 超过这个字号不 hint（默认 16，约 12pt）
engine.hintsPixels();             // 排版端据此把 1/4px 相位清零
```

关键设计：**hinting 与 1/4px 亚像素相位互斥**。`font.cpp` 里
`subpixel = textTuning().subpixel && !engine->hintsPixels()`：
既然轮廓已经落在整像素上，再叠 1/4px 相位等于把边重新推回半像素，白忙。
布局缓存键也带了这一位（`flags` 的 bit3），开关切换不会命中旧布局。

### 验收数据（`ut/font_hint_test`，15 条全绿）

| 用例 | 结果 |
| --- | --- |
| 12px `H` 竖边对齐率 | 100%（6/6 条落整像素） |
| 12px `H` 相邻竖边间距 | 全为整像素（1.00 / 2.00 / 6.00…） |
| 圆角字形 `o@12px` | 顶点零位移，轮廓与关闭时逐点相同 |
| 11px `田` 横边最小间距 | 1.00px（原 0.43px，会粘连） |
| 11px `田` 对齐整像素 | 12/12 |
| 20px `H` | 超出 hint 区间，轮廓与关闭时完全一致 |
| 关掉开关 | 轮廓与"从未 hint"逐点一致（幂等） |
| `layoutText` 相位 | hint 开启时全部为 `sp = 0` |

整页对比图（同一段文字，上=关、下=开）：`docs/images/text_hint.png`，
3 倍最近邻放大：`docs/images/text_hint_zoom.png`。
灰边占比（softRatio，越低越锐）：

| 字号 | 关 | 开 |
| --- | --- | --- |
| 11px | 85.3% | 72.0% |
| 12px | 81.8% | 69.5% |
| 14px（18.7 设备像素） | 75.5% | 75.5%（超出 16px 区间，未 hint） |

nfont 侧单测 `nfont_hint`（24 条）另外覆盖：位移上限、重复调用一致性、
`advance`/点数不变、CJK 压缩触发条件。

### 这一版新增的边界

- **不做** TrueType 指令（fpgm/prep/cvt）解释，因此没有字体自带的 hinting 质量；
  这是"零依赖自研"换来的代价；
- **不做** LCD 子像素（RGB 三通道抗锯齿），灰度抗锯齿下锐度上限就在这里；
- 只处理横/竖直线笔画：斜线（`V`、`W`、`7`）与曲线（`o`、`e`、`S`）完全不动，
  宁可欠 hint 也不把字形改坏；
- CFF（OTTO）轮廓走 `segments` 三次曲线路径，本模块直接返回 false 不做处理；
- 汉字在小字号上会被推高/加宽最多 1px（笔画补到至少 1px 的必然结果），
  密集字（如"矗"）可能出现轻微笔画错位，属于已知取舍；
- `minPpem = 8`：更小的字号不 hint，交由渲染端与 gamma 兜底；
- 与 GDI 逐字形对比（`font_engine_test`）仍然通过：hint 后的包围盒反而更接近 GDI。

## 54. 字重补偿（weightCompensation = 0.6）

### 为什么需要

上一版把所有细笔一律撑到满 1px：0.7px 的笔在归整后覆盖率 100%，
笔画确实是"一根整像素的实笔"，但整体比 GDI 灰度重 30%–44%，
11–12px 的汉字看起来偏黑。

补偿只做一件事：把"被撑粗的那部分"按比例退回去。

```
g = 1 - c * (1 - before)      // before = 归整前的自然笔宽（px）
g = clamp(g, 0.80, before)    // 不低于 0.8px（再低就糊成灰边），不细于原始宽度
```

只平移笔画的**上（右）侧线**，外侧线仍落在整像素上，
所以退回来的是「同一列像素的深浅」，不会多出第二列灰边——
观感是变淡，不是变虚。这是关键：靠"分开两条边"做的补偿一定会发虚。

`c = 0.6` 是实测折中：0 等于旧行为（最锐、偏黑），1 等于完全还原（等于不 hint）。

### 实测数据（同一段文本，600px 宽，雅黑 + Arial 混排）

墨量（覆盖率加权，越低越淡）：

| 字号 | GDI ClearType | GDI 灰度 | nfont（c=0） | nfont（c=0.6） |
|---|---|---|---|---|
| 9px | 395 | 308 | 326 | 316 |
| 10px | 455 | 349 | 387 | 368 |
| 11px | 522 | 404 | 562 | 547 |
| 12px | 602 | 466 | 665 | 652 |
| 14px | 803 | 603 | 770 | 762 |
| 16px | 1017 | 1053 | 1154 | 1162 |
| 平均 | 632 | 531 | 644 | 635 |

边缘中间调占比（20%–80% 过渡像素占墨量的比例，越低边缘越硬）平均：
ClearType 50.3% / GDI 灰度 41.8% / nfont 43.4%——补偿几乎没有削弱边缘硬度。

### 这条改动的两面

- 收益：整体字重与 ClearType 齐平（635 vs 632），11–12px 不再偏黑；
- 代价：9–10px 的笔画从"满格实笔"变成"0.8 的实笔"，
  实心芯像素占比从 16.8% 掉到 4.7%（覆盖率 90% 以上的像素几乎没有了）。
  总墨量只掉 3%，因为笔画仍在同一列上，只是变浅；
- 因此这是纯偏好项：小字优先可读就调回 0，优先字重均匀就用 0.6。
  主库通过 `HintOptions::weightCompensation` 控制，默认为 0.6。

### 顺带修掉的测试误差

`font_hint_test` 的 `makeFont(..., px)` 原来把 px 当磅传
（`pointSize = px`，实际渲染是 px × 1.333），所以"12px H"其实测的是 16px。
现在改成 `pointSize = px * 72 / 96`，断言才真正落在 11/12px 上：
12px H 竖边 `1.00 2.00 2.00 7.00 7.00 8.00` 全部整像素，
11px 田横边最小间距 0.86px、外缘落整像素内缘回退 0.06–0.14px，与设计一致。

### 54.1 补偿强度按字号渐进（最终版）

固定 0.6 解决了 11–12px 偏黑，却把 9–10px 的"满格笔芯"一起削掉了——小字最需要那点墨。
所以补偿强度改成随 ppem 线性过渡：

```
scale(ppem) = 0.15                                   ppem <= 9
            = 0.15 + 0.85 * (ppem - 9) / 3           9 < ppem < 12
            = 1.0                                    ppem >= 12
c(ppem) = weightCompensation * scale(ppem)
```

9px 只还 9%（0.6×0.15），10px 26%，11px 43%，12px 起满额 60%。
`HintStats::weightComp` 会回传本字号实际生效的强度，测试据此断言。

三档实测（同一段文本，覆盖率加权墨量；实心芯 = 覆盖率 >90% 的像素占比）：

| 字号 | ClearType 墨量 | nfont c=0 | nfont 固定 0.6 | nfont 渐进 |
|---|---|---|---|---|
| 9px | 395 | 326（芯 16.8%） | 316（芯 4.7%） | **324（芯 16.6%）** |
| 10px | 455 | 387（芯 23.8%） | 368（芯 14.6%） | **383（芯 23.3%）** |
| 11px | 522 | 562（芯 33.7%） | 547（芯 27.4%） | **551（芯 30.8%）** |
| 12px | 602 | 665（芯 38.8%） | 652（芯 35.8%） | **652（芯 35.8%）** |
| 14px | 803 | 770 | 762 | **762** |
| 16px | 1017 | 1154 | 1162 | **1162** |
| 平均 | 632 | 644（芯 34.4%） | 635（芯 28.5%） | **639（芯 32.5%）** |

结论：渐进版把 9–10px 的实心笔芯拿回来了（4.7%→16.6%、14.6%→23.3%，
几乎等于不做补偿），同时 11–12px 仍保持在收过的字重上。
平均墨量 639 比 ClearType 的 632 只高 1%，中间调占比 42.9%（ClearType 50.3%），
也就是"字重和 ClearType 一样、边缘比它更硬"。

约束：斜坡只改强度，不改算法；`weightCompensation = 0` 仍是完全关闭，
这两个参数是正交的。

## 55. 任意角度文本绘制（斜排）

### 55.1 能力与 API

`Canvas` 新增一个非纯虚入口，默认实现退回 `drawText`（不支持旋转的画布不会画错，只是不转）：

```cpp
virtual void drawTextRotated(const Rect& r, const std::string& utf8, float degrees,
                             const Color& c, int flags = 0);
```

`DisplayListCanvas` 复写它：先按普通文本录一条 `Text` 指令，再回填 `DrawCmd::angle`。
回填用"调用前后的指令条数差"判断（`before = cur_->cmds.size()`，只有新增了恰好一条才标），
这样"不可见直接返回"的路径不会把角度错标到上一条指令上。
`DrawCmd` 因此只多了一个 `float angle = 0`，没有新增 `CmdType`——老的 `TextRotate90`
标志继续走图集转置快路径，两者并存。

### 55.2 为什么按轮廓重光栅化，而不是转位图

图集里存的是"整像素覆盖图"。旋转位图必然重采样：非 90° 的角度会立刻出现锯齿加半透明过渡，
小字尤其明显。所以任意角度一律走 `FontEngine::outline()` → 旋转 → `Rasterizer::fill`，
精度与正常文本一致，代价是不吃图集缓存、斜排文字逐帧重算（已在代码里标注这个取舍）。

### 55.3 旋转轴：文本基线左端，不是矩形中心

第一版绕**矩形中心**转，测试直接暴露出问题：30°/45°/90° 墨量全为 0。
原因是文字往往只占矩形左侧一小段（左对齐 + 宽容器），绕矩形中心转等于把整行甩到矩形外面，
加上包围盒仍按 `cmd.rect` 裁剪，整条指令被当成"不在可视区"跳过。

现在轴点取**对齐之后首行的起点 + 首行基线**，等价于 `painter.translate(原点) + rotate(deg)`：
文字在自己位置上原地转，不会因为容器比文字宽就被甩走。居中/右对齐/RTL/分散对齐都参与轴点计算。

另外必须把 `p.bounds` 扩到旋转后的包围盒（`p.bounds.united(rotatedBbox)`），
否则 tile 级裁剪会按原矩形把斜排文字切掉。这两件事是同一个坑的两面。

### 55.4 hinting 在斜排下的定位（结论，不是缺陷）

字一旦斜排，笔画必然斜跨像素网格，不存在让笔画与像素网格同时轴对齐的坐标系，
所以"任意角度的整像素对齐"物理上不存在——这点此前已用 `movedPoints = 0` 的实验证伪过。

但现有 hinting 本来就是**旋转协变**的：它在字形坐标系里把笔宽归一到整像素，旋转保持长度，
所以斜过去的笔宽仍是 1.00px。斜排下它的价值是"笔宽恒定"，不是"更黑"。
实测 30° 下 hint on/off 墨量总量 576 vs 572（差 0.8%），实心芯 11.5% vs 11.8%——
差在噪声量级，这正是期望结果。想在小字斜排上更黑只能靠 gamma 与字重补偿，不能靠对齐。

### 55.5 验收

`tests/text_rotate_test.cpp`（`text_rotate_test` 目标）：

| 用例 | 结果 |
|---|---|
| 0° 与 `drawText` 逐字节一致 | 通过（墨量 908，`memcmp` 全等） |
| 90° 轮廓路径 vs 图集转置 | 908 / 908，比值 1.00 |
| 15° / 30° / 45° 出字 | 1101 / 1107 / 1086（平缓，无整块丢失） |
| 斜排 hint on/off 墨量差 | 0.8%（< 5% 阈值） |

11 条断言全绿。对照图 `docs/images/text_rotate.png`（0/15/30/45/90 五档，14px 微软雅黑）。

### 55.6 已知边界

- 斜排不画下划线/删除线：跟着转的装饰线要单独算角度与端点，收益不值这个复杂度。
- 斜排不走彩色位图字形（COLR/CBDT）：位图旋转同样要重采样，灰阶轮廓是当前唯一全精度路径。
- 竖排 + 任意角度暂不支持（竖排有独立的原点语义，混进来会让基线计算两头不讨好）。
- 每帧逐字形重新光栅化，没有按 (font, glyph, px, 量化角度) 做轮廓缓存；字多时这是主要开销点，
  需要时再加缓存，接口不用动。
