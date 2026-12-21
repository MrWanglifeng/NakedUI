# 视觉回归基线（golden image）

`nakedui_bench --verify` 比的是**同进程单线程 vs 多线程**，只能证明线程确定性。
任何一次光栅改动只要单线程也一起变，`--verify` 照样全绿 —— 仓库一直没有参考图，
挡不住视觉回归。这里补上。

## 用法

```powershell
# 生成/更新基线（本地）
build\nakedui_golden.exe --store bench\golden\scene.bin

# 比对（退出码 0 = 完全一致）
build\nakedui_golden.exe --check bench\golden\scene.bin

# 只跑场景自检：确认"每一块真的画出来了"（防基变成空图）
build\nakedui_golden.exe --selfcheck

# 场景渲染耗时（只看这个固定场景，不掺别的基准）
build\nakedui_golden.exe --bench
```

可选参数：`--mt 0|1`（默认 1）、`--gamma 0|1`（默认 0）、`--tile N`（默认 256）、
`--dpi 1..4`（默认 1，设备倍率）、`--diff <file>`（不一致时把差异掩码写出来）。

`--gamma 1` 走的是另一套混合数学，必须用**单独的基线**：
`--store bench\golden\scene-gamma.bin --gamma 1`。

## 三份基线

| 文件 | 倍率 | 用途 |
| --- | --- | --- |
| `scene.hash` | 1× | 日常门禁 |
| `scene-gamma.hash` | 1×，gamma 开 | gamma 混合路径 |
| `scene@2x.hash` | 2×（2560×1440） | HiDPI：`dp()` 取整、缩放插值、九宫格 insets 只在倍率 != 1 时暴露 |

## 两份资产

| 文件 | 进 git | 作用 |
| --- | --- | --- |
| `scene.hash` / `scene-gamma.hash` | 是（几百字节） | 每个 256×256 tile 一个 FNV-1a64。能指出"哪几个 tile 变了"，够做 CI 门禁 |
| `scene.bin` / `scene-gamma.bin` | 否（3.6 MB/张，`.gitignore` 掉） | 原始 BGRA。本地生成时才有，用来看最大差值、包围盒、写 diff 图 |

`--check` 优先读 `.bin`；没有 `.bin` 就退化成纯指纹比对，仍然可用。

## 场景覆盖

固定 1280×720、固定内容、无随机、无时间依赖，每块对应一个"出过问题或容易出问题"的特性：

纯色/线性渐变/径向渐变/带 alpha 渐变、圆角（3/10/24）、椭圆填充与描边、
细/粗/虚线/圆角矩形描边、直线、折线、星形（自交、非零环绕）、圆环（双子轮廓）、
路径描边、外阴影（软/硬）、内阴影、图像放大 Nearest/Bilinear、九宫格、
组透明（嵌套 0.6×0.5）、圆角裁剪 + 渐变、路径裁剪、文本（常规/粗体/多行/下划线/旋转 17°）。

`--selfcheck` 对每块给一个保守下限，只会抓到"整块没画"，不会因为抗锯齿微调误报。

## 已知的确定性边界

已验证：

* 跨进程逐字节一致（两次 `--store` 的 SHA-256 相同）
* `--mt 0` 与 `--mt 1` 逐字节一致（整场景，不只是简单图元）
* `--tile 64/128/256` 逐字节一致（tile 尺寸不影响输出）

**含文本的基线是"同机同字体"的**：换机器或系统字体升级后，文本块会整块变灰，
那不是回归。跨机器比对前先确认两边字体一致，或者先在本地重跑一次 `--store`。
字体引擎与 `Application::init` 同一条路（默认自研 TTF，`NAKEDUI_FONT_ENGINE=gdi` 才回退 GDI）。

抗锯齿档位变化（`kSubSamples` 4 → 16 之类）会大面积改像素，属于"按预期更新基线"：
确认差异方向对之后重跑 `--store`，并把新旧两张 `.bin` 都留一份用于对比。

**2× 基线曾经与 tile 尺寸有关，已修（docs/CANVAS-GAP.md §10.20/§10.21）**：根因是文本图元的裁剪包围盒
取的是文本框而不是上墨范围，字形下伸部/下划线伸出 rect 后，在不含 rect 的 tile 里整条指令被跳过。
修完 `--dpi 2` 下 `--tile 64/128/256/512`、`--mt 0/1` 全部逐字节一致：

```
--dpi 2                  -> 0 px differ
--dpi 2 --tile 128/64/512 -> 0 px differ（修前 9864 / 30136 / 1544 px）
```

回归锁在 `tests/raster/text_tile_invariance_test.cpp`（1×/2×/3× × 5 种文本形态 × 4 种 tile）。
`scene@2x.hash` 因这次修复重建过一版（旧指纹记的是"丢掉下伸部"的错图）。

## Windows 控件场景

`widget_visual_test` 走真实控件的布局、命中、事件、窗口绘制和光栅入口。固定 Microsoft YaHei UI、关闭动画，分别使用 lightCloud 与 darkModern。在 100%、125%、150%、200% 下各画工作区、筛选面板、查找窗口、数据控件、输入对话框和向导，共 48 张。

- 工作区为 1040 × 680 逻辑像素，包含表格、Ribbon、Dock、LineEdit、CommandGroup 和 Splitter。查找窗口为 496 × 206。
- 数据控件为 1072 × 700，包含小数、日期和日期时间输入，选中闰日的日历、属性表、虚拟图标列表、加载动画首帧、三种图表和图元视图。属性列宽只在布局时换算一次，检查实际列宽和日历、列表边界。
- 输入对话框和向导使用 620 × 400 的宿主，分别固定在校验失败和第二页。检查输入框、页、按钮的范围与间距。

```powershell
$build = 'build/windows-Release'
cmake --build $build --target widget_visual_test
if ($LASTEXITCODE) { throw 'Cannot build widget_visual_test' }
& "$build/ut/widget_visual_test.exe" --check bench/golden/widgets.hash --output "$build/visual" --live-glass
if ($LASTEXITCODE) { throw 'Windows visual regression' }
```

默认 CTest 桌面用例核对每个场景单、多线程逐像素一致，并检查表头与单元格边界、编辑框、弹层锚点、搜索框、图文间距、输入光标、清空通知和分割条命中。指定 `--live-glass` 还会在真实窗体打开和关闭原生 Acrylic，要求系统报告的实际状态与请求一致。原生效果需要合适的 Windows 版本及窗口合成环境。

`--output` 保存 PNG，`--check` 另行比对同机字体指纹。每行包含场景名、像素尺寸以及按行排列的 256 × 256 分块指纹，与基础场景共用 `fingerprint.h`。仅在设计或字体有意变化时，把旧图与新图保存在不同目录，记录差异原因。先用 `--store build/widgets-candidate.hash` 生成候选指纹，经过人工核对后才更新版本库中的基线。此选项不能与 `--check` 同时使用。
