# NakedUI 交接文档：下一步做什么

> 这份文档只回答两件事：**下一步做什么、即将实现的部件长什么样**。
> 能力总览、尾项全表、已完成部件的已知缺陷，见 `docs/OVERVIEW.md`。
>
> 基线：2026-12-14，`master`（含同事的 TreeView 高级档 `2fc0524`、`PlainTextEdit`、Popover + 取色系、`GroupBox` / `CardGroupBox`、`Expander` / `AccordionMenu`、`ContentPanel` / `SegmentedControl` / `BreadcrumbBar` / `StatusBar`，以及 Dock 的浮窗容器化 / 浮窗独立于主窗）。接手前先跑一遍第五节的命令，确认基线是绿的。

## 一、当前进度判断

- **Ribbon**：能力面已到 90% 左右。R1–R8 全部收口；R9（平台面）里 UIA provider 已随 TreeView 那批写好（`win32_uia.cpp`），i18n 还没开。加上已明确排除的动画、就地拖拽、特效，剩下的全是集成面：i18n、UIA 回归、布局差量节流、`effects` 消费方。
- **Dock + 字体引擎**：两块底座已落地（分割树、四步落点、浮窗拖拽、Flyout、JSON 快照；GDI 与自研 TTF 双路径）。浮窗从 2026-12-14 起**自带一棵 `DockContainer`**，窗内与主窗同构（四边箭头、窗内切分、页签跨格插入），并且**不随主窗最小化**（`WS_EX_TOOLWINDOW` + TOPMOST，无 owner）。
- **TreeView**：高级档已由同事一次性实现并合入（`2fc0524`），原 23 条缺口（A1–A4 / B1–B10 / C1–C6 / D1–D2 / E1）全部落地，详见第二节。
- **`PlainTextEdit`**：已落地（见 §4.2），十万行打开 7 ms，单测 63 条全绿。
- **`Popover` + 取色系**：已落地（见 §4.3），四件套 + 浮层基座，单测 78 条全绿。
- **`GroupBox` / `CardGroupBox`**：已落地（见 §4.4），一个控件两种外观（Frame / Card），单测 63 条全绿。
- **`Expander` / `AccordionMenu`**：已落地（见 §4.7），折叠段落 + 互斥手风琴，单测 90 条全绿。
- **容器与导航件**：已落地（见 §4.8），`ContentPanel` / `SegmentedControl` / `BreadcrumbBar` / `StatusBar` 四件，单测 40 + 59 + 41 + 56 条全绿。
- **真正的空白**：`effects`、i18n、控件级动画编排；`Sidebar` / `NavigationBar` / `CommandLinkButton` 一类还没有。UIA 代码已就位但按用户决定挂起。

所以下一步主线是 **Dock 尾项与 Ribbon 集成面**（队列见第三节），容器与导航这一档已经收口。

## 二、刚合入的 TreeView 高级档（接手要点）

原清单的 23 条缺口——A1–A4（惰性、代理、细粒度通知、每列视觉）、B1–B10（多选、列头、调宽、编辑、右键、键盘、拖拽、tooltip、点击细化、内嵌控件）、C1–C6（增量摊平、可变行高、引导线、网格、滚动保位、伪控件）、D1–D2（状态持久化、UIA）、E1（布局树拖拽）——同事已一次性实现，合入提交 `2fc0524`。**不要再按旧清单重做**，接手只需要知道下面四件事。

**代码分布**：公共头只有 `treeview.h`（347 行），实现拆成 `treeview.cpp`（结构、几何、行维护）、`treeview_paint.cpp`（表头、行、装饰、拖拽指示线）、`treeview_cells.cpp`（编辑与内嵌控件宿主）、`treeview_interaction.cpp`（鼠标、键盘、拖拽、框选）、`treeview_state.cpp`（`saveState/restoreState` 与 JSON）；模型侧 `tree_model.h` 新增 `hasChildren/isLazy/fetchChildren`、`cellIcon/cellForeground/cellBackground/cellFont`、`nodeInserted/nodeRemoved`，代理在 `tree_proxy_model.h`（`FilterTreeModel` / `SortTreeModel`）。

**几条容易踩的行为**：

- `model()` 返回的是 `ordered_`（排序投影），要原始模型用 `sourceModel()`。
- 行内编辑只在内置模型上写回文本；外部模型必须自己处理 `editCommitted`。
- 内嵌控件工厂与 binder 在 UI 线程执行，binder 里只更新实例数据，别在绑定时改树结构。
- 过滤或排序生效时，代理上的手动换序被禁用（避免顺序互相打架）。
- 惰性模型下 `setAllExpanded(true)` 只展开已加载的分支。
- 固定行高时行命中走除法；给了 `RowHeightProvider` 才建立前缀和与二分，两条路径都保留。

**已知未收口**：`treeview_uia_test` 在本机红（`ElementFromHandle` 取不到根片段，UIA 整体按用户决定挂起）；`treeview_demo` 还没挂进 `gallery`。

**回归口径**：`treeview_test` 覆盖代理、惰性、十万节点增删、可变行高、拖拽、编辑、状态往返与一万行控件回收；`ribbon_test` 用真实鼠标分发验证自定义对话框的草稿与应用。改 TreeView 跑这两个就够，UIA 那套暂不列入验收。

## 三、后续排队（按价值）

1. **容器与导航件** —— 已完成（`GroupBox` / `CardGroupBox` 见 §4.4，`Expander` / `AccordionMenu` 见 §4.7，`ContentPanel` / `SegmentedControl` / `BreadcrumbBar` / `StatusBar` 见 §4.8）。
2. **Dock 尾项** —— 旧清单大半已落地（透明度、Esc、浮窗原位、整组浮动、键盘轮换、页签溢出都做了）。2026-12-14 又补完两件：**浮窗自带 `DockContainer`（窗内四边箭头 + 窗内切分）**、**浮窗不随主窗最小化（去 owner + `WS_EX_TOOLWINDOW` + TOPMOST）**；同日二轮把浮窗内拖动的手感对齐主窗（**指针在窗里就一直画落点**、**中央/并组可命中**、**跟手窗压在浮窗和指示层之上**），修掉"拖分割条炸在光栅化里"的崩溃（`Surface::safeClip()` 全覆盖 + 浮窗销毁/延迟删除不再留野指针），并把**页签带显隐改成状态驱动**（拖出一页就收起、拖回来自己恢复），**浮窗最小化改成真的进任务栏**（最小化那一刻临时去掉 `TOOLWINDOW`/`TOPMOST`，从任务栏点回来再装回去），**整组浮窗拖回主窗改成整组搬**（窗内切了好几格也一起回来，并在主窗里并成一格多页）。同日三轮把**工作区（中央区）改成内层停靠世界**（见 §4.9：内部可劈分/并页签/占位拖动调页序，与外层双向隔离，永远钉中央，不可关，关掉最后一篇留空工作区，透视连带存内层树），并补了**两级关闭键 API**。剩四条：浮窗内多格树进快照、主区域被摘走后的 `rebindArea` 是否要"记住原主区域"、一次落点偏移实测、浮窗副格单页的页签拖不动。清单见 `OVERVIEW.md` §4.2。
3. **Ribbon 集成面** —— `effects` 消费方、`setRole` 发信号、批量灌命令入口、`applyLayout` 差量节流。
4. **UIA 收口** —— provider 已写好（TreeView + Ribbon），差的是回归测试；按用户决定最后处理，和 i18n 一批。`PlainTextEdit` / 取色系的 UIA 也并进这一批。
5. **`effects` 与控件级动画编排** —— 最后做。

## 四、即将实现的部件：功能需求

### 4.1 TreeView（已完成，留作回归口径）

原来列的需求——惰性子节点、过滤/排序代理、多选、列头（排序 + 调宽 + 显隐）、行内编辑、右键菜单、type-ahead、内嵌真控件、内嵌伪控件、状态持久化、拖拽换序、可变行高——已全部实现。

非功能要求同样达成：十万节点打开与末尾增删在单测里计时；滚动只处理可见区间；可见区外常驻子控件为 0（一万行滚动用例里工厂实例数恒定为 5）。UIA 是唯一没验收的一项，挂起。

### 4.2 PlainTextEdit（已完成，留作回归口径）

原需求——按行存储 + 只排版可见行、十万行不卡、选区/撤销/剪贴板、IME、导航、软/硬换行、只读/最大长度/Tab/行号栏、三个信号——已全部实现。

**代码分布**：`include/nakedui/widgets/plaintextedit.h`（公共头，约 270 行）；`plaintextedit.cpp`（文档模型、撤销栈、排版与几何、绘制）；`plaintextedit_input.cpp`（鼠标、键盘、输入法、滚轮）。外观复用 `LineEditStyle`（输入框一族共用 token，换主题不用改两处），行号栏底色取 `theme().surfaceAlt`。

**几条实现口径，改之前先看**：

- 文档是 `vector<string>`，每行一条；`lineStart_` 存行首字节偏移（末尾会多算一个"虚拟换行"，`byteLength()` 因此减 1）；视觉行数在 `rows_` 里按行缓存，`rowPrefix_` 是前缀和，`rowDirtyFrom_` 标记从哪行起作废。
- 对外位置一律是**全文 UTF-8 字节偏移**；内部是 `(行, 行内字节)`。`setCursorPosition` 落在码点中间会自动退到码点起点。
- 所有改写只有一个出口 `replaceRange(a, b, text)`；撤销/重做是它的逆操作，只存"删掉的串 + 插入的串"，不存整篇快照。连续打字/连续退格各合并成一条记录，栈封顶 500 条。
- 软换行宽度取 `areaRect().w`（已扣内边距、行号栏、竖向条）。**竖向条在软换行模式下总是预留 9dp**，避免"有没有滚动条"来回抖；不换行模式按内容高度决定。
- `visualLineCount()` 在 ≤2000 行时全部量准；超过 2000 行按 1 行/条估值（真量就是排版全篇，正是要避免的），滚到哪儿量到哪儿。这是**已知近似**，不影响命中与绘制。
- 字面 `\t` 显示时按一格宽画（不展开），Tab 键插入的是软空格——所以列对齐靠 Tab 键，老文本里的硬 Tab 不会对齐。这是有意的简化。
- 横向滚动范围取"视口里见过的最宽一行"（`widestSeen_`），不去全量量十万行；所以横向滚动条长度会随可见内容变化。

**回归口径**：`plaintext_edit_test`（63 条）覆盖打字/回车/行首退格/跨行删除、撤销重做与合并、500 条封顶、码点边界、点击命中和 `layoutText` 逐点对齐、软换行视觉行数、十万行打开与跳转、`appendPlainText` 一万次（日志场景）、只读、IME 上屏、Tab 缩进、换行归一与信号、行号栏整行选中，以及一帧真录制（`DisplayListCanvas` + `CmdType::Text` 计数）。

**还没接的**：UIA（`TextPattern`/`ValuePattern` 没做，和 UIA 那一批一起）；RichText/语法着色（明确不做）；`grep`/查找替换（Table 已有 `findNext`，编辑器侧没接）。

### 4.3 Popover + 取色系（已完成，留作回归口径）

原需求：`Popover` 能装任意控件、点外/Esc 关闭、贴边翻转；取色四件 `ColorButton` / `ColorEditor` / `ColorPickerPanel` / `ColorPickerPopup`；HSV↔RGB 往返 ≤ 1、拖动只脏色板、出口是一个 `Color`。全部实现。

**代码分布**：`widgets/popover.h` + `popover.cpp`（约 200 行）；`widgets/colorpicker.h`（四个类的公共头）；`colorpicker_panel.cpp`（板/条/预设与拖动）、`colorpicker_editor.cpp`（数值与 Hex）、`colorpicker.cpp`（组合浮层 + 按钮）；HSV 换算与 Hex 解析在 `include/nakedui/core/color_hsv.h`（纯头，不依赖窗口）。

**几条实现口径，改之前先看**：

- `Popover` 直接复用窗口的 `OverlayPolicy::DismissOnOutsideClick`：点外关闭、Esc 关闭、关闭时 `overlayClosing()` 把焦点还给 owner —— 这一套和 `Menu` 完全一样，不要另起一套浮层机制。
- 层级就是浮层链的加入顺序（后加在上）。`Menu` 与 `Popover` 谁后开谁在上面，没有额外的"菜单永远最上层"规则。
- 非模态浮层**不进窗口的 Tab 主链**。`Popover::keyPressEvent` 自己收集子树里的可聚焦控件做循环；子控件（`LineEdit`）不认 Tab 时会冒泡上来，正好接住。
- 卡片外观复用 `MenuStyle`（`resolveMenu`），不新增 Style 结构；面板/编辑器只画内容，不画底板。
- 面板的 HSV 是权威值：`setColor` 读到灰阶（`s=0`）保留旧 `h`、读到纯黑（`v=0`）保留旧 `h/s`，否则把明度拖到底再拖回来色相会跳回红。`color_` 仍存**精确输入值**，不让往返误差出现在 `setColor` 之后。
- 拖动时的脏区是"色板矩形 + 指示器半径"，改色相额外脏色相条，改 alpha 只脏透明度条；SV 变化会顺带脏透明度条（它的预览色跟着变）。别改成整块 `update()`。
- Hex 输入接受 6 位或 8 位；**显示固定 6 位**，alpha 走独立的 A 字段。6 位输入保留当前 alpha，不会被解析成 255。
- 色板指示器圆心夹在板内（`v=1` 时白圈不被切半个）；色相条用两段四色标渐变（`Brush` 上限 4 个色标）。
- `ColorButton` 不持有浮层指针：`isOpen()` / `closePopup()` 都是扫 `window()->overlays()` 找"content 是我的 ColorPickerPopup"。这样点外关闭、窗口析构都不会留悬垂指针。

**回归口径**：`colorpicker_test`（78 条）覆盖 HSV 全网格往返（最大误差 0）、Hex 解析/格式化、面板几何与 alpha 条开关、色板/色相/透明度拖动（含保留 alpha）、预设点选、数值与 Hex 双向同步、非法输入不改色、Popover 翻转/夹紧/Esc/Tab 循环、按钮开合与转发、三块绘制冒烟。

**还没接的**：UIA（取色器没有 `ValuePattern` / `RangeValuePattern`，和 UIA 那批一起）；色板不支持键盘微调（方向键留给宿主）；没有"最近使用颜色"；`ColorPickerPanel` 的预设是固定 16 格，宿主可 `setPresets` 换掉。

### 4.4 GroupBox / CardGroupBox（已完成，留作回归口径）

原需求：属性面板与设置页要一个"带标题的内容容器"，且要能顶替 PipeUI 的 `CardGroupBox`。做法是**一个控件两种外观**，不是两个控件：

- `GroupBoxLook::Frame`：只有一圈描边，标题在框内左上、用次级文字色，**底板透明**——它能叠在卡片、侧栏、对话框任何一层上，不会带出自己的色块。
- `GroupBoxLook::Card`：卡片底（`theme.surface`）+ 顶部标题带（`theme.surfaceAlt`）+ 左侧强调条（`theme.accent`）+ 外框，即原 `CardGroupBox` 的样子。
- `CardGroupBox` 只是把外观钉死在 `Card` 的子类，`title` / `setTitle` / `isAccentVisible` / `contentPadding` / `contentRect` / `contentRadius` / `addContentWidget` / `contentLayout` 与 PipeUI 原 API 同名同义（`contentLayout()` 返回 NakedUI 的 `Layout*`）。

**几条实现口径，改之前先看**：

- 标题带高度**按字体行高实测**（`measureTextStandalone("Ag")`），不按标题文字量：换长标题不会把带子撑高，带内用 `TextEllipsis` 截断。行高按 `scaleFactor()` 缓存，窗口换屏（缩放变了）自动重算。
- 内容边距不是自己摆的，而是写进 `layout()->margins()`，让基类的 `setGeometry → layout->apply` 一条路走完。Card 的上边距 = 标题带 + pad/2；Frame = 样式留白 + 行高 + titleGap。`setContentPadding(0)` 是"内容铺满"，标题仍然让开（不要把它理解成"连标题也不要留白"）。
- 边距变化但尺寸没变时，基类 `setGeometry` 会提前返回、不重跑布局，所以 `GroupBox::setGeometry` 自己在末尾补一次 `relayout()`。删掉这段会出现"换外观后内容区还停在旧位置，动一下窗口才对"。
- 绘制走 `paintGroupBoxVisual`（`visual.h`）：`shape` 非空时只接管底板，标题仍由库里画；标题带的填充必须 `clipRoundRect` 到卡片轮廓，否则带子会从圆角探出两个直角。
- 禁用态不另造一套色：标题降到 `textDisabled`、强调条向底板混合，其余照常。
- `sizeHint()` 额外把标题宽度算进最小宽度（空内容的分组框不该把标题截断），`minimumSizeHint()` 保底 160dp 宽、标题带 + 上下留白高。

**回归口径**：`groupbox_test`（63 条）覆盖两种外观的主题取色、内容边距与 `contentPadding` 覆盖（含 0）、子控件摆放与改尺寸、嵌套（卡片里放 Frame）、`contentRadius = radius - pad`、`sizeHint` / `minimumSizeHint`、`setStyle` 覆盖不被 `notifyStyleChanged` 丢掉、`titleChanged` 只在真变时发、四类绘制冒烟（Frame / Card / 关强调条 / 空标题 / 禁用 / 铺满）。

**还没接的**：分组框没有可勾选标题（`checkable`）与标题栏按钮槽位；标题带右侧没留通用按钮槽（`Expander` 的折叠箭头是直接覆盖 `titleTrailingRoomPx()` 实现的，见 §4.7）。清单底板用 §4.8 的 `ContentPanel`。

### 4.7 Expander / AccordionMenu（已完成，留作回归口径）

排队里只要求"折叠段落"，因此取的是 PipeUI `Expander` 的语义、砍掉 `AccordionMenu` 的侧栏那一套（rail 折叠 / 密度三档 / 阴影 / 段内 QAction 按钮都没做）：

- **`Expander` 继承 `GroupBox`**，不重写卡片绘制。构造默认 `Card` 外观；`setLook(Frame)` 就是一行描边 + 标题的折叠条。
- 新增 API：`isExpanded()/setExpanded/toggleExpanded`、`isChevronVisible/setChevronVisible`、`headerHeightPx()`、`Signal<bool> expandedChanged`。
- 标题带右侧折叠箭头用 `iconGeometry(IconId::ChevronUp/Down, dp(12), 1.8f)` 画路径（1.8px 描边，太细会糊成实心）；标题宽度自动减去 `titleTrailingRoomPx()`，不会压到箭头。
- 收起时 `sizeHint()/minimumSizeHint()` 高度 = `collapsedHeightPx()`：Card 是标题带高，Frame 是 `2×contentPad + 行高`；`paintBandHeightPx()` 覆盖成"取控件整高"，所以 Card 收起后整张卡就是标题带、标题垂直居中。
- 内容隐藏走 `layout()->itemWidget(i)->setVisible(expanded_)`，不动直接 `new` 在控件下的子节点（那是宿主自己的事）。
- 交互：标题带按下、同一区域松开才切换（拖出去松手 = 取消）；空格 / 回车切换，← 收起、→ 展开；`acceptsFocus()` 恒真。鼠标点击 `setFocusVisible(false)`，键盘焦点在标题带下沿画 `dp(2)` 的 `focusRing` 线（不画整卡焦点环，会和卡片边框打架）。
- **不做动画**：折叠即时生效，`setExpanded` 里 `updateGeometry()` 让父布局下一帧按新 `sizeHint` 重排；展开时先 `relayout()` 把内容摆回新边距。
- **`AccordionMenu`**：`std::vector<Expander*>`，`addSection(title)` 返回索引，**首段默认展开、其余默认收起**；`setExpandedSection(index)`（`-1` 全收、越界忽略）、`expandedSection()` 返回最后展开段、`isAutoCollapseSections/setAutoCollapseSections` 默认互斥、`setSectionLook` 整体换外观、`sectionSpacing` 默认 8dp、`Signal<int> expandedSectionChanged`。
- 段的摆放**不用 Layout**（`Layout::apply` 在 total < avail 且无 stretch 时会把余量平均分给控件，段会被拉高、内容区忽大忽小）：`reflow()` 按每段 `sizeHint().h` 从 y=0 依次 `setGeometry(Rect(0, y, width(), h))`，剩余空间留白；`reflow()` 不调 `updateGeometry()`（否则 `resizeEvent → reflow → 置父脏 → 再布局` 会自激），改由 add/toggle/set 这些真改 `sizeHint` 的入口显式调。
- `syncing_` 防互斥互收时的信号回环：`onSectionToggled` 在 `syncing_` 里直接返回；`setExpandedSection` 批量设置后只发一次信号。

**回归口径**：`expander_test`（90 条）覆盖默认态与显隐、收起后 `sizeHint` 只剩标题带、子项可见性、点标题带切换 / 点内容区不切换 / 按下拖出取消 / 右键忽略 / 禁用忽略、空格 / 回车 / ← / →、箭头开关与绘制指令数、Frame 收起高度、Accordion 首段展开 / 互斥 / `-1` 全收 / 越界忽略 / 关互斥多开 / 信号次数与值、段位置与宽度、段间距、展开段下方的段下移、`contentPadding(0)` 仍让开标题带。

**还没接的**：水平方向折叠（PipeUI 有 `orientation`）没做；没有折叠动画；`AccordionMenu` 的对齐 PipeUI 侧栏档（rail 折叠、density、阴影、段内命令按钮、段图标）没做——要做等于重开一套侧栏件，别顺手加。

### 4.8 ContentPanel / SegmentedControl / BreadcrumbBar / StatusBar（已完成，留作回归口径）

四个部件共用一套"Style 结构 + `resolve*` 函数"的取色口径（`style.h` 新增 `ContentPanelStyle` / `SegmentedStyle` / `BreadcrumbStyle` / `StatusBarStyle`，`style.cpp` 里四个 `resolve` 取 `theme` 的 surface / surfaceAlt / border / borderStrong / controlBg / controlHover / controlPressed / textPrimary / textSecondary / textDisabled / focusRing / accent / radius / borderWidth / fontNormal，小字号统一 `max(8, fontNormal-1)`）：

- **`ContentPanel`**：清单底板的统一实现，不再靠 `Panel` + 手写边距。自带一条纵向 `Layout`；`contentPadding`（`-1` 跟样式，默认 4dp）写进 `layout()->margins()` 后 `relayout()`；`contentRadius`（默认 `theme.radius`）通过 `Widget::setClipRadius()` 生效，绘制与子控件裁剪共用同一条圆角路径。`sizeHint = max(layout hint, 120×28 dp)`（布局 hint 已含边距，不重复加）。`notifyStyleChanged` 只在没有显式样式时置脏，`setStyle` 不会被主题变化冲掉。
- **`SegmentedControl`**：段**不建子控件**，纯"矩形命中 + 自绘"，因此没有 `AbstractItemListWidget` 那层开销。段宽按边界均分（`x0 + w*i/n`，余数落最后一段），滑块就是当前段矩形。交互：按下记段、同段松开才切换（拖出取消）、`mouseMove` 只改悬停 + 手型光标、`Left/Right/Home/End` 走键盘、禁用忽略；鼠标点出的焦点 `setFocusVisible(false)`。`paint` 顺序固定：轨道 → 未选中段 hover/pressed 底 → 滑块 + 描边 + `decor` → 轨道描边（压最上，段与段之间的分隔线靠它）→ 段文字 → 焦点环套在滑块外。`insertItem` 在选中段之前插入时选中自动后移（`if (current_ >= index) ++current_`）。
- **`StatusBar`**：**不用 Layout**（水平 Layout 会把没有 stretch 的槽位平均拉开）。左右两组槽位按各自 `sizeHint` 手动摆：右侧从右往左、左侧从左往右，垂直居中、间隔 `gap`；`rightAreaX()` / `messageRect()` 暴露几何给宿主断言。`showMessage` 非空时左侧常驻槽整体隐藏、`clearMessage` 恢复（几何始终照摆，不因显隐重排）；`addWidget` / `addPermanentWidget` / `removeWidget`（只摘不删）。
- **`BreadcrumbBar`**：`setPath` 归一化 `\`→`/`、按 `/` 拆非空段、逐段累计拼接（Windows `C:/Users`、POSIX `/usr/local` 都保留前导分隔符），根条目默认"此电脑"、路径是空串、`setRootEntryVisible(false)` 可关。`relayout()` 先按实测文字宽算总宽，放不下就找最小的 `firstVisible_` 让"「…」+ 箭头 + 末尾若干段"塞得下（至少留最后一段）；「…」用三个 `fillRoundRect` 小圆点画（库里没有省略号图标），点它 `Menu::popupAt` 列出被折掉的段。点段发 `pathActivated(累计路径)`（根条目发空串），双击任意处或点空白发 `editRequested`。**不接受焦点**（键盘进不去，`paint` 里的焦点环分支走不到）。

**几条实现口径，改之前先看**：

- 四个 `resolve*` 必须留在 `namespace nui` 内。最初用脚本追加到文件末尾（闭合括号之后）会报"`XxxStyle` does not name a type"，一报就是四条。
- `SegmentedControl` 的 `insertItem` 语义是"保持原选中项"，不是"永远让选中后移"：往选中位置**之后**插入时 `current_` 不变，写测试时别把期望值写反。
- `StatusBar` 的槽位是手动摆的，`setGeometry` 之后必须 `relayoutSlots()`；不要为了省事改成 Layout，否则右侧槽位会被拉宽。
- `BreadcrumbBar` 的 `crumbCount()` **含根条目**：`C:/Users/Administrator/Documents` 是 5 段（根 + `C:` + `Users` + `Administrator` + `Documents`），写断言时最容易数错。
- `Menu::popupAt` 在没有窗口时返回 `nullptr`（已有守卫），面包屑在离屏测试里点「…」不会崩。

**回归口径**：`contentpanel_test`（40 条）覆盖默认/覆盖边距与圆角、子控件摆放、`sizeHint`、显式样式不被主题冲掉、`shape` 接管底板；`segmented_test`（59 条）覆盖增删改段、选中信号只发一次、边界均分与余数、点击/拖出/键盘/禁用、绘制指令数；`statusbar_test`（41 条，2026-12-14 已按用户要求删除，`StatusBar` 的布局口径之后靠截图守）曾覆盖左右槽位坐标、消息显隐、`removeWidget` 只摘不删、`sizeHint`、绘制；`breadcrumb_test`（56 条）覆盖拆段与累计路径（Windows / POSIX / 反斜杠归一）、根条目开关、宽窗全显、窄窗折叠与「…」命中、点段激活、双击/点空白 `editRequested`、显式样式。

**还没接的**：`SegmentedControl` 每段图标 / 独立禁用 / Badge；`StatusBar::addSeparator()`；`BreadcrumbBar` 不支持键盘与可编辑输入框（只发 `editRequested`，控件的落地由宿主做）；`ContentPanel` 不提供内建滚动（要滚动套 `ScrollArea`）。

### 4.9 Dock 工作区（已完成，留作回归口径）

用户定的四条语义：①工作区内部支持拖拽停靠（并页签、四边劈分）；②与工作区外**双向隔离**（外面拖不进来、里面的文档也停不出去）；③工作区自身永不浮出 / 收边，永远钉在中央；④工作区不可关闭，关掉最后一篇文档后留一个**空工作区**；另外工作区标签要能**占位拖动**调页序、页签之间画**插入分割线**，关闭键默认开启并给两级 API。

**实现口径**：工作区不是新控件，就是"中央那枚 `DockWidget` 里再放一块 `DockManager`"——`setWorkspaceManager(mgr)` 一行接上。隔离天然成立（两套 `container_` / `floatWindows_` / 拖拽状态），落点判定、页签、劈分一行没改，不会碰到刚验完的 `dropTargetAt`。代价是快照要多存一段：`saveState()` 里多一个 `"workspace"` 键（内层 `saveState()` 解析进 JSON），`restoreState()` 在外层树摆好之后再恢复内层；透视本来就是 `saveState()` 的命名副本，所以"透视带上工作区内部布局"自动成立。

- 中央那枚面板由 `setWorkspaceManager()` 里 `setClosable(false)` + `applyCentralState()` 摘掉 `Movable/Floatable/AutoHideable`。
- `applyCentralState()` 以前整份拿 `centralFeatures_` 回写，钉住之后再 `setClosable(false)` 会被下一次 apply 无声抹回；现在**非受限位以"面板现在是什么"为准**，受限位只保留原值供解锁时还原。
- 关闭键两级：面板级 `DockWidget::setClosable(bool)`，区域级 `DockArea::setCloseButtonVisible(std::optional<bool>)`（`nullopt` = 跟当前页能力位走）。工作区文档页签默认就带关闭键（默认能力位含 `Closable`）。
- 占位拖动：`DockTitleBar::setDragState(dragged, insert)` 把被拖那枚从条上摘出来，按落点插一个**等宽空槽**（`layoutTabs()` 的 `order` 用 `-1` 表示空槽），其余页签回流；空槽画淡强调色 + 描边，落点分割线由 `paintTabInsertion()` 画在槽的左沿。管理器在 `refreshDragTarget()` 末尾统一刷（`updateTabPlaceholders()`），`cleanupDrag()` 收槽。落点是"插到两枚页签之间"时不再压一整片四边箭头，改成只画那条分割线（主窗与浮窗同一套）。
- `scroll_` 的语义跟着变成"`order` 里的起点"，无空槽时 `order[k] == k`，和以前完全一致。

**演示接法**（`examples/dock_demo/main.cpp` 里工作区目前仍是一枚 `TabWidget`，本轮没动那个文件）：

```cpp
auto* workspace = new DockManager();
dock_->setWorkspaceManager(workspace);
workspace->addDockWidget(DockSide::Center, new DockWidget("doc1", "P-003 管段 ISO 图"));
workspace->addDockWidget(DockSide::Center, new DockWidget("doc2", "弯头 R=1.5D 详图"), 前一块->area());
```

**回归口径**：`dock_test` `[13]` 覆盖隔离（两个方向）、工作区内部左右劈分、占位空槽与回落、关掉最后一篇留空工作区、两级关闭键、钉住后能力位不被抹回、透视与整份快照往返都带上工作区树。

**还没接的**：工作区文档能不能拖出成独立浮窗（内层管理器允许浮出，但"文档窗"是否算越出隔离边界用户没单独拍板）；跨内层/外层的 `focusNextDock` 轮换仍然各管各的。

### 4.10 自动隐藏边缘条的小标签（已完成，留作回归口径）

收进边缘的那枚竖条标签原本有三个毛病：图标看着偏右不居中、图标与竖排文字之间空一大截、横条（上/下边）上标题被省略号吃成 `图…`。

- **居中**：`Rect::adjusted()` 的三、四两个参数是"从右边/下边再往里收多少"，收边要给正数；老代码传的是 `-dp(6)`，等于把内容盒**撑大** 6dp，图标和文字整体右移半个字身。现在两侧都用正数内缩。
- **墨迹居中**：`iconGeometry()` 只对纯 path 图标做了墨迹归一，搬家自 PipeDraw 的那批（`fromGlyph`）保留原始 24 栅格坐标，窄条上偏得很明显；`paintIcon()` 现在用几何点集量一次墨迹框（`iconInkBox`，按 icon+size 缓存）再按墨迹中心对上方框中心。
- **图文间距**：竖排时图标贴格子顶端、文字紧随其后，缝只有一个常量（`kIconGapV = 2`，横排 `kIconGapH = 5`）；`cellExtent()` 与 `paint()` 共用同一组常量，量出来的格和画出来的内容严格对齐。
- **竖排文字偏前**：`TextRotate90` 是绕矩形中心转，但字形块在字身盒里（基线上方 ascent、下方 descent），墨迹块心比矩形中心偏 `(descent - ascent)/2`（9pt 下实测 4~5px），`rotateCenterShift()` 把矩形中心后移同样的量补回来。
- **省略号吃光**：`measureTextStandalone()` 给的是纯步进，排版按字形取整落笔还要再占几个像素；`cellExtent()` 末尾留余量（竖排 `dp(2)`、横排 `dp(6)`），否则横条上四字标题直接显示成 `图…`。

**回归口径**：`dock_test` 全绿、`nakedui_bench --verify` 仍是 `0 / 8294400 px differ`。观感用离线渲染取证（`build/shot_autohide.cpp`，临时工具不进仓库）：左/右竖条 + 下边横条各一张，量过图标与文字的墨迹中心都落在格子中线上、图文净空 4px。

### 4.11 悬停收边条标签时竖条闪一下（已完成，留作回归口径）

现象：面板收起后，鼠标一放到收边条标签上，那条竖条先闪一下才出面板。

真因是入场动画穿过收边条：`DockFlyout::position()` 老实现先 `setGeometry(target_)`（面板直接摆到最终位置，横跨收边条那一条）再 `setAnimated(true)`，下一帧把 `progress_` 归 0 从窗口外滑回来；中间这一帧加上滑入的若干帧都把收边条压住，横穿期间 `leaveEvent` 又抹掉悬停高亮，于是看着就是"闪一下"。

- `DockFlyout` 新增 `setEnterAnimation(bool)` / `enterAnimation()`：`position()` 里"落位即到位"分支把 `progress_` 直接置 1、`animatedIn_ = true` 再 `setGeometry(target_)`，不走 park 到画面外再滑回。
- 入场帧公式抽成 `frameFor(float progress)`，`position()` 的 park 与 `animate()` 共用，不再两处各算一遍偏移。
- `DockManager::openAutoHideFlyout()` 里对收边条弹出层关掉入场动画（落点本就在容器区，滑入必然横穿收边条）；普通浮出面板的动画能力保留。
- 顺带补一条可见性缺口：面板不再压住收边条以后，"当前展开的那一格"必须自己标出选中态，否则面板开着时整条看着没人选。`DockAutoHideBar::setActiveDock()` 由 `openAutoHideFlyout` / `closeAutoHideFlyout` 成对维护。

**回归口径**：`dock_test` 的 `[14] 自动隐藏弹出层的落位`——弹出层不走入场动画、落点 x 落在收边条右边（容器区内）、一帧 `animate()` 后几何不再变、展开时该格标签为选中且收起后清空。真机复核要看运行时数字而不是屏幕像素：窗口在 125% DPI 下自身坐标是 1568×1034，PowerShell 侧拿到的是虚拟化后的尺寸，用屏幕坐标去猜条的位置一定会猜偏。

### 4.12 底部状态条与右下角缩放柄（已完成，留作回归口径）

`dock_demo` 底部那条"就绪"原来是个裸 `Label`，不是 `StatusBar`——所以文字贴着左边缘、没有顶边框、右下角也没有缩放指示。换成 `StatusBar` 后前两样是现成的（`padX = 10` 的左侧留白、`border` 画的顶边线），第三样这轮补进组件：

- `StatusBar::setSizeGripEnabled(bool)`（默认开）、`isSizeGripEnabled()`、`sizeGripRect()`；柄是右下角逐行收尖的三道斜点，颜色 `textDisabled`（透明则退回 `text`）。
- 柄的占位从"右侧槽位左边界"与"消息区右边界"里一起扣掉，右侧常驻槽不会压到它（`rightAreaX()` 随之左移）。
- 光标：柄上 `SizeNWSE`，`leaveEvent` 回 `Arrow`；为此 `CursorShape` 增 `SizeNWSE`，win32 侧映射 `IDC_SIZENWSE`。
- **拖动窗口大小不归它管**：仍由窗口 `NCHITTEST` 报的 `HTBOTTOMRIGHT` 接（`win32_backend.cpp` 里自己算 `SM_CXSIZEFRAME + SM_CXPADDEDBORDER` 那圈），柄只做指示。

**回归口径**：`nakedui_bench --verify` 仍是 `0 / 8294400 px differ`；观感用离线渲染（`build/shot_statusbar.cpp`，临时工具不进仓库）量 `grip=(686,12 14x14)`、`message=(10,0 520x26)`，左侧留白 10px、顶边框 1px、柄落在右下 14×14 内。

### 4.13 侧边栏 Sidebar（已完成，留作回归口径）

PipeUI `Sidebar` 的对应物，`include/nakedui/widgets/sidebar.h` + `src/widgets/sidebar.cpp`。口径按"VS Code activity bar"那一套对齐：

- **结构**：外侧窄条（宽度 `max(30dp, 字高+12, 图标+16)`，互斥图标按钮）+ 内侧内容区（顶部标题带 + 页面栈）。内容区的圆角只圆**贴工作区那两侧的两个角**，贴窗口那一侧永远直角；标题带只圆它的内上角。外框 1px 线走装饰层（`setDecorPaint`），压在页面内容之上，否则线里侧那一半会被子控件的直角吃掉。
- **形状**：`cornerRadius()` 负值跟随主题 `radius`。非对称圆角（只有内侧两个角是圆的）没有现成 API，`sidebar.cpp` 里用 `PathData` 自己拼轮廓：外框环 = 外轮廓顺时针 + 内轮廓逆时针（nonzero 填充正好挖空中间），路径按"失效版本号"缓存，静态重绘不重建几何。
- **交互**：点未选中按钮 = 切页；点当前按钮 = 收起；收起态点任意按钮 = 展开并切过去。关闭键 = 收起 + `pageCloseRequested(index)`（页本身留着，想真删就在槽里 `removePage`）。
- **宽度自己管**：收起 = 本控件宽度动画到 `frameMargin*2 + 窄条`（`motionSlowMs`、`inOutCubic`），展开回到 `expandedWidth`。所以它适合直接 `setGeometry` 摆放；塞进 `Layout` 时只能吃到静态 `sizeHint`（布局会覆盖每帧宽度，动画看不见）。
- **抓手**：内侧 4dp，悬停/拖动时画三颗点、光标 `SizeWE`，拖动改 `expandedWidth` 并夹在 `setWidthLimits` 里。页面内容区主动让开这 4dp，所以抓手不会被页面吃掉鼠标。
- 状态：`saveState()` / `restoreState()` 只保 `index / collapsed / width` 三项（`key=value;` 串，不引 JSON 依赖）。

**回归口径**：`sidebar_test`（7 组 62 项）——默认值、增删页与可见性、贴左/贴右的内容区摆位（含标题带高度覆盖、关标题带、关抓手）、收起/展开的宽度与页面可见性、点按钮与关闭键的交互、状态往返、绘制冒烟（收起态指令数 < 展开态）。本机唯一没覆盖的是"真机 60fps 收起动画的观感"，靠 `build/shot_sidebar.cpp`（临时工具）离线对照。

### 4.14 卡片强调条越界与折叠卡高度（已完成，留作回归口径）

两个观感 bug 同一个根：**收起后的折叠卡被父布局拉高了**。

- `Expander::paintBandHeightPx()` 收起时返回 `max(bandHeightPx(), rect().h)`，卡片被拉多高，强调条就跟着画多高，于是"竖条太高"；条子自己圆角 2dp、卡片圆角 8dp，贴着左上角时还会从卡片轮廓外探出两个直角。
- 修法两条：
  1. `Expander::setGeometry()` 收起时把高度钳到 `collapsedHeightPx()`（= 标题带高），不再接受父布局的额外高度；
  2. `paintGroupBoxVisual()` 把强调条包在 `clipRoundRect(卡片轮廓)` 里画 —— 圆角处跟着卡片弧线走，取任何圆角半径都不会越界。
- 顺带把标题带的行反馈补上：`GroupBox` 新增两个 protected 虚函数 `headerHighlight01()` / `headerHighlightHeightPx()`，`paintGroupBoxVisual` 多两个带默认值的参数（`highlightHeight = 0, highlight01 = 0`），`Expander` 用它画 hover/按下的提亮（同样跟卡片圆角裁）。

**回归口径**：离线渲染里让 `Expander` 在收起态被要求 90px 高，实际几何必须回落到 `h == headerHeightPx()`；卡片圆角外 1px 范围内不应出现强调色像素（`build/shot_accordion.cpp` 里的越界计数必须是 0）。

### 4.15 手风琴段图标（已完成，留作回归口径）

PipeUI `AccordionMenu::setSectionIcon()` 的对应物，加在 `Expander` 上、`AccordionMenu` 转发：

- `Expander::setHeaderIcon(IconId)` / `headerIcon()` / `setHeaderIconSize(dp)`（默认 14dp，0 = 不显示）；图标颜色跟标题走（禁用态 `textDisabled`），位置贴标题文字左侧、垂直居中于标题带。
- 标题可用宽度靠 `GroupBox` 新增的 `titleLeadingRoomPx()` 让出来（和原有的 `titleTrailingRoomPx()` 对称：一个给图标、一个给折叠箭头），`sizeHint()` 的最小宽度也把这两段算进去。
- `AccordionMenu::sectionIcon(i)` / `setSectionIcon(i, icon)` / `sectionIconSize()` / `setSectionIconSize()`；新增的段自动吃当前的图标尺寸。

**回归口径**：`expander_test` 里段图标存在时标题左边界 = `titlePadX + accentWidth + accentGap + 图标边长 + 8dp`，`sizeHint().w` 随图标变宽；`AccordionMenu` 批量设尺寸后每段 `headerIcon()` 一致。

### 4.16 命令组 CommandGroup 与实心分段控制器（已完成，留作回归口径）

PipeUI `CommandGroup` 的对应物，新的独立部件 `include/nakedui/widgets/commandgroup.h` + `src/widgets/commandgroup.cpp`：

- 组本身只是容器：不画底板 / 边框 / 阴影，边距为零；唯一的常驻自绘是"选中滑块"（`mixColor(surface, accent, 0.22f)` 的淡底），切换时直接换位置（本阶段不做滑动动画）。
- 按钮不建子控件，和 `SegmentedControl` / `Toolbar` 同一取舍：`addButton(text, IconId)`、`addSeparator()`、`setButtonText/Icon`、`currentIndex/setCurrentIndex`、`Signal<int> currentIndexChanged` / `buttonClicked`。
- `exclusive`（默认 `true`）点已选项不改选择；置 `false` 后点已选项 = 取消选择。
- `scrollable`（默认 `true`）：放不下时整条平移、两头露箭头、滚轮按 `wheelDelta` 整块翻；关掉后最小尺寸 = 内容总长。
- 横竖两向、`spacing`（默认 6）、`iconSize`（默认 16）、`itemCornerRadius`（默认 6）、`itemMinExtent`（默认 30）。

`SegmentedControl` 同步改成"实心填充、无边框"：`src/theme/style.cpp::resolveSegmented` 把 `trackBorder` / `thumbBorder` 置成全透明，thumb 用 `mixColor(surfaceAlt, accent, 0.28f)`。理由：深色底上"圆角矩形边框"看着像两个套起来的框。

`Sidebar` 的窄条改由内部竖向 `CommandGroup` 承担（自绘按钮与按钮命中逻辑已删除）：`Sidebar::strip()` 暴露给它，`pageButtonRect(i)` 对外报按钮位置；`syncStrip()` 在增删页后按 `pages_` 重建按钮。

**回归口径**：`sidebar_test` 64 项（按钮被点、收起态点任意按钮先展开再切页、点当前页收起）；`segmented_test` 59 项仍绿（边框去掉只改默认样式解析，不动几何）。

### 4.17 手风琴的密度 / 行底色 / 分割线 / 窄轨（已完成，留作回归口径）

对齐 PipeUI `AccordionMenu` 剩下的形态，全部是 `AccordionMenu` 上的开关：

- `Density{Compact, Normal, Comfortable}`：一次性改标题带固定高度、内容留白、段间距、图标尺寸（28/8/4/14、Auto/10/8/14、42/14/12/18）。`Normal` 的标题带走"自动"（标题行 + 上下留白），所以切回 `Normal` 等于恢复原观感。
- 标题带固定高度靠 `GroupBox::setBandHeight(dp)`（0 = 自动）；`bandHeightPx()` 优先读它，`collapsedHeightPx()` 跟着变，所以密度也决定了折叠卡的高度。
- `itemCornerRadius`（默认 6，负值 = 跟卡片圆角）：段标题带行底色的圆角。落点是 `paintGroupBoxVisual()` 新增的 `highlightRadius` 参数——卡片照旧按外轮廓裁，淡底自己再按小圆角裁并往里让开，才是"带内一格底"而不是"整张卡变色"。
- `isSectionSeparatorsVisible()`（默认 `true`）：顶级段之间一条通长 1px 线，画在段间距的中线上。
- 窄轨（`setCollapsed(true)` / `isCollapsed()` / `railWidth()` / `Signal<bool> collapsedChanged`）：收起后段全部隐藏，整列由 `AccordionMenu` 自己画成一列图标钮（hover / 按下淡底，无图标的段退化成一个小点），点图标 = 展开整列并切到该段。宽度不自己改（布局会覆盖），宿主要按 `railWidth()` 同步。

**回归口径**：`expander_test` 的 `testDensityAndRail()`（39 项）——三档的标题带 / 留白 / 间距 / 图标尺寸、切密度不动展开段、行底色圆角同步到已有段和新加的段、窄轨下段全隐藏且 `sizeHint().w == railWidth()`、点窄轨第 2 行展开并选中第 2 段、点空白不改状态。

### 4.18 统一工作台 demo（已完成，留作回归口径）

`examples/treeview_demo` 从"TreeView 单件演示"升级成整个工作台，`examples/dock_demo` 已删除（功能并进来），CMake 里只剩 `gallery`（组件总览）和 `treeview_demo`（工作台）两个 `WIN32` 示例。

窗口自下而上：`TitleBar` → `RibbonBar`（开始 / 插入 / 视图，页面级 `clicked(id)` 分派）→ body（`Sidebar` 248dp + `DockManager`）→ `StatusBar`。侧栏三页分别是 TreeView（带过滤）、属性表单、`AccordionMenu`（Comfortable 密度 + 另带 Compact/Normal 切换与窄轨开关）。停靠区：中央画布（文档页签）→ 输出（底）→ 浏览器（右，TableView 60 行构件表）→ 属性 / 历史（与浏览器同组）。原 dock 示例的验收开关（`--demo-float` / `--demo-autohide` / `--demo-tabs` / `--demo-json` / `--demo-save` / `--demo-clean` / `--demo-native-frame`）、F5/F9 存取布局、透视保存与删除都保留。

### 4.19 目录收口 + 双仓全量复检（2026-12-14，已完成，留作回归口径）

**目录收口（原计划的阶段 4）**：`src/ tests/ bench/ examples/` 与 OnePDF 的 `src/ tools/` 全部 include 改到分组路径（363 处 / 154 文件），根层 49 个转发壳一次性删除，`include/nakedui/` 根下只剩 `nakedui.h`。删壳后第一轮 24 个目标失败，原因是 `include/nakedui/widgets/*.h` 里还有 `#include "../widget.h"` 这类指向根壳的相对引用（4 个文件），改成 `nakedui/<group>/...` 后全绿。教训：搬头文件时，相对引用的检查不能只看"文件是否存在"，因为旧的相对路径在壳还没删时是有效的。

**CMake 单测段函数化**：53 个四行模板压成一个 `nui_unit_test(name src)` + 五段清单，729 行 → 252 行。模板差异（链 `nkfont`、`-I src`、WIN32-only、产物进 `ut/`）都收进函数体，以后加一套单测是一行。（`statusbar_test` 之后被删除，清单现为 52 项。）

**复检发现并清掉的死代码**（"别人改过代码"的残留，`clang-cl` 报 `-Wunused-const-variable` / `-Wunused-private-field` / `-Wunused-function` / `-Wunused-lambda-capture`，`g++` 不报所以之前没暴露）：`menu.cpp` 的 `kPadX`/`kArrowRoom`、`tableview.cpp` 的 `kMinColumn`/`kAutoFitRows`（已被 `minColumnLogical_` / `resizePrecision_` 取代）、`ribbon.cpp` 的 `kSepW`/`kSmallPad`/`kGalleryMore`、`toolbar.h` 的 `arrowPressed_`、`ribbon.h` 的 `measureAutoLarge_`、`ttf_font_engine.cpp` 的 `py()`、`dockmanager.cpp` 浮窗里空捕获的 `[this]`。

**MSVC 侧的弃用告警**（`-Wdeprecated-declarations`：`getenv`/`fopen`/`_wfopen`/`wcsncpy`）：源码是跨平台写法，不改成 `*_s`。`NakedUI/CMakeLists.txt` 与 `nkfont/CMakeLists.txt` 的 `if(MSVC)` 分支加 `_CRT_SECURE_NO_WARNINGS`；`win32_font.cpp` 里的 `wcsncpy` 换成"手工截断 + `memcpy` + 补 0"（MinGW 没有 `wcsncpy_s`，`_s` 版本两边不通用）。

**注意两侧工具链不同**：NakedUI 自己的 `build/` 是 MinGW g++（`-Wall -Wextra` 也看不到 clang 专属告警）；OnePDF 通过 `add_subdirectory(NAKEDUI_DIR ... EXCLUDE_FROM_ALL)` 把库源码用 **clang-cl 22.1.8** 重编一遍。所以判断"零告警"必须两边都编，只编 NakedUI 会漏。

**回归数据**：NakedUI `-t clean` 全清重编 240 目标 0 错 0 警；52 套单测（49 个断言型 + 3 个开窗的对照/基准）**全部通过**；`nakedui_bench --verify` = `0 / 8294400 px differ (max delta 0)`，`threads=20`；OnePDF 79 目标 0 错 0 警。

**statusbar_test 已删除**（用户决定）：它唯一的失败断言是"sizeGrip 右槽按 `dp(14)` 算"，与现行 `StatusBar` 的布局口径不符；`StatusBar` 也不参与 PDFWidget，留着只会让"全绿"这个验收口径长期带一个例外。删后 49 个断言型用例全绿，这是本库第一次做到"零红"。

**顺手清掉的幽灵产物**：`build/ut/undo_test.exe` 是 12/11 的旧 exe，`undo` 模块与 `tests/*/undo_test.cpp` 现在都不存在，CMake 也不生成它 —— 删掉后 `ut/` 里的 exe 与测试源码一一对应。

**仓库卫生**：删掉根上的 `render_font_demo.png` 与 `build-nfont/`（旧 nkfont 独立构建目录）；OnePDF 的 44 张验收截图从 `docs/` 挪到 `docs/shots/`（文档里的 10 处引用同步改路径），`build-last.log` 删除；NakedUI 的两张示例冒烟图进 `docs/images/`。

**示例冒烟**（截图在 `docs/images/smoke-gallery.png`、`smoke-treeview-demo.png`）：`gallery` 起窗正常（标题 "NakedUI v1.44 · 零依赖 UI 框架"，控件树/信号槽/50,000 行虚拟列表/视觉原料/TabWidget/进度条都在）；`treeview_demo` 工作台正常（标题栏 + 三页功能区 + 左侧图层树 + 文档页签 + 右侧浏览器/属性 + 底部输出 + 状态条）。OnePDF 的 `OnePdfDemo.exe docs/sample.pdf` 正常出图（第 1/122 页）。

> 截图取窗用 `PrintWindow(hwnd, hdc, 2)`，别用 `CopyFromScreen`：窗口在屏幕边缘或未激活时，`GetWindowRect` 会给负坐标，截出来是错位的另一块屏幕。

### 4.5 Ribbon UIA + i18n

UIA：provider 已经写完（`src/platform/win32/win32_uia.cpp`，TreeView 节点与 Ribbon 页签/组/命令都在里面，模式覆盖 `Invoke` / `Toggle` / `ExpandCollapse` / `Selection`）。缺的是回归：`treeview_uia_test` 本机卡在 `ElementFromHandle`，**按用户决定挂起**。收口时先查同进程 MTA 客户端查刚显示窗口这条路径，别急着改 provider 逻辑。

i18n：字符串表（key → 多语言），`tr(key)` 取值，语言切换发一次全局信号，`Ribbon` / `Menu` / `Dialog` / `Toast` 接入；默认语言仍是中文，切换语言不重建控件（只刷文案）。

### 4.6 AboutDialog / FileExplorerDialog

`AboutDialog`：产品名、版本、构建时间、许可、第三方声明（当前为零）、可滚动正文、一个"确定"。

`FileExplorerDialog`：左侧目录树（用 `TreeView`）+ 右侧文件列表（用 `TableView`）、路径面包屑、文件名输入、过滤器、系统文件图标（`SHGetFileInfo` 取图标后转位图）、双击进入目录、确定/取消。

## 五、开工前五分钟

```powershell
cd D:\QtProject\NakedUI

# 1. 编译（约 30 秒）
& "D:\CppToolchain\Ninja_V1.13.2\ninja.exe" -C build

# 2. 像素基线 —— 期望 单线程/多线程 0 px differ, max delta = 0
.\build\nakedui_bench.exe --verify

# 3. 相关单测 —— 期望 fails=0（treeview_uia_test 目前本机红，UIA 挂起，不计入）
.\build\ut\treeview_test.exe
.\build\ut\ribbon_test.exe
.\build\ut\dock_test.exe
.\build\ut\plaintext_edit_test.exe
.\build\ut\colorpicker_test.exe
.\build\ut\groupbox_test.exe
.\build\ut\expander_test.exe
.\build\ut\contentpanel_test.exe
.\build\ut\segmented_test.exe
.\build\ut\breadcrumb_test.exe

# 4. 看一眼示例（gallery 控件总览；treeview_demo 全工作台）
.\build\gallery.exe
.\build\treeview_demo.exe
```

若 `ninja` 报 `CreateProcess failed` 指向旧 CMake，先重新生成：

```powershell
& "D:\CppToolchain\CMake_V4.5.1\bin\cmake.exe" -S . -B build
```

## 六、不能碰的

- **PipeUI 源码**（`D:\QtProject\PipeUI`）只读，改一行都要先申请授权。
- **其他模块的文件**：动 `ribbon` / `dialog` / `dock*` / `window` / `platform` / 字体之前，先说明"改哪个文件、为什么非改不可、影响哪些调用方"，拿到授权再动。上一轮 Ribbon / Dialog 的授权已用完并提交；TreeView 高级档是同事的分支，已并入 `master`，要动它同样先申请。当前只对 `docs/*` 有授权，`README.md` 只改索引与状态描述。
- 不把平台概念漏进内核（`include/nakedui`、`src/core|raster|text` 不许出现 `windows.h`）。
- 不改"已拍板不做"的项：QML、运行时样式表、属性名动画、每帧重算样式、嵌入 Qt。动画 / i18n / 特效按第三节的排期走，不要顺手提前做。
- 改 `TreeModel` 只加带默认实现的虚函数，不加纯虚函数，避免所有外部模型被迫重编。

## 七、完成定义

一个部件算"做完"，要同时满足：

1. `ninja -C build` 零告警。
2. 新能力至少一条单测断言，且相关套件 `fails=0`。
3. `nakedui_bench --verify` 仍是 `0 px differ`。
4. `OVERVIEW.md` 的"已具备能力"与"尾项清单"同步更新（做完的移到能力表，新发现的欠账进尾项）。
5. 一个能力一个 commit，message 用 `feat:` / `fix:` / `docs:` 前缀，中文。