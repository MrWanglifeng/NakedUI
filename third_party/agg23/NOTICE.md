# AGG / PDFium 移植来源说明

## 锁定来源

- PDFium 提交：`38ad6c9096d7f7fca01f446b22a1c60398b28a91`
- 来源目录：PDFium `third_party/agg23`
- 记录日期：2026-12-15
- 原始许可文件：本目录 `copying`
- PDFium 许可文件：本目录 `PDFIUM-LICENSE`

`copying` 是 Anti-Grain Geometry 2.3 的原始许可文本，`PDFIUM-LICENSE` 是锁定 PDFium 提交中的原始许可文本。本项目分发包同时携带这些许可文件和本说明。

## 算法来源与适配边界

下列文件参考了对应的 PDFium/AGG 算法，并按 NakedUI 的数据结构、线程模型、像素格式和异常边界做了适配。

| NakedUI 文件 | 来源与处理方式 |
|---|---|
| agg_basics.h、agg_math.h、agg_math_stroke.h、agg_vertex_sequence.h、agg_curves.h/.cpp、agg_vcgen_stroke.h/.cpp | 从锁定版本直接移植。保留原版权和许可，改用 nui_agg23 私有命名空间及独立宏前缀。替换 fxcrt 数学函数，增加可配置曲线容差和极端圆弧的最小步长。 |
| agg_array.h | 用 std::vector 重写曲线与描边使用的容器子集，不依赖 fxcrt 分配器。 |
| `src/raster/area_coverage.cpp` | 对 `render_line`、`render_hline`、`sweep_scanline` 的有界改写。使用 NakedUI 的覆盖率缓冲、裁剪和 SIMD 合成接口。 |
| `src/graphics/curve_path.cpp` | 曲线细分、描边、端帽、转角和虚线逻辑的适配。保留 PDFium/AGG 的几何意图，使用 NakedUI 的 `CurvePath` 和 `PathData`。 |
| `src/raster/blend_mode.cpp` | 参考 PDFium DIB/AGG 合成公式的独立实现，适配预乘 BGRA 像素和 NakedUI 混合模式接口。 |
| `src/raster/knockout.cpp` | 参考 PDFium 组透明与背景合成语义的独立实现，提供覆盖率和 Knockout 行合成原语。 |
| `src/graphics/mask8.cpp` | 参考 PDFium 灰度遮罩和 Alpha 相乘流程的独立实现，适配 NakedUI 的 Mask8 数据结构。 |

曲线和连续轮廓生成器保留上游源码，其他部分按本库数据结构重写。未经对应测试和代码审查的语义不在本说明中宣称已经等价。PDFium 原始实现仍保留在 PDF-RENDER 的锁定源码中，用于对照和回归验证。

## PDFium 修复点

锁定的 PDFium AGG 目录包含上游维护的安全和兼容修复，包括异常虚线相位、奇数长度虚线数组、扫描线整数溢出、坐标饱和、死循环和 C++20 兼容等。移植代码在适用处保留相同的边界检查意图。具体修复清单以锁定来源目录中的 `README.pdfium` 和补丁记录为准。

## 许可证与分发

Anti-Grain Geometry 的版权和许可要求见 `copying`。PDFium 的版权、许可及第三方条款见 `PDFIUM-LICENSE`。重新分发包含这些移植实现的 NakedUI 构建产物时，应一并提供本目录下的许可文件和本说明，不得删除或替换原始版权声明。
