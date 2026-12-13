# NakedUI

**零第三方依赖的 C++20 桌面 UI 库。** 自带软件光栅化内核、TTF 字体引擎、SVG 图标、Ribbon 功能区与 Dock 停靠系统；Windows 下只用系统 API 做两件事——拿字形轮廓、把像素贴到屏幕上，其余像素全部由内核自己算。

设计参照 Qt 的骨架（保留模式控件树、盒式布局、信号槽、浮层链），但去掉了 moc、元对象系统、QML 和样式表。

![NakedUI 控件画廊](docs/images/readme-gallery.png)

`gallery.exe`：无边框自绘窗口、标签页、虚拟列表、进度条与开关、矢量图标与位图共用同一个 Canvas。

## 为什么写它

工业软件里用 Qt 常被安装体积、部署依赖和商业授权卡住，MFC 的观感又停在二十年前。NakedUI 想把"现代观感 + 静态链接 + 零依赖"同时拿到：MinGW 全静态链接后 `exe + assets\` 拷到别的机器就能跑，`gallery.exe` 的导入表只有 `KERNEL32 / USER32 / GDI32 / IMM32 / ADVAPI32 / msvcrt`。

## 三条硬约束

1. **内核不碰平台头。** `src/core`、`src/raster`、`src/text`、`include/nakedui` 里不出现 `windows.h`，平台相关只能进 `src/platform/win32/`。这是将来移植的唯一依据，破一次就回不去了。
2. **没有第三方库。** PNG 解码器（自写 `inflate`）、TTF 解析与轮廓展开、JSON、SVG 路径解析、线程池，全部自己实现。
3. **控件不建子控件。** 按钮、页签、表格单元格、工具条条目都是"一次绘制 + 一个矩形命中"；只有真正要吃输入和焦点的东西（`LineEdit`、`ComboBox`、工具条槽位里的真控件）才是独立控件。50 个按钮是 50 个矩形，不是 50 个对象。

## 特性

### 渲染内核

- 扫描线光栅化：4× 垂直超采样 + 解析式水平覆盖率，圆角、椭圆、斜线、矢量图标全部抗锯齿
- 内部预乘 alpha，绘制指令存直通色，光栅化时一次换算
- 脏区按 256×256 tile 合并后 `BitBlt`；帧切片交给线程池 fork-join 并行
- 图层缓存（`setLayered(true)` 的控件渲成离屏图层整块 blit），帧内绘制指令做内容哈希复用
- 组透明 `beginOpacity/endOpacity` 走 tile 级离屏合成，内部重叠不互相透出
- 线性 / 径向渐变画刷（最多 4 个色标）、圆角裁剪遮罩（按尺寸缓存，与位置无关）

### 字体与文本（`third_party/nfont`，自研）

- SFNT 解析：`glyf` / `CFF` / `CFF2` / `COLR v0–v1` / `sbix` / `CBDT` / `GSUB` / `GPOS` / `GDEF` / `fvar` / 子集化
- 排版：script / language / feature 上抛、双向文本（bidi）、断行、竖排、任意角度斜排（`drawTextRotated`，按轮廓重光栅化）、变体轴实例
- 小字 hinting、合成加粗、字形图集缓存；位图字形交给内核的 PNG 解码器
- 只依赖标准库，不含任何 UI 或平台代码，可以单独编译和测试

### 控件与布局

- 30 个控件：`Label` `Button` `CheckBox` `RadioButton` `ComboBox` `LineEdit` `Slider` `SpinBox` `Switch` `ProgressBar` `TabWidget` `Splitter` `Toolbar` `ScrollView` `ScrollArea` `VirtualList` `Image` `Icon` `Menu` `TitleBar` `Dialog` `Toast` `TableView` `RibbonBar` `Dock` …
- 盒式布局（伸缩因子 / 最小尺寸回退 / 外边距 / 间距）与 `GridLayout`（跨行跨列、弹性轨道）
- 信号槽 `Signal<Args...>` 基于 `std::function`，连接返回 ID 可断开，槽内可安全断开自身
- 样式与控件解耦：`paintButtonVisual` 这类自由函数只认"矩形 + token + 状态"，同一套外观能在表格单元格、自绘容器里复用，零控件对象
- 事件沿父链冒泡，按下建立隐式鼠标捕获；浮层链（菜单 / Tooltip / 下拉框）绘制在主树之上、命中优先

### 复杂控件

- **`RibbonBar`**：页签条 + 分组 + 大/小项 + 密度三档 + 两种溢出策略（整组折叠 / 滚动档）+ 组折叠弹层 + Quick Access + 画廊 + 双击折叠
- **`Dock`**：四边停靠、并页签、十字切分、浮出成独立窗口、自动隐藏侧条、布局快照（JSON）与恢复、跨 HWND 拖拽、`Ctrl+Tab` 切换区域
- **`TableView`**：104 万行虚拟化、三态排序、值集合筛选与级联、列宽语义对齐 `QHeaderView`、自动行高、列级对齐、格内部件（`CellLayout`）
- **`Toolbar`**：自绘条目 + `»` 溢出收纳 + 自动换行 + 真控件槽位
- 模态 `Dialog`（焦点锁定 + Tab 循环）与不挡鼠标的 `Toast`

![Ribbon 功能区](docs/images/readme-ribbon.png)

Ribbon 的密度三档、组折叠与「»」溢出；图标几何来自作者另一个项目 PipeDraw 的 `ToolIcons`，按 24×24 描边路径重绘。

![Dock 停靠系统](docs/images/readme-dock.png)

`dock_demo`：项目 / 工作区 / 属性 / 历史 / 输出五个面板，拖页签换位置、拖出窗口浮出、标题带自动隐藏。

### 主题与动效

- `Theme` 是唯一颜色 / 尺寸 / 时长来源，控件只持有解析出的 Style 结构体，换主题整批失效重算
- 两套官方主题：`darkModern()`（圆角、蓝主色）与 `darkIndustrial()`（方角、青绿、等宽）
- `setAccent()` / `setDensity()` / `checkContrast()` 用于品牌化与可读性自检；`setThemeOverride()` 可让某棵子树挂另一套 token
- 14 条内置缓动（含 `cubicBezier`），`tween(&f, a, b, ms, ease)->attach(w)->start()`
- 帧时钟由平台按 `DwmFlush` 对齐显示器刷新率；没有动画时线程睡在消息队列上

### 窗口

- 无边框窗口：`WS_OVERLAPPEDWINDOW` + `WM_NCCALCSIZE` 削掉标题栏，DWM 的圆角、投影、贴边吸附、双击最大化、Snap Layouts 全部原生可用
- 自绘标题栏 34dp，可放 leading / trailing 插槽控件；三键位置上交平台层，Win11 的 Snap Layouts 悬停浮窗才会弹出
- Per-Monitor V2 高 DPI，`Canvas::dp()` 做逻辑像素换算，字体按 DPI 生成并缓存

## 构建

需要 CMake ≥ 3.20、支持 C++20 的编译器（MinGW-w64 与 MSVC 均可），Ninja 可选。

```powershell
cmake -S . -B build -G Ninja -DCMAKE_BUILD_TYPE=Release
cmake --build build

.\build\gallery.exe        # 控件画廊
.\build\dock_demo.exe      # Dock 停靠系统演示
.\build\nakedui_bench.exe  # 内核基准（--verify 跑像素基线）
```

单测产物在 `build\ut\`，例如 `layout_test.exe`、`table_view_test.exe`、`dock_test.exe`，全部打印 `fails=`。

`build.ps1` 是作者机器上的一键脚本，里面写死了工具链路径，按自己的环境改。

## 最小示例

```cpp
#include "nakedui/nakedui.h"

#include <windows.h>

using namespace nui;

int WINAPI WinMain(HINSTANCE, HINSTANCE, LPSTR, int) {
    Application& app = Application::instance();
    if (!app.init()) return 1;

    Window win("Hello NakedUI");
    win.setFrameless(true);                 // 默认自绘标题栏；false 用系统标题栏

    auto* lay = new Layout(Layout::Vertical, Margins(24), 12);
    win.setLayout(std::unique_ptr<Layout>(lay));

    auto* title = new Label("NakedUI", &win);
    title->setBold(true);
    title->setFontSize(24);
    lay->addWidget(title);

    auto* hint = new Label("内核自己光栅化，Win32 只负责上屏。", &win);
    hint->setMuted(true);
    lay->addWidget(hint);

    auto* status = new Label("还没点过", &win);
    auto* button = new Button("点我一下", &win);
    button->setVariant(ButtonVariant::Primary);
    button->clicked.connect([status] { status->setText("点了"); });

    lay->addWidget(button);
    lay->addWidget(status);
    lay->addStretch(1);

    win.resize(720, 480);
    win.centerOnScreen();
    win.show();
    return app.exec();
}
```

链接时只需要 `nakedui` 加上 `nakedfont`，系统库是 `user32 gdi32 dwmapi imm32`。

## 目录结构

```
include/nakedui/     公共头文件（不含 windows.h）
  widget.h           控件基类、事件、焦点、浮层策略
  window.h           窗口、浮层链、帧协议
  style.h            控件样式结构体与可视化状态
  theme.h            主题 token
  canvas.h           绘制接口（坐标即设备像素）
  surface.h          像素表面
  table_model.h      表格数据接口与视图模型
  ...
src/core/            控件树 / 布局 / 窗口 / 应用 / 线程池 / 脏区 / 浮层 / JSON / 排序
src/raster/          光栅化、裁剪、图层、字形图集
src/text/            文本引擎适配、排版、竖排、行宽缓存
src/image/           PNG 解码、缩放、九宫格
src/svg/             path 解析、扁平化、描边转填充
src/widgets/         全部控件（ribbon / dock / tableview / toolbar ...）
src/platform/win32/  Win32 平台层：窗口、上屏、字体轮廓、输入法
src/backend/         字体目录扫描等后端
third_party/nfont/   自研 TTF 字体子模块（只依赖标准库）
examples/            gallery（控件画廊）、dock_demo（停靠系统）
tests/               29 套单测
bench/               内核基准
docs/                交接、架构、字体引擎、Dock 与 Ribbon 记录
```

## 文档

- [`docs/HANDOFF.md`](docs/HANDOFF.md) —— 下一步做什么、什么不能碰（第一次接触先看这个）
- [`docs/DEVELOPMENT.md`](docs/DEVELOPMENT.md) —— 架构、已完成项、实测数据、完整坑表
- [`docs/FONT_ENGINE.md`](docs/FONT_ENGINE.md) —— 自研字体引擎的设计与验收
- [`docs/DOCK_REVIEW.md`](docs/DOCK_REVIEW.md) —— Dock 停靠系统的实现与回归
- [`docs/RIBBON_GAP.md`](docs/RIBBON_GAP.md) —— 功能区与参照实现的差集

## 状态与路线

内核、控件树、样式体系、无边框窗口、Dock、字体引擎都已打通，30 个控件可用。还在补的是基础部件（`StatusBar` / `Breadcrumb` / `GroupBox` / `DateEdit`）、树表与日期选择器、Ribbon 的折叠动画与 KeyTip、以及表格的低基数列位图索引。细节和优先级见 `docs/HANDOFF.md` 第十节。

## 平台

目前只有 Windows 10/11 的平台层实现（Win32 + DWM）。内核、光栅器、字体引擎、控件全部与平台无关，移植只需要按 `include/nakedui/window.h` 的帧协议补一份平台层。

## 许可证

[Apache License 2.0](LICENSE)。

Ribbon 与 Dock 的交互语义参照作者自己的另一个 Qt 项目 PipeUI，绘制、布局与命中测试全部重写，未包含其代码。`tests/data/sbix.ttf` 仅作为字形解码测试样本。