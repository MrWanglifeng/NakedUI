# NakedUI

零第三方依赖的 C++ UI 库。只调用系统 API：内核（几何 / 光栅化 / 文字排版 / 字形缓存）是纯 C++ 且不含任何平台头文件；平台层只做上屏。

Windows 下 `GDI` 只承担两件事：**拿字形轮廓**（`GetGlyphOutlineW(GGO_NATIVE)`）与 **`BitBlt` 上屏**。所有像素都由内核自己的软件光栅器产生。

设计参照 Qt 的骨架：保留模式控件树、绘图接口抽象、盒式布局、信号槽、浮层链——但去掉了 moc、元对象系统、QML 和样式表。

## 当前进度与下一步

> **第一次接触这个项目？先读 [`docs/HANDOFF.md`](docs/HANDOFF.md)**（下一步做什么、什么不能碰），架构与已完成项看 [`docs/DEVELOPMENT.md`](docs/DEVELOPMENT.md)。

- **已完成**：v1.42。渲染内核、控件树、样式体系、无边框窗口全部打通；22 个控件可用，其中 `TableView` 已收口成"基本通用表格"（虚拟化 / 三态排序 / 值集合筛选与级联 / **列宽语义对齐 QHeaderView** / 自动行高 / 列级对齐 / 浮层滚动条）；基础部件这一档已补上 `TabWidget`（标签条自绘 + 页面真控件）、`ProgressBar`（含不确定态）、`Switch`、`SpinBox`（范围 / 步进 / 前后缀 / 连发）、`Splitter`（份额制布局 + 握把 + 握把底色开关）、`Toolbar`（自绘条目 + 溢出收纳 + 下拉按钮 + 真控件槽位）。v1.35 把滚动条重做成"按需出现 / 常驻预留 / 浮层显形"三件套（细节见下）；v1.37 是一轮交互打磨（SpinBox 焦点环即时刷新、表头漏斗与筛选面板按钮悬停态、只填充不描边的分栏块）；v1.38 是 `Toolbar`（自绘条目 + 自动换行），v1.39 是 `RibbonBar`（页签条 + 分组 + 大/小项 + 「»」整组收起 + 折叠），v1.40 补齐 Ribbon 的高阶档位（密度三档 / 两种溢出策略 / 组折叠弹层 / Quick Access / 画廊）；v1.41 把功能区按 PipeUI 逐条还原（几何走 `RibbonMetrics`、页签居中、Quick Access 左置、滚动档按 Auto 小档一行排开 + 可视图裁剪），图标几何直接从 PipeDraw `ToolIcons.cpp` 搬 path 数据（`nakedui/glyphs.h`，91 个形状）。 v1.42 把功能区的"看起来不像"逐条对齐 PipeUI：页底板改成"左右留 `contentSideMargin`、圆角 `borderRadius`、只描上/左/右三边"的卡片，按钮底片按 `cornerRadiusFor` 随尺寸现算、同列上下两行只隔 3dp，组标题右下的 dialog launcher 换成 PipeUI 的"右下箭头"，页签条右端补上常驻的收起箭头，图标按 24 viewBox 整格落位（不再做 ink 包围盒重居中）。
- **下一步**：`Dock`（停靠区树 / 浮动窗口 / 自动隐藏，语义同样移植自 `PipeUI` 并重写自绘）；再补 `StatusBar` / `Breadcrumb` / `GroupBox` / `DateEdit`。Ribbon 只剩折叠动画、SplitButton/DropDown 子项、KeyTip 与 JSON 布局没做。详见 [`docs/HANDOFF.md`](docs/HANDOFF.md)。
- 版本变更记录见 `docs/DEVELOPMENT.md` §4.2，表格设计细节见 §4.4–§4.7，标签页见 §4.8，进度条与开关见 §4.9，滚动条与列宽见 §4.10，数字输入与分隔器见 §4.11，v1.37 交互打磨见 §4.12，工具条见 §4.13，功能区见 §4.14（密度/溢出/折叠/画廊在 §4.15）。

## 特性：窗口与观感（v1.20 里程碑）

- **窗口边框跨 DPI 恒定 1 物理像素**：`Theme::windowFrame` 两条主题各给一档。DWM 的可见边框被 clamp 到 1 个**逻辑**像素、永远盖在客户区最外圈，所以自绘描边内缩 `round(scaleFactor())`（125% 让 1px、150% 让 2px），线宽写死 1（画布坐标不缩放，1 就是 1 个设备像素）。四条直角边在 DWM 圆角切口上会断，改成一条 8dp 圆角环
- **描边宽度只有一处换算**：`Canvas` 的 `strokeRect/strokeRoundRect/strokeEllipse/drawLine` 的 `width` **一律是设备像素**，内部不再乘 `dp`；控件层统一走 `visualStroke(c, n)`（向下取整、保底 1）。之前两头各乘一次，125% 下看不出来，150% 下 `round(1.5)=2` —— 容器和输入框边框到 4K 屏上粗一倍
- **轻量分发**：MinGW `-static` 全静态链接，`gallery.exe` 1.41 MB，导入表只剩 `KERNEL32 / USER32 / GDI32 / IMM32 / msvcrt`，`exe + assets\` 同级拷走即可运行
- **按下态边框跟随底色**：次要按钮的 `border` 是固定暗色，底色一提亮它就反转成暗线（四边各一条，底边最显眼）。按下时边框向底色混合 70%，实测从暗 12 阶压到 3 阶
- **标题栏 34dp**（125% 下 42px），图标与文字不再贴边

- **双击不再吞点**：窗口类带 `CS_DBLCLKS`，双击时间窗内的第二次按下会被发成 `WM_LBUTTONDBLCLK`。以前内核只把它翻成 `MouseDoubleClick`，按钮不处理就无人接受，紧随的 `UP` 因 `pressed_ == false` 被丢弃 —— 连点 10 次只记 6 次。现在双击无人接受时**退化成一次按下**（与 Qt 同策略），实测 10 次 = 10
- **标题栏插槽**：一行五段 `[leading...] [标题] [弹性空白] [trailing...] [最小化][最大化][关闭]`。`addLeadingWidget` / `addTrailingWidget` 放任意控件，宽度走控件自己的 `sizeHint`（**按内容伸缩**，不写死），窗口不够宽时截断但给标题保底宽度；插槽高度统一取 `dp(controlHeight)` 并垂直居中
- **插槽控件点得到**：整条标题栏报 `HTCAPTION`（系统拖动/双击最大化/贴边吸附），插槽控件另外报 `HTCLIENT` —— `NCHITTEST` 里**必须先判插槽再判 caption**，否则 `HTCAPTION` 会把子控件的鼠标消息全吞掉
- **插槽跟随内容重排**：`TitleBar` 不走 `Layout`，在 `paintTree()` 里检查 `layoutDirty_` 并重排；`Button::setText` 补上 `updateGeometry()`（以前只 `update()`，文字变长按钮不变宽）
- **标准窗口样式**：用 `WS_OVERLAPPEDWINDOW` 而不是 `WS_POPUP`。`WM_NCCALCSIZE` 先让 `DefWindowProc` 按标准样式算默认非客户区，再把 `rgrc[0].top` 恢复成原值 —— 顶部标题栏整块消失，左右下三边的缩放边框保留。最大化/还原/最小化的 DWM 过渡动画、窗口阴影、Snap Layouts、双击最大化、系统 caption 拖动全部原生可用（`WS_POPUP` 拿不到这几样，改参数绕不过去）
- **原生圆角与阴影**：`DWMWA_WINDOW_CORNER_PREFERENCE = ROUND`。内容落在圆角内侧，圆角只作用在窗口外轮廓，标题栏与 body 一起被裁，不会出现"标题栏直角、下面板圆角"
- **切换窗口不再有白边**：`WM_NCACTIVATE` 返回 `DefWindowProc(wParam, -1)` —— lParam 传 -1 就是"别重画非客户区"。实测切换后窗口内侧只有 1px 深色描边（涂成 `theme().windowBackground`），无浅色带
- **最大化仍然铺满**：最大化时窗口矩形是工作区外扩一个 frame，顶部已被吃掉，所以在 `WM_NCCALCSIZE` 里补回 `SM_CYSIZEFRAME + SM_CXPADDEDBORDER`，实测 `client = 2560×1380 = 工作区`
- **标题栏图标线宽 3px**：`round(sizePx / 10)`，`dp(24)` 格下取 3px；上一版是 4px，比系统按钮重

- **客户区 == 窗口矩形**（v1.9 的做法，已被 v1.10 的标准窗口样式取代，见上）：`WM_NCCALCSIZE` 在无边框时无条件 `return 0`（包括 `wParam == FALSE` 那次）。放行给 `DefWindowProc` 会按 `WS_THICKFRAME` 把客户区缩进一圈，缩进的那圈就是"白边"，而客户区原点偏移又让内容四角落进窗口圆角里，看起来像"面板自己带圆角" —— 一个 bug 的两个侧面
- **不变式自愈**：`setFrameless()` 幂等（状态没变也重写 `GWL_STYLE` + `SWP_FRAMECHANGED`）；`ensureClientMatchesWindow()` 在每次激活与大小时异步比对 `GetClientRect` 与 `GetWindowRect`，不一致就整窗归位。DWM 在激活/切桌面/恢复时会重算非客户区，只靠初始化挡不住
- **标题栏图标统一 16 单位**：最小化 `M4 12h16`、最大化 `M4 4h16v16H4Z`、关闭斜叉，三个图标视觉等大（以前 14 / 12 / 12 差 40%）；格子 `dp(24)` 向上对齐到偶数，起点取整 → 水平/垂直笔画落在像素边界，不再有半像素灰边（线宽 v1.10 起改为 `size/10` = 3px）
- **菜单子项箭头与下拉箭头同规格**：左右 chevron 几何加宽到 8×16，菜单用 `dp(12)` 格配 1.8px 描边，按"线间留白"配线宽；与 `ComboBox` 的下拉箭头是同一只箭头转 90°
- **点空白失焦**：窗口的 `MousePress` 分支无论事件是否被接受，都会向上找可聚焦祖先，找不到就 `setFocusWidget(nullptr)`
- **滑块不做 focus-visible 时的焦点环**：鼠标拖过不留描边，Tab 进来的才有
- **直角无边框窗口**：`DWMWA_WINDOW_CORNER_PREFERENCE = DONOTROUND` 关掉 Win11 合成器圆角（否则四角露出桌面，像"面板自己带圆角"）；`applyDwmChrome()` 在窗口创建后立刻调用，不依赖 `setFrameless(true)`
- **边缘零白线**：Win11 的可见边框厚度最小被 clamp 到 1px，`DWMWA_COLOR_NONE` 在部分版本又会退回主题色；现在把 `DWMWA_BORDER_COLOR` 涂成 `theme().windowBackground`，主题切换时自动重设
- **最大化铺满**：`WM_NCCALCSIZE` 不再对内收边框厚度（本窗口最大化时窗口矩形就是工作区），实测 `client == window == 2560×1380`
- **默认无边框窗口**：`CreateWindowExW` 直接用 `WS_POPUP | WS_THICKFRAME | ...`，窗口从出生就没有系统 caption。先按 `WS_OVERLAPPEDWINDOW` 建、再改样式会让 DWM 保留第一帧那张带系统标题栏的画面，改样式不会让合成器丢旧帧
- **focus-visible 焦点环**：鼠标点出来的焦点不画环，只有键盘导航/程序性聚焦才画（`Widget::setFocusVisible`）。勾选框/单选框不画焦点环
- **圆形单选**：`RadioButton` 覆写 `paintFrame` 走 `fillEllipse/strokeEllipse`；外壳形状与内部标记（勾 / 圆点 / 半选横杠）分成两个虚函数

- **位图 · 内核自带 PNG 解码**：自写 `inflate`（存/固定/动态三种块、canonical Huffman）+ PNG 解析（IHDR/PLTE/tRNS/IDAT、非隔行、8/16 位、灰度/RGB/调色板/带 alpha），解码即转预乘 BGRA；400×240 图 0.7–1.0 ms，零依赖、不碰 WIC
- **图片缩放**：`drawImage(src, dst)` 三条路径 —— 1:1 直接拷贝（0.177 ms/百万像素）、最近邻、双线性（16.16 定点步长、8 位权重、**预乘空间插值**，不会出现透明边缘渗黑）
- **`Image` 控件 + 九宫格**：`Contain` / `Cover` / `Stretch` / `Original` / `NinePatch` 五种铺法；九宫格四角保持原像素、边单向拉伸、中心双向拉伸，按钮皮肤放大既不糊也不变形
- **矢量图标 · SVG 路径自绘**：内置 36 个图标以 24×24 path 字符串存储（`M/L/H/V/C/S/Q/T/A/Z` 全命令 + 隐式重复参数 + 弧转中心参数化），`svg::parse → flatten → strokeToFill` 把描边转成填充轮廓（圆头 + 圆角连接 + 统一绕向），只走内核既有的多边形填充路径，零图片资源；`iconGeometry` 内部把几何包围盒**居中归一化**到 `sizePx` 方框，调用方只需摆方框
- **图标随主题着色**：几何里**不带颜色**，颜色在 `fillPath(path, at, color)` 时给 —— 悬停反白、主题切换、半透明淡出都不需要第二份图；「按 尺寸+线宽 量化」缓存几何，命中 14.7 ns，冷构建 17.9 µs（一次性）
- **内置标题栏图标**：最小化 / 最大化 / 还原 / 关闭 用内置图标绘制（`dp(24)` 格、线宽 `size/10` 取整），矢量随 DPI 缩放，不用字符也不用位图
- **内核软件光栅**：扫描线 + 4× 垂直超采样 + 解析式水平覆盖率，圆角/椭圆/斜线**和图标**全部抗锯齿
- **样式 token**：`Theme` 是唯一颜色/尺寸/时长来源，控件只持有 `resolveXxx(theme)` 解析出的 Style 结构体（纯数据 + `operator==`），paint 里只读字段；解析一次 0.003 µs，换主题整批失效重算
- **作用域覆盖**：`setThemeOverride()` / `setThemeOverride` 沿父链查找，某棵子树可挂另一套 token（侧栏换皮、品牌区独立配色都不用动全局）
- **两套官方主题**：`darkModern()`（圆角 / 蓝主色）与 `darkIndustrial()`（方角 / 青绿 / 等宽），`setAccent()`、`setDensity()`、`checkContrast()` 支持品牌化与可读性自检
- **按钮变体**：`Primary` / `Secondary` / `Ghost` / `Danger`，状态色（normal/hover/pressed）全部预解析进结构体，切换状态只是取不同字段
- **tween 动画**：14 条内置缓动（含 `cubicBezier` 牛顿迭代），`tween(&f, a, b, ms, ease)->attach(w)->start()`；与 `animate(dtMs)` 帧时钟、浮层树合成同一条 tick 链，稳态 64 条 0.267 µs/帧
- **动画与图层互斥**：`isAnimating()` 的控件自动跳过图层缓存，避免每帧重建图层白付 blit 带宽
- **渐变画刷**：`Brush::linear/radial` + 最多 4 个色标，直接作为 `DrawCmd`/`Prim` 字段（不新增指令类型）；sRGB 直通色插值；256 级 LUT + 轴对齐整行同色，全屏竖向渐变只比铺纯色贵 1.4×
- **圆角裁剪**：`clipRoundRect()` 按「尺寸 + 半径」缓存 8 位覆盖率遮罩（与位置无关，滚动不失效），SDF 一次生成、渲染每像素一次乘法（1.07 ns/px）；最多两层嵌套
- **组透明**：`beginOpacity/endOpacity` 把整段指令在 tile 级离屏缓冲合成后整块乘 alpha，内部重叠处不会互相透出（真组透明）；控件层 `setOpacity()` 直接可用，且自动跳过图层缓存
- **脏区重绘**：以 256×256 tile 为最小脏区单位；帧内合并成矩形逐块 `BitBlt`，只重画真正变化的 tile
- **渲染缓存**：每帧对绘制指令算内容哈希，与上帧同索引一致就复用已展开的轮廓、字形放置表与包围盒
- **tile 并行**：帧切成 tile，线程池 fork-join 分派；光栅器无状态，结果与单线程逐像素一致
- **滚动视图**：`ScrollView` 基类提供滚动状态/滚动条/滚轮键盘拖拽；`ScrollArea` 用「视口裁剪 + 平移」实现，内容几何不动、滚动一帧只改两个整数；视口外的子树**一条绘制指令都不录**
- **图层缓存（per-widget）**：`setLayered(true)` 的控件第一次绘制时渲成一张离屏图层，之后内容没变就整块 `blit`，跳过轮廓展开与逐像素混合（复杂子树实测 7×）
- **虚拟列表**：`VirtualList` 控件池 + 位置回收，5 万行只常驻 10 个控件、39 条指令，与总行数无关（100 万行同价：20 个控件 / 0.003 ms）
- **文本输入 + 输入法**：`LineEdit` 自绘光标/选区/预输入串，`WM_IME_COMPOSITION` 走内联预输入（不用系统候选窗），`ImmAssociateContext` 按「是否需要输入」动态挂摘
- **浮层链**：菜单 / Tooltip / 下拉框走独立浮层链，绘制在主树之上、命中测试优先、不参与布局与父裁剪
- **菜单级联**：`MenuItem::submenu` 逐层展开，悬停切换、左右键进出、整链从最上层往下关闭并归还焦点
- **翻转定位**：`placeOverlay()` 按可用空间自动上下/左右翻面，再沿次轴夹紧，菜单贴边不会被切掉
- **Tooltip**：悬停延迟到点弹出、离开即消失，只显示不吃鼠标（`InputTransparent`）；滚动后自动重算命中，气泡不会粘在滚走的行上
- **动画帧时钟**：`animate(dtMs)` 由平台按 `DwmFlush` 对齐显示器刷新率驱动；无动画时线程睡在消息队列上
- **内部预乘 alpha**：绘制指令存直通色，光栅化时一次换算成预乘，混合公式与通道顺序解耦
- **DisplayList**：控件树只记录绘制指令，不碰像素；轮廓在 `prepare()` 建一次，tile 光栅化只读复用
- **自建字形管线**：`GGO_NATIVE` 轮廓 → 内核展开二次贝塞尔 → 扫描线覆盖率 → 自建字形图集 → 着色
- **控件树**：`Widget` 父子所有权，几何/可见性/坐标沿树传递，析构级联释放
- **事件系统**：命中测试 → 局部坐标换算 → 向父链冒泡；按下建立隐式鼠标捕获，拖出窗口仍能收到事件
- **盒式布局**：伸缩因子、最小尺寸回退、外边距、间距；显式最小尺寸优先于提示尺寸
- **信号槽**：`Signal<Args...>` 基于 `std::function`，连接返回 ID 可断开
- **DPI 感知**：Per-Monitor V2，`Canvas::dp()` 做逻辑像素换算，字体按 DPI 生成并缓存
- **无边框窗口**：`setFrameless(true)` 后客户区铺满整个窗口，缩放/吸附/最大化过渡仍由系统完成（`WM_NCCALCSIZE` + `WM_NCHITTEST` 只报边框），Win11 圆角与投影交给 DWM
- **自绘标题栏**：`TitleBar` 提供标题 + 最小化/最大化/关闭三键，按住可拖动（走系统拖动循环，自带 Aero Snap）、双击最大化；三键位置上报平台层，Windows 11 的 Snap Layouts 悬停浮窗才会弹出
- **表单控件 · 勾选框**：`CheckBox` 三态（空 / 勾 / 半选）、hover tween、勾选 tween（勾图标按进度插值长度）、键盘 Space、焦点环；`RadioButton` 只覆盖 `paintMark()` 与 `activate()`，同父自动互斥、点中不可取消
- **表单控件 · 下拉框**：`ComboBox` 自绘按钮 + 浮层列表，当前位置打勾、hover 高亮、限高滚动、滚轮三行、键盘 ↑↓/Home/End/Enter/Esc/Tab；浮层走 `placeOverlay()` 自动上下翻面，点外部/Esc 关闭并归还焦点
- **样式函数（外观与控件解耦）**：`paintButtonVisual` / `paintLabelVisual` / `paintSliderVisual` / `paintComboVisual` 是自由函数，只认「矩形 + token + `VisualState`」，不认控件实例；控件 paint 只是转调。于是同一套外观能在表格单元格、自绘容器、任意位置复用，**零控件对象**；`shape` / `decor` / 内容槽 / 渐变画刷四个可空入口，让用户在「换肤」之上还能换形状、加图标、加装饰
- **控件**：`Label` / `Button` / `Panel` / `Slider` / `LineEdit` / `Menu` / `ScrollArea` / `ScrollView` / `VirtualList` / `TitleBar` / `Icon` / `Image` / `CheckBox` / `RadioButton` / `ComboBox` / `TabWidget` / `ProgressBar` / `Switch`，两套内置主题 + 全局/局部 token 覆盖

## 构建

```powershell
cmake -S . -B build -G Ninja -DCMAKE_BUILD_TYPE=Release `
      -DCMAKE_CXX_COMPILER=D:/CppToolchain/mingw64_V16.1.0/bin/g++.exe
cmake --build build
./build/gallery.exe
./build/nakedui_bench.exe   # 内核基准
```

需要：CMake ≥ 3.20、支持 C++20 的编译器、Ninja（可选）。MSVC 与 MinGW 均可。

## 目录

```
include/nakedui/     公共头文件（不含 windows.h）
  surface.h          像素表面（stride / PixelFormat / 预乘混合）
  display_list.h     绘制指令列表（含 CmdType::Layer 图层指令）
  dirty.h            TileGrid：脏 tile 网格
  placement.h        浮层定位（翻面 + 夹紧）
  tooltip.h          提示气泡
  engine.h           引擎配置（gamma / 多线程 / tile / 调度器注入）
  window.h           窗口、浮层链、帧协议
  font.h             字体引擎接口 + 内核排版
  path.h             任意多边形（设备像素坐标，供 fillPath 使用）
  svg.h              path 的 d 属性解析 / 扁平化 / 描边转填充
  icon.h             内置图标集 + 几何缓存 + Icon 控件
  glyphs.h           功能区图标形状库（几何搬自 PipeDraw 的 ToolIcons，24×24 描边）
  image.h            位图（预乘 BGRA）+ PNG 解码入口
src/core/            控件树 / 布局 / 窗口 / 应用 / 线程池 / 脏区 / 浮层定位 / 气泡
src/raster/          光栅器 / 图元轮廓 / DisplayListCanvas / 渲染器（含 Prim 缓存）
src/svg/             SVG path 解析与描边转填充
src/image/           inflate（DEFLATE 解码）/ PNG 解析 / 位图工具
src/widgets/         控件：Label / Button / Panel / Slider / LineEdit / Menu / ScrollView / ScrollArea / VirtualList / TitleBar / Icon / Image / CheckBox / RadioButton / ComboBox / TabWidget / ProgressBar / Switch
src/text/            字体与字形图集 / UTF-8 / 换行
src/backend/win32/   屏幕目标(DIB)、GDI 字形轮廓取出
src/platform/win32/  窗口过程 / 消息循环 / 定时器 / DPI
bench/               内核基准
examples/gallery/    控件画廊示例（含浮层菜单、动画）
assets/              示例素材（demo.png / frame.png）
docs/                开发文档与交接文档
```

## 最小示例

```cpp
#include "nakedui/nakedui.h"
#include <windows.h>
#include <memory>

static std::unique_ptr<nui::Window> g_window;

static int runApp() {
    nui::Application& app = nui::Application::instance();
    app.init();

    g_window = std::make_unique<nui::Window>("Hello NakedUI");
    g_window->setLayout(std::unique_ptr<nui::Layout>(new nui::Layout(nui::Layout::Vertical, nui::Margins(24), 12)));

    auto* label = new nui::Label("零依赖 UI", g_window.get());
    label->setFontSize(24);
    label->setBold(true);
    g_window->layout()->addWidget(label);

    auto* button = new nui::Button("点我", g_window.get());
    button->setPrimary(true);
    g_window->layout()->addWidget(button);

    button->clicked.connect([label]() { label->setText("按钮被点击"); });

    g_window->resize(480, 320);
    g_window->centerOnScreen();
    g_window->show();

    const int code = app.exec();
    g_window.reset();
    return code;
}

int WINAPI WinMain(HINSTANCE, HINSTANCE, LPSTR, int) { return runApp(); }
```

## API 速览

| 目标 | 用法 |
|---|---|
| 建立层级 | `new Widget(parent)` 或 `parent->addChild(w)` |
| 尺寸 | 覆写 `sizeHint()/minimumSizeHint()`，或 `setFixedSize()` |
| 布局 | `setLayout(new Layout(Layout::Horizontal, Margins(12), 8))`，再 `addWidget(w, stretch)` |
| 绘制 | 覆写 `paint(Canvas&)`，用 `fillRoundRect/drawText/…`，`c.dp(px)` 做 DPI 换算 |
| 渐变 | `c.fillRoundRect(r, 12, Brush::linear(r, true).stop(0.f, c1).stop(1.f, c2))`；径向 `Brush::radial(PointF(cx,cy), radius)` |
| 圆角裁剪 | `c.save(); c.clipRoundRect(r, 18); …; c.restore()`，或控件级 `w->setClipRadius(18)` |
| 组透明 | 控件级 `w->setOpacity(0.55f)`；或 `c.beginOpacity(0.55f); …; c.endOpacity()` 包一段指令 |
| 交互 | 覆写 `mousePressEvent/keyPressEvent`，事件参数里的 `pos()` 已是本控件局部坐标 |
| 通知 | 构造 `Signal<>` 成员，`connect(lambda)` 拿 ID，`disconnect(id)` 断开 |
| 重绘 | `update()` 整控件，或 `update(rect)` 只标局部（客户区坐标，内部归到 tile） |
| 动画 | `setAnimated(true)` + 覆写 `bool animate(double dtMs)`，返回 `true` 继续下一帧 |
| 属性动画 | `anim::tween(&v, 0.f, 1.f, 200, ease::outCubic())->attach(w)->start()`；`presets::fadeIn/fadeOut` |
| 换主题 | `Application::instance().setTheme(t)`；局部 `w->setThemeOverride(t)` / `clearThemeOverride()` |
| 控件样式 | `ButtonStyle s = resolveButton(theme(), ButtonVariant::Primary); b->setStyle(s);` 或 `setVariant()` |
| 浮层 | `addOverlay(w, OverlayPolicy::DismissOnOutsideClick)`、`closeOverlay(w)`、`dismissTopOverlay()` |
| 定位 | `placeOverlay(anchorRect, size, clientSize, Placement::Below, gap)` → `{pos, flipped, clamped}` |
| 提示 | `widget->setToolTip("...")`，`window->setToolTipDelay(600)`，`hideToolTip()` |
| 滚动 | `setContent(w)` + `scrollTo(x,y)` / `scrollBy` / `ensureVisible(w)`；事件用滚轮、拖滑块、↑↓ PgUp PgDn Home End |
| 滚动条 | `setScrollBarPolicy(BarPolicy::AsNeeded/AlwaysOn/AlwaysOff)`、`setBarPlacement(BarPlacement::Reserved/Overlay)`、`setBarThickness(4, 9)`（静止→显形，逻辑像素）、`setBarHitThickness(20)`（捕捉带，只影响命中）；`verticalBarShown()` / `barReveal()` 可查 |
| 表格列宽 | `setResizeMode(c, ResizeMode::Interactive/Fixed/Stretch/ResizeToContents)`、`setStretchLastSection(true)`、`setMinimumSectionSize(n)`、`setMaximumSectionSize(n)`、`setResizeContentsPrecision(n)`、`resizeSections()`：与 `QHeaderView` 同名同义 |
| 大列表 | `setItemCount(n)` + `setRowHeight()` + `setItemFactory()` + `setItemBinder()`；点中走 `itemClicked`，键盘走 `currentIndex()` |
| 图层缓存 | `w->setLayered(true)`：内容不变时整块 blit；`isLayered()` / `layerId()` 查询状态 |
| 输入框 | `new LineEdit(parent)`；`text()/setText()`、`selectAll()`、`selectedText()`、`returnPressed`、`textChanged` |
| 菜单 | `Menu::popup(anchorWidget, { {"新建", 1, true, false, false, submenuItems}, {"刷新视图", 2} })`，`triggered(int)` 收结果 |
| 定时器 | `Application::instance().startTimer(ms, fn)`，**一次性**：回调触发后条目即被摘除，要连续触发就在回调里重新 `startTimer` |
| 图标控件 | `auto* ic = new Icon(IconId::Settings, parent); ic->setIconSize(16); ic->setColor(theme().accent);` 不设颜色就跟主题次要文字色 |
| 读图片 | `ImageRef img = png::decodePng(bytes, size);` 失败返回空，原因见 `png::lastError()`；也可 `makeSolidImage(w, h, color)` |
| 显示图片 | `auto* iv = new Image(img, parent); iv->setFit(ImageFit::Contain);` 五种铺法：`Original/Stretch/Contain/Cover/NinePatch` |
| 九宫格 | `iv->setNinePatch(18, 18, 18, 18)`（源图像素）；四角不缩放，边与中心拉伸，任意尺寸不失真 |
| 复用外观 | `paintButtonVisual(c, rect, theme(), resolveButton(theme(), ButtonVariant::Primary), st, "确定")`：任意矩形画一次，不创建控件 |
| 自定义形状 | `s.shape = makeVisualPaint([](Canvas& c, const Rect& r, const VisualState& st){ ... })`：接管底板，文字仍由库里排 |
| 勾选框 | `auto* cb = new CheckBox("自动保存", parent); cb->setChecked(true); cb->toggled.connect(fn);` 三态用 `setTristate(true)` + `setIndeterminate(true)` |
| 单选框 | `new RadioButton("线性", parent)`：同父自动互斥，点中不可取消；要两组就各包一个 `Panel` |
| 下拉框 | `auto* c = new ComboBox(parent); c->setItems({...}); c->setCurrentIndex(0); c->currentIndexChanged.connect(fn);` 浮层自动翻面、Esc 关闭 |
| 标签页 | `auto* t = new TabWidget(parent); t->addTab("概览", page1); t->setTabsClosable(true); t->currentChanged.connect(fn);` 切页只 `setVisible`，页面状态保留 |
| 进度条 | `auto* p = new ProgressBar(parent); p->setRange(0, 100); p->setValue(42); p->setTextVisible(true);` 不确定态用 `setIndeterminate(true)` |
| 开关 | `auto* s = new Switch("自动更新", parent); s->setChecked(true); s->toggled.connect(fn);` 与 CheckBox 同语义，只换外形 |
| 数字输入 | `auto* sp = new SpinBox(parent); sp->setRange(0, 500); sp->setSuffix(" mm"); sp->setValue(120); sp->valueChanged.connect(fn);` 点进去即选中数字段，直接敲就替换；`setButtonSymbols()` 换箭头/±/无按钮 |
| 分隔器 | `auto* sp = new Splitter(Splitter::Orientation::Horizontal, parent); sp->addWidget(a); sp->addWidget(b);` 拖握把挪相邻两格，`setSizes({220,520,260})` 定初值，`splitterMoved` 报位 |
| 自定义图标 | 直接在 `paint` 里：`c.fillPath(iconGeometry(IconId::Close, dp(12)), Point(x, y), Color::rgba(255,255,255,255))` |
| SVG 路径 | `svg::parse(d)` → `svg::flatten(p)` → 手工缩放到目标尺寸 → `svg::strokeToFill(polys, widthPx, pd)`，得到可 `fillPath` 的 `PathData` |

## 矢量图标

图标是**形状**不是图片：内置 36 个 24×24 的 path 字符串，运行时转成填充轮廓，颜色在绘制时才给。所以同一个图标在浅色/深色/悬停反白/半透明淡出里都用同一份几何，不存在"暗色版图标包"。

链路（`svg.h` + `icon.h`）：

```
path 字符串 → parse（M/L/H/V/C/S/Q/T/A/Z，绝对/相对，隐式重复参数）
           → flatten（贝塞尔按控制多边形长度自适应细分；弧→端点参数化→中心参数化→采样）
           → scalePolylines（24 视图 → 目标设备像素）
           → strokeToFill（每段一个四边形 + 每个顶点一个圆，绕向统一）
           → PathData（按 图标+尺寸+线宽 缓存）
           → Canvas::fillPath(path, at, color) → 复用既有扫描线光栅器
```

描边转填充是这条链路的关键取舍：内核只有多边形填充能力，而 UI 图标 90% 是描边风格。把描边做成"四边形 + 顶点圆"的并集，非零环绕下一次填充就得到圆头圆角；代价是顶点数变成原来的十几倍（`Grid` 40px：36 轮廓 / 304 点），但**每个图标每个尺寸只算一次**。

实测（`nakedui_bench` 的 `P4 图标` 段）：

| 项目 | 结果 |
|---|---|
| 冷构建几何 @40px | **17.9 µs/个**（解析 + 扁平化 + 描边转轮廓，每个尺寸一次） |
| 命中缓存 | **14.7 ns/次**（一次 map 查找 + `shared_ptr` 拷贝） |
| 200 个 20px 图标 · 录制 | 0.007 ms/帧（每个 `fillPath` 约 35 ns，只压一条指令） |
| 200 个 20px 图标 · 光栅 | 0.839 ms（1920×1080，含 `buildPrim` 轮廓展开） |
| 同位置两层 50% 叠加 | 单层 R=255 → 双层 R=191（线性叠加，绕向统一后没有互相抵消） |

边界：这不是通用 SVG 渲染器 —— 只认 path 的 `d`，不支持 `<use>` / 渐变 / 滤镜 / 文字 / `transform` 属性。`Prim` 目前每帧把点展开成绝对坐标，所以图标数量极大时（数千个）`buildPrim` 会变成瓶颈，后续可改成 `Prim` 直接持有 `PathRef` + 偏移、光栅时再加。

## 位图与九宫格

图片也走同一条链路：**解码 → 预乘 BGRA → `drawImage` 指令 → 光栅时采样并混合**。区别只是"形状从哪来"——图标来自 path，图片来自像素。

为什么自己写 PNG 解码：零依赖是硬约束，接 WIC 就等于把内核绑到 Windows。所以 `src/image/inflate.cpp` 是一个完整 DEFLATE 解码器（存/固定/动态三种块、canonical Huffman、长度-距离表），`png.cpp` 在其上做 chunk 解析、反滤波（None/Sub/Up/Average/Paeth）、调色板与 tRNS 透明键，输出直接是预乘 BGRA —— 后续所有混合都不必再关心 alpha 语义。

```cpp
nui::ImageRef img = nui::png::decodePng(bytes, size);   // 失败返回 nullptr，原因在 png::lastError()
auto* view = new nui::Image(img, parent);
view->setFit(nui::ImageFit::Contain);                   // Original / Stretch / Contain / Cover / NinePatch
view->setFixedSize(Size(240, 160));
```

三种采样路径按"要不要插值"分派：1:1 命中时逐行 `memcpy` 式拷贝（连 alpha 混合都省掉）；放大或非整数缩放走最近邻（`setSmooth(false)`，像素画放大用）或双线性；双线性是 16.16 定点步长 + 8 位权重，**在预乘空间插值**，所以透明边缘不会渗出黑边。

九宫格是 `NinePatch` 模式：`setNinePatch(l, t, r, b)` 给源图四条边宽（源像素），四角按原尺寸绘制，四边单向拉伸，中心双向拉伸。目标比两个角还窄时，中间那列/行直接跳过而不是算出负宽度。

实测（`nakedui_bench` 的 `P4 位图` 段）：

| 项目 | 结果 |
|---|---|
| 解码 400×240 PNG（375 KB 像素） | **0.66–1.04 ms**（≈360–570 MB/s，含 inflate + 反滤波 + 预乘转换） |
| 8×8 图逐像素校验 | OK（解预乘回直通色，最大误差 1 LSB） |
| 1024² → 1024² 1:1 | **0.177 ms**（约 5.9 GB/s，纯写带宽） |
| 1024² → 1920×1080 双线性 | 1.600 ms |
| 1024² → 1920×1080 最近邻 | 0.324 ms |
| 1024² → 480×270 双线性 | 0.681 ms |

边界：只做 PNG（1/2/4 位深与 Adam7 隔行显式报错返回 nullptr）；JPEG/WebP 若要支持，由平台层解码后塞进同一个 `ImageData` 即可，内核不需要知道格式。缩放是"一次采样"而不是 mipmap，所以**大图缩小到很小时会有摩尔纹**——需要更高质量就该由调用方预生成小尺寸图（加载期做一次，不占每帧预算）。
## 表单控件（勾选 / 单选 / 下拉）

三个控件共用一套思路：**状态在自己身上，外观全从 `CheckStyle` / `ComboStyle` 解析**，`paint` 只读字段。

```cpp
auto* cb = new CheckBox("自动保存", panel);
cb->setChecked(true);
cb->toggled.connect([](bool on) { /* ... */ });

auto* tri = new CheckBox("三态", panel);
tri->setTristate(true);
tri->setIndeterminate(true);      // 空 → 勾 → 半选 → 空

// 单选框按「同一个父控件」自动分组：要两组就各包一个 Panel
auto* r1 = new RadioButton("线性", panel);
auto* r2 = new RadioButton("角度", panel);

auto* combo = new ComboBox(panel);
combo->setItems({"暗色 · 现代", "暗色 · 工业", "浅色 · 高对比"});
combo->setCurrentIndex(0);
combo->currentIndexChanged.connect([combo](int) { use(combo->currentText()); });
```

**勾选框不是两张图**。方框是 `fillRoundRect` + `strokeRoundRect`，勾是内置 `IconId::Check` 的 SVG 几何，靠 `fillPath` 着色；勾选进度 `checkT_` 是一条 0→1 的 tween，`paintMark` 按进度决定画勾还是画半选横杠。切主题只换颜色，几何一份。

**单选框靠复用**。`RadioButton : CheckBox` 只重写两处 —— `paintMark()` 画圆点、`activate()` 在设为选中后清掉同父的其他单选框。键盘 Space、焦点环、禁用态、hover tween 全部继承，没有第二份逻辑。

**下拉框的关键是浮层**。按钮自身不画列表，`openPopup()` 造一个 `ComboPopup` 交给 `Window::addOverlay()`：浮层画在主树之上、命中优先、不参与布局。位置由 `placeOverlay()` 算，下方放不下就翻到按钮上方（箭头同时翻向）。

一个实测出来的坑：浮层开着时点 ComboBox 自己，`DismissOnOutsideClick` 会先在按下阶段关掉浮层，接着 `mouseReleaseEvent` 又把它开回来 —— 看起来「点了没反应」。修法是在浮层被外部关掉的那一刻记时间戳，250 ms 内的 release 不再重开。

| 项目 | 实测（1920×1080，单线程，预热后） |
|---|---|
| `resolveCheck` | 0.0024 µs/次 |
| `resolveCombo` | 0.0030 µs/次 |
| 200 个勾选框 录制 | 0.031 ms/帧（667 条指令，0.2 µs/个） |
| 200 个勾选框 光栅 | 1.222 ms/帧（含 200 段文字与 200 个圆角遮罩） |
| 下拉浮层 20 行 录制 / 光栅 | 0.002 ms / 0.068 ms |
## 滚动视图

`ScrollArea` 是「视口 + 一个内容控件」的单内容滚动容器，内核侧只做三件事：

1. **平移**：`childOffset()` 返回 `(-scrollX, -scrollY)`，只影响「画到哪 / 点到哪 / 脏区在哪」，**不改任何子控件的 geometry**——所以滚动一帧不触发任何重排，只是两个整数变了。
2. **裁剪**：绘制时把 canvas 裁到视口，再按平移量整体位移。
3. **不录视口外**：`paintTreeCulled(canvas, cull)` 里，与 `cull` 不相交的子控件**连同整棵子树一条指令都不产生**。这是滚动能撑住大列表的真正原因——省的不是像素，是指令录制。

```
ScrollArea::paintTreeCulled()
  clip(viewport ∩ cull)
  translate(-scrollX, -scrollY)
  content->paintTreeCulled(contentCull)   // 视口外的行直接 continue，不递归
  再画滚动条（自绘，不占布局）
```

cull 下传到子控件前必须换算到子控件坐标系（`cull.translated(-childGeo)`），否则子控件拿自己的本地 rect 跟父坐标系的 cull 比，滚过第一屏就会全判"不可见"。

## 滚动条（v1.35）

滚动条归 `ScrollView` 本体，派生控件（`ScrollArea` / `TableView` / `VirtualList`）只负责回答"内容有多大"（`contentSize()`）。三件事拆开：

| 维度 | 取值 | 说明 |
|---|---|---|
| 策略 | `BarPolicy::AsNeeded` / `AlwaysOn` / `AlwaysOff` | 按需 / 常显 / 关闭；`AsNeeded` 用**未扣条的整幅**跟内容比，条子永远挤不掉 |
| 摆放 | `BarPlacement::Reserved` / `Overlay` | 预留（占一条边，视口变窄）或浮层（压在最外一圈内容上） |
| 粗细 | `setBarThickness(4, 9)` | 静止 4dp 细条、光标进边缘带才 130ms 插值到 9dp 并抬亮 |

**"始终显示"的正确含义**：窗口缩小时容不下内容，条子仍在**窗口内**可见——靠 `Reserved` 把那条边让出去（`viewport()` 扣 `barWidth()+barMargin()`），条子画在控件自己的矩形里，不会被内容宽度挤出可视区。以前 `TableView` 里那句"浮层就常亮横条"的 `updateScrollBars()` 会把调用方设的 `AlwaysOn` 覆盖回 `AsNeeded`，已删。

**平时窄、悬停加宽的坐标一致性**：`Reserved` 下预留格子恒为 9dp（`barReserveThickness()`），只让**绘制**粗细在 4↔9dp 之间插值并居中——所以加宽时视口不会每帧抖、内容不重排。`Overlay` 下静止态 reveal≤0.02 一条都不画，且隐藏期不抢鼠标点击。

**捕捉带比滑块宽得多**：`Bar::zone = max(barHitThickness, barWidth+6dp, 12dp)`。画得细（静止 4dp）但抓得宽，默认 `setBarHitThickness(20)`——4dp 的条子按 20dp 的整条边缘带命中，往内偏 15dp 也能压住；这个宽度只影响命中，不影响绘制，也不改视口。滑块抓取区同样按整条带算（只保留 thumb 的上下范围），否则细条只有几个像素宽，抓不住。

**命中区怎么进得来**：边缘带常常压在格内容（按钮 / 勾选 / 徽标）上面，走正常派发会被它们先吃掉。于是 `Widget::observePointerMove()` 是一条旁听通道——窗口在每次移动时沿"窗口 → 目标控件"链逐个回调，`ScrollView` 在这里判 `hitBarZone()` 并推进显形动画；条子真显形后 `childAt()` 再把边缘带接管回来（等价于 Qt 里滚动条是独立子控件）。`TableView` 覆盖了 `childAt()`，把**表头那一段**还给"拖列宽"，否则末列的右边界永远拖不动。

实测（`nakedui_bench` 的 `scroll` 段）：视口 900×600、500 行、行高 34px。

| | 录制指令数 | 录制阶段耗时 |
|---|---|---|
| 不做视口裁剪（整棵树） | 1000 条 | 0.164 ms |
| `ScrollArea` 视口裁剪 | **39 条** | **0.004 ms** |

滚动位置在顶部/中间/底部时指令数都是 39 条——说明代价只跟视口大小有关，跟内容总长无关。

**代价与边界**：因为平移量变了，视口内那十几行的 Prim 哈希每帧都会重建，用的是"重录少量"换"不建持久图层"；per-widget 图层缓存 v0.8 已提供（`setLayered(true)`），但要按控件 opt-in、且半露的控件不走建层路径，滚动场景反而先别开。滚动是瞬时的，尚无惯性/平滑动画。`ScrollArea` 适合"一整块内容"（表单、画布）；**上万行这种量级要用 `VirtualList`**，否则光是建控件就卡死了。

## 虚拟列表

`ScrollArea` 只解决"画多少"，不解决"建多少"——行还是全部存在的。上万行时真正的瓶颈是控件对象本身（构造、布局、析构、内存）。`VirtualList` 解决的是这一层：

| 机制 | 做法 |
|---|---|
| 控件池 | 常驻控件数 = 视口行数 + `overscan`，滚动时**复用**，不新建也不销毁 |
| 位置回收 | 池控件按"视口槽位"排，滚过一行就把最上面那个控件改绑成新露出的那一行 |
| 行定位 | 统一行高时 O(1) 除法；变高行建前缀和，O(log n) 二分 |
| 重绑通知 | 复用前先给旧行补一次 `leaveEvent()`，避免悬停高亮粘在换了数据的那一行上 |

```cpp
auto* list = new VirtualList(parent);
list->setRowHeight(34);            // 统一行高（默认路径，100 万行也不建表）
list->setOverscan(1);              // 视口上下各多绑 1 行
list->setItemCount(50000);
list->setItemFactory([list]() { return new MyRow(list); });        // 造空行
list->setItemBinder([](Widget* w, int i) {                          // 灌数据
    static_cast<MyRow*>(w)->setIndex(i);
});
list->itemClicked.connect([](int i) { /* 点中第 i 行 */ });
```

行控件是列表的子控件（所有权归列表，列表亡则行亡），但它们的位置在**内容坐标系**里，位移照样由 `childOffset()` 给出——所以滚动一帧依旧只是改两个整数，只有跨行时才重绑 1 个控件。

实测（`nakedui_bench` 的 `virtual` 段，视口 900×600、行高 34px、overscan 2）：

| 总行数 | 建表/建控件 | 池大小 | 绑定行数 | 指令数 | 一帧录制 |
|---|---|---|---|---|---|
| 1,000 | 0.004 ms | 20 | 20 | 39 | 0.0029 ms |
| 100,000 | 0.000 ms | 20 | 20 | 39 | 0.0029 ms |
| 1,000,000 | 0.000 ms | 20 | 20 | 39 | 0.0029 ms |

三个数量级的耗时完全一样——这才是"虚拟化"该有的样子。对照同样行数的真实控件（`ScrollArea` + 两万个行控件）：**建 2.6 ms、常驻 20000 个控件、全树录制 40000 条指令 / 10.3 ms**。

其他实测：

- 连续滚 40px × 300 次（100 万行）：**0.003 ms/步**，池稳定在 20–23 个，指令 41 条
- 变高行（10 万行，行高 26–50px 循环）：前缀和建表 **0.23 ms**，滚动定位靠二分，绘制行数与统一行高时相同

**边界**：暂无惯性/平滑滚动、暂无横向滚动演示、暂无"行内动画"（复用行会把动画状态一起复用，需要自己在 binder 里重置）、嵌套虚拟列表未验证。行高变了必须重新 `setRowHeight*`，否则 `setItemCount` 时不会重算。

## 表格 TableView（v1.32）

`TableView : ScrollView`，和 `VirtualList` 的分工正相反：**行是数据，不是控件**。一帧只问 Model 要可见那几格的文字，画完就扔，5 万行 × 6 列也还是 0 个常驻子控件。

三条决策已经定死（不要再重新论证）：

1. **数据模型独立成层**：只认 `TableModel`，换数据源不改 View 一行
2. **默认固定行高**：行 i 的位置 = `i * rowH`，可见区间 O(1)；自动行高是可选开关
3. **单元格不建控件**：默认委托直接画，只有进入编辑态才建那一个 `LineEdit`

### 数据层

```cpp
class TableModel {                              // 只读 + 变更通知
    int rowCount() const = 0;
    int columnCount() const = 0;
    std::string_view cellText(int row, int col) const;      // 返 view，避免每帧堆分配
    void cellPaint(int row, int col, Canvas&, const Rect&, const CellState&);  // 整格接管
    int  cellAlign(int row, int col) const;                 // AlignLeft|AlignVCenter
    std::string_view headerText(int col) const;
    void cellLayout(int row, int col, const CellMetrics&, CellLayout& out) const; // 格内部件
    bool setCellText(int row, int col, std::string text);   // 默认 false = 只读
    bool rowMatches(int row, const TableFilter& f) const;   // 值集合筛选
    Signal<> changed;                                       // 整表失效
    Signal<int,int> cellChanged;                            // 只脏这一格
};

class SortableTableModel { bool sortByColumn(int col, SortOrder order, const CellComparator* cmp); };
class FilterValueProvider { /* filterValues / columnFilter / applyColumnFilter / applyColumnNone */ };
```

内置实现：`VectorTableModel`（`vector<string>` 后端，排序走 `order_` 置换表，`None` 回导入顺序）、`FilterTableModel`（筛选代理，夹在 View 与源 Model 之间，行号用 `sourceRow/displayRowOf` 双向映射）。

### 排序

```cpp
enum class SortOrder { None, Ascending, Descending };          // sort.h
enum class SortAlgorithm { Stable, Merge, Quick, Heap, Shell, Insertion, Selection, Bubble };

bool sortRowsByColumn(std::vector<int>& rows, const TableModel& model, int col,
                      const CellComparator& cmp, SortOrder order,
                      SortAlgorithm algo = SortAlgorithm::Stable);
```

- 点表头三态：**升 → 降 → 取消（回原始顺序）**，结果发 `sortChanged(col, order)`
- 比较器可换：`setSortComparator(shared_ptr<const CellComparator>)`；内置 `Text / Number / Smart`
- 算法全自实现，进算法前**只取一次 key**（数值列抽 `vector<double>`），相等按行号兜底保证可复现
- 半列数字半列文本时 `SmartComparator` 不满足传递性，内置模型先用 `columnLooksNumeric()` 定整列的序

### 筛选

```cpp
proxy->setColumnFilter(col, values);   // 即时重扫
proxy->buildValueIndex(-1);            // 导入后建一次，之后点漏斗零等待
proxy->uniqueValues(col, /*cascade=*/true);
```

- 值索引常驻、按列懒建，排序/改筛选不作废；行数变化自动失效，同规模重载要 `invalidateValueIndex()`
- 级联候选：只统计"其它列仍通过"的行，本列条件不计入（否则越筛越选不回来）
- 点表头漏斗弹 `FilterPanel`：普通勾选**点确定才写回**，「仅筛选此项」「清除筛选」立即生效；搜索后确定按搜索结果那批值筛
- 勾选全空 = 这列一个值都不允许（0 行），不是"不筛"

### 视图接口速查

| 分组 | 接口 |
|---|---|
| 模型 | `setModel / model` |
| 度量 | `setRowHeight / rowHeight`、`setColumnWidths / setColumnWidth / columnWidth / totalColumnWidth`、`columnCount` |
| 列宽模式 | `setResizeMode(col, ResizeMode)` / `setColumnResizeMode`（默认 `Interactive`）、`setStretchLastSection`（默认 false）、`setMinimumSectionSize`、`setMaximumSectionSize`（-1 不设）、`setResizeContentsPrecision`、`resizeSections()` |
| 列宽 | `setMinimumColumnWidth`（默认 24，等同 `setMinimumSectionSize`）、`autoFitWidth / autoFitColumn`（双击表头边界，按 `resizeContentsPrecision` 决定量哪些行） |
| 表头 | `setHeaderVisible / headerHeight`、`setSortIndicator / clearSortIndicator / sortColumn / sortAscending`、`setClickSortEnabled`、`setFilterEnabled`、`setColumnFiltered` |
| 行高 | `setAutoRowHeight / setAutoRowHeightLimit`（默认 5000）、`rowHeightAt` |
| 对齐 | `setColumnAlignment / columnAlignment / clearColumnAlignments`、`setCellWrap` |
| 选择 | `setSelectionMode(None\|SingleRow\|Range)`、`selectRow / selectedRow`、`selectRange / selection / isCellSelected` |
| 编辑 | `setEditable / beginEdit / commitEdit / cancelEdit / isEditing / editRow / editColumn` |
| 查找 | `findNext / replaceAt / replaceAll` |
| 几何 | `rowRect / cellRect / rowIndexAt / columnIndexAt / firstVisibleRow / lastVisibleRow / firstVisibleColumn / lastVisibleColumn / contentSize` |
| 诊断 | `paintedRows / paintedCells / layoutNodes / liveChildren`（验收"常驻控件 0"就看这些） |
| 信号 | `rowSelected / rowClicked / headerClicked / sortChanged / columnResized / rangeChanged / editStarted / editCommitted / filterClicked / cellPartClicked` |

列宽语义**照抄 `QHeaderView`**（v1.35 起，同名同义）：

| `ResizeMode` | 谁改 | 备注 |
|---|---|---|
| `Interactive`（默认） | 用户拖边界，代码 `setColumnWidth` | 尺寸持久；`minimumSectionSize` 一直守、`maximumSectionSize` 也守 |
| `Fixed` | 只有代码 | 用户拖不动，连 `SizeWE` 光标都不给 |
| `Stretch` | 没人能改 | 自动填满剩余宽度；忽略 `setColumnWidth` 与最大宽限制 |
| `ResizeToContents` | 没人能改 | 按内容最优，`resizeContentsPrecision` 决定采几行样本 |

拖边界的语义也跟着改了：**只改被拖那一列，右侧整体平移，总宽会变**（以前是"左加右减、总宽不变"的 Excel 分割线语义，已废）。`stretchLastSection` 为 true 时覆盖末列自己的模式（`QTreeView` 的横向表头默认 true，`QTableView` 不设；这里默认 false，gallery 的表格卡显式打开）。

老接口 `setColumnStretch(None|LastColumn|Proportional)` 降级成兼容映射：`None` → 全 `Interactive` 不铺末列、`LastColumn` → `setStretchLastSection(true)`、`Proportional` → 全 `Stretch`；`columnStretch()` 由模式反推，旧代码不用改。

### 格内部件与滚动条

- 一格里的勾选框 / 按钮 / 徽标不建控件，走 `CellLayout`（定容 24 节点的布局小树，容器可嵌套），点击由 `cellPartActivated` 回给 Model
- 滚动条默认**浮层 + 按需**：不占视口、半透明压在内容上，静止态一条都不画（`reveal≤0.02`），光标压到边缘带才 130ms 淡入并加宽到 9dp；隐藏期不抢点击，显形后边缘带才接管命中（表头那一段除外，留给拖列宽）。需要"常驻预留"就 `setBarPlacement(BarPlacement::Reserved)`

### 实测（104 万行）

| 场景 | 数字 |
|---|---|
| 录制一帧 | 0.015–0.023 ms（画 17–18 行，常驻控件 0） |
| 真滚一行 | 0.194 ms / 帧 |
| 筛选重扫（值集合） | 16–24 ms（一次性） |
| 值索引构建（长文本列，840 个唯一值） | 153 ms（建一次常驻） |
| 数值列归并排序 | 109 ms |
| 自动列宽（7 列 × 200 行） | 0.78 ms |

架构、坑表与逐版本记录见 [`docs/DEVELOPMENT.md`](docs/DEVELOPMENT.md) §4.4–§4.7；下一步做什么见 [`docs/HANDOFF.md`](docs/HANDOFF.md)。

## 标签页 TabWidget（v1.33）

标签条是**画出来的**，页面是**真控件**——这两句话定了它的全部行为。

```cpp
auto* tabs = new TabWidget(parent);
tabs->addTab("概览", makeOverviewPage(tabs));
tabs->addTab("输入", makeInputPage(tabs));
tabs->setTabIcon(1, IconId::File);
tabs->setTabsClosable(true);
tabs->currentChanged.connect([](int i) { /* 当前页变了 */ });
tabs->tabCloseRequested.connect([tabs](int i) {
    if (Widget* page = tabs->removeTab(i)) delete page;   // removeTab 把所有权还给你
});
```

- **标签不建控件**：一个标签 = 一次绘制 + 一个矩形命中。100 个标签也是 100 个 `Rect`，不是 100 个 `Button`，没有 100 条 hover 动画在跑
- **页面不销毁**：切页只 `setVisible`，页里的输入框内容、滚动位置、勾选状态原样留着（非当前页整棵子树连绘制指令都不录）
- **宽度三档退化**：自然宽 → 保 `minTabWidth` 下限后等比铺满 → 连下限都放不下就排到不能排为止，后面宽度记 0（不画、不可点，键盘仍可达）
- **选中态是一根 accent 短线 + 文字提亮**，不铺整块底色——标签条与页面同色调时铺色会脏
- 键盘 `←/→/Home/End` + `Ctrl+Tab`（回绕、自动跳过禁用标签）；关闭叉扣在标签矩形内，命中先判叉再判标签

设计与坑表见 [`docs/DEVELOPMENT.md`](docs/DEVELOPMENT.md) §4.8。

## 进度条与开关（v1.34）

一个只管"报进度"，一个只管"二选一"。

```cpp
auto* bar = new ProgressBar(parent);
bar->setValue(42);            // 0..100，自动夹进 range
bar->setTextVisible(true);    // 条尾显示 "42%"
bar->setIndeterminate(true);  // 不确定态：45° 滚动条纹，进度值被忽略

auto* sw = new Switch("自动更新", parent);
sw->setChecked(true);         // 程序设置：静默落位，不发信号
sw->toggled.connect([](bool on) { /* 只有用户操作才到这里 */ });
```

- **进度条是输出控件**：不吃鼠标、不进焦点链、没有 `valueChanged`；动画帧只在不确定态挂上，确定态零成本
- 填充段用"裁到轨道圆角里再铺矩形"，很窄的进度也不必自己算末端圆角；条纹斜移量取条高，改厚度不改变斜度
- **开关与勾选框同语义不同外形**：`setChecked` 静默、`toggle()/点击/Space` 播 140ms 动画并发 `toggled`；开态靠"滑块位置 + 轨道染色"两个信号，禁用态滑块留在原位只转暗

设计与坑表见 [`docs/DEVELOPMENT.md`](docs/DEVELOPMENT.md) §4.10。

## 数字输入 SpinBox（v1.36）

数值恒在 `[min, max]` 里，文本只是它的一个视图。

```cpp
auto* sp = new SpinBox(parent);
sp->setRange(1, 500);
sp->setPrefix("L=");
sp->setSuffix(" mm");        // 文本 = 前缀 + 数字 + 后缀
sp->setValue(120);           // 与 QSpinBox 一致：程序设值也发 valueChanged
sp->setSingleStep(5);        // 箭头/↑↓ 走一步
sp->setPageStep(20);         // PgUp/PgDn 走一页
sp->valueChanged.connect([](int v) { /* 值变了 */ });
```

- **内部是一个真 `LineEdit`**：IME、选区、撤销、双击选词全部复用，`SpinBox::acceptsFocus()` 返回 `false`，焦点落在内部编辑框上（`editor()` 可拿到）
- **点进去选中数字段**：只把 `[前缀长度, 前缀+数字长度)` 选中，前后缀原样留着。否则光标停在后缀里打字会得到 `"120 mm9"` 这种非法串，提交只能整串退回——手感就是"点了打字没反应"
- **非法输入退回上一个有效值**：回车或失焦提交时解析失败（缺前缀、非数字、整串没吃完），不回写值、把文本还原；超范围提交会被夹到边界再规范化
- `setKeyboardTracking(true)`（默认）时，输入过程中解析出的数只要在范围内就实时改值；`setWrapping(true)` 按 `range` 长度取模回绕；`setAccelerated(true)` 按住箭头 400ms 后 60ms 连发、越按越快
- 箭头列 `18dp` 宽、三档符号 `UpDownArrows / PlusMinus / NoButtons`；`fieldRect()/buttonColumnRect()/upButtonRect()/downButtonRect()` 都公开，测试和自定义绘制都用得上

## 分隔器 Splitter（v1.36）

尺寸存"份额"而不是像素，这是它唯一需要解释的设计。

```cpp
auto* sp = new Splitter(Splitter::Orientation::Horizontal, parent);
sp->addWidget(new TreePane(sp));     // 接管所有权，setParent(this)
sp->addWidget(new EditorPane(sp));
sp->setHandleWidth(6);               // 握把宽（逻辑像素）
sp->setSizes({220, 520, 260});       // 初值：按当前可用宽换算成份额
sp->splitterMoved.connect([](int i) { /* 第 i 个握把被拖动 */ });
```

- **拖动只挪相邻两格、总长守恒**：夹取范围 `lo = minA`、`hi = total - minB`，两格最小都按子控件 `minimumSizeHint` 取（`setChildrenCollapsible(true)` 时最小为 0）
- **份额制**：`weights_`（double）记比例，每次 `relayout` 按 `round(avail * cumWeight)` 重算像素。按像素反复乘比例会在窗口来回缩放时攒下 1–2px 的累计误差，份额制不会
- 握把是画出来的三颗 `dp(3)` 圆点（间距 `dp(6)`），热态换 `controlHover` 底 + `textSecondary` 点，不建控件；`handleRect(i)/handleAt(pos)` 供测试与自定义命中
- **握把底色可关**：`setHandleBackgroundVisible(false)` 只留三颗点，分隔条与两侧面板同底色（默认 `true`，保持老观感）。三颗点、命中范围、`handleRect` 都不受影响
- 竖向用同一个类：`Orientation::Vertical` 时分隔条横向铺开

## 交互细节（v1.37）

这一版没有新控件，全是"看着不对"的手感问题，改动都不大但每一条都有坑。

- **焦点环要自己跟着子控件走**：`SpinBox` 的绘制里读 `edit_->hasFocus()`，但焦点变化只会把内部 `LineEdit` 标脏，父控件不重画 —— 表现为"点进去没框，鼠标一移开才补上"。修法是 `SpinField::focusInEvent/focusOutEvent` 里 `parent()->update()`。凡是"父控件画焦点环、焦点在子控件上"的组合都要显式转发一次
- **表头漏斗悬停**：表头原本一个 hover 态都没有。`headerHoverCol_` 记住鼠标停在哪一列的漏斗上（`filterIconAt()` 的判定与点击同源，所以"能点中"就等于"能悬停"），只重画表头带 `Rect(0, 0, w, headerHeight())`；漏斗垫一层 `dp(4)` 圆角底、图标从 `textSecondary` 提到 `textPrimary`。悬停底是"往内缩的矩形往外扩"，用 `Rect::fromLTRB` 显式给四边，别用 `adjusted`（它按"往里收"解释，负值是整体平移）
- **筛选面板按钮悬停**：原来只有按下态，且工具行里写死 `i == 2` 恒为 hover（"清除筛选"永远亮着）。现在 `hoverTool_ / hoverFooter_` 统一由 `mouseMoveEvent` 算、`leaveEvent` 清，按钮与「仅筛选此项」都给 `Hand` 光标
- **有色分栏块不要描边**：`Panel` 的主题边框是给卡片用的 1px 细线，套在纯色块上就是一圈黑边。`Panel` 本来就支持"边框色 alpha=0 就整条跳过"，所以 `setBorderColor(Color(0,0,0,0))` 就是**只填充不描边**，不需要额外的 `setBorderVisible`

设计与坑表见 [`docs/DEVELOPMENT.md`](docs/DEVELOPMENT.md) §4.11。

## 工具条 Toolbar（v1.38）

三种取舍，和 `TabWidget` / `TableView` 是同一套思路：

1. **按钮不建控件** —— 一个按钮 = 一次绘制 + 一个矩形命中。50 个按钮是 50 个 `Rect`，不是 50 个 `Button` 实例；
2. **能放真控件** —— `addWidget()` 挂进去的是真控件（搜索框、下拉框），照常吃鼠标、走自己的 paint 与焦点，工具条只负责摆位置；
3. **溢出归自己管** —— 宽度不够时末尾的按钮收进「»」，点它用菜单列出来（Qt 的 extension button 就是这个语义），而不是把整条横向滚动。

```cpp
auto* tb = new Toolbar(Toolbar::Orientation::Horizontal, card);
tb->setButtonStyle(Toolbar::ButtonStyle::TextBesideIcon);
tb->addButton(1, "新建", IconId::Plus, "新建文件");
tb->addToggle(2, "网格", IconId::Grid, "显示网格");
tb->addSeparator();
tb->addDropDown(6, "导出", IconId::Folder, {{1, "导出 PNG"}, {2, "导出 PDF"}, {3, "导出 SVG"}});
tb->addSpacer();                       // 弹性空白：后面的项顶到右端
tb->addButton(9, "设置", IconId::Menu);
tb->clicked.connect([](int id) { /* QAction::triggered */ });
tb->toggled.connect([](int id, bool on) { });
tb->menuTriggered.connect([](int itemId, int menuId) { });
```

- **`ButtonStyle` 对齐 `QToolBar::ToolButtonStyle`**：`IconOnly / TextOnly / TextUnderIcon / TextBesideIcon`，`setIconSize/setItemHeight/setFontSize` 传 0 表示跟随 style
- **溢出只有一条正确算法**：先按"全部放得下"算一遍；放不下才把「»」的宽度预留出来再排一次。顺序反了，预留的按钮会盖住最后一项。收缩时从末尾往前丢，且**先丢尾部 Spacer**（它不占信息量）
- **`sizeHint()` 报"全放得下的宽"**（与 `QToolBar` 一致），所以工具条自己不会因为容器窄而变窄——要看到「»」必须由外部布局限宽（`GridLayout::setColumnWidth` 之类）
- **自动换行与溢出共存**：`setWrapEnabled(true)` 后主轴装不下就往侧面换一行（横向条往下、竖向条往右），**换到高度用完还没放下，才把剩下的收进「»」**，且「»」贴在被截断那一行的末端。换行要高度，所以 `setPreferredRows(2)` 让 `sizeHint` 报两行高（外层才肯给空间），`setMaxRows(n)` 封顶（0 = 高度够几行就几行），`rows()` 读当前实际用了几行。行数只够一行时算法与不换行完全一致
- **布局缓存键要带高**：缓存只盯宽度时，`setItemHeight` / `TextUnderIcon` 让高度变了但 y 与高度不重算，表现为文字被底板边缘切掉。`cachedWidth_ + cachedHeight_` 两个都记
- **下拉菜单锚到"这一格"**：`Menu::popupAt(owner, anchorRect, items)` 收的是一块窗口客户区矩形，用 `itemRect(i)`（溢出时 `overflowRect()`）拼出来。拿整条当锚点的话，1600 宽的条会把菜单弹到最左边
- **单项 tooltip 要自己叫一次**：`Window::scheduleToolTip()` 只在"命中控件变了"时排气泡，同一条工具条内部换项不会重排，所以 `hovered_` 一变就 `window()->refreshToolTip()`
- **键盘**：`←/→`（竖条 `↑/↓`）走项、跳过分隔条与收起项，`Enter/Space` 触发；键盘一动就 `setFocusVisible(true)`，焦点环只框当前项
- `itemRect/dropDownArrowRect/overflowRect/itemAt/isOverflowing/hiddenCount` 供测试与自定义命中

设计与坑表见 [`docs/DEVELOPMENT.md`](docs/DEVELOPMENT.md) §4.13。

## 功能区 Ribbon（v1.39 → v1.40）

档位比 `Toolbar` 高一层：**页签条 + 页面 + 分组 + 大/小项**。分层照 PipeUI（Qt 版）的语义拆，但绘制全部重写：

1. **页签条自绘** —— 与 `TabWidget` 同一套（矩形命中），不建 N 个 `Button`；选中态是底部强调线，未选中悬停是**一条灰线**（不铺整块底色）；
2. **页面是真控件** —— 每页一个 `RibbonPage`，切页只 `setVisible`，页内状态（选中、真控件位置）原样保留；
3. **分组不是控件** —— 一段绘制 + 一个矩形，组标题贴底边，右下角可选 dialog launcher；
4. **项也不是控件** —— 大项（图标在上、文字在下，独占一列）与小项（图标在左，一列两行）都是"画一次 + 一个矩形"，只有 `addWidget()` 挂的是真控件。

```cpp
auto* bar = new RibbonBar(card);
RibbonPage* home = bar->addPage("开始", IconId::Grid);
const int gFile = home->addGroup("文件");
home->addLargeButton(gFile, 1, "新建", IconId::Plus, "新建图纸");
home->addLargeButton(gFile, 2, "打开", IconId::Folder);
const int gClip = home->addGroup("剪贴板");
home->addSmallButton(gClip, 3, "粘贴", IconId::File);
home->addSmallToggle(gClip, 7, "网格", IconId::Eye, "显示网格");
home->addSeparator(gClip);
home->setGroupDialogLauncher(gClip, true);
home->clicked.connect([](int id) { });
home->toggled.connect([](int id, bool on) { });
bar->currentChanged.connect([](int index) { });

// v1.40：密度 / 溢出策略 / Quick Access / 画廊
bar->setDensity(RibbonDensity::Compact);                       // Loose / Normal / Compact
bar->setOverflowMode(RibbonOverflowMode::ScrollCompact);       // AutoCollapse / ScrollCompact
bar->addQuickAccess(1, IconId::Save, "保存");
bar->quickAccessClicked.connect([](int id) { });
std::vector<RibbonGalleryEntry> lines;
for (const char* name : {"线型 1", "线型 2", "线型 3", "线型 4"})
    lines.push_back(RibbonGalleryEntry{200, name, IconId::Layers, "线型", false});
home->addGallery(gClip, lines, 0, 3);   // 第三个参数 0 = 首屏按密度自动，第四个 = 弹层列数
```

- **几何口径**：页高 = `pageHeight`（默认 70）= 项区 `contentHeight` 50 + 底部组标题条 `titleHeight` 14 + 上下呼吸；项区在"页高 − 标题条"里居中。小项行数由项区高反推：`rows = (contentHeight + itemGap) / (smallRowH + itemGap)`，默认 2 行
- **组内按列摆**：大项独占一整列（宽 `largeW`），小项在列内往下堆、堆满 `rows` 换列，组宽 = 左右 `groupPadX` + 内容宽；组与组之间只画一根 divider
- **溢出两种策略**（`RibbonOverflowMode`）：
  - `AutoCollapse`（默认，Office 的语义）：先**从末尾往前把整组折成"组名按钮"**（整字竖排、宽 `compactGroupW`），放不下才把「`»`」的宽从预算里扣掉再数一遍、**从末尾整组收起**。点「」弹菜单，按组分段（`组名 · 项名` + 分隔线）
  - `ScrollCompact`：组一律单行、大项退化成小项、不折叠；超宽时左右各出一个箭头（点一次翻半屏）+ 滚轮横滚，`scrollOffset` 夹在 `[0, contentWidth-w]`
- **组折叠**（PipeUI B-01 / B-06）：双击组标题 = 手动折叠整组；折叠后的"组名按钮"单击开**组面板**（`RibbonChipPopup`，必要时分节、按 `columns` 排网格），双击恢复；悬停画"从中间向两边展开"的下划线。`setGroupCollapsed / isGroupCollapsed / isGroupAutoCollapsed / collapseAllGroups`
- **密度三档**（`RibbonDensity`，进 `resolveRibbon(theme, density)`，成为度量的唯一来源）：`Loose` 3 行（页高 104）、`Normal` 2 行（70，与 v1.39 数值完全一致）、`Compact` 1 行且不画组标题（46、大项按小项排）。行数仍从 `contentHeight` 反推，所以显式改 `style.contentHeight` 也认
- **Quick Access**：贴在页签条右端，纯图标，`addQuickAccess(id, icon, tooltip, checked)`；点击只发 `quickAccessClicked(id)`，勾选由 `setQuickAccessChecked` 外部维护（`quickAccessToggled` 已删，避免和"外部状态"打架）
- **画廊**（`Kind::Gallery`）：首屏固定 2 列 × 至多 `rows` 行（`visibleItems` 可覆盖），条目超出时右侧多一个「展开」角标，点开是同一套 `RibbonChipPopup`（按 `section` 分节、`columns` 默认 4）；点首屏 chip 走 `activateEntry()`——切自己的条目态并发 `clicked(entryId)`
- **双击页签折叠整条**（Office 的语义），折叠后只留页签条，`sizeHint().h` 同步变矮
- **`sizeHint()` 报自然宽**（全部组一字排开），窄了就自己收组，不会撑破外层——要给窄由外部布局限宽
- **键盘**：`←/→`（含 Home/End）走页签，键盘一动就 `setFocusVisible(true)`，焦点环只框当前页签
- 几何查询：`groupRect / itemRect / launcherRect / overflowRect / collapsedGroupRect / galleryChipRect / galleryExpandRect / itemAt / groupAt / groupTitleAt / isOverflowing / collapsedGroupCount / contentWidth / canScroll / scrollLeftRect / scrollRightRect`

还没做（PipeUI 有、这里按版本排）：折叠动画、`SplitButton` / `DropDown` 子项、KeyTip、JSON 布局 / `RibbonLayoutOverride`、自定义模式（拖拽改布局）。

设计与坑表见 [`docs/DEVELOPMENT.md`](docs/DEVELOPMENT.md) §4.14。

## 图层缓存

`Widget::setLayered(true)` 的控件，第一次（或内容变化时）把整棵子树画进一张离屏图层，之后每帧只做一次 `blit`。三层结构：

```
DisplayListCanvas::beginLayer(id, localRect)  → 记一条 CmdType::Layer，切换局部坐标系
Renderer::prepareLayer()                      → 内容哈希比对：变了建 Prim 入队，没变标记 valid
Renderer::flushPendingLayers()                → 按层并行光栅化成像素（层之间无依赖）
Renderer::drawTile()                          → blitPremul（半透明层）/ blitOpaque（逐行 memcpy）
```

规则与边界：

- 图层**不允许嵌套**，`beginLayer` 在已入层时直接忽略（避免"层内层"的坐标系与失效传播失控）
- 只有「layered 且整个控件在视口内」才建层；半露的控件走普通路径（否则每滚一像素就得重建一层）
- 层的内存按 `layerId` 复用，`pruneLayers()` 回收连续多帧没出现的层（`layerCount` / `lastLayerBytes` 可查）
- blit 走 `blendPremultiplied` 的同一条数学路径，与直绘只在"是否重跑轮廓"上不同——实测像素差 0.08%/0.12%、最大通道差 1–2
- 建层分两段：**建 Prim 必须单线程**（要往字形图集插字形），**画像素可多线程**（只写自己的位图）。这一拆是首帧尖峰的主要解法

实测（4K 3840×2160、96 张 420×150 卡片、Release）：

| 内容 | 首帧建层 | 稳态（只 blit） | 不开图层 | 结论 |
|---|---|---|---|---|
| 简单（矩形 + 文字） | 7.6 ms | 2.30 ms | 1.81 ms | **慢 0.79×**，blit 带宽吃满 |
| 复杂（光晕 + 渐变） | 8.0 ms | 2.29 ms | 16.53 ms | **快 7.2×** |

结论很明确：**图层是"用一次拷贝换掉一次光栅化"**，只有当被缓存内容的单帧光栅化成本高于一次 blit 时才划算，所以默认关闭、按控件 opt-in。首帧要不要节流，取决于层数：并行建层下 96 层只要 8.6 ms，节流反而把成本付很多遍（见下文基准段的实测）。

## 渐变 / 圆角裁剪 / 组透明

这三样是"视觉原料"：有了它们才谈得上样式 token 与动画，否则整个库只能画纯色方块。

```cpp
// 渐变：坐标是当前画布局部坐标，录制时统一换成设备坐标
c.fillRoundRect(r, 12, Brush::linear(r, true)
                         .stop(0.f, Color::fromHex(0x3A5A96))
                         .stop(1.f, Color::fromHex(0x141A24)));
c.fillEllipse(r2, Brush::radial(PointF(cx, cy), radius));

// 圆角裁剪：子内容不溢出圆角（卡片里放列表、头像叠加）
c.save();
c.clipRoundRect(cardRect, 18);
drawChildren(c);
c.restore();

// 组透明：整段先离屏合成，再整体乘 alpha —— 内部重叠处不会互相透出
c.beginOpacity(0.55f);
c.fillEllipse(a, blue);
c.fillEllipse(b, blue);   // 与 a 重叠处亮度不变
c.endOpacity();

// 控件级等价物
card->setClipRadius(18);
panel->setOpacity(0.55f);   // 带组透明的控件自动跳过图层缓存
```

1920×1080 全屏铺满、单线程、30 次平均：

| 画法 | 耗时 | 相对纯色 |
|---|---|---|
| 单色 `fillRect` | 0.209 ms | 1.0× |
| 竖向渐变 `fillRect` | 0.297 ms | 1.42× |
| 圆角遮罩 + 单色 | 2.233 ms | 10.7×（1.07 ns/px）|
| 组透明 0.5 + 单色 | 10.943 ms | 52× |

组透明那 52× 是物理决定的：它必然要"写一遍离屏 + 读一遍 + 混合"三次全屏流量。**用它做浮层淡入淡出、卡片变暗没问题；别用它给整个窗口做整体淡入。** 圆角遮罩的 10.7× 看着吓人，但绝对值是 1.07 ns/px —— 分母那个纯色是 `memset` 级（0.1 ns/px）。

## 样式 token / 主题 / tween

控件里的颜色**不再写字面量**，全部走三级派生：`Theme`（token 表）→ `resolveXxx(theme)`（一次解析）→ `paint()` 只读字段。

```cpp
// 1) 自定义品牌：改 token 就行，控件代码零改动
Theme brand = Theme::darkModern();
brand.accent = Color::fromHex(0xFF6B3D);
brand.setDensity(Density::Compact);      // 控件高度/内边距/圆角一起缩放
brand.motionFastMs = 120;                // 全局调动画快慢
Application::instance().setTheme(brand); // 整棵树收到 notifyStyleChanged，下一帧重解析

// 2) 局部覆盖：某棵子树用另一套 token（不需要动全局）
sidePanel->setThemeOverride(Theme::darkIndustrial());
sidePanel->clearThemeOverride();         // 回到跟随全局

// 3) 控件级显式样式：优先级高于主题解析
ButtonStyle s = resolveButton(theme(), ButtonVariant::Primary);
s.radius = 999;                          // 药丸形
s.padX = 20;
okButton->setStyle(s);
okButton->clearStyle();                  // 回到跟随主题
```

内置两套官方主题：`Theme::darkModern()`（圆角、蓝主色）、`Theme::darkIndustrial()`（方角、青绿主色、等宽字体）。`checkContrast()` 可自检 WCAG 对比度，两套主题实测正文 13.59 / 11.75，次要 6.50 / 5.22，都过 AA。

动画与帧时钟是**同一条链**：`tickAll()` 推进属性动画 → 各窗口 `frameTick()` → 浮层树。

```cpp
float k = 0.f;
anim::tween(&k, 0.f, 1.f, 200, ease::outCubic())->attach(this)->start();  // attach 后每帧自动 update
anim::presets::fadeIn(widget, 260)->start();                              // 淡入
anim::presets::fadeOut(widget, 160)->onFinished([] { /* ... */ })->start();
```

按钮的 hover 过渡就是这套机制的实证：`enterEvent` 只拉起一个 `hover01_` 的 tween（0→1，90 ms），`paint()` 里做**一次** `mixColor`，状态色表本身不重算。

| 项目 | 实测（2560×1380 / 180 Hz / 20 线程） |
|---|---|
| 解析一次 `ButtonStyle` | 0.003 µs |
| 换主题重解析 1000 个按钮 | 0.003 ms（一次性，非每帧）|
| hover 混色 | 1.3 ns/次 |
| tween 队列 64 条稳态 | **0.267 µs/帧**（4.2 ns/条）|

结论很直接：**样式解析和 tween 推进都不是瓶颈，瓶颈只在像素**。所以这里的设计取向是"算一次、缓存住、换主题时整批失效"，而绝不是每帧重算样式。

## 样式函数：外观与控件解耦

`Button::paint` 只能画在自己身上。想在别处（表格单元格、自绘容器、托盘）复用这套外观，要么造一堆真控件，要么把绘制逻辑抄一遍 —— 两条路都会失控。

所以外观被抽成了自由函数：

```cpp
#include "nakedui/nakedui.h"

void MyPanel::paint(Canvas& c) {
    const Theme& t = theme();
    const auto bs = resolveButton(t, ButtonVariant::Primary);

    VisualState st;                 // 纯数据，状态由你说了算
    paintButtonVisual(c, Rect(0, 0, 96, 34), t, bs, st, "确定");

    st.hover01 = 1.f;               // 假造一个 hover 态，不需要真有鼠标停在上面
    paintButtonVisual(c, Rect(106, 0, 96, 34), t, bs, st, "悬停");
}
```

**这一段没有创建任何控件对象。** gallery 里那张「按钮 / 滑块 / 下拉」卡就是这么画出来的 —— 四个按钮、两条滑块、两个下拉，全是 `paint` 里的十几次函数调用。

三个选项由 `VisualState` 一个结构体承载，都是纯数据：`enabled` / `hovered` / `pressed` / `focused` / `hover01`（过渡系数）/ `checkT`（勾选进度）。

三条使用约定：

- 函数内**不读**控件状态（`theme()`、`isEnabled()`、`hasFocus()` 都不行），一切经参数进来
- 尺寸换算用传入 `Canvas` 的 `scaleFactor()`，与 `Widget::dp` 同一口径
- 坐标是 Canvas 当前坐标系：控件里调就是控件局部，委托里调就是单元格

这条路径让 Table、Tree、列表的单元格可以用「样式函数 + 委托」实现，**不需要给每个单元格造控件**，虚拟化不被破坏。

### 改到形状这一层

`ButtonStyle` 是 token 表，只能换肤。要换形状、加图标、加装饰，走三个可空入口：`shape` 接管底板、`decor` 追加装饰、内容槽扩图标，另外 `brush` 支持渐变。

```cpp
ButtonStyle s = resolveButton(theme(), ButtonVariant::Primary);

// 1) shape：接管底板（背景 + 边框 + 焦点环），文字仍由库里排
s.shape = makeVisualPaint([](Canvas& c, const Rect& r, const VisualState& st) {
    PathData p;
    p.beginContour();
    p.addPoint(r.x + 9, r.y);              p.addPoint(r.right(), r.y);
    p.addPoint(r.right(), r.bottom() - 9); p.addPoint(r.right() - 9, r.bottom());
    p.addPoint(r.x, r.bottom());           p.addPoint(r.x, r.y + 9);
    p.computeBounds(1);
    c.fillPath(std::make_shared<PathData>(std::move(p)), Point(0, 0), Color(0x3A, 0x7B, 0xD5));
});
paintButtonVisual(c, Rect(0, 0, 110, 34), theme(), s, st, "形状");

// 2) 画刷：渐变替代单色
ButtonStyle g = resolveButton(theme(), ButtonVariant::Primary);
g.hasBrush = true;
g.brush = Brush::linear(Rect(0, 0, 110, 34), true);
g.brush.stop(0.f, Color(0x7B, 0x5C, 0xE0)).stop(1.f, Color(0x35, 0x7B, 0xD8));

// 3) 内容槽：图标 + 文字
ButtonContent bc;
bc.text = "设置";
bc.icon = IconId::Settings;
paintButtonVisual(c, Rect(0, 0, 110, 34), theme(), s, st, bc);

// 4) decor：内容之后追加（阴影、角标、发光）
s.decor = makeVisualPaint([](Canvas& c, const Rect& r, const VisualState&) {
    c.fillEllipse(Rect(r.right() - 7, r.y - 3, 9, 9), Color(0xF2, 0x53, 0x53));
});
```

调用顺序是 **shape → 内容 → decor**。内容始终由库里画，所以换形状不会丢掉文字排布和禁用态配色；反过来，文字位置也不该让用户重算一遍。

`VisualPaint` 是「函数指针 + `void*`」而不是 `std::function`：Style 每帧按值返回、按值比较，`std::function` 会堆分配且无法比较。需要持有状态（缓存的 Path、动画相位）就实现 `VisualPainter`，把对象指针传进去，生命周期自己管。

四个入口全部可空，不设就与内置外观逐像素一致。`PanelStyle` 同样有 `shape`，`SliderStyle` / `ComboStyle` 有 `decor`。

### 任意控件都能挂装饰

Style 里的 `decor` 只管有 Style 的那几个控件。要在**任何**控件上加一层视觉——校验红框、选中高亮、序号徽标——用 `Widget::setDecorPaint`，不用继承：

```cpp
checkBox->setDecorPaint(makeVisualPaint([](Canvas& c, const Rect& r, const VisualState&) {
    c.strokeRoundRect(r, 6, Color(0xF2, 0x53, 0x53), 1);
}));
```

它画在「本控件 + 全部子控件」之后，永远在最上层；坐标系是控件局部坐标，且父级已裁剪到控件边界。拿不到 hover 状态——需要响应悬停的东西应该走控件自己的 Style。
## 文本输入与输入法

`LineEdit` 是自绘控件：光标闪烁、选区、水平滚动、`Ctrl+A/C/V/X`、`Home/End/Shift+方向` 全部内核实现，剪贴板走平台层 `platformClipboardText/SetText`。

输入法链路（Win32）：

```
WM_IME_SETCONTEXT   → 去掉 ISC_SHOWUICOMPOSITIONWINDOW（不弹系统候选窗）
WM_IME_COMPOSITION  → GCS_COMPSTR 取预输入串 → LineEdit::compositionEvent(preedit, false) → 内联绘制带下划线
                    → GCS_RESULTSTR 取上屏串 → compositionEvent(result, true) → 落进 text_
WM_CHAR             → 无 IME 时直接插入（含 surrogate 配对）
syncIme()           → 每帧按 imeCaretRect() 是否为空 ImmAssociateContext 挂/摘输入法上下文
```

`syncIme()` 这一步是必须的：焦点落在按钮/列表上时若不摘掉 IME 上下文，中文输入法会先吃掉按键、发一串 `WM_IME_*`，控件根本收不到字符。

## 菜单级联

`Menu::popup(anchor, items, Placement::Auto)` 每个带 `submenu` 的项都可以再开一层 `Menu`，靠浮层链串起来：

- 悬停到带子菜单的行就在右侧立刻展开（不做延迟），移到没有子菜单的行自动收起本层子菜单
- `→` 进入、`←` 回退、`Esc` 只关当前层；键盘换行时子菜单跟着换（有就开、没有就关）
- 关闭时 `dismissChain()` 从**最上层往下**逐层关（先收集整条链，再倒序关），每层的 `overlayClosing()` 把焦点还给锚点：最外层是触发按钮，中间层是父菜单，锚点失效时退回打开菜单前的 `prevFocus_`
- 每层定位都走 `placeOverlay()`，右侧放不下会翻到左侧、贴底会向上展开

## 无边框窗口与标题栏

```cpp
win->setFrameless(true);
auto* bar = new TitleBar(win->title(), win);
win->layout()->addWidget(bar);   // 竖排布局的第一个
```

**后端只做三件事**，系统行为一样都不重写：

```
样式换成 WS_POPUP | WS_THICKFRAME   → THICKFRAME 必须留，缩放/吸附/最大化过渡全靠它
WM_NCCALCSIZE 返回 0                → 客户区覆盖整个窗口，系统标题栏"消失"
WM_NCHITTEST 只把四周 8px 报边框    → 其余一律 HTCLIENT，自绘标题栏照常收鼠标
```

于是 Aero Snap（拖到屏幕边缘左右半屏/顶部最大化）、双击最大化、多屏拖动、高 DPI 缩放全部白拿。拖动不是手工 `SetWindowPos`，而是控件按下时调 `Window::startDrag()` → `ReleaseCapture()` + `SendMessage(WM_NCLBUTTONDOWN, HTCAPTION)`，把控制权交给系统的拖动循环。

**Snap Layouts 的关键在返回值**：`WM_NCHITTEST` 必须在三个按钮所在矩形上分别返回 `HTMINBUTTON` / `HTMAXBUTTON` / `HTCLOSE`，Windows 11 的贴靠布局浮窗只认这个（`TitleBar` 每次布局后把三键的窗口坐标交给平台层）。但**点击动作系统不会替 `WS_POPUP` 窗口做**——实测 `DefWindowProc` 拿到 `WM_NCLBUTTONDOWN(HTMAXBUTTON)` 什么也不干，所以按下/松开消息被翻译成客户区指针事件转给内核，由 `TitleBar` 自己执行最小化/最大化/关闭；Android 等平台自然复用同一套行为。

无边框窗口的边框消息走 `WM_NC*`，而按钮是普通控件，需要客户区消息才能画悬停/按下——所以这里自己 `SetCapture`/`ReleaseCapture`，否则按住拖出按钮就收不到松开。最大化时 `WM_NCCALCSIZE` 按 `SM_CXSIZEFRAME + SM_CXPADDEDBORDER` 内缩一圈，`WM_GETMINMAXINFO` 把最大化矩形钉在 `rcWork` 上，保证不盖任务栏也不露缝。

## 脏区与浮层

**帧协议**（平台后端驱动）：

```
beginFrame(size)   → 整窗/增量判定，把脏 tile 合并成矩形列表
记录绘制指令        → 每帧重录全树（不改像素）
render(regions)    → 只光栅化脏矩形内的 tile，多线程分派
present(dc, rects) → 每个矩形一次 BitBlt
endFrame()         → 只清除本帧画过的 tile，绘制中新增的脏区留给下一帧
```

`beginFrame` 遇到「首次绘制 / 窗口尺寸变化 / 脏区为空但收到 WM_PAINT」才整窗重绘，其余走增量。
`Widget::update()` 按客户区坐标记账，`Window::requestRepaint()` 同时调 `InvalidateRect(精确矩形)`——不能用 `InvalidateRect(hwnd, nullptr, ...)`，否则系统会把整窗塞进 `ps.rcPaint`，增量立刻退化成全窗。

**浮层链**：`addOverlay()` 接管所有权但**不挂进 `children_`**（`adoptTransient`），因此不参与布局、不被父控件裁剪；绘制顺序在主树之后、后加入者在上层；命中测试从最上层往下找。`OverlayPolicy` 三个位：`DismissOnOutsideClick` / `Sticky` / `InputTransparent`。关闭时若正处于事件分发中，只入 `pendingDelete_`，等分发返回再 `delete`，避免控件在自己的回调里自毁。

**翻转定位**：`placeOverlay(anchor, size, client, pref, gap, margin)` 只算位置、不碰控件，可以单独测。

```
首选方向放得下 → 就放在那一侧
放不下        → 翻到反方向（flipped = true）
两边都放不下   → 夹紧进客户区（clamped = true，会盖住锚点，这是"窗口太小"时唯一能让整块可见的做法）
次轴           → 先对齐锚点左/上边，越界则贴另一边，再夹紧
```

菜单靠近窗口底部会自动向上展开，靠近右边缘会改成右对齐——这两件事全部由这个函数负责，`MenuPopup` 自己不知道窗口有多大。

**Tooltip**：窗口记录悬停控件，沿父链找最近的 `toolTip()` 文本（子控件自己的优先），等 `toolTipDelay()` 毫秒后建一个 `Tooltip` 浮层，挂成 `InputTransparent`——鼠标事件照旧打到下面的控件，气泡纯装饰。悬停换目标、鼠标按下、窗口隐藏、`WM_MOUSELEAVE` 都会立即收起气泡。

**定时器**：平台层不用 `SetTimer/WM_TIMER`，自己维护「到期时间表」，消息泵每轮兑现到期的回调，空闲时用 `MsgWaitForMultipleObjectsEx` 睡到最近一个到期点（没有定时器就无限等）。原因见 `docs/DEVELOPMENT.md` §3 第 3 条：`WM_TIMER` 是队列里优先级最低的合成消息，每帧 `InvalidateRect` 会让它长期得不到生成机会。

兑现是**一次性语义**：`fireDueTimers()` 把回调 `std::move` 出来、条目立刻 `erase`，再调用。早期实现是"把 `dueMs` 往后推、条目留着"，结果 `LineEdit` 光标闪烁在回调里先 `blinkTimer_ = 0` 再 `startTimer`，旧条目永远留在表里——每 530 ms 数量翻一倍，十几拍后上千条同帧到期，主线程直接卡死。要重复触发必须自己续期。

**外部 DC 绘制**：`WM_PRINTCLIENT`（`PrintWindow`、截图工具、辅助功能）会把窗口画到别人的 DC 上。这里必须**先 `invalidateAll()` 再整窗重画**——增量脏区只覆盖本帧真正变化的 tile，画到外部 DC 上会保留上一次的旧像素，截出来的图就会"慢一拍"。

## 已知限制（v0.8）

- 字形按整数像素落位，未做 1/4 像素水平定位，小字号精度还可再提（Tooltip 宽度已为此留 3% 余量）
- `GGO_NATIVE` 无 hinting，小字号比 ClearType 略软
- 排版只覆盖 LATIN + CJK，未做阿拉伯/印度语系 shaping 与双向文本
- 无坐标旋转/缩放变换，只支持平移 + 裁剪
- 图层**不能嵌套**，只对整个控件建层（不做"绘制指令级"的局部缓存）；建层已按层并行，层数上千时仍需打开预算分摊到多帧
- 每帧仍重录整棵控件树（`paint` 全部执行一遍），靠指令哈希复用 `prepare` 产物；但虚拟化之后"整棵树"只等于一屏
- 浮层尚无：模态遮罩、气泡多行/富文本；级联只有"悬停 + 左右键"两种进入方式
- 滚动尚无惯性/平滑动画、无横向滚动演示；虚拟列表的"行内动画"需要手动重置
- 输入框只支持单行（无多行/自动换行），无 `undo/redo` 栈
- Android 后端尚未实现（内核已零平台依赖，缺的是字形轮廓来源与上屏层）

## 引擎配置

渲染策略全在 `nui::EngineConfig`，运行时可改，无需重建：

```cpp
EngineConfig cfg;
cfg.gammaCorrectBlend  = true;   // 线性空间混合（正确但更慢）
cfg.followRefreshRate   = true;  // 动画帧率跟随显示器刷新率
cfg.multithreaded       = true;  // tile 并行总开关
cfg.threadCount         = 0;     // 0 = 自动（硬件线程 - 1）
cfg.tileSize            = 256;   // tile 边长，并行与脏区的最小粒度
cfg.minTilesForParallel = 4;     // 少于这么多 tile 直接单线程，省掉唤醒代价
cfg.scheduler           = nullptr; // 注入外部调度器，走 TaskScheduler 接口
setEngineConfig(cfg);
```

图层预算（默认全 0 = 不节流，见「图层缓存」与基准段的实测结论）：

```cpp
cfg.layerRebuildMaxPerFrame  = 0;    // 每帧最多建几层（0 = 不限）
cfg.layerRebuildBudgetMs     = 0.0;  // 建层耗时上限；>0 时按上一帧实测自适应回灌成层数上限
cfg.layerMemoryBudgetBytes   = 0;    // 所有层像素总和上限（防爆阀门，不是策略）
```

动画：控件 `setAnimated(true)` + 覆写 `bool animate(double dtMs)`，返回 `true` 表示还要下一帧。
没有活动动画时主线程完全睡在消息队列上（CPU 0%）；有动画时按 `DwmFlush` 与合成器对齐。

## 基准

内核基准（3840×2160 = 8.29 Mpx，Release，MinGW GCC 16.1，20 硬件线程）：

```
clear       : 1.09 ms   (1 cmd；全屏填充)
shapes      : 1.66 ms   (520 cmd；260 张圆角卡片)
text        : 0.16 ms   (520 段文本，约 2 万字形实例)
full frame  : 2.00 ms   (1041 cmd，约 4.1 GPix/s)
  线程数   ms/帧    prepare   raster    加速比
      1    13.94     0.041     13.86     1.00x
      2     4.98     0.040      4.99     2.80x
      4     3.20     0.040      2.94     4.36x
      8     2.06     0.040      1.90     6.77x
     16     1.85     0.042      1.99     7.52x
```

脏区收益（同一 4K 画布，按脏 tile 数计）：

```
整窗 (135 tiles)     1.62 ms
8 tiles (1024×512)   0.25 ms
1 tile  (256×256)    0.11 ms
光标大小 (64×64)     0.05 ms
```

滚动视口裁剪收益（900×600 视口、500 行 × 34px）：

```
不做裁剪（整树）   cmds=1000   0.164 ms
视口裁剪           cmds=  39   0.004 ms     ← 顶部/中间/底部都是 39 条
```

虚拟化收益（同一视口，行高 34px）：

```
总行数        池控件   指令   一帧录制
   1,000         20     39    0.0029 ms
 100,000         20     39    0.0029 ms
1,000,000        20     39    0.0029 ms   ← 与行数无关
滚 40px ×300 @100 万行      0.003 ms/步
对照：真实控件 20000 行      建 2.6 ms、20000 个控件、全树 40000 指令 / 10.3 ms
```

Prim 缓存预热后 `reuse 1041 / rebuild 0`，`prepare()` 恒定 0.04–0.07 ms（4K 满屏）。

图层缓存（同一 4K 画布，96 张 420×150 卡片）：

```
                          首帧建层      稳态(blit)    不开图层
简单内容（矩形+文字）       7.6 ms      2.30 ms      1.81 ms     ← 慢 0.79×
复杂内容（光晕+渐变）       8.0 ms      2.29 ms     16.53 ms     ← 快 7.2×
图层平移 1px/帧            —            2.40 ms
像素差 vs 直绘            6528 / 9939 px（0.08% / 0.12%），最大通道差 1 / 2
```

首帧建层已改成**两段 + 并行**：建 Prim（碰字形图集，单线程）与画像素（只写自己的位图，可多线程）分开，96 层由线程池按层并行。这条改动把复杂内容的首帧从 **156 ms 压到 8.0 ms（约 19×）**——尖峰的真正来源是"96 层排在一条单线程队列里"，不是光栅化本身慢。

节流实测（同一场景，`layerRebuildBudgetMs = 2.0`）：

```
冷启动（首帧全建）        8.7 ms      预算不会拦第一帧：并行建层本来就快
热层整批失效（换主题）    重建 27 层 + 69 层 blit 旧内容，8.9 ms，29 帧内补齐
硬限 1 层/帧              重建 1 + 95 层 blit 旧内容，1.95 ms
```

结论：**预算设小反而更慢**。没建成的层每帧要走"就地直绘"，成本和不开图层一样；分成 29 帧就等于把成本付 29 次。所以正确用法是「一帧建完，超了才分摊」，默认关闭、只在层数量级失控（几百上千层）时才开。

`gallery`（1018×807，全屏动画 + 5 万行虚拟列表 + 180 Hz 刷新）实测 CPU **约 5% 单核**；同样负载在脏区生效前是 **29.7% 单核**，约 6× 差距。

`--verify` 会逐像素比对单线程与多线程输出：当前 0 / 8294400 像素差异，最大通道差 0。
gamma 开关只影响半透明与抗锯齿边缘（实测 2.91% 像素、最大通道差 56），不透明区域完全一致。

详见 `docs/DEVELOPMENT.md`（架构思想、已完成项、待完成清单、硬约定、已知坑）。