# NakedUI 项目总览

> 纯 Win32、零第三方依赖的 C++20 保留模式 UI 库：自写软件光栅、自研 TTF 字体引擎，内核不含任何平台头文件。
> 本文是唯一的总览文档，回答三件事：**已具备什么能力 / 还欠什么 / 已完成的部件有哪些已知缺陷**。
> 下一步做什么、每个部件的功能规格，见 `docs/HANDOFF.md`。
>
> 基线：2026-12-13，`master` 分支（提交 `7e48f88`）。

## 一、规模与形态

| 项 | 数值 |
|---|---|
| 自有代码 | 约 4.57 万行 / 160 个文件（`src` + `include`） |
| 字体子模块 `nkfont` | 约 1.0 万行 / 48 个文件（自研 TTF/TTC 解析，唯一真源） |
| 控件 | 32 个公共头（含 6 个 Dock 部件） |
| 测试 | 30 套单测 + 1 个渲染演示 `bench` + 1 个 `gallery` 示例 |
| 依赖 | **零第三方**：JSON、SVG、PNG 解码、字体解析、排序算法全部自研 |
| 产物 | 全静态 exe，`exe + assets\` 拷走即跑，无运行时 DLL |

## 二、架构

```
公共 API   include/nakedui/*.h        纯头文件，零平台依赖，UTF-8 字符串
   ↓
内核       src/core  src/raster  src/text  src/widgets
           控件树 / 布局 / 事件 / 软件光栅 / 文本排版 / 32 个控件
   ↓
平台层     src/platform/win32
           窗口过程 / 消息循环 / DPI / DWM / BitBlt 上屏
```

**必须守住的边界**：`include/nakedui/`、`src/core|raster|text` 里不能出现 `windows.h`；平台相关全部收在 `src/platform/win32/`。这是将来换平台（Android 后端）的唯一依据。

一条绘制链路：`WM_PAINT` → 256×256 tile 脏区 → 每 tile 一个线程任务 → `Widget::paintTree` 录 `DisplayList` 指令 → `Renderer` 转轮廓 → 扫描线光栅写 `Surface`（预乘 alpha）→ 合成 → `BitBlt`。`Canvas` 的坐标**已经是设备像素**，`dp()` 只在录制阶段用一次。

三个技术底座：软件光栅（4× 垂直超采样 + 解析式水平覆盖率）、全链路预乘 alpha、平台隔离（内核可在 Linux 上编译）。

## 三、已具备的能力

### 3.1 基础设施

| 层 | 已具备 |
|---|---|
| 渲染内核 | 软件光栅、预乘 alpha、256×256 tile 并行、Prim 缓存、图层缓存、脏区重绘 |
| 绘制 | 矩形 / 圆角 / 椭圆 / 线 / 折线 / 任意路径 / 文字 / 图片，全抗锯齿；渐变；圆角裁剪；组透明 |
| 文字 | 轮廓取字形 + 字形图集 + 排版 + 16× 垂直超采样；下划线/删除线、旋转、竖排、双向文本、子像素定位 |
| 控件树 | 父子所有权、坐标链、命中测试、事件冒泡与隐式捕获、焦点链、`visible/enabled` 继承 |
| 布局 | 盒式布局（横/纵、伸缩、间距、边距）+ `GridLayout`（`Fixed`/`Stretch`/`Content` 轨道、跨行列） |
| 样式 | token 表、两套主题（`darkModern` / `darkIndustrial`）、三级覆盖、样式函数与控件解耦、14 条 tween 缓动 |
| 浮层 | 菜单级联、Tooltip、Toast、Esc/点外关闭、贴边翻转定位 |
| 滚动 | `ScrollView`（视口裁剪 + 子控件剔除）、`ScrollArea`、`VirtualList`（池化 + 变高前缀和）；滚动条三态策略 × 两档位置、静止 4dp / 显形 9dp、宽判定带 |
| 窗口 | 无边框窗口、自绘标题栏（五段布局 + 插槽）、窗口按钮、缩放边、跨 DPI、1px 描边 |
| 资源 | SVG 路径解析（91 图标 / 266 轮廓）、PNG 解码、位图、九宫格 |
| 支撑设施 | `nui::Timer`（对象化定时器，一次性/周期、析构自停）、`json.h`、`sort.h`（8 种排序 + 比较器）、`anim.h`/`easing.h` |

### 3.2 控件（32 个）

`Panel` `Label` `Button`（含 `ButtonVariant`）`CheckBox` / `RadioButton` `ComboBox` `Slider` `LineEdit`（IME/选区/撤销/复制粘贴）`SpinBox` `Switch` `ProgressBar` `Splitter` `Toolbar` `Menu` `ScrollArea` `ScrollView` `VirtualList` `TableView` `TabWidget` `TitleBar` `Image` `Toast` `Dialog` `FilterPanel` `TreeView` `RibbonBar` / `RibbonPage` / `RibbonForm`，以及 Dock 六件 `DockTypes` `DockWidget` `DockArea` `DockContainer` `DockManager` `DockAutoHide`。

关键部件的档位：

- **TableView**：纯虚拟化（固定行高 O(1) / 自动行高前缀和二分）、表头三件套（文字/排序箭头/筛选漏斗）、三态排序、`ResizeMode` 四态 + `stretchLastSection`、单元格编辑、自动换行、查找替换、列级对齐、`FilterTableModel` 值索引与级联、框选。104 万行现算 Model 单帧 0.015–0.023 ms。
- **Ribbon**：页签四档样式、拖拽换序、右键菜单、溢出翻页、双击折叠；密度三档、组标题开关、两种溢出策略、折叠组真面板；`RibbonCommandRegistry`（category / kind / shortcut / keyTip / roles）+ 四路加权搜索 + NFKC 归一 + 命令面板（真 `LineEdit`）；KeyTip（Alt 150ms 延迟、前缀收窄、中文输入）；项级键盘光标导航；`RibbonQuickAccessBar` + 共享 `RibbonQuickAccessModel`；`RibbonLayout` 覆盖模型（文本/JSON 双向、`applyLayout`、版本迁移、`reset*`）；自定义模式视觉层与自定义对话框（树 + 复选框 + 组/项差量 + 新建页/新建组）；画廊绑表。
- **RibbonForm**：标题带与页签行同高、底色同取、底边线透明，视觉上一条连续 chrome；工作区槽位；QAT 可在标题栏 / 页签行两侧切换。
- **TreeView**：`TreeModel` 抽象 + `VectorTreeModel` 内置实现，视图只认模型；多列（0 宽度吃剩余）；三态勾选（聚合策略在 Model）；固定行高 + 摊平式虚拟化；基本键盘导航；`cellClicked/cellDoubleClicked/currentChanged/activated/nodeDoubleClicked/expandedChanged/checkChanged`。
- **Dialog**：卡片式布局，`OverlayPolicy::Modal`，`setCardWidth` / `setCardMaxHeight` / `setBodyMinHeight` / `setBodyScrollable` / `buttonAt` / `setButtonEnabled` / `cardSize`。
- **Dock**：分割树、四步落点（容器四边条 + 区域十字 + 页签插入光标）、页签拖拽浮出与拖回、Flyout 四边自动隐藏、JSON v2 快照、真中央块、Toast 抬到模态之上、跨窗口（主窗 ↔ 浮窗）拖拽。
- **字体**：双路径可切换——GDI `GetGlyphOutlineW` 与自研 `TtfFontEngine`（`nkfont`：GPOS、CFF、可变字体、彩色字形、子集化、回退链），默认走自研路径。

## 四、尾项清单

### 4.1 Ribbon 残留

| # | 项 | 说明 |
|---|---|---|
| R-1 | 无障碍 UIA | 全库 0 条 `IAccessible`。先做 `role` / `name` / `state` / 焦点矩形四件，与库级 UIA 同一批 |
| R-2 | i18n | 文案硬编码，`ribbon.cpp` 约 196 处中文字面量；无字符串表、无 `tr()`、无语言切换信号 |
| R-3 | `effects` 开关 | `ribbon.h:573` 只有声明，全库无消费方，设了不生效 |
| R-4 | `setRole` 不发信号 | 改角色后需手动 `refreshCommands()` |
| R-5 | 批量灌命令无静默入口 | 每条 `add` 都整刷所有页；缺 `beginUpdate/endUpdate` 或 `setCommands(vector)` |
| R-6 | 页签 hover 预览 | 折叠态悬停 300ms 弹整页缩略图，未做 |
| R-7 | gallery 未接 `RibbonForm` | 示例仍用裸 `RibbonBar`，整壳没有可视回归 |
| — | 动画、就地拖拽 | 已明确排除，不再列 |

### 4.2 Dock 待办（记录于第六轮审查，最新提交已修页签拖放与图标对齐，其余需复核）

1. 浮窗窗口风格是否改成"带系统标题栏"（Win11 圆角/阴影/双击最大化）——待拍板。
2. 跟手窗透明度（PipeUI 约 0.85，当前不透明）——待拍板。
3. 落点预览是否改成置顶分层窗——待拍板。
4. `clearLayout` 是否保留中央区、`focusNextDock` 遍历顺序、`aboutToClose` 命名——待拍板。
5. 标题带整体拖动（整组浮出）未做，现在拖标题带是搬整扇主窗。
6. 浮窗落点偏移（`dp()` 与物理像素混用）需重测。
7. 拖拽中仍会弹 tooltip，建议拖拽期间 `setToolTip("")`。
8. Esc 取消拖拽的键盘接线未接。
9. 跨窗口拖拽只覆盖"主窗 ↔ 浮窗"。
10. `layers` 场景 `--verify` 有 9939px 的 ±1~2 通道差（图层/平面两条路径的舍入差，非回归项）。
11. `clearLayout` / `collectWidgets` 只有声明。

### 4.3 库级缺口

| 优先 | 缺什么 | 说明 |
|---|---|---|
| P0 | `PlainTextEdit` | 只有单行 `LineEdit`；脚注/备注/日志窗需要多行 + 选区 + 滚动 + IME |
| P1 | `GroupBox` / `CardGroupBox` / `ContentPanel` | 属性面板、设置页的容器语义 |
| P1 | `Expander` / `AccordionMenu` | 折叠段落，组折叠逻辑 Ribbon 已有可复用 |
| P1 | `SegmentedControl` | 视图切换（单页/连续/双页） |
| P1 | `BreadcrumbBar` / `StatusBar` | 路径条、状态条 |
| P2 | `Popover` / `PopoverButton` | 非模态浮层地基；`Menu` 不能塞任意控件 |
| P2 | 取色系（`ColorButton` / `ColorEditor` / `ColorPickerPanel` / `ColorPickerPopup`） | PipeDraw 刚需，依赖 Popover |
| P2 | `CommandLinkButton` / `CommandGroup` | 向导、引导卡 |
| P3 | `Sidebar` / `NavigationBar` / `DockSidebar` / `DocumentTabs` | 与 Dock 标签化打通 |
| P3 | `LoadingSpinner` / `StatusBadge` / `NotificationBadge` / `IconWidget` / `ResizeGrip` / `RoundedFocusFrame` | 零碎但便宜，可打包一个版本 |

模块层的整块缺口：`effects`（Glow/WidgetEffects 等，0 实现）、控件级动画编排（`WidgetAnimator` 一类，只有 tween 内核）、多色/分层图标、绘图基元复用层（虚线圆角框、箭头、对勾已有重复实现）、`AutoIconColor` / `BadgeUtils` / `BlurUtils`、`ThemeEditor`、资源打包初始化。

平台与工程层：Android 后端、UIA provider、i18n、光标形状表（I 型/手型）、`TableDelegate` 抽象。

### 4.4 Table 债务

- 框选拖出视口不自动滚动（夹到首/末可见行）。
- 查找 `findNext` 仍是 O(行数)（104 万行 36–43 ms）；缺列索引/位图倒排（低基数列可压到 1 ms 级）。
- 自动行高在超 `autoRowHeightLimit`（默认 5000）行时是"量到才准"。
- `replaceAll` 当 `column >= cols` 时退化成全列扫描（不影响正确性，多干一倍活）。
- 编辑只支持 `LineEdit`，无编辑器工厂。
- 自动列宽只量可见 200 行，分布不均时可能偏窄。
- 布局动画未接（tween 已有）。

### 4.5 窗口与系统集成

- Win11 Snap Layouts 丢失（v1.14 窗口按钮迁到客户区后）。
- 菜单没有真投影（"控件矩形即脏区"与外扩绘制冲突）。
- 焦点链（Tab 顺序）是简单顺序，无循环与无障碍语义。

## 五、已完成部件的已知缺陷

| 部件 | 现象 | 影响 / 规避 |
|---|---|---|
| Ribbon | `effects` 开关无消费方 | 设了没反应，别当功能存在 |
| Ribbon | `setRole` 静默赋值 | 换角色后必须手动 `refreshCommands()` |
| Ribbon | 批量 `add` 命令每条整刷 | 灌几十条命令会明显卡；分批或等 `beginUpdate` |
| Ribbon | `applyLayout` 是"布局即权威" | 传片段会删掉未列出的页/组；宿主必须传完整布局 |
| Ribbon | 标题带与页签行只是"视觉一体化" | 窗口按钮不在页签行里；彻底合并要改栏高与 `NCHITTEST` 模型 |
| Ribbon | 页签行搜索是文字按钮 | `Button` 没有图标 API，只能用文字 |
| Ribbon | 文案硬编码 | 无法切换语言（约 196 处） |
| TreeView | 结构变化整表 `rebuild()` | O(n)，大树上增删一个节点会卡 |
| TreeView | 只有单选；无列头/编辑/内嵌控件 | 多选、排序、行内编辑都要另写 |
| TreeView | 固定行高 | 两行文字/换行项放不下 |
| TableView | 框选拖出视口不滚动 | 只能选到可见范围 |
| TableView | `replaceAll` 列号越界退化为全列 | 性能问题，非正确性问题 |
| Window | 无 Snap Layouts、无真投影 | 与 Win11 原生观感有差距 |
| 文字 | 深底浅字偏灰（gamma 未定档） | 观感问题 |
| 文字 | 竖排仍靠逐字堆 | `drawTextRotated` 已落地，尚未接进 `Label`/`LineEdit` |
| gallery | "项目"/"设置"按钮留着点击计数器 | 调试残留，可删 |

## 六、质量基线（每次改动都要跑）

```powershell
cd D:\QtProject\NakedUI
& "D:\CppToolchain\Ninja_V1.13.2\ninja.exe" -C build      # 零告警：-Wall -Wextra
.\build\nakedui_bench.exe --verify                        # 期望 0 / 8294400 px differ, max delta = 0
.\build\ut\ribbon_test.exe                                # 30 套单测，全部 fails=0
```

- 单测清单（30 套）：`layout` `json` `scroll` `table_model` `table_view` `tabwidget` `progressbar` `switch` `spinbox` `splitter` `toolbar` `ribbon` `treeview` `dock` `lineedit`，以及字体与文本 13 套（`font_*` `text_*` `bidi_text` `vertical_text` `variable_axis` `color_glyph` `subpixel`）。
- `--verify` 里 `pixel diff vs flat : 9939 / 8294400 (max delta 2)` 是图层/平面两条路径的已知舍入差，**不是验收项**；只看 `单线程/多线程 0 px differ`。
- 视觉类改动必须截图比对，且要声明 DPI 感知、等 ≥1s、放大 8–12 倍看细节、用 `GetPixel` 读具体 RGB——只看放大图会被抗锯齿骗过去。
- 悬停类测试必须"移过去 → 移开 2–3px → 再移回"，光标原地不动不会产生 `WM_MOUSEMOVE`。

## 七、代码地图

| 路径 | 内容 |
|---|---|
| `include/nakedui/` | 公共头：几何、颜色、画布、信号、主题、控件 |
| `include/nakedui/widgets/` | 32 个控件头 |
| `src/core/` | 控件树、布局、样式、事件、浮层、timer、json、sort |
| `src/raster/` | 光栅器、Surface、tile 调度、图层缓存 |
| `src/text/` | 排版、字形缓存、TTF 引擎适配、双向/竖排 |
| `src/widgets/` | 控件实现（`ribbon.cpp` 约 6,000 行是最大单体） |
| `src/platform/win32/` | 窗口过程、消息循环、DPI、DWM、上屏 |
| `nkfont/` | 自研 TTF/TTC 解析子模块 |
| `tests/` | 30 套单测 |
| `bench/` | 渲染演示与像素基线 |
| `examples/` | gallery 示例 |
| `assets/` | 图标、字体、图片资源 |

## 八、硬约定（破一条就会出连锁问题）

1. 内核里不许出现平台头文件。
2. 颜色一律预乘 alpha，用 `Color` 接口，不手工拆通道。
3. `dp()` 只在录制阶段用一次；`stroke*` 的 `width` 已是设备像素，控件层走 `visualStroke`。
4. 样式函数不读控件状态（不调 `theme()` / `isEnabled()` / `hasFocus()`），一切经参数进来。
5. 样式不写死在控件里，颜色/圆角/线宽全部来自 `Theme` token。
6. 改完必须零告警。

## 九、历史文档

原来分散的 `DEVELOPMENT.md`（架构与实现知识库）、`RIBBON_GAP.md`（功能区差集与批次记录）、`TREEVIEW_PLAN.md`（树视图清单）、`DOCK_REVIEW.md`（Dock 六轮审查）、`FONT_ENGINE.md`（字体双路径设计）、`README-v1.42.md`（旧版 README 快照）已合并进本文与 `HANDOFF.md`。需要查原始细节时从 git 历史取，删除前的最后一版在提交 `7e48f88`：

```powershell
git show 7e48f88:docs/DEVELOPMENT.md
git show 7e48f88:docs/DOCK_REVIEW.md
```