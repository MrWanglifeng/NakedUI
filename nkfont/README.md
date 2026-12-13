# nkfont（NakedUI 自研字体子模块）

NakedUI 的字体解析模块，以 `nkfont/` 子目录的形式放在主工程里：**独立子模块**，不 include 任何 `nakedui/*` 头、
不链接任何 NakedUI 目标，只依赖 C++17 标准库。主工程 `add_subdirectory(nkfont)` 只编静态库；
要单独编译、单独测试就自己配一份 `build-nfont`，两边共用同一份源码，不存在"同步副本"。

定位很明确：把现在走 GDI 的那一段（`CreateFontIndirectW` → `GetGlyphIndicesW` → `GetGlyphOutlineW`）
换成自己解析 TTF 字节，为跨平台留出唯一入口。**不做**文字排版（shaping），那是上层的事。

```
nkfont/
├── include/nfont/
│   ├── types.h        Point / Vertex / Contour / GlyphOutline / Segment
│   ├── face.h         Face：加载、度量、cmap、advance、轮廓、kern
│   └── outline.h      buildSegments / flatten / Transform / svgPath
├── src/
│   ├── reader.h       带边界检查的字节读取器（字体是不可信输入）
│   ├── face_data.h    表结构与各 parse 函数声明
│   ├── sfnt.cpp       容器 + head/maxp/hhea/loca/hmtx/cmap/name/OS2/post/kern
│   ├── cmap.cpp       format 0/4/6/12/13 + 多子表兜底 + (3,0) 符号兜底
│   ├── glyf.cpp       简单字形 + 复合字形 + 包围盒
│   ├── outline.cpp    隐含点补全、段展开、曲线扁平化、SVG
│   └── face.cpp       对外 API
├── tools/
│   ├── nfont_probe.cpp      单字体体检 + 出 SVG
│   ├── nfont_sweep.cpp      全目录字体扫描（鲁棒性）
│   └── nfont_gdi_compare.cpp 与 GDI 逐字形交叉验证
└── tests/nfont_test.cpp     50 条断言，不依赖测试框架
```

## 怎么编译

```powershell
$env:Path = "D:\CppToolchain\mingw64_V16.1.0\bin;D:\CppToolchain\Ninja_V1.13.2;" + $env:Path
D:\CppToolchain\CMake_V4.3.2\bin\cmake.exe -S D:\QtProject\NakedUI\nkfont -B D:\QtProject\NakedUI\build-nfont -G Ninja `
  -DCMAKE_BUILD_TYPE=Release `
  -DCMAKE_CXX_COMPILER=D:/CppToolchain/mingw64_V16.1.0/bin/g++.exe `
  -DCMAKE_MAKE_PROGRAM=D:/CppToolchain/Ninja_V1.13.2/ninja.exe
D:\CppToolchain\CMake_V4.3.2\bin\cmake.exe --build D:\QtProject\NakedUI\build-nfont
```

产物：静态库 `libnkfont.a` + 自测/工具 exe（`NKFONT_BUILD_TESTS=OFF` 时只出静态库）。MSVC 下同样能编（CMakeLists 里按编译器切 `/W4 /utf-8` 和 `-Wall -Wextra -Wpedantic`）。

## 三个工具

```powershell
# 字体体检：度量、cmap 覆盖、逐码位的 gid/advance/bbox/点数，可导出 SVG 目视
build-nfont\nfont_probe.exe C:\Windows\Fonts\msyh.ttc --face 0 --chars "ABC中文" --svg out.svg

# 鲁棒性回归：扫一整个目录，逐 face 采样展开轮廓，统计失败与最大点数
build-nfont\nfont_sweep.exe C:\Windows\Fonts 200

# 交叉验证：同一字形，GDI 报的 gid / advance / 黑框必须和我们一致
build-nfont\nfont_gdi_compare.exe C:\Windows\Fonts

# 断言测试
build-nfont\nfont_test.exe
```

## 畸形字体与 sanitizer

字体是不可信输入，`tests/nfont_robust.cpp` 专测"坏字节不崩"：

```powershell
build-nfont\nfont_robust.exe          # Release 版，10 组用例
tools\asan_build.bat            # clang-cl + ASAN/UBSAN 重编到 build-asan\
build-asan\nfont_robust.exe
build-asan\nfont_test.exe
```

覆盖：128 档截断、800 次随机字节翻转、表目录 offset/length 破坏、`maxp.numGlyphs=0xFFFF`、
`numTables=0xFFFF`、全部 tag 归零、`loca` 偏移越界、复合字形自引用（`_cycle.ttf`）、
sbix strike 数与偏移越界、COLR v1 记录数写成 1600 万。

MinGW GCC 16.1 不带 `libasan`/`libubsan`，所以 sanitizer 走 clang-cl：脚本用 `vswhere` 那套
`vcvars64.bat` 起环境，并强制 `VCToolsVersion=14.44.35207`（VS 18 自带的 14.52 STL 要求 Clang ≥ 22，
我们只有 Clang 20，会直接 `static_assert` 拦下来）。运行 exe 时要把
`D:\CppToolchain\LLVM_V20.1.0\lib\clang\20\lib\windows` 加进 `PATH`，否则缺
`clang_rt.asan_dynamic-x86_64.dll`。

## 实测数据（本机 Windows 字体全量）

| 项目 | 结果 |
| --- | --- |
| `nfont_sweep` | 549 个文件 / 572 个 face 全部解析成功，0 失败；采样 130,787 个字形全部返回，单点最多 970（Courier New） |
| `nfont_gdi_compare` | 180 个可比 face / 19,260 个码位：**advance 差异 0（最大差 0 单位）**，字形索引差异 21（0.11%），黑框差异集中在 56 个 face |
| `nfont_test` | 50 条断言全通过：截断 64 档、随机字节翻转 300 次均安全返回，垃圾数据/空文件/越界 face 都有明确错误码 |

那 21 处 gid 差异全部来自两类字体的既有毛病，不是解析错：

- `FSGB2312.ttf` / `KTGB2312.ttf`（仿宋_GB2312、楷体_GB2312）：Windows 根本不按文件里的 cmap 取字形，
  而是套固定表（两个不同文件给出一模一样的 gid，且把"文"映射到 26 个轮廓的字形）。
  按 cmap 取才是对的——我们 `中`=4 轮廓、`文`=4 轮廓、`，`=1 轮廓，形态正常。
- 一个符号字体走 `(3,0)` 表，我们把 `0xF000+c` 当兜底，GDI 不这么做。这是 Windows 平台的惯例差异。

## 两个坑，写下来免得再踩

1. **GDI 的 `lfHeight` 对 TrueType 就是 em 高度**，不是"字符格高度"。设成 `-unitsPerEm` 才能让
   1 设备单位 = 1 字体单位。按 `hhea` 的 `asc - desc` 去设会整体放大 1.2 倍，看起来像"步进全错"。
2. **同 family 多字重没法用 GDI 定位**。`Artifakt Element` 有 Thin..Black 七档，GDI 只按 family+weight 挑；
   挑到邻档就是 10% 的步进差。交叉验证里对这类 family 直接跳过（按 family 名计数的第二遍扫描）。

## 能力边界（这一轮有意不做）

- **CFF / OTF 轮廓**：检测出来（`Format::CFF`）并明确报 `UnsupportedContainer`，不静默出错。
- **WOFF / WOFF2**：同样报错，不解压。
- **TrueType hinting**：不实现。NakedUI 现有链路是 16× 垂直超采样 + 图集，视觉上够用；
  真需要再从 `gasp`/`prep` 那套指令解释器做起，那是另一个一万行的活。
- **可变字体实例**：`fvar` 只用来打标志（`isVariable()`），不做轴插值。
- **彩色字形**：`COLR v0/v1`、`CPAL`、`sbix`/`CBDT` 位图都能解析；位图的 PNG 解码不在库内，
  通过 `nfont::setPngDecoder()` 注入（`Face::bitmapImage()` 直接给预乘像素），JPEG/TIFF 位图明确拒绝。
- **shaping**：没有 kerning 之外的排版。连字、复杂文种、双向文本都要接 HarfBuzz + SheenBidi，
  接口上留的是"`kern` 表 + 单码位 → gid"这一层，换实现不影响上层。

## 接到 NakedUI 的映射

上层只要这六个数和一份轮廓：

| NakedUI 现在（GDI） | NakedFont |
| --- | --- |
| `CreateFontIndirectW` + `GetTextMetricsW` | `Face::loadFile` + `Face::metrics()`（`ascender`/`descender`/`lineGap`） |
| px = pointSize × scale × 96/72 | 不变，在 `Renderer::emitText` 里算 |
| `GetGlyphIndicesW` | `Face::glyphIndex(cp)` |
| `GGO_METRICS.gmCellIncX`（整数） | `Face::advanceWidth(gid)`（设计单位，浮点排版时才不丢精度） |
| `GetGlyphOutlineW` + `TTPOLYCURVE` 细分 | `Face::outline(gid)` 直接给二次曲线；`nfont::flatten` 才拍平 |
| `GGO_GRAY8_BITMAP` 回退 | 不需要，`Rasterizer::coverage()` 吃到的是曲线 |

一句话：**曲线不再由后端拍平**。`GlyphOutline` 保留 `onCurve` 顶点，`buildSegments` 出 `Move/Line/Quad/Close`，
要不要拍平、按多少容差拍平，由光栅器决定——这也顺手修掉了现在"细分逻辑沉在后端 `flattenQuad`"的问题。

## 下一步优先级

1. 接进 NakedUI：新的 `TTFontEngine : FontEngine`，`createFont/layoutText` 不动，只换字形来源。
2. CFF（OTTO）：`CFF ` 表的 charstring 解释器，约 2k 行，能覆盖系统里那批 .otf。
3. 字体回退链：`family → 若干 Face`，缺字时按序试，替换现在的 □。
4. 可变字体 + 彩色字形：前者影响 UI 主题（字重轴做动效），后者影响 emoji。