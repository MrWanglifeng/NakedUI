# NakedUI

Android 8.0+ 后端已提供独立应用和原生多视图嵌入示例，支持 `arm64-v8a` 与 `x86_64`。参见 [Android 接入与平台能力](docs/ANDROID.md) 和 [构建与验证记录](docs/ANDROID-VALIDATION.md)。

**零第三方依赖的 C++20 桌面 UI 库。** 自带软件光栅化内核、TTF 字体引擎、SVG 图标、Ribbon 功能区、Dock 停靠系统、手风琴窗体与 Windows 11 原生 Acrylic 半透明窗口；字形轮廓、排版和栅格化全部由内核自己算，像素不经过任何系统绘图 API。Windows 侧的系统调用只出现在平台层——提供原生窗口与材质、把内核算好的像素贴到屏幕上、把字体族名解析成磁盘上的字体文件（另加文件对话框、剪贴板、拖放、Shell 图标、UI Automation 等外围能力）。

设计参照 Qt 的骨架（保留模式控件树、盒式布局、信号槽、浮层链），但去掉了 moc、元对象系统、QML 和样式表。

![NakedUI 组件示例 · 通用组件](docs/images/readme-gallery.png)

`nakedui_demo_common.exe`：无边框自绘窗口、自绘标题栏、标签页总览、按钮/输入/数值/取色/数据视图/浮层与主题切换。

## 界面展示

![通用组件 · 浅色主题](docs/images/readme-light.png)

12 套内置主题可实时切换；同一套控件和绘制内核覆盖深色、浅色与高对比配色。

### 通用组件

![选择与分段](docs/images/readme-selection.png)

![文本输入与下拉](docs/images/readme-inputs.png)

![数值与取色](docs/images/readme-numeric-color.png)

![数据视图：TreeView / TableView / Splitter](docs/images/readme-data.png)

![主题总览](docs/images/readme-themes.png)

选择与分段、文本输入与下拉、数值与取色、树/表数据视图、主题切换均由同一套控件与渲染内核实现。

### Ribbon 与 Dock

![Ribbon 功能区 + Dock 停靠工作区](docs/images/readme-ribbon.png)

![Dock 自动隐藏侧条](docs/images/readme-dock.png)

Ribbon 三档密度、组折叠与溢出收纳；Dock 四边停靠、并页签、浮出、自动隐藏侧条、布局保存与恢复。

### 手风琴窗体

![手风琴窗体 · 原生 Windows 11 Acrylic](docs/images/readme-accordion.png)

`AccordionForm` 手风琴窗体：原生 Acrylic 半透明窗体、可收起窄轨、窄轨点击弹出面板、控件表面按窗口透明度派生，同时保持文字、边框和交互指示器清晰不透明。

## 基于 NakedUI 的应用

![NakedZip · 基于 NakedUI 的解压缩工具](docs/images/readme-nakedzip.png)

**NakedZip**：基于 NakedUI 构建的解压缩工具。界面采用无边框 Acrylic 半透明主窗体、自绘命令工具栏、最近打开列表与快捷操作卡片，是 NakedUI 在完整桌面应用中的实际落地案例。

## 特性

### 渲染内核

- 扫描线光栅化：4× 垂直超采样 + 解析式水平覆盖率，圆角、椭圆、斜线、矢量图标全部抗锯齿
- 内部预乘 alpha，绘制指令存直通色，光栅化时一次换算
- 脏区按 256×256 tile 合并后 `BitBlt`；帧切片交给线程池 fork-join 并行
- 图层缓存（`setLayered(true)` 的控件渲成离屏图层整块 blit），帧内绘制指令做内容哈希复用
- 组透明 `beginOpacity/endOpacity` 走 tile 级离屏合成，内部重叠不互相透出
- 线性 / 径向渐变画刷（最多 4 个色标）、圆角裁剪遮罩（按尺寸缓存，与位置无关）
- 阴影、高斯模糊、背景抓取模糊、混合模式、虚线描边与亚像素几何

### 字体与文本（`nkfont`，自研）

- SFNT 解析：`glyf` / `CFF` / `CFF2` / `COLR v0–v1` / `sbix` / `CBDT` / `GSUB` / `GPOS` / `GDEF` / `fvar` / 子集化
- 排版：script / language / feature 上抛、双向文本（bidi）、断行、竖排、任意角度斜排（`drawTextRotated`，按轮廓重光栅化）、变体轴实例
- 小字 hinting、合成加粗、字形图集缓存；位图字形交给内核的 PNG 解码器
- 只依赖标准库，不含任何 UI 或平台代码，可以单独编译和测试

### 控件与布局

- 66 个控件公共头（含 `docktypes.h` 仅类型定义），覆盖输入、选择、数值、取色、日期时间、容器、导航、命令、数据视图、浮层与窗口外壳：
  `Label` `Button` `CheckBox` `RadioButton` `Switch` `ComboBox` `LineEdit` `PlainTextEdit`
  `SpinBox` `DoubleSpinBox` `Slider` `ProgressBar` `SegmentedControl` `ChipRow`
  `Calendar` `DateEdit` `DateTimeEdit` `TimeField`
  `ColorButton` `ColorPicker` `ColorEditor` `FontComboBox` `Breadcrumb`
  `GroupBox` `Expander` `AccordionMenu` `AccordionWindow` `AccordionForm`
  `Panel` `ContentPanel` `Sidebar` `Splitter` `TabWidget` `StatusBar` `TitleBar` `TitleBarButton` `Toolbar`
  `CommandButton` `CommandGroup` `RibbonBar` `RibbonForm` `ScrollView` `ScrollArea` `ScrollBar`
  `VirtualList` `ListView` `TableView` `TreeView` `PropertyGrid` `Chart` `GraphicsView`
  `Image` `Menu` `Popover` `PopupWindow` `Dialog` `InputDialog` `Wizard` `LoadingSpinner`
  `Toast` `Notification` `FileDialog` `FilterPanel` 与 Dock 六件
- 盒式布局（伸缩因子 / 最小尺寸回退 / 外边距 / 间距）与 `GridLayout`（跨行跨列、弹性轨道）
- 信号槽 `Signal<Args...>` 基于 `std::function`，连接返回 ID 可断开，槽内可安全断开自身
- 样式与控件解耦：`paintButtonVisual` 这类自由函数只认“矩形 + token + 状态”，同一套外观能在表格单元格、自绘容器里复用，零控件对象
- 事件沿父链冒泡，按下建立隐式鼠标捕获；顶层弹出窗口与窗口内浮层链统一处理菜单、Tooltip、下拉框和取色面板

### 复杂控件

- **`RibbonBar`**：页签条 + 分组 + 大/小项 + 密度三档 + 两种溢出策略（整组折叠 / 滚动档）+ 组折叠弹层 + Quick Access + 画廊 + 双击折叠；SplitButton 的“主体”与“箭头”各自独立按下态，箭头松手才弹菜单
- **`Dock`**：四边停靠、并页签、十字切分、浮出成独立窗口、自动隐藏侧条、布局快照（JSON）与恢复、跨 HWND 拖拽、`Ctrl+Tab` 切换区域
- **`AccordionWindow` / `AccordionForm`**：左侧整高 `AccordionMenu` + 右侧内容列；`AccordionForm` 为库内默认窗体，无整宽顶部标题栏，展开时标识标题在手风琴头部、收成窄轨后回到右侧 `TitleBar`；支持圆角窗体外轮廓与手风琴圆角联动、可折叠/展开动画、窄轨点击弹出段内容、段标题加粗与段内正文字号差 2pt 且提供字号设置 API
- **`TableView`**：104 万行虚拟化、三态排序、值集合筛选与级联、列宽语义对齐 `QHeaderView`、自动行高、列级对齐、格内部件（`CellLayout`）、横/纵网格线独立开关；选中行左侧 2dp 主题色指示条与 TreeView 同口径
- **`TreeView`**：`TreeModel` 抽象 + 代理（排序 / 过滤，保留命中路径）、惰性加载、多列 + 表头、三档选择、三态勾选、行内编辑、格内真控件与装饰器、拖拽换序改父、固定行高除法 / 可变行高前缀和二分、`saveState` / `restoreState`。展开与收起是**真动画**：收起前把要退场的子行几何一次性快照下来（结构一改这些行就没了），展开后按新行重取，滚动与视口变化只重锚不中断动画；箭头旋转、勾选淡入按 `TreeViewStyle.expand` 过渡，节点首次被绘制也不会瞬跳
- **`Calendar` / `DateEdit` / `DateTimeEdit` / `TimeField`**：日历支持单日 / 区间选择、`min`/`max` 限制、点标题进 4×3 年视图、月份翻页带方向动画；日格 hover 淡入光晕（与按钮同一处 `paintSurfaceGlow`，同心不偏）、年月标题改为文字变主题色；`TimeField` 是时分秒单列滚动轮，滚轮 / 点上下格 / 方向键都能改，值变化从 ±1 过渡回 0，看起来是真滚了一格
- **`Chart`**：线 / 柱 / 饼三种图形，平涂 + 1dp 背景色切缝（饼图不再画径向亮斑与白球高光）；折线入场按弧长驱动的笔尖描线（520ms `inOutCubic`），面积、数据点与轴标签随笔尖到达；柱状图入场与数据切换会重播
- **`SpinBox`**：连点箭头接 `WM_LBUTTONDBLCLK`（系统把第二次按下发成双击，不接就等于丢一次点击），点起来跟手；`PropertyGrid` 内的数值格同样连续编辑
- **`CommandGroup`**：按 Ribbon 三档密度自动适配，组内承载真 `RibbonButton`；选中滑块按组矩形（含圆角）裁剪，组四周留 4dp 光晕渲染空间；溢出翻页器常态完全透明、只留 chevron，hover / 按下铺主题色底
- **`Toolbar`**：自绘条目 + `»` 溢出收纳 + 自动换行 + 真控件槽位；DropDown 主体点击只发 `clicked`、箭头弹菜单，两块按下态互不干扰
- **`LineEdit`**：回显模式 `Normal / NoEcho / Password`（掩码按原码点字节数替换，正文、选区、剪贴板、输入法全按原文）
- **`ColorPicker`**：外置粗边框取色板、色相/透明度滑轨、`ColorButton` 色块与 Hex/Alpha 显示；取色面板在顶层弹出窗口中继承父级透明度
- 模态 `Dialog`（焦点锁定 + Tab 循环）与不挡鼠标的 `Toast` / `Notification`；两者都是**95% 实底卡片 + 语义色层**（成功 / 警告 / 错误各一色 + 左侧类型竖条），长文本压在任意背景上都读得清又留一点透感，入场缩放淡入、到期缩小淡出
- `Dialog::open(DialogPresentation::NativeWindow)` 可在独立的系统窗口中使用同一套正文、按钮与结果回调。窗口关闭后恢复宿主窗体输入。消息框、确认框和文件浏览器也可指定该模式。
- **`showFileDialog`**：窗口内自绘文件浏览器，支持打开、保存、选目录、异步搜索、详情和图标视图，以及新建目录、改名与回收站操作。需要跨进程记忆目录时，由宿主加载并保存 `Settings`。
- **`FontComboBox`**：系统字体枚举、搜索、最近使用和虚拟化预览。

### 窗口与半透明

- 无边框窗口：`WS_OVERLAPPEDWINDOW` + `WM_NCCALCSIZE` 削掉标题栏，DWM 的圆角、投影、贴边吸附、双击最大化、Snap Layouts 全部原生可用
- 自绘标题栏 34dp，可放 leading / trailing 插槽控件；三键位置上交平台层，Win11 的 Snap Layouts 悬停浮窗才会弹出
- Per-Monitor V2 高 DPI，`Canvas::dp()` 做逻辑像素换算，字体按 DPI 生成并缓存
- **Windows 11 原生 Acrylic**：`Window::setAcrylicBackdrop(true, opacity)` 使用 DWM 材质 + DirectComposition 透明合成，窗口背景实时高斯模糊，不依赖整窗 `WS_EX_LAYERED`，文字和控件不会跟着发虚；旧系统自动回退到背景抓取模糊
- **派生表面透明度**：透明窗体中的控件表面按窗口 Acrylic 强度派生，且只作用于表面底色填充；边框、文字、图标、焦点环、选区与鼠标反馈保持不透明。强交互/指示类控件（`RadioButton`、`CheckBox`、`Switch`、`Slider`、`ProgressBar`、`SegmentedControl`）整体不参与派生
- **弹层继承**：`Popover`、`Menu`、`ComboBox` 下拉、取色面板等顶层弹出窗口可按父部件是否处于透明子树自动判断，并沿嵌套层级继续派生透明度

### 主题与动效

- `Theme` 是唯一颜色 / 尺寸 / 时长来源，控件只持有解析出的 Style 结构体，换主题整批失效重算
- **12 套内置主题**：2 套基础主题（`darkModern` / `darkIndustrial`）+ 5 套亮色现代主题 + 5 套暗色现代主题；`Theme::builtinTheme(i)` / `builtinThemeInfo(i)` 可枚举与切换
- `setAccent()` / `setDensity()` / `checkContrast()` 用于品牌化与可读性自检；`setThemeOverride()` 可让某棵子树挂另一套 token
- 统一顶层 hover / 按下光晕，主题级 `glowEnabled` 总开关控制；光晕只有一处绘制实现 `paintSurfaceGlow`，按钮、日历日格、命令组与功能区翻页器共用同一套 `SurfaceGeometry` 与圆角
- 14 条内置缓动（含 `cubicBezier`），`tween(&f, a, b, ms, ease)->attach(w)->start()`
- 帧时钟由平台按 `DwmFlush` 对齐显示器刷新率；没有动画时线程睡在消息队列上
- `anim::transition` 从当前值替换同一属性的旧动画。`Application::setReducedMotion` 与 `Widget::setMotionEnabled` 提供减少动效及子树开关
- 页签切换、Ribbon 折叠、Dock 页签翻页、手风琴展开/收起、ComboBox 箭头翻转、日期面板进出场均带动画
- **浮层进出场**：`revealTransform` 按浮层尺寸分级缩放（大面板 0.97）并沿 origin 方向回缩 8dp，配 300ms 淡入 / 220ms 淡出
- **图表入场**：`Chart::startEnter` / `startDataMix`——折线按笔尖描线画出、柱子与饼片逐项淡入上浮，切换数据时从旧值混到新值
- **主题切换**：`Window::beginThemeFade` 让整窗穿过底色淡入到新配色，中途取新 token
- **滚动惯性**：`Application::setScrollInertia(true)` 是总开关，**库默认关闭**，示例程序自行打开；关闭时滚轮与拖动即时落位
- 命令组与功能区的溢出翻页按钮常态完全透明（只留 chevron），hover / 按下铺主题色底，透明度由主题 token 派生

## 文件对话框

在 UI 线程中传入窗口或已挂到窗口的控件。静态方法同步返回 UTF-8 路径，取消时返回空字符串或空列表。默认使用 NakedUI 自绘独立窗口。

```cpp
using nui::FileDialog;
auto file = FileDialog::getOpenFileName(this);
auto files = FileDialog::getOpenFileNames(this, "打开图片", "D:/Images",
    "图片 (*.png *.jpg *.bmp);;所有文件 (*.*)", FileDialog::SystemNative);
auto save = FileDialog::getSaveFileName(this, "另存为", "报告.txt", "文本 (*.txt)");
auto dir = FileDialog::getExistingDirectory(this, "选择目录", "", FileDialog::Overlay);
```

四个方法都可省略显示方式，或直接传 `FileDialog::CustomWindow`、`FileDialog::Overlay`、`FileDialog::SystemNative` 作为显示方式。选择目录只返回实际路径。另存为仅确认目标路径，写入由调用方负责。

两种自绘界面跟随应用主题。按 `Ctrl+L` 编辑地址，按 `Ctrl+F` 输入关键词后回车搜索。用 `Alt+左/右` 后退或前进，`Alt+上` 返回上一级，`Alt+P` 切换预览。窗口变窄时先收起预览，再将导航树替换为“位置”按钮。系统原生方式由 Windows 管理。

需要异步回调或记住位置、视图和筛选条件时，使用 `nui::showFileDialog` 与 `FileDialogOptions`，默认仍为浮层。跨进程记忆需由宿主同步 `Settings`。

在 NakedUIDemo 通用组件的“浮层与对话框”页中可以切换显示方式并试用四个入口。集成测试在自己的临时目录里创建、复制、移动和改名文件。下面的命令从构建目录执行。

```powershell
.\ut\file_dialog_test.exe
.\ut\file_picker_test.exe --snapshots --system
```

`--snapshots` 将两个主题和两种自绘窗口的截图写入当前目录。`--system` 会打开 Windows 原生对话框并自动确认或取消。系统剪贴板非空或已有所有者时跳过实际写入，内存中的 Unicode 文件列表转换始终会测试。

## Windows 构建

需要 CMake ≥ 3.20、支持 C++20 的编译器（MinGW-w64 与 MSVC 均可），Ninja 可选。Windows 平台层使用 DWM、DirectComposition、D3D11/DXGI、UIAutomation、WIC 等系统组件，均随系统提供，无第三方库依赖。

```powershell
cmake -S . -B build -G Ninja -DCMAKE_BUILD_TYPE=Release
cmake --build build

.\build\examples\NakedUIDemo\nakedui_demo_common.exe       # 通用组件总览
.\build\examples\NakedUIDemo\nakedui_demo_ribbon_dock.exe  # Ribbon + Dock 工作台
.\build\examples\NakedUIDemo\nakedui_demo_accordion.exe    # 手风琴窗格 / 原生 Acrylic 示例
.\build\nakedui_bench.exe                                  # 内核基准（--verify 跑像素基线）
```

单测产物在 `build\ut\`，例如 `layout_test.exe`、`table_view_test.exe`、`dock_test.exe`、`accordion_window_test.exe`，全部打印 `fails=`。

示例程序标题栏右侧自带主题下拉框（12 套主题）、光晕总开关和 FPS 标签；通用组件页用标签页收纳按钮与图标、选择与分段、文本与下拉、数值与取色、容器与标签页、导航与状态、工具条与命令组、数据视图、浮层与对话框、主题总览。设置环境变量 `NAKEDUI_DEMO_THEME=0..11` 可指定启动主题。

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

链接时只需要 `nakedui` 加上 `nkfont`，Windows 系统库由 CMake 目标自动传递。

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
  widgets/            全部控件公共头
src/
  core/               控件树 / 窗口 / 应用 / 事件 / 布局 / 浮层 / 引擎 / 脏区
  anim/ theme/ data/ model/ concurrency/     从 core 里拆出来的独立关注点
  graphics/           路径、形状、描边（纯几何，不碰像素）
  raster/             光栅化、裁剪、图层、字形图集、显示列表录制
  text/               字体引擎适配、排版、字体目录扫描
  image/              PNG / BMP 解码、缩放、九宫格、SVG 路径解析
  platform/win32/     Win32 平台层：窗口、DComp 合成、上屏、字体轮廓、UIA、输入法
  platform/android/   Android 平台层、JNI、Bitmap、输入与系统服务
android/              Gradle 库、共用 C++ 页面、独立与嵌入示例
  widgets/            控件；成组的进子目录（docking / ribbon / tree / table / scroll / text / color）
nkfont/   自研 TTF 字体子模块（只依赖标准库）
examples/NakedUIDemo/  三个独立示例：通用组件 / Ribbon+Dock / 手风琴
tests/     单测源码，按 core / raster / text / widgets 分目录
bench/     内核基准（`nakedui_bench --verify` 比对渲染基线）
docs/      OVERVIEW / HANDOFF / CANVAS-GAP / DIRECTORY-PLAN 等
```

## 文档

- [`docs/OVERVIEW.md`](docs/OVERVIEW.md) —— 能力总览：形态、架构、能力清单、已知限制、代码地图、硬约定
- [`docs/HANDOFF.md`](docs/HANDOFF.md) —— 下一步做什么、即将实现的部件功能需求（第一次接触先看这个）
- [`examples/NakedUIDemo/README.md`](examples/NakedUIDemo/README.md) —— 示例程序说明与页面组织

## 状态与路线

内核、控件树、样式体系、无边框窗口、Ribbon、Dock、TreeView、ColorPicker、手风琴窗体、文件对话框和字体引擎均可用。`TreeView` 支持惰性加载、排序与过滤代理、行内编辑和虚拟化。Windows UIA 已接入 Ribbon、TreeView、对话框、按钮、单行输入、折叠段、下拉框及提供行名称的虚拟列表。对应自动化入口为 `treeview_uia_test.exe`。

Windows 11 Acrylic 半透明已做到库级可用：主窗使用原生材质，弹层自动抓取背景模糊并继承父级派生透明度；透明窗体中的控件按“只派生表面填充、保护边框文本与强交互指示器”的规则逐控件分支绘制。

## 平台

Windows 10/11 使用 Win32、DWM 和 DirectComposition。Android 8.0+ 由原生 View 承载，复用同一套 C++ 控件、软件光栅器和字体引擎。两个后端遵循 `include/nakedui/core/window.h` 的帧协议，Android 系统交互仍待设备验收。

## 许可证

[Apache License 2.0](LICENSE)。

Ribbon、Dock 与手风琴的交互语义参照作者自己的另一个 Qt 项目 PipeUI，绘制、布局与命中测试全部重写，未包含其代码。`tests/data/sbix.ttf` 仅作为字形解码测试样本。
