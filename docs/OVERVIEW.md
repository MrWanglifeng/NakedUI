# NakedUI 项目总览

> 纯 Win32、零第三方依赖的 C++20 保留模式 UI 库：自写软件光栅、自研 TTF 字体引擎，内核不含任何平台头文件。
> 本文只说明**目前已经实现的能力和它的边界**：形态、架构、能力清单、已知限制、代码地图、硬约定。
> 下一步做什么见 `docs/HANDOFF.md`，分阶段验收与兼容边界见 [实施记录](WINDOWS-IMPLEMENTATION.md)。

## 一、规模与形态

| 项 | 数值 |
|---|---|
| 自有代码 | 约 10.38 万行 / 360 个文件（`src` + `include`，2026-12-22 实测） |
| 字体子模块 `nkfont` | 约 1.53 万行 / 69 个文件（自研 TTF/TTC 解析，唯一真源） |
| 控件 | `include/nakedui/widgets` 下 66 个公共头，含控件与配套类型 |
| 测试 | Windows 下 139 个 `*_test.cpp`、139 个 CTest 注册项（120 自动 / 18 桌面 / 1 `deferred`） |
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
| 动效与光效 | `paintSurfaceGlow` 是**唯一**一处光晕绘制实现（按钮 / 日历日格 / 命令组 / 功能区翻页器共用，同心同圆角）；浮层分级缩放 + 8dp 上浮 + 组透明（300/220ms）；图表入场与数据切换；主题切换穿底淡入；`Application::setScrollInertia` 滚动惯性总开关（默认关）；`Application::setReducedMotion` 与 `Widget::setMotionEnabled` 逐级可关 |
| 浮层 | 菜单级联、Tooltip、Toast / Notification（95% 实底卡片 + 语义色层 + 左侧类型竖条、堆叠与排队、入场缩放淡入 / 到期缩小淡出、可带操作按钮）、Esc/点外关闭、贴边翻转定位 |
| 滚动 | `ScrollView`（视口裁剪 + 子控件剔除）、`ScrollArea`、`VirtualList`（池化 + 变高前缀和）；滚动条三态策略 × 两档位置、静止 4dp / 显形 9dp、宽判定带 |
| 窗口 | 无边框窗口、自绘标题栏（五段布局 + 插槽）、窗口按钮、缩放边、跨 DPI、1px 描边 |
| 资源 | SVG 路径解析（91 个字形 / 266 条路径，供 51 个 `IconId` 取用）、PNG 解码、位图、九宫格 |
| 支撑设施 | `nui::Timer`（对象化定时器，一次性/周期/重启/`singleShot`、析构自停）、`json.h`、`sort.h`（8 种排序 + 比较器）、`anim.h`/`easing.h` |
| 线程与生命周期 | `dispatch.h`（`post` / `postUnique` / `invokeSync` / `isUiThread` / `processEvents`，等价 `invokeMethod`）、`Signal` 四档连接类型（Direct/Queued/Blocking/Unique）、`guard.h`（`Guard` / `Trackable` / `Connection`，控件析构后连接与队列任务自动失效）、`Application::aboutToQuit` |
| 文件与配置 | `file.h`（整文件读写/原子写/列目录/已知目录/时间戳）、`settings.h`（JSON 落地，`/` 分段 key）、`file_watcher.h`（轮询式改动监视） |
| 拖放 | `DropEvent` + `Widget::dropEvent` + `Window::dropFiles`，平台侧 `WM_DROPFILES`（从资源管理器拖文件进窗口） |

### 3.2 控件（公共头 66 个）

`Panel` `Label` `Button`（含 `ButtonVariant`）`CheckBox` / `RadioButton` `ComboBox` `Slider` `LineEdit`（IME/选区/撤销/复制粘贴）`PlainTextEdit`（多行/行号/软换行/撤销/IME）`SpinBox` `DoubleSpinBox` `Calendar` `DateEdit` `DateTimeEdit` `TimeField` `Switch` `ProgressBar` `Splitter` `Toolbar` `Menu` `Popover` `PopupWindow` `GroupBox` / `CardGroupBox` `Expander` / `AccordionMenu` `ContentPanel` `SegmentedControl` `BreadcrumbBar` `StatusBar` `ScrollArea` `ScrollView` `VirtualList` `ListView` `TableView` `PropertyGrid` `Chart` `GraphicsView` `TabWidget` `TitleBar` / `TitleBarButton` `Image` `Toast` / `Notification` `Dialog` `InputDialog` `Wizard` `LoadingSpinner` `FilterPanel` `ChipRow` `TreeView` `CommandButton` `CommandGroup` `RibbonBar` / `RibbonPage` / `RibbonForm`，取色四件 `ColorButton` / `ColorEditor` / `ColorPickerPanel` / `ColorPickerPopup`，以及 Dock 六件 `DockTypes` `DockWidget` `DockArea` `DockContainer` `DockManager` `DockAutoHide`。

关键部件的档位：

- **TableView**：纯虚拟化（固定行高 O(1) / 自动行高前缀和二分）、表头三件套（文字/排序箭头/筛选漏斗）、三态排序、`ResizeMode` 四态 + `stretchLastSection`、单元格编辑、自动换行、查找替换、列级对齐、`FilterTableModel` 值索引与级联、框选。104 万行现算 Model 单帧 0.015–0.023 ms。
  - 拖动分隔线调整列宽，双击分隔线按内容适配。调用 `setColumnsMovable(true)` 可开启拖动标题换序，`columnsMovable()` 查询当前开关。拖动时按 Esc 取消，松手完成换序后发出 `columnMoved(模型列号, 原显示序号, 新显示序号)`。默认关闭，关闭时保留当前顺序，换模型或列数变化时恢复模型顺序。
  - 列宽、排序、筛选、编辑和命中测试均使用模型列号。框选矩形的左右边界按显示序号计算。用 `logicalColumnIndex(显示序号)` 查询模型列号，用 `visualColumnIndex(模型列号)` 查询显示位置。
  - `setFindReplaceEnabled(true)` 开启非模态查找替换窗口，默认关闭。表格获得焦点后按 Ctrl+F 打开，Enter / F3 查找下一个，Shift+F3 查找上一个，Esc 关闭。重复打开保留输入。代码也可调用 `openFindReplace()`、`closeFindReplace()`，用 `findReplaceEnabled()` 和 `findReplaceOpen()` 分别查询开关与窗口状态。
  - 查找按列的显示顺序循环，命中后居中定位。“全字匹配”要求整格内容相等，查找和两种替换共用同一规则。使用 `FilterTableModel` 时仅操作筛选结果，写入由模型的 `setCellText` 决定。内置模型合并批量写入的通知。窗口开关不影响已有的 `findNext`、`replaceAt`、`replaceAll` 程序化接口。
- **Ribbon**：页签四档样式、拖拽换序、右键菜单、溢出翻页、双击折叠；密度三档、组标题开关、两种溢出策略、折叠组真面板；`RibbonCommandRegistry`（category / kind / shortcut / keyTip / roles）+ 四路加权搜索 + NFKC 归一 + 命令面板（真 `LineEdit`）；KeyTip（Alt 150ms 延迟、前缀收窄、中文输入）；项级键盘光标导航；`RibbonQuickAccessBar` + 共享 `RibbonQuickAccessModel`；`RibbonLayout` 覆盖模型（文本/JSON 双向、`applyLayout`、版本迁移、`reset*`）；自定义模式视觉层与自定义对话框（树 + 复选框 + 组/项差量 + 新建页/新建组 + 布局树拖拽换序）；画廊绑表；UIA provider（页签 / 组 / 命令，与 TreeView 共用一套）。
- **RibbonForm**：标题带与页签行同高、底色同取、底边线透明，视觉上一条连续 chrome；工作区槽位；QAT 可在标题栏 / 页签行两侧切换。
- **TreeView**：`TreeModel` 抽象 + `VectorTreeModel` 内置实现，视图只认模型，中间叠一层 `SortTreeModel` 做排序投影；`tree_proxy_model.h` 提供 `FilterTreeModel` / `SortTreeModel` 代理（保留命中路径、同层稳定排序、id 原样透传）。惰性加载（`hasChildren` / `isLazy` / `fetchChildren`，默认实现走 `childCount`，老模型不改）；细粒度结构通知（`nodeInserted` / `nodeRemoved`）只替换受影响的可见行，不再整表重建；多列 + 表头（标题、点击排序、拖拽调宽、双击量宽、右键显隐列）；单/多/扩展三档选择（Ctrl 点选、Shift 连选、Ctrl+A、Alt 框选）；三态勾选（聚合在 Model）；行内编辑（Enter 提交 / Esc 取消 / 失焦提交）；单元格内嵌真控件（工厂 + 复用池 + binder，可见区外实例归零）与伪控件装饰器 `setCellDecorator`；拖拽换序与改父（`setDropValidator`、`nodeMoved`）；固定行高按除法、可变行高走前缀和 + 二分；type-ahead、`*` / `+` / `-`、F2；右键菜单、截断 tooltip、层级引导线、交替底色、网格线；`saveState` / `restoreState` 含 JSON 往返；另带 Win32 UI Automation provider（与 Ribbon 共用 `win32_uia.cpp`）。展开/收起走渐进动画：收起前把要退场的子行几何一次性快照下来（结构一改这些行就从 `rows_` 里没了），展开后按新行重取；滚动与视口变化只重锚（`reanchorBranch`）不中断动画，起步第一帧内到达的结构/布局抖动也只重锚（`cancelBranch` 的起步宽限）；箭头旋转与勾选淡入按 `TreeViewStyle.expand` 过渡，状态改变前先把旧值播种进绘制缓存，节点首次被绘制也不会瞬跳。
- **日期时间四件（2026-12-21 新增 `TimeField`）**：`Calendar` 单日 / 区间选择、`min`/`max` 限制、点标题进 4×3 年视图（切换动画）、月份翻页按方向淡入淡出、日格 hover 淡入光晕（与按钮共用 `paintSurfaceGlow`，同心不偏）、年月标题改为文字变主题色；`DateEdit` 以复合面板（日历 + 时分秒）弹层，`Calendar::setSurfaceVisible(false)` 让裸日历融进外层一次底板，`overlayCornerRadius` 与浮层卡片圆角同口径；`TimeField` 是时分秒单列 `TimeWheel`，滚轮 / 点上下格 / 方向键都能改，值变化从 ±1 过渡回 0。
- **`Chart`**：线 / 柱 / 饼三型，状态机（`Ready` / `Empty` / `Invalid` / `InvalidPie` / `TooSmall`）。饼图重做成平涂 + 1dp 背景色切缝（去掉早期径向亮斑与中央白高光）；折线入场按弧长驱动的笔尖描线（520ms `inOutCubic`），面积、数据点与轴标签随笔尖到达；柱状图入场与 `startDataMix` 数据切换。
- **`CommandGroup`**：按 Ribbon 三档密度（Large/Medium/Small）自动适配，组内承载真 `RibbonButton` 而非自绘假按钮；选中滑块按组矩形（含圆角）裁剪，滑动中间帧不溢出组外；组四周留 4dp 光晕渲染空间（`kGlowPadDp`，`contentStart` / `contentEnd` / `sizeHint` 同步）；溢出翻页器常态完全透明只留 chevron，hover / 按下铺主题色底（`accent@84` / `accent@140`），底片只圆外侧两角。
- **`SpinBox`**：连点箭头时系统把第二次按下发成 `WM_LBUTTONDBLCLK`，控件接收这一路（否则等于丢一次点击，手感是"点了没反应、要等一下再点"）；`PropertyGrid` 内的数值格同样连续编辑。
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
- **Toast / Notification**：卡片先铺 `OverlayStyle::cardBg` 实底、再叠语义色层（`toastInfo` / `toastSuccess` / `toastWarning` / `toastError`）与左侧类型竖条，两层合成后 95% 不透明（`kToastCardOpacity` / `kNotificationCardOpacity`，底色层 alpha 由这个目标反解）——既不是"半透明语义色"那样被背景穿透到读不清，也不至于死板无透感。Toast 顶部弹出、多条堆叠（`toastGap`）、入场缩放淡入 / 到期缩小淡出、可点击关闭；`Notification` 默认独立顶层窗口（不改主窗脏区），支持标题 + 正文 + 操作按钮、同屏上限与排队提升、`dismiss` / `dismissAll`，卡片内容整体光栅后随动画缩放。
- **Dock**：分割树、四步落点（容器四边条 + 区域十字 + 页签插入光标）、页签拖拽浮出与拖回、整组浮出（拖标题带 / 拖页签组）、浮窗停回原位（记父分割器路径 + 索引 + 比例）、跟手窗透明度（拖动 0.88 / 收进自动隐藏边 0.66）、拖拽中抑制 tooltip、Esc 取消、Flyout 四边自动隐藏、页签溢出改滚动键、JSON v4 快照（兼容 v2 和 v3）、命名视角（perspective）、真中央块、Toast 抬到模态之上、F6 区域轮换与 Ctrl+Tab 面板轮换、跨窗口（主窗 ↔ 浮窗）拖拽。
- **字体**：双路径可切换——GDI `GetGlyphOutlineW` 与自研 `TtfFontEngine`（`nkfont`：GPOS、CFF、可变字体、彩色字形、子集化、回退链），默认走自研路径。

### 3.3 基于 NakedUI 的应用与界面展示（2026-12-22 更新）

![手风琴窗体 · 原生 Windows 11 Acrylic](images/readme-accordion.png)

`AccordionForm` 手风琴窗体：原生 Acrylic 半透明主窗体、展开段与可收起窄轨、窄轨点击弹出面板、圆角联动，以及按窗口强度派生的控件表面透明度。

![NakedZip · 基于 NakedUI 的解压缩工具](images/readme-nakedzip.png)

**NakedZip**：基于 NakedUI 构建的独立解压缩工具。界面使用无边框 Acrylic 半透明主窗体、自绘命令工具栏、最近打开列表和快捷操作卡片，是 NakedUI 在完整桌面应用中的实际落地案例。

更多通用组件截图（选择与分段、文本输入与下拉、数值与取色、树/表数据视图、主题总览）见仓库根目录 `README.md` 的「界面展示」。

其余在用的库能力：窗口级派生表面透明度总开关（`Window::setSurfaceDerivationEnabled` / `setSurfaceDeriveOpacity`）、`TableView::SelectionMode::MultiRow` 整行多选、`Splitter` 抓手胶囊与拉线样式、原生 Acrylic 交换链 `ResizeBuffers` 原地缩放，以及恢复 `WS_CAPTION` 后的最大化/最小化系统动画与 Snap Layouts 浮层。

## 四、已知限制

都是当前实现的取舍，不是待办；要做的事在 `docs/HANDOFF.md`。

| 部件 | 限制 |
|---|---|
| Ribbon | `effects` 开关只有声明、无消费方；`applyLayout` 是"布局即权威"（传片段会删掉未列出的页/组）；页签行搜索是文字按钮 |
| Ribbon | 标题带与页签行只是视觉一体化，窗口按钮不在页签行里 |
| TreeView | `setAllExpanded` 在惰性模型下只能展开已加载分支；UIA 用例 `treeview_uia_test` 单列 `deferred` 复跑 |
| TableView | 自动行高超 5000 行是"量到才准"；自动列宽只量可见 200 行；布局动画未接 |
| Window | 菜单 / 浮层无真投影（"控件矩形即脏区"不越界绘制）；焦点链是简单顺序 |
| Dock | 浮窗置顶是硬 TOPMOST，会压住其它应用窗口 |
| 文字 | 竖排接口 `Canvas::drawTextRotated` 已有，尚无控件使用；gamma 校正默认关闭 |
| 控件 | `SegmentedControl` 每段只有文字；`StatusBar` 没有 `addSeparator()`；`BreadcrumbBar` 不接受焦点；`ContentPanel` 的裁剪依赖圆角半径，`setContentRadius(0)` 时由调用方保证不越界 |

## 五、代码地图

| 路径 | 内容 |
|---|---|
| `include/nakedui/nakedui.h` | 聚合头（按层分组的完整清单） |
| `include/nakedui/core/` | 应用/窗口/控件树/事件/信号/布局/脏区/计时/绘制指令/颜色 |
| `include/nakedui/anim|theme|data|model|concurrency/` | 补间、主题、数据、模型、任务队列 |
| `include/nakedui/graphics/` | 几何、变换、路径、描边、画布、位图、字体、字形、图标、SVG |
| `include/nakedui/widgets/` | 66 个公共头，含控件与配套类型 |
| `src/core/` | 控件树、窗口、应用、事件分派、布局、浮层、引擎、脏区 |
| `src/anim|theme|data|model|concurrency/` | 从 core 拆出的独立关注点 |
| `src/graphics/` | 路径、形状、描边（纯几何，不碰像素） |
| `src/raster/` | 光栅器、Surface、tile 调度、图层缓存、显示列表录制、字形图集 |
| `src/text/` | 排版、字形缓存、TTF 引擎适配、双向/竖排、字体目录扫描 |
| `src/image/` | PNG/BMP 解码、缩放、九宫格、SVG 路径解析 |
| `src/widgets/` | 控件实现。表格按列布局、编辑、剪贴板、查找、历史、查询和合并分文件，其他分组见 `docking/ ribbon/ tree/ scroll/ text/ color/` |
| `src/platform/win32/` | 窗口过程、消息循环、DPI、DWM、上屏、字体轮廓、`win32_uia.cpp`（UI Automation provider） |
| `nkfont/` | 自研 TTF/TTC 解析子模块 |
| `tests/` | 139 个 Windows 测试源，另含素材和仓库外消费样例 |
| `bench/` | 渲染演示与像素基线 |
| `examples/NakedUIDemo/` | 通用控件、Ribbon 与 Dock、手风琴三套示例 |
| `assets/` | 图标、字体、图片资源 |

## 六、硬约定（破一条就会出连锁问题）

1. 内核里不许出现平台头文件。
2. 颜色一律预乘 alpha，用 `Color` 接口，不手工拆通道。
3. `dp()` 只在录制阶段用一次；`stroke*` 的 `width` 已是设备像素，控件层走 `visualStroke`。
4. 样式函数不读控件状态（不调 `theme()` / `isEnabled()` / `hasFocus()`），一切经参数进来。
5. 样式不写死在控件里，颜色/圆角/线宽全部来自 `Theme` token。
6. 改完必须零告警。
