# NakedUI

**零第三方依赖的 C++20 桌面 UI 库。** 自带软件光栅化内核、TTF 字体引擎、SVG 图标、Ribbon 功能区与 Dock 停靠系统；Windows 下只用系统 API 做两件事——拿字形轮廓、把像素贴到屏幕上，其余像素全部由内核自己算。

设计参照 Qt 的骨架（保留模式控件树、盒式布局、信号槽、浮层链），但去掉了 moc、元对象系统、QML 和样式表。

![NakedUI 控件画廊](docs/images/readme-gallery.png)

`gallery.exe`：无边框自绘窗口、标签页、虚拟列表、进度条与开关、矢量图标与位图共用同一个 Canvas。

## 特性

### 渲染内核

- 扫描线光栅化：4× 垂直超采样 + 解析式水平覆盖率，圆角、椭圆、斜线、矢量图标全部抗锯齿
- 内部预乘 alpha，绘制指令存直通色，光栅化时一次换算
- 脏区按 256×256 tile 合并后 `BitBlt`；帧切片交给线程池 fork-join 并行
- 图层缓存（`setLayered(true)` 的控件渲成离屏图层整块 blit），帧内绘制指令做内容哈希复用
- 组透明 `beginOpacity/endOpacity` 走 tile 级离屏合成，内部重叠不互相透出
- 线性 / 径向渐变画刷（最多 4 个色标）、圆角裁剪遮罩（按尺寸缓存，与位置无关）

### 字体与文本（`nkfont`，自研）

- SFNT 解析：`glyf` / `CFF` / `CFF2` / `COLR v0–v1` / `sbix` / `CBDT` / `GSUB` / `GPOS` / `GDEF` / `fvar` / 子集化
- 排版：script / language / feature 上抛、双向文本（bidi）、断行、竖排、任意角度斜排（`drawTextRotated`，按轮廓重光栅化）、变体轴实例
- 小字 hinting、合成加粗、字形图集缓存；位图字形交给内核的 PNG 解码器
- 只依赖标准库，不含任何 UI 或平台代码，可以单独编译和测试

### 控件与布局

- 43 个控件（44 个公共头，`docktypes.h` 只放类型）：`Label` `Button` `CheckBox` `ComboBox`
  `ColorPicker` `LineEdit` `PlainTextEdit` `Slider` `SpinBox` `Switch` `ProgressBar` `Segmented`
  `Breadcrumb` `GroupBox` `Expander` `Panel` `ContentPanel` `Sidebar` `Splitter` `TabWidget`
  `StatusBar` `Toolbar` `CommandGroup` `RibbonBar` `RibbonForm` `ScrollView` `ScrollArea`
  `ScrollBar` `VirtualList` `Image` `Menu` `Popover` `TitleBar` `Dialog` `Toast` `TableView`
  `TreeView` `FilterPanel` 与 Dock 六件（`DockManager`/`DockContainer`/`DockArea`/
  `DockWidget`/`DockAutoHideBar`/`DockFlyout`）
- 盒式布局（伸缩因子 / 最小尺寸回退 / 外边距 / 间距）与 `GridLayout`（跨行跨列、弹性轨道）
- 信号槽 `Signal<Args...>` 基于 `std::function`，连接返回 ID 可断开，槽内可安全断开自身
- 样式与控件解耦：`paintButtonVisual` 这类自由函数只认"矩形 + token + 状态"，同一套外观能在表格单元格、自绘容器里复用，零控件对象
- 事件沿父链冒泡，按下建立隐式鼠标捕获；浮层链（菜单 / Tooltip / 下拉框）绘制在主树之上、命中优先

### 复杂控件

- **`RibbonBar`**：页签条 + 分组 + 大/小项 + 密度三档 + 两种溢出策略（整组折叠 / 滚动档）+ 组折叠弹层 + Quick Access + 画廊 + 双击折叠；SplitButton 的"主体"与"箭头"各自独立按下态，箭头松手才弹菜单
- **`Dock`**：四边停靠、并页签、十字切分、浮出成独立窗口、自动隐藏侧条、布局快照（JSON）与恢复、跨 HWND 拖拽、`Ctrl+Tab` 切换区域
- **`TableView`**：104 万行虚拟化、三态排序、值集合筛选与级联、列宽语义对齐 `QHeaderView`、自动行高、列级对齐、格内部件（`CellLayout`）、横/纵网格线独立开关
- **`Toolbar`**：自绘条目 + `»` 溢出收纳 + 自动换行 + 真控件槽位；DropDown 主体点击只发 `clicked`、箭头弹菜单，两块按下态互不干扰
- **`LineEdit`**：回显模式 `Normal / NoEcho / Password`（掩码按原码点字节数替换，正文、选区、剪贴板、输入法全按原文）
- 模态 `Dialog`（焦点锁定 + Tab 循环）与不挡鼠标的 `Toast`
- `Dialog::open(DialogPresentation::NativeWindow)` 可在独立的系统窗口中使用同一套正文、按钮与结果回调。窗口关闭后恢复宿主窗体输入。消息框、确认框和文件浏览器也可指定该模式。
- **`showFileDialog`**：窗口内自绘文件浏览器，支持打开、保存、选目录、异步搜索、详情和图标视图，以及新建目录、改名与回收站操作。需要跨进程记忆目录时，由宿主加载并保存 `Settings`。
- **`FontComboBox`**：系统字体枚举、搜索、最近使用和虚拟化预览。手风琴支持可收起标题、命令按钮和键盘窄轨导航。

![Ribbon 功能区](docs/images/readme-ribbon.png)

Ribbon 的密度三档、组折叠与「»」溢出；图标几何来自作者另一个项目 PipeDraw 的 `ToolIcons`，按 24×24 描边路径重绘。

![Dock 停靠系统](docs/images/readme-dock.png)

`treeview_demo` 的工作台提供图层、浏览器、工作区、属性和输出面板。可拖页签或整组浮动、停回，也可将组收进四边窄条。工具栏右侧的 `»` 展开自动隐藏设置和命名透视。布局保存在 `%LOCALAPPDATA%\NakedUI\DockDemo`，支持读取旧版 v2 布局，新保存使用 v3。

### 主题与动效

- `Theme` 是唯一颜色 / 尺寸 / 时长来源，控件只持有解析出的 Style 结构体，换主题整批失效重算
- 两套官方主题：`darkModern()`（圆角、蓝主色）与 `darkIndustrial()`（方角、青绿、等宽）
- `setAccent()` / `setDensity()` / `checkContrast()` 用于品牌化与可读性自检；`setThemeOverride()` 可让某棵子树挂另一套 token
- 14 条内置缓动（含 `cubicBezier`），`tween(&f, a, b, ms, ease)->attach(w)->start()`
- 帧时钟由平台按 `DwmFlush` 对齐显示器刷新率；没有动画时线程睡在消息队列上
- `anim::transition` 从当前值替换同一属性的旧动画。`Application::setReducedMotion` 与 `Widget::setMotionEnabled` 提供减少动效及子树开关。

### 窗口

- 无边框窗口：`WS_OVERLAPPEDWINDOW` + `WM_NCCALCSIZE` 削掉标题栏，DWM 的圆角、投影、贴边吸附、双击最大化、Snap Layouts 全部原生可用
- 自绘标题栏 34dp，可放 leading / trailing 插槽控件；三键位置上交平台层，Win11 的 Snap Layouts 悬停浮窗才会弹出
- Per-Monitor V2 高 DPI，`Canvas::dp()` 做逻辑像素换算，字体按 DPI 生成并缓存

## 文件对话框

在 UI 线程中传入窗口或已挂到窗口的控件。静态方法同步返回 UTF-8 路径，取消时返回空字符串或空列表。默认使用 NakedUI 自绘独立窗口。

```cpp
using nui::FileDialog;
auto file = FileDialog::getOpenFileName(this);
auto files = FileDialog::getOpenFileNames(this, "打开图片", "D:/Images",
    "图片 (*.png *.jpg *.bmp);;所有文件 (*.*)", FileDialog::SystemNative);
auto save = FileDialog::getSaveFileName(this, "另存为", "报告.txt", "文本 (*.txt)");
auto dir = FileDialog::getExistingDirectory(this, FileDialog::Overlay);
```

四个方法都可省略显示方式，或直接传 `FileDialog::CustomWindow`、`FileDialog::Overlay`、`FileDialog::SystemNative` 作为第二个参数。选择目录只返回实际路径。另存为仅确认目标路径，写入由调用方负责。

两种自绘界面跟随应用主题。按 `Ctrl+L` 编辑地址，按 `Ctrl+F` 输入关键词后回车搜索。用 `Alt+左/右` 后退或前进，`Alt+上` 返回上一级，`Alt+P` 切换预览。窗口变窄时先收起预览，再将导航树替换为“位置”按钮。系统原生方式由 Windows 管理。

需要异步回调或记住位置、视图和筛选条件时，使用 `nui::showFileDialog` 与 `FileDialogOptions`，默认仍为浮层。跨进程记忆需由宿主同步 `Settings`。

在 Gallery 的“对话框与文件”中可以切换显示方式并试用四个入口。集成测试在自己的临时目录里创建、复制、移动和改名文件。下面的命令从构建目录执行。

```powershell
.\ut\file_dialog_test.exe
.\ut\file_picker_test.exe --snapshots --system
```

`--snapshots` 将两个主题和两种自绘窗口的截图写入当前目录。`--system` 会打开 Windows 原生对话框并自动确认或取消。系统剪贴板非空或已有所有者时跳过实际写入，内存中的 Unicode 文件列表转换始终会测试。

## 构建

需要 CMake ≥ 3.20、支持 C++20 的编译器（MinGW-w64 与 MSVC 均可），Ninja 可选。

```powershell
cmake -S . -B build -G Ninja -DCMAKE_BUILD_TYPE=Release
cmake --build build

.\build\gallery.exe        # 控件画廊
.\build\treeview_demo.exe  # 统一工作台（标题栏 + 功能区 + 侧栏 + 停靠区 + 状态条）
.\build\nakedui_bench.exe  # 内核基准（--verify 跑像素基线）
```

单测产物在 `build\ut\`，例如 `layout_test.exe`、`table_view_test.exe`、`dock_test.exe`，全部打印 `fails=`。

打开 `gallery` 后可通过「示例索引」直达对话框与文件、动画与材质、Ribbon 与停靠、表单与字体、数据视图、取色与绘制、手风琴与导航。对话框示例可对比窗口内表单和独立模态表单，文件浏览器可切换显示形式，Ribbon 工作台可拖出面板并恢复初始布局。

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

链接时只需要 `nakedui` 加上 `nkfont`，系统库是 `user32 gdi32 dwmapi imm32`。

## 目录结构

公共头按层分组，与 `src/` 同构：`include/nakedui/<group>/xxx.h`。根下只有聚合头 `nakedui.h`。

```
include/nakedui/
  nakedui.h           聚合头：一键全引
  core/               应用与窗口、控件树、事件与过滤器、信号、布局、脏区、计时、绘制指令、颜色
  anim/               时间曲线与补间
  theme/              Theme token 与样式解析
  data/               JSON / 设置 / 文件 / 字符串 / 排序 / 文件监视
  model/              表格与树模型
  concurrency/        任务队列
  graphics/           几何、变换、路径、描边、画布、位图、字体、字形、图标、SVG
  widgets/            全部控件（单层，44 个头）
src/
  core/               控件树 / 窗口 / 应用 / 事件 / 布局 / 浮层 / 引擎 / 脏区
  anim/ theme/ data/ model/ concurrency/     从 core 里拆出来的独立关注点
  graphics/           路径、形状、描边（纯几何，不碰像素）
  raster/             光栅化、裁剪、图层、字形图集、显示列表录制
  text/               字体引擎适配、排版、字体目录扫描
  image/              PNG / BMP 解码、缩放、九宫格、SVG 路径解析
  platform/win32/     Win32 平台层：窗口、上屏、字体轮廓、UIA、输入法
  widgets/            控件；成组的进子目录（docking / ribbon / tree / table / scroll / text / color）
nkfont/   自研 TTF 字体子模块（只依赖标准库）
examples/  gallery（控件画廊）、treeview_demo（统一工作台）
tests/     54 个单测，按 core / raster / text / widgets 分目录
bench/     内核基准（`nakedui_bench --verify` 比对渲染基线）
docs/      OVERVIEW / HANDOFF / CANVAS-GAP / DIRECTORY-PLAN 等
```

## 文档

- [`docs/OVERVIEW.md`](docs/OVERVIEW.md) —— 能力总览、尾项清单、已完成部件的已知缺陷
- [`docs/HANDOFF.md`](docs/HANDOFF.md) —— 下一步做什么、即将实现的部件功能需求（第一次接触先看这个）

## 状态与路线

内核、控件树、样式体系、无边框窗口、Ribbon、Dock、TreeView 和字体引擎均可用。`TreeView` 支持惰性加载、排序与过滤代理、行内编辑和虚拟化。Windows UIA 已接入 Ribbon、TreeView、对话框、按钮、单行输入、折叠段、下拉框及提供行名称的虚拟列表。对应自动化入口为 `treeview_uia_test.exe`。

## 平台

目前只有 Windows 10/11 的平台层实现（Win32 + DWM）。内核、光栅器、字体引擎、控件全部与平台无关，移植只需要按 `include/nakedui/core/window.h` 的帧协议补一份平台层。

## 许可证

[Apache License 2.0](LICENSE)。

Ribbon 与 Dock 的交互语义参照作者自己的另一个 Qt 项目 PipeUI，绘制、布局与命中测试全部重写，未包含其代码。`tests/data/sbix.ttf` 仅作为字形解码测试样本。
