# NakedUI 项目总览

> 纯 Win32、零第三方依赖的 C++20 保留模式 UI 库：自写软件光栅、自研 TTF 字体引擎，内核不含任何平台头文件。
> 本文是唯一的总览文档，回答三件事：**已具备什么能力 / 还欠什么 / 已完成的部件有哪些已知缺陷**。
> 下一步做什么、每个部件的功能规格，见 `docs/HANDOFF.md`。
>
> 历史记录从 `7115804` 开始。Windows 桌面扩展基于 `efa0206`，分阶段测试、兼容边界和回退方法见 [实施记录](WINDOWS-IMPLEMENTATION.md)。

## 一、规模与形态

| 项 | 数值 |
|---|---|
| 自有代码 | 约 5.21 万行 / 181 个文件（`src` + `include`，早期基线） |
| 字体子模块 `nkfont` | 约 1.53 万行 / 69 个文件（自研 TTF/TTC 解析，唯一真源） |
| 控件 | `include/nakedui/widgets` 下 65 个公共头，含控件与配套类型 |
| 测试 | Windows 下 128 个 `*_test.cpp`、128 个 CTest 注册项。必测执行 127 项（113 个自动、14 个桌面），另单跑 1 个挂起用例。性能基准和示例单列 |
| 依赖 | **零第三方**：JSON、SVG、PNG 解码、字体解析、排序算法全部自研 |
| 产物 | 全静态 exe，`exe + assets\` 拷走即跑，无运行时 DLL |

## 二、架构

```
公共 API   include/nakedui/*.h        纯头文件，零平台依赖，UTF-8 字符串
   ↓
内核       src/core  src/raster  src/text  src/widgets
           控件树 / 布局 / 事件 / 软件光栅 / 文本排版 / 40 个控件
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
| 样式 | token 表、12 套内置主题（2 基础 + 5 亮 + 5 暗现代）、三级覆盖、样式函数与控件解耦、14 条 tween 缓动 |
| 浮层 | 菜单级联、Tooltip、Toast、Esc/点外关闭、贴边翻转定位 |
| 滚动 | `ScrollView`（视口裁剪 + 子控件剔除）、`ScrollArea`、`VirtualList`（池化 + 变高前缀和）；滚动条三态策略 × 两档位置、静止 4dp / 显形 9dp、宽判定带 |
| 窗口 | 无边框窗口、自绘标题栏（五段布局 + 插槽）、窗口按钮、缩放边、跨 DPI、1px 描边 |
| 资源 | SVG 路径解析（91 个字形 / 266 条路径，供 51 个 `IconId` 取用）、PNG 解码、位图、九宫格 |
| 支撑设施 | `nui::Timer`（对象化定时器，一次性/周期/重启/`singleShot`、析构自停）、`json.h`、`sort.h`（8 种排序 + 比较器）、`anim.h`/`easing.h` |
| 线程与生命周期 | `dispatch.h`（`post` / `postUnique` / `invokeSync` / `isUiThread` / `processEvents`，等价 `invokeMethod`）、`Signal` 四档连接类型（Direct/Queued/Blocking/Unique）、`guard.h`（`Guard` / `Trackable` / `Connection`，控件析构后连接与队列任务自动失效）、`Application::aboutToQuit` |
| 文件与配置 | `file.h`（整文件读写/原子写/列目录/已知目录/时间戳）、`settings.h`（JSON 落地，`/` 分段 key）、`file_watcher.h`（轮询式改动监视） |
| 拖放 | `DropEvent` + `Widget::dropEvent` + `Window::dropFiles`，平台侧 `WM_DROPFILES`（从资源管理器拖文件进窗口） |

### 3.2 控件（公共头 65 个）

`Panel` `Label` `Button`（含 `ButtonVariant`）`CheckBox` / `RadioButton` `ComboBox` `Slider` `LineEdit`（IME/选区/撤销/复制粘贴）`PlainTextEdit`（多行/行号/软换行/撤销/IME）`SpinBox` `DoubleSpinBox` `Calendar` `DateEdit` `DateTimeEdit` `Switch` `ProgressBar` `Splitter` `Toolbar` `Menu` `Popover` `GroupBox` / `CardGroupBox` `Expander` / `AccordionMenu` `ContentPanel` `SegmentedControl` `BreadcrumbBar` `StatusBar` `ScrollArea` `ScrollView` `VirtualList` `ListView` `TableView` `PropertyGrid` `Chart` `GraphicsView` `TabWidget` `TitleBar` `Image` `Toast` `Dialog` `InputDialog` `Wizard` `LoadingSpinner` `FilterPanel` `TreeView` `RibbonBar` / `RibbonPage` / `RibbonForm`，取色四件 `ColorButton` / `ColorEditor` / `ColorPickerPanel` / `ColorPickerPopup`，以及 Dock 六件 `DockTypes` `DockWidget` `DockArea` `DockContainer` `DockManager` `DockAutoHide`。

关键部件的档位：

- **TableView**：纯虚拟化（固定行高 O(1) / 自动行高前缀和二分）、表头三件套（文字/排序箭头/筛选漏斗）、三态排序、`ResizeMode` 四态 + `stretchLastSection`、单元格编辑、自动换行、查找替换、列级对齐、`FilterTableModel` 值索引与级联、框选。104 万行现算 Model 单帧 0.015–0.023 ms。
  - 拖动分隔线调整列宽，双击分隔线按内容适配。调用 `setColumnsMovable(true)` 可开启拖动标题换序，`columnsMovable()` 查询当前开关。拖动时按 Esc 取消，松手完成换序后发出 `columnMoved(模型列号, 原显示序号, 新显示序号)`。默认关闭，关闭时保留当前顺序，换模型或列数变化时恢复模型顺序。
  - 列宽、排序、筛选、编辑和命中测试均使用模型列号。框选矩形的左右边界按显示序号计算。用 `logicalColumnIndex(显示序号)` 查询模型列号，用 `visualColumnIndex(模型列号)` 查询显示位置。
  - `setFindReplaceEnabled(true)` 开启非模态查找替换窗口，默认关闭。表格获得焦点后按 Ctrl+F 打开，Enter / F3 查找下一个，Shift+F3 查找上一个，Esc 关闭。重复打开保留输入。代码也可调用 `openFindReplace()`、`closeFindReplace()`，用 `findReplaceEnabled()` 和 `findReplaceOpen()` 分别查询开关与窗口状态。
  - 查找按列的显示顺序循环，命中后居中定位。“全字匹配”要求整格内容相等，查找和两种替换共用同一规则。使用 `FilterTableModel` 时仅操作筛选结果，写入由模型的 `setCellText` 决定。内置模型合并批量写入的通知。窗口开关不影响已有的 `findNext`、`replaceAt`、`replaceAll` 程序化接口。
- **Ribbon**：页签四档样式、拖拽换序、右键菜单、溢出翻页、双击折叠；密度三档、组标题开关、两种溢出策略、折叠组真面板；`RibbonCommandRegistry`（category / kind / shortcut / keyTip / roles）+ 四路加权搜索 + NFKC 归一 + 命令面板（真 `LineEdit`）；KeyTip（Alt 150ms 延迟、前缀收窄、中文输入）；项级键盘光标导航；`RibbonQuickAccessBar` + 共享 `RibbonQuickAccessModel`；`RibbonLayout` 覆盖模型（文本/JSON 双向、`applyLayout`、版本迁移、`reset*`）；自定义模式视觉层与自定义对话框（树 + 复选框 + 组/项差量 + 新建页/新建组 + 布局树拖拽换序）；画廊绑表；UIA provider（页签 / 组 / 命令，与 TreeView 共用一套）。
- **RibbonForm**：标题带与页签行同高、底色同取、底边线透明，视觉上一条连续 chrome；工作区槽位；QAT 可在标题栏 / 页签行两侧切换。
- **TreeView**：`TreeModel` 抽象 + `VectorTreeModel` 内置实现，视图只认模型，中间叠一层 `SortTreeModel` 做排序投影；`tree_proxy_model.h` 提供 `FilterTreeModel` / `SortTreeModel` 代理（保留命中路径、同层稳定排序、id 原样透传）。惰性加载（`hasChildren` / `isLazy` / `fetchChildren`，默认实现走 `childCount`，老模型不改）；细粒度结构通知（`nodeInserted` / `nodeRemoved`）只替换受影响的可见行，不再整表重建；多列 + 表头（标题、点击排序、拖拽调宽、双击量宽、右键显隐列）；单/多/扩展三档选择（Ctrl 点选、Shift 连选、Ctrl+A、Alt 框选）；三态勾选（聚合在 Model）；行内编辑（Enter 提交 / Esc 取消 / 失焦提交）；单元格内嵌真控件（工厂 + 复用池 + binder，可见区外实例归零）与伪控件装饰器 `setCellDecorator`；拖拽换序与改父（`setDropValidator`、`nodeMoved`）；固定行高按除法、可变行高走前缀和 + 二分；type-ahead、`*` / `+` / `-`、F2；右键菜单、截断 tooltip、层级引导线、交替底色、网格线；`saveState` / `restoreState` 含 JSON 往返；另带 Win32 UI Automation provider（与 Ribbon 共用 `win32_uia.cpp`）。
- **PlainTextEdit**：文档按逻辑行存（`vector<string>` + 行首偏移表），视觉行数走前缀和 + 二分，排版只碰可见行；十万行 `setPlainText` 实测 7 ms（单测里计时），跳行 O(log n)。编辑：插入/删除、跨行选区（拖动 / 双击选词 / 三击选行 / Shift 扩展 / Ctrl+A）、撤销重做（"删除串 + 插入串"的逆操作，连打一字合并一条，栈封顶 500 条）、系统剪贴板、Tab/Shift+Tab 软缩进。导航：↑↓←→（Ctrl 按词）/ Home 两段 / End / Ctrl+Home / Ctrl+End / PgUp / PgDn / 滚轮，光标自动滚进视口。软换行按 `layoutText` 断行，可选行号栏、只读、最大长度、占位文字、竖向 + 横向滚动条；IME 组合串走 `compositionEvent`，候选窗位置来自 `inputMethodRect()`。
- **Popover**：非模态浮层容器，内容可以是任意控件（`Menu` 只能是一列文字）。定位复用 `placeOverlay`（放不下翻转、再放不下夹紧），点外 / Esc 由 `Window` 的 `OverlayPolicy::DismissOnOutsideClick` 统一关闭，Tab 在浮层内部循环、不出到主树；卡片外观复用 `MenuStyle`，不新增 Style 结构。
- **GroupBox / CardGroupBox**：一个控件两种外观——`Frame`（只有描边，标题在框内左上，底板透明，能叠在任何背景上）与 `Card`（卡片底 + 顶部标题带 + 左侧强调条 + 外框，即原 PipeUI `CardGroupBox` 的样子）。`CardGroupBox` 是固定 `Card` 的子类，`title` / `setTitle` / `isAccentVisible` / `contentPadding` / `contentRect` / `contentRadius` / `addContentWidget` / `contentLayout` 与原 API 同名同义。标题带高度按字体行高实测（换长标题不撑高，带省略号），内容区上边距自动跳过标题带；`setContentPadding(0)` 是"内容铺满"，标题仍让开。`sizeHint` 把标题宽度也算进最小宽度。
- **Expander / AccordionMenu**：`Expander` 是"能收起的 GroupBox"，直接复用 `Frame` / `Card` 两套外观，不另开折叠头样式。标题带右侧折叠箭头（`ChevronUp/Down`，1.8px 描边不糊成实心），点标题带 / 空格 / 回车切换、左收右展；收起后 `sizeHint` 只剩标题带（Card 外观下整张卡都是标题带、标题垂直居中），内容整棵子树 `setVisible(false)`；`contentPadding` / `contentRect` 与 GroupBox 同义，`setContentPadding(0)` 照样让开标题带。鼠标点出的焦点不画环，键盘焦点在标题带下沿画 2dp 强调线。不做动画（折叠即时生效，靠 `updateGeometry` 让父布局按新 `sizeHint` 重排）。`AccordionMenu` 是一列 `Expander` 段：首段默认展开、默认互斥（`setAutoCollapseSections(false)` 可多开），`expandedSection()` 返回最后展开段、`-1` 表示全收，`setSectionLook` 在 Card / Frame 之间整体切换；段各自按 `sizeHint` 摆放、剩余空间留白，不用 Layout 均分（否则段会被拉高）。
- **ContentPanel**：清单类内容的统一底板，自带纵向 `Layout`。`contentPadding`（`-1` 跟样式，默认 4dp）直接写进布局边距并重排；`contentRadius`（默认取 `theme.radius`）走 `Widget::setClipRadius()`，绘制与子控件裁剪共用同一条圆角路径，子控件不会溢出圆角。`setStyle` 的 `shape` 非空时整块底板交给外观回调接管；没有显式样式时主题变化才刷新，`setStyle` 不会被主题冲掉。
- **SegmentedControl**：分段不建子控件，纯"矩形命中 + 自绘"。段宽按边界均分（余数落最后一段），滑块就是当前段矩形；点击按下记段、同段松开才切换，拖出取消；`Left/Right/Home/End` 键盘切换、鼠标点出的焦点不画环；`setCurrentIndex` 只在真的变了才发 `currentChanged`，`-1` 表示不选。`insertItem` 在选中段之前插入时选中自动后移。
- **BreadcrumbBar**：`setPath` 归一化 `\`→`/` 并按段累计拼接（Windows `C:/Users`、POSIX `/usr/local` 都保留前导分隔符），根条目默认"此电脑"可关。宽度不够时从左边折进「…」菜单，至少保留末段；点段发 `pathActivated(累计路径)`（根条目发空串），双击任意处或点空白发 `editRequested`。单段文字实测宽度决定排布，末段用 `textCurrent` 高亮。
- **StatusBar**：不用 Layout，左右两组槽位按各自 `sizeHint` 手动摆位（右侧从右往左），垂直居中、间隔统一。`showMessage` 显示期间左侧常驻槽隐藏、`clearMessage` 恢复；`addWidget` / `addPermanentWidget` / `removeWidget`（只摘不删）。`sizeHint` 宽 = 消息区 160dp + 右侧槽宽，高 26dp，顶部 1dp 分隔线。
- **手风琴窗体（2026-12 新增）**：`AccordionWindow`（左侧整高 `AccordionMenu` + 右侧内容列两栏容器）与 `AccordionForm`（库内默认窗体，无整宽顶部标题栏；展开时标题在手风琴头部、收成窄轨后回到右侧 `TitleBar`）。支持窗口圆角同步裁剪与手风琴圆角联动、折叠/展开动画、窄轨点击弹出段内容、段标题加粗与段内正文字号差 2pt 并可设置字号、可收起标题/命令按钮/键盘窄轨导航。
- **原生 Acrylic 与派生表面透明度（2026-12 新增）**：`Window::setAcrylicBackdrop(true, opacity)` 在 Win11 走 DWM 材质 + DirectComposition 透明合成，旧系统回退背景抓取模糊；透明窗体子树内的控件按窗口强度派生表面透明度，只作用于表面底色填充，边框、文字、图标与强交互指示控件（`RadioButton` / `CheckBox` / `Switch` / `Slider` / `ProgressBar` / `SegmentedControl`）保持不透明；`Popover` / `Menu` / `ComboBox` 下拉等顶层弹层自动判断父部件透明状态并沿嵌套层级继承。
- **取色系**：`ColorPickerPanel`（饱和度/明度板 + 色相条 + 透明度条 + 16 格预设）、`ColorEditor`（RGB / HSV / Hex / Alpha 四种输入互相同步）、`ColorPickerPopup`（Panel + Editor 装进 Popover）、`ColorButton`（色块 + Hex + 下拉箭头）。HSV↔RGB 全网格往返最大通道误差 0；拖动时只脏色板/色相条/透明度条；出口永远是一个 `Color`（直通 alpha，不做预乘）；色相在灰阶/纯黑上保留上一次的值，不会拖回明度时跳回红。取色板边框绘制在板外紧贴边缘。
- **Dialog**：卡片式布局，`OverlayPolicy::Modal`，`setCardWidth` / `setCardMaxHeight` / `setBodyMinHeight` / `setBodyScrollable` / `buttonAt` / `setButtonEnabled` / `cardSize`。
- **Dock**：分割树、四步落点（容器四边条 + 区域十字 + 页签插入光标）、页签拖拽浮出与拖回、整组浮出（拖标题带 / 拖页签组）、浮窗停回原位（记父分割器路径 + 索引 + 比例）、跟手窗透明度（拖动 0.88 / 收进自动隐藏边 0.66）、拖拽中抑制 tooltip、Esc 取消、Flyout 四边自动隐藏、页签溢出改滚动键、JSON v4 快照（兼容 v2 和 v3）、命名视角（perspective）、真中央块、Toast 抬到模态之上、F6 区域轮换与 Ctrl+Tab 面板轮换、跨窗口（主窗 ↔ 浮窗）拖拽。
- **字体**：双路径可切换——GDI `GetGlyphOutlineW` 与自研 `TtfFontEngine`（`nkfont`：GPOS、CFF、可变字体、彩色字形、子集化、回退链），默认走自研路径。

### 3.3 基于 NakedUI 的应用与界面展示（2026-12-20 更新）

![手风琴窗体 · 原生 Windows 11 Acrylic](images/readme-accordion.png)

`AccordionForm` 手风琴窗体：原生 Acrylic 半透明主窗体、展开段与可收起窄轨、窄轨点击弹出面板、圆角联动，以及按窗口强度派生的控件表面透明度。

![NakedZip · 基于 NakedUI 的解压缩工具](images/readme-nakedzip.png)

**NakedZip**：基于 NakedUI 构建的独立解压缩工具。界面使用无边框 Acrylic 半透明主窗体、自绘命令工具栏、最近打开列表和快捷操作卡片，是 NakedUI 在完整桌面应用中的实际落地案例。

更多通用组件截图（选择与分段、文本输入与下拉、数值与取色、树/表数据视图、主题总览）见仓库根目录 `README.md` 的「界面展示」。

本轮补充的库能力：窗口级派生表面透明度总开关（`Window::setSurfaceDerivationEnabled` / `setSurfaceDeriveOpacity`）、`TableView::SelectionMode::MultiRow` 整行多选、`Splitter` 抓手胶囊与拉线样式、原生 Acrylic 交换链 `ResizeBuffers` 原地缩放，以及恢复 `WS_CAPTION` 后的最大化/最小化系统动画与 Snap Layouts 浮层。

## 四、尾项清单

### 4.1 Ribbon 接入与尾项

| # | 项 | 说明 |
|---|---|---|
| R-1 | 无障碍 UIA | 已提供 Ribbon、TreeView 等控件的 UIA 接口。`treeview_uia_test` 保留历史挂起分类，在 Windows 上单独复测 |
| R-2 | 国际化 | 内置命令面板、搜索和自定义窗口接入 `tr()`。应用自己提供的标题和命令可按资源键绑定 |
| R-3 | `effects` 开关 | `ribbon.h:573` 只有声明，全库无消费方，设了不生效 |
| R-4 | `setRole` 在角色发生变化时发出 `changed` | 绑定的 Ribbon 自动刷新 |
| R-5 | 批量添加命令 | 用 `auto update = ribbon.commands().batch()` 包围更新，最外层作用域结束后统一刷新 |
| R-6 | 页签 hover 预览 | 折叠态悬停 300ms 弹整页缩略图，未做 |
| R-7 | `RibbonForm` | 独立的 Ribbon 与 Dock 示例使用 `RibbonBar`，尚未把整个外壳纳入截图回归 |
| — | 动画、就地拖拽 | 已明确排除，不再列 |

### 4.2 Dock 待办（2026-12-13 复核）

**已解决、不再列为尾项**（旧审查记录里挂着的，代码里已经做了）：

- 跟手窗透明度：`dockmanager.cpp:1299` 拖动时 0.88、收进自动隐藏边 0.66。
- Esc 取消拖拽：16ms 轮询里检 `VK_ESCAPE`，按 `dragOriginArea_/dragOriginIndex_` 放回。
- 浮窗原位：`FloatOrigin` 记父分割器路径 + 索引 + 比例，`resolveOrigin` 恢复。
- 整组浮动：`floatGroup` / `beginAreaDrag`，浮窗只剩一页时拖页签可移动现有窗口。
- 拖拽中 tooltip：`if (moving_) setToolTip({})`，不再跟出小气泡。
- 键盘：F6 区域轮换、Ctrl+Tab / Ctrl+Shift+Tab 面板轮换，`setKeyboardNavigationEnabled` 可关。
- 页签 tooltip、页签溢出改滚动键（对齐 `PipeTabBar`）。
- `clearLayout` 已实现；`collectWidgets` 已不存在（旧"空声明"一条作废）。
- 新增能力：命名视角 `addPerspective/restorePerspective/savePerspectives`。
- 落点预览**已是**置顶分层透明窗（`WS_EX_LAYERED|WS_EX_TRANSPARENT` + `UpdateLayeredWindow`），跨窗口也能盖住浮窗；旧记录"在主窗里绘制"作废。
- 浮窗拖到只剩一页自动收起页签带（`DockArea::setTitleBarAutoHide` + `DockFloatWindow::syncTabs`），与 PipeUI 一致，不再需要切页签才刷新。**2026-12-14 二轮改成"状态驱动"**：规则挂在区域自己身上（`addDockWidget/removeDockWidget/takeDockWidgets` 里按页数重算），浮窗只负责把容器里每块区域都打开它，于是"拖出去再拖回来"页签带会自己恢复，不再依赖谁去记"原来要不要页签"；`endDockDrag/cancelDockDrag` 结束时还会 `syncAllFloatTabs()` 把所有浮窗拉正一遍。
- 悬停其它浮窗正文给落点提示（多页签：页签带末尾插入线；单页签：整窗描边），以前正文一律无提示。
- **浮窗自带停靠容器**（2026-12-14）：每扇 `DockFloatWindow` 里挂一棵 `DockContainer`（`content_` / `container()` / `adopt` / `release` / `rebindArea`，`DockArea::setContainer` 把区域的坐标终点换成浮窗容器），浮窗内部因此是真停靠树——**窗内四边箭头、窗内切一刀、把页签插进窗内另一格的页签带**全部复用主窗同一套 `dropTargetAt` / `applyDrop` / `paintDropPreview`，没有第二套判定。`refreshDragTarget` 新增 `dropContainer_`，落点在哪棵树就交给哪棵树的 `applyDrop`。
- **浮窗独立于主窗**（2026-12-14）：`floatArea` 不再给浮窗设 owner（owned 窗口会被 owner 最小化带着一起隐藏），改用 `WS_EX_TOOLWINDOW`（不进任务栏/Alt+Tab）+ `HWND_TOPMOST`。主窗最小化后浮窗仍在屏上、仍压在主窗之上。
- **浮窗内拖动的手感与主窗完全一致**（2026-12-14 二轮）：
  - 落点预览改为"指针在窗里就一直画"（`refreshDragTarget` 浮窗分支不再等 `t.valid()` 才 `show`），和主窗分支同一句 `preview_->show(...)`。
  - 取消"拖自己页签时排除源区域"的额外规则：浮窗里的单页签也能命中**中央（并组）**与四边（窗内切一刀），只有"整组拖动压在自己这扇窗上"才不给落点（那是"拖出去另开窗"）。拖出成独立窗口仍靠"松手落在所有容器之外"。
  - `raiseDragGhost()`：指示层是 TOPMOST 层叠窗，每次刷新都会把自己提到最前；跟手窗在每次 `preview_->show` 之后补一次 `HWND_TOPMOST`，于是"拖着的窗"永远压在浮窗和指示层之上。整窗拖动起手（`beginFloatingWindowMove`）同样先提一层，避免被另一扇浮窗压住。
- **整组浮窗拖回主窗是"整组"回来**（2026-12-14 四轮）：`endDockDrag` 的 `whole` 分支不再只搬
  `dragArea_` 那一格，而是先把源浮窗容器里的**所有格子**收成一组（`group`，主格排第一占落点方位），
  **副格先摘、主格最后摘**（主格摘掉时浮窗才看得见"容器空了"并关掉自己），落点用
  `applyAreaDrop(target, 主格)` 摆位，其余格子的页再 `applyAreaDrop({主格, Center}, 副格)` 并成页签。
  于是"窗内切了两格的浮窗拖回主窗"= 主窗里一格两页（以前只回主格，副格留在原地变一扇只剩一页的浮窗）。
  落点仍然沿用主窗规则：中央要落在**非中央区域**上，指针压在画布中心是"不给落点"（不是不允许拖，是那块
  不能并组）。
- **浮窗最小化真的进任务栏**（2026-12-14 三轮，按"只在最小化时降格"的方案做）：平时仍是
  `WS_EX_TOOLWINDOW` + `HWND_TOPMOST`（不占任务栏、永远压在主窗上），点标题栏最小化那一刻
  临时去掉 `TOOLWINDOW`、降成 `HWND_NOTOPMOST` 再 `minimize()`——于是任务栏里立刻出现按钮、
  能点回来；`pollTaskbarFloats()`（80ms `Timer`，iconic 的窗口收不到帧，只能轮询）发现它不再
  iconic 就把 `TOOLWINDOW + TOPMOST` 装回去，位置也回到原处。改样式时 `ShowWindow(SW_HIDE)` →
  改 ex-style → `SW_SHOWNA`，因为任务栏按钮是 shell 在窗口可见性变化时重算的，光改样式不生效；
  代价是切换那一瞬间闪一下（已确认接受）。`DockManager::minimizeFloatWindow(Window*)` 是入口。
- **崩溃修复（拖分割条）**：崩溃转储（`%LOCALAPPDATA%\CrashDumps`，5 份）一致落在软件光栅化里读越界（`Rasterizer::fillRectFast` / `fill`(scanContours) / `sampleGradient`，读地址是 `缓冲基址 + 上 GB`），即"被画的这块 Surface 的 clip/几何已经是乱的"。两条根因都堵上：
  - `Surface::bounds()/safeClip()`：光栅化所有入口改用它，`clip` 再和像素缓冲范围求交，坏矩形退化成"什么都不画"，不再越界；`fillRectFast`、`fill`、`fillGradient`、`fillRectGradient`、`blitCoverage*`、`blitPremul*`、`blitOpaque`、`blitImage` 全覆盖，像素输出逐位不变（`--verify` 仍 0 px）。
  - 所有权：`~DockFloatWindow` 不再让容器里的 `DockArea` 跟着窗口一起被 delete（先 `setParent(nullptr)` + `setContainer(主容器)`），`animate()` 删延迟队列里的控件前先从父分割器的 `panes_` 里摘掉——这两处都会留下"父级握着已释放对象"，下一帧重绘就是野指针。

**仍然开放的**：

1. 浮窗仍是自绘无边框（`setFrameless(true)`），是否改成"带系统标题栏"（Win11 圆角/阴影/双击最大化）——待拍板。
2. 浮窗内拆分后，若"主区域"被拖回主窗或关掉，剩下那块会顶上来当主区域（`rebindArea` 会把 `titleWasVisible_` 重置为 true，多页时页签带必定显示）。想保持原样就还得再加一层"记住原主区域"的状态。
3. 落点偏移（`dp()` 与物理像素混用）需要真机重测一次。
4. 跨窗口拖拽只认"主窗 ↔ 浮窗"，第三个不相干窗口不认（PipeUI 也不认，可以留）。
5. `layers` 场景 `--verify` 有 9939px 的 ±1~2 通道差（图层/平面两条路径的舍入差，非回归项）。
6. 原浮窗正文按设计仍是"拖出去另开窗"——但只在"松手落在所有停靠容器之外"时成立；压在自己这扇窗的正文中央现在是**并组**（与主窗一致），`dock_test` 有守护用例。
7. `DockManager::saveState` 的 v4 快照保存各浮窗完整容器树、页序、分割比例、最大化和停靠来源。恢复前校验整份布局。
8. 浮窗里切出来的**副格只有一页时，页签拖不动**：`beginDockTabDrag` 见"浮动态 + 只有一页"就走 `beginFloatingWindowMove`，而副格不在 `floatWindows_` 里（窗口只认主格），于是整趟拖拽直接被拒。现在副格会显示页签带（多格窗口），所以"显示但抓不动"很显眼——要修得让 `detachDragWindow` 支持从浮窗容器里摘一格，属于单独一条。

### 4.3 库级缺口

| 优先 | 缺什么 | 说明 |
|---|---|---|
| P2 | `CommandLinkButton` / `CommandGroup` | 向导、引导卡 |
| P3 | `Sidebar` / `NavigationBar` / `DockSidebar` / `DocumentTabs` | 与 Dock 标签化打通 |
| P3 | `StatusBadge` / `NotificationBadge` / `IconWidget` / `ResizeGrip` / `RoundedFocusFrame` | 零碎但便宜，可打包一个版本 |

模块层的整块缺口：`effects`（Glow/WidgetEffects 等，0 实现）、控件级动画编排（`WidgetAnimator` 一类，只有 tween 内核）、多色/分层图标、绘图基元复用层（虚线圆角框、箭头、对勾已有重复实现）、`AutoIconColor` / `BadgeUtils` / `BlurUtils`、`ThemeEditor`、资源打包初始化。

Windows 分支仍待完善光标形状表和 `TableDelegate` 抽象。中英文切换已接入表格、筛选、查找、菜单、对话框与 Ribbon。Android 后端在独立分支维护。

### 4.4 表格行为与限制

- 框选越过视口时按距离连续滚动。松手、失去捕获或更换模型会停止。冻结区只滚动可滚动的内容。
- 查找命中即停，最坏情况读取筛选结果的全部单元格。指定列时每行只读一格。英文大小写按 ASCII 折叠。
- 自动行高在超 `autoRowHeightLimit`（默认 5000）行时是"量到才准"。
- 默认编辑器为 `LineEdit`。可通过 `setColumnEditor` 或 `setCellEditorProvider` 接入选项、整数、小数、日期与时间等编辑器，表内同时只创建一个。
- 自动列宽只量可见 200 行（`kAutoFitRows = 200`），分布不均时可能偏窄。
- 布局动画未接（tween 已有）。

`replaceAll` 指定的非负列号越界时返回 0，不写入任何数据。负列号表示不限定列。

### 4.5 窗口与系统集成

- Win11 Snap Layouts 已恢复：最大化按钮报 `HTMAXBUTTON`，按下自己 `toggleMaximize`，悬停靠转发 `WM_NCMOUSEMOVE` 回客户区，按钮高亮不失真。
- 菜单没有真投影（"控件矩形即脏区"与外扩绘制冲突）。
- 焦点链（Tab 顺序）是简单顺序，无循环与无障碍语义。

### 4.6 TreeView 剩余

主线（原 A1–A4、B1–B10、C1–C6、D1–D2、E1 共 23 条）已全部落地，只剩三条收尾：

1. `treeview_uia_test` 历史上有同进程取根失败的记录。保留 `deferred` 标签，每次单独运行并记录结果。
2. `setAllExpanded` 在惰性模型下只展开已加载分支（见缺陷表）。
3. `treeview_demo` 还没挂进 `gallery`，日常回归只能单独跑这个例子。

## 五、已完成部件的已知缺陷

| 部件 | 现象 | 影响 / 规避 |
|---|---|---|
| Ribbon | `effects` 开关无消费方 | 设了没反应，别当功能存在 |
| Ribbon | `applyLayout` 是"布局即权威" | 传片段会删掉未列出的页/组；宿主必须传完整布局 |
| Ribbon | 标题带与页签行只是"视觉一体化" | 窗口按钮不在页签行里；彻底合并要改栏高与 `NCHITTEST` 模型 |
| Ribbon | 页签行搜索是文字按钮 | `Button` 没有图标 API，只能用文字 |
| TreeView | 同进程 UIA 曾经取根失败 | `treeview_uia_test` 在本轮 Windows 环境复测通过，继续单列，避免与常规必测重复计数 |
| TreeView | `setAllExpanded` 只展开已加载分支 | 惰性模型下要逐层 `fetchChildren`，一次性全展开拿不到未加载的子孙 |
| Window | ~~无 Snap Layouts~~ 已修 | 最大化按钮改报 `HTMAXBUTTON`（Snap 浮窗的唯一开关），按下自己 `toggleMaximize` 避免系统重复最大化；悬停转发 `WM_NCMOUSEMOVE` + `WM_NCMOUSELEAVE` 保住自绘高亮。最小化/关闭仍是 `HTCLIENT` |
| Dock | 浮窗置顶是硬 TOPMOST | 压住所有其它应用窗口（PipeUI 同款取舍）；如果要做"跟着主窗的层级"，得改成 owner + 手动跟随最小化 |
| Window | 菜单/浮层无真投影 | `Menu::shadowExtent()` 返回 0（"控件矩形即脏区"，不越界绘制），是设计取舍 |
| 文字 | gamma 校正默认关闭 | 已实现（`EngineOptions::gammaCorrectBlend`，rasterizer 有 gamma 表），默认 `false`；深底浅字是否默认开启待定 |
| 文字 | 竖排尚未接进控件 | `Canvas::drawTextRotated` 已有且测试通过，但全库没有控件调用它；`Label` 不支持竖排 |
| gallery | "项目"/"设置"按钮留着点击计数器 | 调试残留，可删 |
| SegmentedControl | 每段只有文字 | 没有图标 / 每段独立禁用 / Badge；需要时再扩 `items_` 结构 |
| StatusBar | 没有 `addSeparator()` | 槽位之间只能靠控件自带间距分隔 |
| BreadcrumbBar | 不接受焦点 | 键盘进不去，「…」折叠菜单只能鼠标点 |
| ContentPanel | 裁剪依赖圆角半径 | `setContentRadius(0)` 时子控件可越界绘制，flush 场景由调用方保证不越界 |

复核记录（2026-12-13，逐条对着代码与单测查过）：

- 合并前的基线：30 套单测全绿（`fails=0` / `FAIL 0`），`--verify` 仍是 `0 px differ`。
- 合并 TreeView 高级档后重跑：32 套里 31 套绿，只有 `treeview_uia_test` 红，已按挂起项登记。
- 2026-12-13 补 `PlainTextEdit` 后：33 套里 32 套绿，仍只有 `treeview_uia_test` 红；`--verify` 仍 0 px differ。
- 2026-12-13 补 `Popover` + 取色系后：34 套里 33 套绿，仍只有 `treeview_uia_test` 红；`--verify` 仍 0 px differ。
- 2026-12-13 补 `GroupBox` / `CardGroupBox` 后：35 套里 34 套绿，仍只有 `treeview_uia_test` 红；`--verify` 仍 0 px differ。
- 2026-12-13 补 `Expander` / `AccordionMenu` 后：36 套里 35 套绿，仍只有 `treeview_uia_test` 红；`--verify` 仍 0 px differ。
- 2026-12-13 补 `ContentPanel` / `SegmentedControl` / `BreadcrumbBar` / `StatusBar` 后：40 套里 39 套绿，仍只有 `treeview_uia_test` 红（挂起项）；`--verify` 仍 0 px differ。
- 旧清单里 Dock 的 7 条（透明度、Esc、浮窗原位、整组浮动、拖拽 tooltip、键盘轮换、页签溢出）已在代码里实现，本次从尾项清单移除，改列在 §4.2 的"已解决"里。
- `replaceAll` 拒绝越界的非负列号，回归测试核对返回值和原始数据。
- gamma 校正早已实现（默认关闭），旧说法"未定档"不准确，已改写。
- 文档层小问题已清：`include/nakedui/graphics/canvas.h` 的注释原先指向已删除的 `docs/DEVELOPMENT.md §3`，现已改为 `docs/OVERVIEW.md` 第二节。

## 六、质量基线

从配置好编译器的 PowerShell 在仓库根执行。在不具备交互桌面的节点用 `-Suite auto`，随后在桌面节点另跑 `-Suite desktop`。下列 `required` 会同时执行这两组。

```powershell
$buildDir = 'build/windows-Release'
.\build.ps1 -BuildDir $buildDir -Config Release -Generator Ninja --parallel
if ($LASTEXITCODE) { throw 'Build failed' }
.\tools\verify_windows.ps1 -BuildDir $buildDir -Config Release -Suite required
.\tools\verify_windows.ps1 -BuildDir $buildDir -Config Release -Suite deferred
& "$buildDir/nakedui_bench.exe" --verify
if ($LASTEXITCODE) { throw 'Pixel verification failed' }
```

- Windows 测试源按目录统计为 core 16、image 1、model 1、platform 2、raster 47、text 14、widgets 47。新用例用 `nui_unit_test` 注册。配置时核对目标与源码，验证脚本再比对 CTest 清单和 JUnit 结果，拒绝空集合、漏跑、重复、跳过和禁用。JUnit 输出需要 CTest 3.21 及以上。
- `treeview_uia_test` 涉及 COM/UIA，保留 `deferred` 标签，单独记录执行结果。`dock_bench`、`text_render_demo` 和 `gdi_nfont_compare` 不在用例清单内。
- `nakedui_bench --verify` 在主场景或视觉原料场景出现单线程与多线程像素差异时返回 1。核对两项差异像素数与最大通道差均为 0。另按 [渲染基线说明](../bench/golden/README.md) 复查 1×、2×、gamma 和 48 张固定控件场景。
- 在启用 AddressSanitizer 的独立构建目录执行 `./tools/verify_windows.ps1 -BuildDir build/windows-asan -Config RelWithDebInfo -Suite asan`，一次运行 32 项专项用例。若检测时需隔离第三方输入法，只在该目录配置 `-DNAKEDUI_TEST_ISOLATE_IME=ON`，普通桌面测试保留系统输入法。
- **两侧工具链不同**：NakedUI 自己是 MinGW g++，OnePDF 通过 `add_subdirectory` 用 clang-cl 重编库源码。`-Wunused-private-field` 这类只有 clang 报，所以"零告警"必须两边都编。
- `--verify` 里 `pixel diff vs flat : 9939 / 8294400 (max delta 2)` 是图层/平面两条路径的已知舍入差，**不是验收项**；只看 `单线程/多线程 0 px differ`。
- 视觉类改动必须截图比对，且要声明 DPI 感知、等 ≥1s、放大 8–12 倍看细节、用 `GetPixel` 读具体 RGB——只看放大图会被抗锯齿骗过去。
- 悬停类测试必须"移过去 → 移开 2–3px → 再移回"，光标原地不动不会产生 `WM_MOUSEMOVE`。

## 七、代码地图

| 路径 | 内容 |
|---|---|
| `include/nakedui/nakedui.h` | 聚合头（按层分组的完整清单） |
| `include/nakedui/core/` | 应用/窗口/控件树/事件/信号/布局/脏区/计时/绘制指令/颜色 |
| `include/nakedui/anim|theme|data|model|concurrency/` | 补间、主题、数据、模型、任务队列 |
| `include/nakedui/graphics/` | 几何、变换、路径、描边、画布、位图、字体、字形、图标、SVG |
| `include/nakedui/widgets/` | 65 个公共头，含控件与配套类型 |
| `src/core/` | 控件树、窗口、应用、事件分派、布局、浮层、引擎、脏区 |
| `src/anim|theme|data|model|concurrency/` | 从 core 拆出的独立关注点 |
| `src/graphics/` | 路径、形状、描边（纯几何，不碰像素） |
| `src/raster/` | 光栅器、Surface、tile 调度、图层缓存、显示列表录制、字形图集 |
| `src/text/` | 排版、字形缓存、TTF 引擎适配、双向/竖排、字体目录扫描 |
| `src/image/` | PNG/BMP 解码、缩放、九宫格、SVG 路径解析 |
| `src/widgets/` | 控件实现。表格按列布局、编辑、剪贴板、查找、历史、查询和合并分文件，其他分组见 `docking/ ribbon/ tree/ scroll/ text/ color/` |
| `src/platform/win32/` | 窗口过程、消息循环、DPI、DWM、上屏、字体轮廓、`win32_uia.cpp`（UI Automation provider） |
| `nkfont/` | 自研 TTF/TTC 解析子模块 |
| `tests/` | 128 个 Windows 测试源，另含素材和仓库外消费样例 |
| `bench/` | 渲染演示与像素基线 |
| `examples/NakedUIDemo/` | 通用控件、Ribbon 与 Dock、手风琴三套示例 |
| `assets/` | 图标、字体、图片资源 |

## 八、硬约定（破一条就会出连锁问题）

1. 内核里不许出现平台头文件。
2. 颜色一律预乘 alpha，用 `Color` 接口，不手工拆通道。
3. `dp()` 只在录制阶段用一次；`stroke*` 的 `width` 已是设备像素，控件层走 `visualStroke`。
4. 样式函数不读控件状态（不调 `theme()` / `isEnabled()` / `hasFocus()`），一切经参数进来。
5. 样式不写死在控件里，颜色/圆角/线宽全部来自 `Theme` token。
6. 改完必须零告警。

## 九、历史文档

> 新增模块（2026-12-14，一次补完 A–H，明细见 `INFRA-ADDITIONS-2026-12-14.md`）：
> `nui::ScrollBar`（`widgets/scrollbar.h`）、`Mat2x3` + `Canvas` 变换栈（`transform.h`）、
> `nui::Bitmap` 值语义位图 + BMP 解码（`image.h`、`image/`）、`StrokeStyle` dash/join/cap（`stroke.h`）、
> `nui::TaskQueue` 每线程任务队列 + `Signal::connect(TaskQueue&, …)`（`task_queue.h`）、
> `Event`/`EventFilter`（`event.h`）、换屏/DPI 通知（`DpiChangeEvent`、`Window::frameDpiChanged`）、
> `TableModel` 区间通知 + `VirtualList::refreshRows`。`Canvas` 还缺什么见 `docs/CANVAS-GAP.md`。

原来分散的 `DEVELOPMENT.md`（架构与实现知识库）、`RIBBON_GAP.md`（功能区差集与批次记录）、`TREEVIEW_PLAN.md`（树视图清单）、`DOCK_REVIEW.md`（Dock 六轮审查）、`FONT_ENGINE.md`（字体双路径设计）、`README-v1.42.md`（旧版 README 快照）已合并进本文与 `HANDOFF.md`。需要查原始细节时从 git 历史取，删除前的最后一版在提交 `7e48f88`：

```powershell
git show 7e48f88:docs/DEVELOPMENT.md
git show 7e48f88:docs/DOCK_REVIEW.md
```

此前散落在 `docs/` 下的 7 个 Dock 调试脚本（`dbgdrag.ps1`、`dragshot.ps1`、`dropoutside.ps1`、`droprepro.ps1`、`dropsequence.ps1`、`floatback.ps1`、`shot.ps1`）已删除，需要时同样从 `git show 7e48f88:docs/<name>` 取回。

## Windows 桌面扩展

- 表格列号按模型解释，`CellRange` 左右边界按显示顺序解释。按列 ID 保存和还原布局。未指定 ID 时要求列结构与保存时一致。筛选、冻结、隐藏、组合排序、自动扩选、按列编辑器、TSV 和撤销可独立启用。
- `TableView::mergeCells` 只改视图。命中与视图读取归到左上格，被覆盖的数据保留在模型里。同一主格接收不同粘贴值时，返回 `PasteError::MergeConflict` 且整批零写入。合并区域不可跨冻结边界。切换源、删除记录或更换列 ID 后不按旧下标套用合并。共享同一内置模型的其他视图粘贴时也会先检查筛选合并区。
- 需要跨排序和筛选撤销时，模型须提供稳定的记录 ID、反查和唯一列 ID。撤销会预检整批内容，外部改动发生冲突时通过 `UndoResult` 报告记录和列。当前编辑器先处理自身的撤销与复制。
- `VectorTableModel` 提供分块只读快照，`FilterTableModel` 提供映射快照。表格调用 `setAsyncQueriesEnabled(true)` 后，查找窗口与筛选面板优先使用后台任务。没有快照的模型仍走同步入口，旧任务不覆盖新结果。
- 通用示例的数据视图演示表格、属性编辑、列表和图形场景。数值与颜色、浮层页面可体验十进制步进、日历和时间编辑、输入框、向导等。公共命令、快捷键、撤销栈和语言资源位于 `include/nakedui/core`。各项限制与实测见 [桌面验收记录](WINDOWS-IMPLEMENTATION.md)。

## Windows 构建、测试和安装

从 VS Developer PowerShell 执行。配置和编译需要 CMake 3.20 以上和 Ninja。把变量 `$repo` 设为仓库绝对路径，也可以在仓库根目录执行下面的命令。可通过 `-Toolchain` 传入工具链文件，或在 `-ConfigureArgs` 中增加 CMake 选项。

```powershell
$repo = (Get-Location).Path
foreach ($cfg in 'Debug','Release') {
    $buildDir = Join-Path $repo "build/windows-$cfg"
    & "$repo/build.ps1" -BuildDir $buildDir -Config $cfg -Generator Ninja --parallel
    if ($LASTEXITCODE) { throw "build $cfg failed" }
    ctest --test-dir $buildDir -N
    ctest --test-dir $buildDir -L '^auto$' --output-on-failure --no-tests=error
    if ($LASTEXITCODE) { throw "tests $cfg failed" }
    cmake --install $buildDir --prefix "$repo/build/installed" --config $cfg
    if ($LASTEXITCODE) { throw "install $cfg failed" }
}
```

有交互桌面时另运行 `ctest --test-dir $buildDir -L '^desktop$' --output-on-failure --no-tests=error`。挂起的 `treeview_uia_test` 单独使用 `-L '^deferred$'`。关闭测试用 `-ConfigureArgs '-DBUILD_TESTING=OFF'`。各次执行的测试数量和异常记录见 [桌面验收记录](WINDOWS-IMPLEMENTATION.md)。

安装后可将整个前缀移到任意位置，保留 `include` 和 `lib` 相对布局。在仓库外复制 `tests/consumer`，指定移动后的前缀即可，无需填写其他依赖。

```powershell
$sdk = Join-Path $env:TEMP "NakedUI SDK $([guid]::NewGuid())"
Move-Item -LiteralPath "$repo/build/installed" -Destination $sdk
$sample = Join-Path $env:TEMP "NakedUI sample $([guid]::NewGuid())"
Copy-Item -LiteralPath "$repo/tests/consumer" -Destination $sample -Recurse
foreach ($cfg in 'Debug','Release') {
    cmake -S $sample -B "$sample/$cfg" -G Ninja "-DCMAKE_PREFIX_PATH=$sdk" "-DCMAKE_BUILD_TYPE=$cfg"
    if ($LASTEXITCODE) { throw "consumer configuration failed" }
    cmake --build "$sample/$cfg"
    if ($LASTEXITCODE) { throw "consumer build failed" }
    & "$sample/$cfg/consumer.exe"
    if ($LASTEXITCODE) { throw "consumer did not run correctly" }
}
```
