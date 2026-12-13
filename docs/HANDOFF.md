# NakedUI 交接文档

> **这份文档只回答两个问题：下一步做什么、什么不能碰。**
> 架构思想、已完成项、实测数据、完整坑表都在 `docs/DEVELOPMENT.md`，这里不重复。

---

## 一、你现在接手的是什么

一个已经跑到 **v1.60** 的 C++20 UI 框架（内核全部自研，**零第三方依赖**：`third_party/nfont` 是自己写的字体子模块，Dock 快照用的 JSON 也是自研的 `src/core/json.h`）。渲染内核、控件树、样式体系、无边框窗口、**Dock 停靠系统**、**自研 TTF 字体引擎**全部打通，30 个控件可用，**没有已知的视觉 bug**（`text_decoration_test` 还有 7 条度量断言在修）。Table 这条线在 v1.32 收口成"基本通用表格"：五步施工 + 格内部件（`CellLayout`）+ 表头三件套（文字 / 排序箭头 / 筛选漏斗）+ 筛选面板，再补齐三态排序、核心层排序算法、常驻值索引与级联、自动行高、列级对齐。v1.33 起转回"补基础部件"：`TabWidget`（标签条自绘、页面是真控件、切页只 `setVisible`），v1.34 补上 `ProgressBar`（含不确定态）与 `Switch`，v1.35 把滚动条重做成"按需出现 / 常驻预留 / 浮层显形加宽"，并把表格列宽语义对齐 `QHeaderView`（`ResizeMode` 四态 + `stretchLastSection` + 拖拽改单列语义），v1.36 补上 `SpinBox`（范围 / 步进 / 前后缀 / 连发按钮）与 `Splitter`（份额制布局 + 握把），v1.37 做了一轮交互打磨（焦点环即时刷新、表头漏斗与筛选面板按钮悬停态、握把底色开关），v1.38 补上 `Toolbar`（条目自绘 + 「»」溢出收纳 + 下拉按钮 + 真控件槽位 + 自动换行），v1.39 补上 `RibbonBar`（页签条 + 分组 + 大/小项 + 「」整组收起 + 折叠，语义移植自 PipeUI），v1.40 把 Ribbon 补齐到高阶档（密度三档 / 两种溢出策略 / 组折叠弹层 / Quick Access / 画廊）。压测基准 104 万行。

自有代码 3.7 万行（150 文件，`src/` + `include/`），`third_party/nfont` 另 9,885 行（48 文件，自研字体子模块）；**零第三方依赖**——内核不碰平台头，也没有外部库，公共头不带任何外部类型。`gallery.exe` 全静态，`exe + assets\` 拷走即跑，24 套单测 + 1 个渲染演示。v1.41–v1.58 是功能区对 PipeUI 的逐条还原（`DEVELOPMENT.md` §4.16–§4.32）；v1.59–v1.60 是 Dock + 字体引擎 + 文本层（§4.33，细节见 `DOCK_REVIEW.md` / `FONT_ENGINE.md`）；**剩余工作已收进 §十**：§10.1 Ribbon 差集、§10.2 库级缺口、§10.3 顺序建议。

**现在是干净的起点，不是烂摊子。** 窗口层外观与 Ribbon 已经收尾，Dock 与字体引擎两块底座刚落地；下一步是把这两块的尾项收干净（§10.3 第 1、2 条），再往上加控件。

---

## 二、开工前五分钟

按顺序做完，别跳：

```powershell
cd D:\QtProject\NakedUI

# 1. 编译（约 30 秒）
pwsh -NoProfile -File build.ps1

# 2. 像素回归 —— 期望：0 / 8294400 px differ, max channel delta = 0
& .\build\nakedui_bench.exe --verify

# 3. 撤销单测 —— `tests/undo_test.cpp` 已不在树里，`build\ut\undo_test.exe` 是遗留二进制（别再当验收项，顺手删掉）

# 4. 布局单测 —— 期望：fails=0
& .\build\ut\layout_test.exe

# 5. 数据层单测 —— 期望：fails=0
& .\build\ut\table_model_test.exe

# 6. 滚动单测 —— 期望：fails=0
& .\build\ut\scroll_test.exe

# 7. 表格视图单测 —— 期望：fails=0
& .\build\ut\table_view_test.exe

# 8. 标签页单测 —— 期望：fails=0
& .\build\ut\tabwidget_test.exe

# 9. 进度条 / 开关单测 —— 期望：fails=0
& .\build\ut\progressbar_test.exe
& .\build\ut\switch_test.exe

# 10. 数字输入 / 分隔器单测 —— 期望：fails=0
& .\build\ut\spinbox_test.exe
& .\build\ut\splitter_test.exe

# 11. 工具条单测 —— 期望：fails=0
& .\build\ut\toolbar_test.exe

# 12. 功能区单测 —— 期望：fails=0
& .\build\ut\ribbon_test.exe

# 13. Dock 停靠单测 —— 期望：fails=0
& .\build\ut\dock_test.exe
& .\build\ut\json_test.exe

# 14. 文本层与字体引擎单测 —— 期望：fails=0（text_decoration 现有 7 条在修）
& .\build\ut\vertical_text_test.exe
& .\build\ut\bidi_text_test.exe
& .\build\ut\text_caret_test.exe
& .\build\ut\text_cache_test.exe
& .\build\ut\font_engine_test.exe

# 15. 看一眼视觉基准（整页已挂进 ScrollArea，滚轮能滚到底）
Start-Process .\build\gallery.exe
```

**十五条都通过，说明环境干净，可以开工。** 任何一条不通过，先排查环境再动手 —— 在脏基线上改东西，后面分不清是新 bug 还是老 bug。

---

## 三、Table 五步已全部完成，v1.32 已收口

### 三条决策已定，不要重新论证

1. **数据模型独立成层** —— 不做 `QTableWidget` 那种"控件即数据"
2. **默认固定行高** —— O(1) 定位、零内存；可变行高做成开关
3. **单元格不建控件** —— 委托直接画，只有进入编辑态才建那一个控件

这三条的理由和取舍表在 `docs/DEVELOPMENT.md` §5.1。

### 第 1 步已完成（2026-12-11）

`Layout` 子项访问器 + `GridLayout` 都已落地，验收过：

- `include/nakedui/layout.h` 新增 `itemCount / itemWidget / itemStretch / itemSpacingAfter`，另配 `itemIsSpacer / itemFixedSize` 供遍历时取间距项尺寸
- `GridLayout : Layout`：`addWidget(w, row, col, rowSpan, colSpan, stretch)`，轨道 `Fixed | Stretch | Content`，跨行列的缺口平摊给非 Fixed 轨道，压不下时按可压缩量等比削减、保底 `minimumSize`
- 单测源码在 `tests/layout_test.cpp`（**已加进 CMake**，产物仍是 `build\ut\layout_test.exe`）：子项访问器、3×3 轨道分配、跨列、跨行、空间不足、空网格，fails=0
- gallery 新增「网格布局 · GridLayout」卡，像素实测列宽 70/1526/70、间距 10、行高 43，与 `dp()` 口径一致

### 第 2 步已完成（2026-12-11）

- `include/nakedui/table_model.h`：`TableModel` 纯虚（`rowCount / columnCount / cellText / cellPaint / cellAlign / headerText`）+ `CellState` + `changed / cellChanged` 两个信号
- `include/nakedui/vector_table_model.h` + `src/core/table_model.cpp`：`VectorTableModel`（`std::vector<std::string>` 后端），结构变更发 `changed`、内容变更只在**值真变了**时发 `cellChanged(row, col)`
- 单测 `tests/table_model_test.cpp` → `build\ut\table_model_test.exe`：越界保护、通知次数与参数、`setRow` 只脏变了的格子、表头即列数、`clear` 幂等、以及"另一个 Model 实现"证明 View 只依赖抽象，fails=0

顺带两件事：gallery 整页挂进了 `ScrollArea`（页面终于放得下），新增 `tests/scroll_test.cpp` 覆盖"滚动不改几何 / 坐标换算 / 命中裁剪"；`Widget::mapToGlobal` 里 `childOffset` 的符号写反了（`-=` 应为 `+=`），滚过的控件会偏出 2×滚动量，已修。

### 第 3 步已完成（2026-12-11）

`TableView : ScrollView` 已落地，5 万行 × 6 列验收过：

- 行 i 的 y 恒等于 `i * rowH`，可见区间是两次除法；一帧只录视口里那 19–20 行（230–242 条指令），**常驻子控件 0**
- 单行选择（点击 / ↑↓ Home End PageUp/PageDown）、悬停高亮、默认委托（先 `cellPaint`、再画非空 `cellText`）
- `changed` 整表失效、`cellChanged` 只脏那一格，且格子在视口外直接丢掉
- 单测 `tests/table_view_test.cpp` → `build\ut\table_view_test.exe`（fails=0）：空表、可见区间、50 万行定位、选择夹紧、键盘、鼠标坐标换算、换模型断信号、单格失效
- bench 实测已回填 `DEVELOPMENT.md` §4.3：录制 0.011 ms / 光栅 0.081–0.090 ms / 滚一行 0.097 ms；同样场景换成 50 行还是 0.088 ms
- gallery 新增「表格 · TableView 虚拟化」卡：5 万行真实数据、点一行选中并回显 `liveChildren()`（恒 0）

### 第 4 步已完成（2026-12-11）

表头 / 列宽拖拽 / 横向滚动 / 框选全部落地，验收口径三条都过：

- **表头**：钉在视口顶部，行内容 y = `headerHeight() + row*rowH`，`contentSize().h` 含表头高；有无表头按"Model 有没有 `headerText`"自动判，显式 `setHeaderVisible()` 之后不再自动；排序指示是一个 3 点折线（▲/▼），不引图标资源
- **排序交给 Model**：View 只发 `headerClicked(col)` + `setSortIndicator(col, asc)`，不碰顺序。gallery 的做法是点表头 → 重排一份数据 → 新建 Model → `setModel` → 恢复列宽与指示器（**不是**逐格 `setCell`，5 万行 × 7 列会打 35 万次通知）；实测重排 + 换 Model 140 ms
- **列宽拖拽**：表头里距列边界 `dp(3)` 内是命中区，拖动用 `applyDeviceWidth(col, 起始宽 + 总位移)` 的**绝对量**，来回拖不积累误差、相邻列不抖；最小宽 `dp(24)`；松手才发 `columnResized(col, 设备宽)`
- **横向滚动**：`updateScrollBars()` 按 `totalColumnWidth() > viewport().w` 自动开关，`contentSize().w = max(1, 视口宽, 列宽和)`，滚到尽头正好贴边
- **框选**：`SelectionMode::Range`，锚点 + 活动格规范化成矩形，逐格 `fillRect(cell, selection)`；Shift+方向键从锚点拉区域，无 Shift 折叠成单格；**拖出视口不自动滚动**（夹到首/末可见行，记在 `DEVELOPMENT.md` §5.2）
- 单测从 8 组扩到 12 组（表头 / 列宽拖拽 / 横向滚动 / 框选），`table_view_test.exe` fails=0
- bench 加表头与横滚后重测，`DEVELOPMENT.md` §4.3 已刷新：录制 0.011–0.018 ms、光栅 0.095 ms、**真滚一行 0.230 ms**（旧记的 0.097 ms 是在"已到底"位置测的，每帧被 clamp 回原地，量到的是同帧重画）
- 顺带修掉一个一直没被发现的 bug：`Rect::adjusted(l,t,r,b)` 四个参数是"往里缩"，原来传 `-padX` 等于把矩形向右扩，**单元格右内边距一直是 0**，右对齐数字会贴到下一列文字上（"100.0已入库"）。`lineedit.cpp`、`combobox.cpp` 是同样写法，留在 §5.2 待办

### 第 5 步已完成（2026-12-11）

按用户的追加要求，第 5 步一次做了四件事：单元格编辑 + 自动换行 + 查找/替换 + 值集合筛选，数据换成 1000 万行。

- **筛选**：新增 `FilterTableModel`（`include/nakedui/filter_table_model.h`），夹在 View 与源 Model 之间，语义对齐 PipeUI 的 `FilterTableWidget`（每列一组值、列间 AND、`uniqueValues` 级联候选），但**不做漏斗弹层**——值从 `ComboBox` 或代码给。无筛选时走恒等映射，不为 1000 万行留索引表
- **编辑**：编辑态才建 1 个 `LineEdit`；双击 / F2 / 回车进编辑，Esc 取消，点别的格子自动提交；只有文本真变了且 `setCellText` 返回 true 才发 `editCommitted`
- **换行**：`setCellWrap(true)` 只换文字 flags（`TextWordWrap`），**行高不变、超出裁掉**——保 O(1) 定位；可变行高记在 §5.2
- **查找/替换**：`FindSpec`（列 / 大小写 / 整词 / 向上）+ `findNext` / `replaceAt` / `replaceAll(limit)`；命中会自动滚动并选中那一格
- 单测从 12 组扩到 16 组，`table_view_test.exe` fails=0（4 条首跑 FAIL 全是测试期望值写错：clamp 后的行号、backwards 从 0 起会先命中第 0 行、`cellChanged` 行号翻译，已按语义改正）
- gallery 与 bench 都换成"现算 Model"（`SyntheticTableModel` / `HugeTableModel`）：一行不存、`cellText` 现拼、只记被编辑过的格子。**`VectorTableModel` 存 1000 万 × 7 个 string 要 2 GB 以上，别试**
- bench 数字已回填 `DEVELOPMENT.md` §4.3：1000 万行一帧 **0.013 ms**、滚一帧 0.205 ms（与 5 万行同量级）、筛选一次性 **155 ms**、查找一格 437 ms

### v1.26 实测缺陷修复（2026-12-11）

用户上手实测报了五条，全部修完并有回归证据。**其中一条是会闪退的真 bug，值得记住定位方法**：

- **崩溃（最严重）**：双击进编辑、再点另一格 → `0xC0000005`（约 2/3 几率）。栈是 `Window::setFocusWidget` 里 `old->focusOutEvent()` 打在已释放对象上。根因两处：`~Widget` 完全不清理 `Window::focus_/mouseGrab_/hover_`；而 `TableView::destroyEditor` 是 `releaseChild(e); delete e;`，`releaseChild` 先把 `parent_` 置空 → `~Widget` 里 `window()` 是 nullptr，兜底也兜不住。修法：新增 `Window::forgetWidget(const Widget*)`（判子树、只清指针、**不调任何事件**防重入），`~Widget` 和 `Widget::releaseChild` **两处**都调
- **编辑框不随列宽**：`setColumnWidths / setColumnWidth / applyDeviceWidth` 各补一行 `positionEditor()`
- **表头边界双击自动列宽**：`autoFitWidth(col)` = 表头（粗体）+ 可见 `kAutoFitRows = 200` 行 `measureTextStandalone`，`clamp(dp(24), dp(480))`。`mouseDoubleClickEvent` 里表头判断必须放在 `if (!editable_) return false;` **前面**
- **窄列换行失效**：`paintRow/paintHeader` 的内边距要夹 `min(padX, max(0, (w - dp(4)) / 2))`——列窄到 `maxWidth <= 0` 时 `layoutText` 直接判"不换行"
- **编辑框换行**：`LineEdit` 加 `setWrap/setInnerPadding/lineCount`，`Metrics` 从单行扩成行模型（`byteOf/x/line/lineStart/lineWidth`），新增 `paintWrapped`、`byteAtPoint`、`moveLine`；换行模式才启用 Up/Down 与行首行尾 Home/End。`beginEdit` 把 `kCellPadX` 与 `wrap_` 传下去
- 单测补 `StubFontEngine`（每字 10px、行高 16、ascent 12）并在 `main()` 首行 `setFontEngine`——**没有字体引擎时 `measure()` 直接 early-return，换行/自动列宽这类逻辑根本进不去**。新增第 [14] 组 `testEditFollowsCell`
- 回归：`--verify` 0 / 8294400 px differ，五个单测全 fails=0；bench 新增"自动列宽"一行：**7 列 0.60 ms**（每列 200 行）
- 视觉核对（PostMessage 驱动 gallery 截图）：自动列宽生效、备注列编辑框两行换行、状态列拖窄后 CJK 逐字竖排

### v1.27 格内部件 + 表头三件套（2026-12-12）

用户的设计结论（别重新论证）：**格子里不建控件**，走 v1.6 就定下的外观函数路线；容器里套多个部件用一棵定容布局小树；筛选面板不另开浮层，跟表头画在同一个内容坐标系里；命中与重绘全部按虚拟化、按表格矩形裁剪。

- **协议**：`table_model.h` 新增 `CellKind / CellPartFlags / CellNode / CellLayout（24 节点、超限截断）/ CellMetrics`，加 `cellLayout()` 与 `cellPartActivated()`；`CellState` 加 `hoverPart / pressedPart`
- **绘制**：`paintRow` 里"布局树（按 kind 调样式函数）→ cellPaint → cellText（仅布局为空时）"；`paintCellLayout/paintCellNode` 递归画、容器开 `CellClip`
- **命中**：与绘制同一棵树，取"包含该点且 id≠0 的最后一个节点"；按下记 `pressPart*`，松开必须在同一部件上才算一次点击；`mouseMove` 只算当前这一格
- **表头**：`[ 文字 …… ↑ 漏斗 ]`，漏斗 18dp 贴右、箭头 14dp 在其左；窄列逐级降级；命中优先级写死 **漏斗 > 列边界 ±2dp > 点列排序**；`setFilterEnabled` 默认关，`--verify` 像素零变化
- **样式抽取**：`paintCheckVisual`（`visual.h`/`visuals.cpp`）把 `CheckBox::paintFrame/paintMark` 与 `RadioButton` 的两份 override 收成一条路，`CheckShape{Box,Circle}`；**像素回归 0 / 8294400**
- **代理必须转发**：`FilterTableModel` 补 `cellLayout` / `cellPartActivated`——第一版漏了，表现是"一开筛选，部件列整列消失、行数却对"
- **压测基准降到 104 万行**（与 gallery 同量）：一帧 0.0154 ms、滚一行 0.194 ms、筛选 16.0 ms、查找 35.6 ms、清筛 0.055 ms；**带部件的一帧 0.0199 ms（一屏 4 节点/行），只贵 0.005 ms**
- **索引**：探针实测后决定**暂不做**。低基数列位图倒排（104 万行构建 0.58 ms、查询 0.34 ms、约 520 KB）确实比全扫 16 ms 好，但在 104 万行这个量级"即时生效"已经满足；sqlite 与零依赖冲突，不进内核
- 单测从 16 组扩到 18 组（`testCellParts` / `testFilterIcon`），五套 fails=0

### v1.28 观感与交互收口（2026-12-12）

用户带着截图提了八条，根因其实只有四个半（详见 `DEVELOPMENT.md` §4.5）：

- **排序箭头歪 + 不是一体、漏斗偏小** → 表头两枚图标全部改走矢量图标管线（`iconGeometry` → `strokeToFill` → 一次 `fillPath`），新增 `IconId::Funnel`（`M3 4h18l-6 8.5V20H9v-7.5z`）。形状是一体的、抗锯齿、按 `(图标, 像素, 线宽)` 缓存
- **"标题压表头"/窄列字越过竖线** → 真正的根因是光栅端**从没实现过 `TextEllipsis`**：`emitText` 拿到标志也只当装饰，字形照原宽画到矩形外。现在按 `rect.w` 真裁 + 补 `…`，并新增 `TextClip`（`p.clip ∩ cmd.rect`）做硬裁剪；只有表格的格子/表头带它（`LineEdit` 靠 `w=1` 的矩形当不限宽用，默认裁剪会把它抹掉）
- **窄列换行还是不成功** → `layoutText` 断行单元比整行还宽时（`DN150×100`）永远放不下，退化成**逐字符**断行；`LineEdit::measure` 同规则
- **末列按窗口宽 / 右侧不画线** → `setStretchLastColumn(true)`（增量记 `lastStretch_`，重排前先收回）+ `paintRow/paintHeader` 只画到 `totalColumnWidth()`
- **编辑框** → `LineEdit::setCornerRadius()`（格内用 0=直角）、几何四周缩 `dp(1)`、左右缩进 `kCellPadX`、逐字符换行
- **部件格不进编辑** → `beginEdit()` 先 `buildCellLayout()`，非空返回 false
- **表头降级判据改了**：箭头只在本列排序时占位，且"图标拿完还剩 `dp(40)` 文字区"才画图标——否则 80dp 的"数量"列会被挤成一个 `…`
- 单测从 18 组扩到 22 组（`testHeaderSlots` / `testStretchLast` / `testPartsNotEditable` / `testCharWrap`），五套 fails=0、`--verify` 0 / 8294400

**v1.29（表头图标规矩 + 编辑框裁字）**：
- **图标永不隐藏**：漏斗/排序箭头位置定死（漏斗贴右端、箭头贴漏斗左边），文字让位；躲不开就压在图标下面。v1.28 那套 `headerSlots(colWidth, sorted, hovered)` 的按宽度降级 + 窄列 hover 才出漏斗**整块删掉**了——它让"数量"列干脆没有漏斗、让"单价"列排上序后箭头消失，用户不认这个。
- **`LineEdit::textArea()` 的 `adjusted()` 符号错**：`adjusted(pad, 0, -pad, 0)` 不会收窄，只把 x 右移了 pad、宽度原样 → 换行按过宽的 `rect.w` 断行，文字右端溢出、被自己的裁剪切掉半行。改成 `adjusted(pad, 0, pad, 0)`。
- `testHeaderSlots` 按新规矩重写（窄列有漏斗、关筛选后没有、排序后漏斗仍在），五套 `fails=0`、`--verify` 0 / 8294400。

### v1.30 / v1.31 筛选面板落地（2026-12-12）

四件事：`adjusted()` 同族清扫、勾选标记改白、表头漏斗值集合面板、格内三层嵌套布局。设计与坑表在 `DEVELOPMENT.md` §4.6。

- **`adjusted()` 同族错误**：`combobox.cpp` 的 hover 行、`widget.cpp` 的 `update()` 脏矩形外扩、`window.cpp` 的 `addOverlay/closeOverlay`、`tooltip.cpp` 的气泡与文字区——`adjusted(l,t,r,b)` 的 r/b 是"往里收的正数"，传负数等于**整块平移而不是放大**。
- **勾选后标记变黑**：`CheckStyle::mark` 取 `textOnAccent`，`readableOn()` 按 WCAG 在暗色 accent `0x4C8DFF` 上选了黑（6.6:1 比白 3.2:1 更"合规"）。改成**白优先**（`minWhiteContrast = 2.0f`），勾选框/三态方块/主按钮文字一起变白。
- **筛选面板**：`FilterPanel` 是**宿主窗口的 overlay 子控件**（`addOverlay` + `overlay 定位` + `DismissOnOutsideClick`），不是画在 `paintContent` 里——画布坐标不等于视口坐标，画在里面会跟滚动跑、还会被视口和格子裁剪切掉。协议是 `FilterValueProvider`（4 个纯虚），`TableView` 只 `dynamic_cast`，拿不到就退回"只发 `filterClicked`"。搜索框是真 `LineEdit`，值列表自绘 + 虚拟化（上千候选值不建控件），行内悬停右端浮出「仅筛选此项」。勾选**即时生效**，确定/取消/点外部各自回滚到打开时的快照。
- **`TableFilter::none`（本版最大的语义洞）**：空 values 原来只有"不筛"一个意思，于是"面板里把勾全取消"变成"什么都不做"。加 `std::vector<char> none` + `columnBlocked()`，`rowMatches()` 里 **blocked 必须先于 `columns[c].empty()` 判**。修完仍然没反应，因为 gallery 的算术版 `rowMatches` 有同一段漏判——**同一语义两份实现 = 两个 bug**，已补 `table_model_test.cpp` §9 钉住。
- **格内三层嵌套**（验证 `CellLayout` 的能力边界）：`root` 容器 → 徽标 + 竖排子容器（两个 Label）+ 勾选 + 按钮；两条规矩：全左对齐（右对齐时末列被视口切掉会整块看不见）、按可用宽度分档退化。
- 回归：`--verify` 0 / 8294400 px differ，五套单测 fails=0（`table_model_test` 从 8 组扩到 9 组）。

### v1.32 表格通用化收口（2026-12-12）

目标只有一句：把 `TableView` 从"能演示"推到"能当通用表格用"。六条线各自补齐，设计细节与坑表在 `DEVELOPMENT.md` §4.7。

- **三态排序**：点表头 `升 → 降 → 取消`（`SortOrder::None` 回原始顺序）。`VectorTableModel` 改成"物理行 + `order_` 置换表"，`None` 清空 `order_`；`FilterTableModel` 把 `None` 也转发给源模型。`sortChanged(col, order)` 是唯一的状态出口，`setClickSortEnabled(false)` 退回"只发 `headerClicked`"。
- **排序算法与比较器下沉到核心层**：新增 `include/nakedui/sort.h` —— `CellComparator`（`Text/Number/Smart` 三实现）+ 8 种自实现算法（`Stable/Merge/Quick/Heap/Shell/Insertion/Selection/Bubble`）+ `sortRowsByColumn`。进算法前 key 只取一次（数值列抽 `vector<double>`），相等按行号兜底。104 万行数值列归并 **109 ms**。`setSortComparator()` 让调用方塞自己的比较器。
- **值索引常驻**：`FilterTableModel::buildValueIndex / invalidateValueIndex / hasValueIndex / valueIndexSize`，FNV-1a 去重、按列懒建、建好一直留着（排序/改筛选不作废，行数变化自动失效，同规模重载要显式作废）。104 万行 × 约 150 字长文本列：唯一值 840、构建 **153 ms**。导入后调一次 `buildValueIndex()` 就能"点开面板零等待"。
- **级联候选**：`uniqueValues(col, cascade)` 只统计"其它列仍通过"的行，本列条件不计入；`TableView::setFilterCascadeEnabled(false)` 退回全量值。
- **筛选面板行为定稿**：普通勾选只在面板里改状态，**点确定才写回**；「仅筛选此项」「清除筛选」点下立即生效；搜索后确定按搜索结果那批值筛；取消/Esc/点外部丢弃本次勾选。三态勾选，半选方块 = 勾选框 50%（改 `paintCheckVisual` 一处，全局生效）。
- **列宽**：`ColumnStretch{None,LastColumn,Proportional}` 默认铺满；拖分割线走 `freezeColumnStretch()` + `applySplitResize()` **两侧对分**（左加右减、总和不变、后面的列不动、分割线严格跟鼠标），两侧各夹 `setMinimumColumnWidth()`（默认 24）。`onModelChanged()` 只在列数变化时重建度量，修掉"拖完偶尔变成没铺满"。
- **自动列宽按内容外接矩形**：表头 + 图标位 + 可见 200 行文字 + **格内部件叶子节点的外接矩形**（给 4000dp 可用宽量固有宽，容器节点跳过），clamp `[最小列宽, 480dp]`。
- **自动行高**：`setAutoRowHeight(true)` 逐行算折行后行高、`rowTops_` 前缀和、`rowIndexAt` 二分；超 `setAutoRowHeightLimit`（默认 5000）走懒量。**所有改列宽的入口都要 `recomputeRowHeights()`**，包括拖拽中的每一帧，否则表现就是"调完列宽要滚一下才对"。
- **列级对齐**：`setColumnAlignment(col, flags)` 覆盖 Model 的 `cellAlign`，支持左/中/右/**分散对齐**（`TextJustify` 在光栅端实现），表头始终左对齐。
- **浮层滚动条**：`ScrollView::setScrollBarOverlay(bool)`；`TableView` 默认开。不扣视口、常亮、半透明（轨道 90/140，滑块 150/215，光标压到条上才变实），无可滚范围时滑块撑满滑轨；横条不再改视口高度，顺手消除"拖列宽 → 横条出现 → 视口变矮"的抖动。`ScrollView` 默认仍是 `false`，别改（老控件的几何断言会全变）。
- **其余**：悬停高亮改成单格（`hoverCol_`）；编辑框 `setGeometry(cellRect)` 严格贴齐、无细缝；状态列那种"按钮"是 `CellLayout` 的 Button 节点 + `cellPartActivated`，不是控件。
- 回归：五套单测全绿（`table_view_test` 已 28 组，含 `[t2] 浮层滚动条` / `[u] 列宽下限` / `[s] 列级对齐` / `[r] 自动列宽含部件外接矩形`），零告警。

### v1.33 基础部件：TabWidget（2026-12-12）

用户把方向从"往上做复合控件"改回"先补齐简单基础部件，从 tab 开始"。这一版只做 `TabWidget`，设计取舍与坑表在 `DEVELOPMENT.md` §4.8。

三条取舍（别重新论证）：

1. **标签不建控件** —— 一个标签 = 一次绘制 + 一个矩形命中，没有 N 个隐形 Button、没有 N 条 hover tween
2. **页面是真控件** —— 切页只 `setVisible`，不销毁不重建，页面里的输入框内容/滚动位置原样保留
3. **只画当前页** —— 非当前页 `visible=false`，录制与命中原生跳过；非矩形标签形状（圆角顶）靠绘制，命中仍是矩形

- 选中态用"底部 accent 指示条 + 文字提亮"，不铺整块底色（标签条与页面同色调时铺色会脏）
- 宽度算法：先按自然宽（`2*padX + 文字 + 图标 + 关闭区`）平铺；放不下先保 `minTabWidth` 下限、余量按"超出下限的部分"等比分配、整除误差补给最后一个有余量的标签（严格铺满）；连下限都放不下就排到放不下为止，后面的标签宽记 0（不画、不可点，键盘仍可达）
- 键盘：`←/→/Home/End` + `Ctrl+Tab` / `Ctrl+Shift+Tab`，全部跳过 disabled 标签、到端点回绕
- `removeTab` 返回 `Widget*`（页面 `releaseChild` + 隐藏，所有权还调用方，**不 delete**，对齐 Qt 语义）
- `currentChanged` 的语义是"当前**页**变了才发"：删掉当前页时下标可能不变（删首个/末个），只比下标会漏发信号 —— 单测首跑就是这条 FAIL
- 回归：`--verify` 0 / 8294400 px differ，六套单测全绿（新增 `tabwidget_test`，8 组），零告警；gallery 首屏加了「标签页 · TabWidget」卡（三页 + 矢量图标 + 可关闭 + 页脚"新增/关闭/当前页"）

### v1.34 基础部件：ProgressBar + Switch（2026-12-12）

同一条主线（补简单基础部件）的第二块。两个控件都走"外观函数 + 薄控件"的老路：`paintProgressVisual` / `paintSwitchVisual` 进 `visuals.cpp`，控件只负责几何、状态和事件。

- **`ProgressBar` 是输出控件**：不吃鼠标、`acceptsFocus()` 恒 false、不画焦点环。它与 `Slider` 不共用基类 —— 滑块的旋钮、拖动、键盘步进这堆字段对进度条一个都用不上
- **确定态零动画**：`setAnimated` 只在不确定态挂上，`animate()` 一进来就先判 `indeterminate_`。一屏十个进度条不会把窗口钉在每帧重绘上
- **填充段用裁剪切圆角**：填充宽度很窄时不必自己算末端圆角，条纹带伸出轨道两端也只有裁剪能兜住
- **不确定态条纹 45°**：斜移量取条高，改厚度时"斜度"不变；相位是 0..1 循环的小数，掉帧只会跳一下不会跳回起点
- **`sizeHint` 按"100%"预留宽度**，不按当前值量 —— 否则 9% → 10% 会让整条布局重排一次（单测里抓到过一次）
- **`Switch` 与 `CheckBox` 同语义不同外形**：`setChecked` 静默落位、`toggle()/点击/Space` 播动画并发 `toggled`；不继承 `CheckBox`，因为 `CheckStyle` 的盒子字段对它全是废字段
- 开态 = 滑块位置 + 轨道染强调色两个信号，不靠文字变不变；禁用态滑块**留在原位**只转暗（"关掉"和"不能用"必须能分开看）
- 回归：`--verify` 0 / 8294400 px differ，8 套单测全绿（新增 `progressbar_test` 5 组、`switch_test` 6 组），零告警；gallery 加了「进度与开关」卡（0% / 42% / 100% 成功色 / 不确定态 + 滑块串联 + 开态与禁用态开关）

### v1.35 滚动条重做 + 列宽对齐 QHeaderView（2026-12-12）

用户提了两组要求：① 滚动条"需要滚才显示、窗口缩小时仍在窗口内、平时可隐藏、悬停显形并加宽"；② 表格列宽调整要与 Qt 一致，**先读透 Qt 再动手**。查证依据：`https://doc.qt.io/qt-6/qheaderview.html`（Qt 6.12.1 在线文档）。

**架构归属（已定，别混）**：滚动条的"策略 / 摆放 / 粗细 / 显形动画 / 边缘悬停带"全部归 `ScrollView` 本体；派生控件只回答"内容有多大"（`contentSize()`）。列宽的一切归 `TableView`（对齐 `QHeaderView`）。

- **`BarPolicy{AsNeeded, AlwaysOn, AlwaysOff}` + `BarPlacement{Reserved, Overlay}`**：默认 AsNeeded + Reserved。`barNeeded()` 用**未扣条的整幅**比内容，条子永远挤不掉
- **"始终显示"的真实含义**：窗口缩小时条子仍在窗口内 —— 靠 Reserved 把那条边让出（`viewport()` 扣 `barWidth()+barMargin()`），条子画在控件自己的矩形里。原来 `TableView::updateScrollBars()` 里"浮层就常亮横条"会把调用方设的 `AlwaysOn` 覆盖回 `AsNeeded`，**已删**
- **平时窄、悬停加宽**：`barIdleLogical_=4`、`barShownLogical_=9`，`reveal_` 由 `anim::tween` 驱动（130ms，`ease::outCubic`）。Reserved 下**预留格子恒为 9dp（`barReserveThickness()`），只在绘制上插值并居中** —— 这样加宽时视口不抖、内容不重排。Overlay 静止 `reveal≤0.02` 一条都不画
- **捕捉带 `Bar::zone = max(barHitThickness, barWidth+6dp, 12dp)`**：4dp 细条几乎点不中，判定带必须更宽。`setBarHitThickness(20)` 默认 20dp，只影响命中、不影响绘制与视口；滑块抓取区也按整条带算（只留 thumb 的上下范围）。**另外浮层的 `live` 判定要带 `barHover_`**——只等 `reveal>0.35` 的话，"移过去立刻按下"会被内容吃掉，这是"难捕捉"的真正根因
- **命中通道**：边缘带常压在格内容（按钮/勾选/徽标）上，正常派发会被它们吃掉。于是加 `Widget::observePointerMove()` —— 窗口在每次移动时沿"窗口 → 目标"链逐个回调，`ScrollView` 用 `hitBarZone()` 判显形；条子真显形后 `childAt()` 再把边缘带接管回来（等价 Qt 里滚动条是独立子控件）。隐藏期不抢，避免在表格边上点一下莫名跳页
- **表头让位**：`TableView::childAt()` 把表头那一段还给"拖列宽"，否则末列右边界永远拖不动
- **`ScrollArea` 双趟改三趟**：内容变高 → 竖条占位 → 视口变窄 → 内容宽度重算，最多 3 趟收敛，修掉"内容比视口宽 12px"的假横向可滚
- **`ResizeMode{Interactive, Fixed, Stretch, ResizeToContents}`**（默认 Interactive）+ `setStretchLastSection`（默认 false）+ `setMinimumSectionSize` / `setMaximumSectionSize` / `setResizeContentsPrecision` / `resizeSections()`：名字与语义照抄 `QHeaderView`。旧 `clearColumnStretch / applyColumnStretch / freezeColumnStretch / applySplitResize` 整套删除，`ColumnStretch` 降级成兼容映射
- **拖拽语义变了**：从"左加右减、总宽不变"的 Excel 分割线语义改成 Qt 语义 —— **只改被拖那一列，右侧整体平移，总宽会变**；`columnEdgeAt()` 只对可拖列给边界，`Fixed / Stretch / ResizeToContents` 连 `SizeWE` 光标都不给
- **默认值变了**：表格默认从"横向占满（Proportional）"改成 Qt 的 Interactive + 不铺末列；`ScrollView` 默认两轴 AsNeeded（原来 vbar 常开、hbar 常关）
- 回归：`--verify` 0 / 8294400 px differ，8 套单测全绿（`scroll_test` 新增"预留也细/悬停加宽/视口不抖/旁听命中/显形后接管"，`table_view_test` 新增 `testResizeModes` 与浮层条拖拽、表头边界不被抢两组断言），零告警

### v1.36 基础部件：SpinBox + Splitter（2026-12-12）

同批做两个，因为它们是"简单部件"这一档里最后两个有真语义的：`SpinBox` 是"值 + 文本两个视图"，`Splitter` 是这批里唯一需要拖动与几何守恒的。

**SpinBox（`include/nakedui/widgets/spinbox.h` + `src/widgets/spinbox.cpp`）**

- **不重写文本编辑**：内部挂一个匿名命名空间的 `SpinField : LineEdit`（`specialKey` 回调截 Up/Down/PageUp/PageDown，`blurHook` 在 `focusOutEvent` 提交），IME / 选区 / 撤销全部复用。`SpinBox::acceptsFocus()` 返回 **false**，焦点始终在内部编辑框上（`editor()` 暴露出来给测试和 IME 候选窗用）
- **点进去 = 选中数字段**：`clickHook` 把选区设成 `[prefix.size(), prefix.size()+std::to_string(value_).size())`，前缀后缀原样留着。不这么做，光标停在后缀里打字会得到 `"120 mm9"`，提交只能整串退回——实测就是"点了打字没反应、回车又弹回原值"。**这个坑是这轮真机验证才发现的，单测直接喂 `editor()->keyPressEvent` 走过场是看不出来的**
- **值与文本**：`setValue` 与 `QSpinBox` 一致**会发** `valueChanged`（和 `ProgressBar`/`CheckBox` 的"程序设置静默"相反，头注释里写了）；`setRange` 倒序自动交换；提交解析失败（缺前缀 / 非数字 / 串没吃完）退回上一个有效值；超范围夹到边界再规范化
- `singleStep`/`pageStep`（默认 1/10）、`wrapping` 按 range 长度取模、`accelerated`（按住 400ms 后 60ms 一拍，>8 拍后步长递增到最多 10）、`keyboardTracking`（输入中解析出的数在范围内就实时改值）
- `ButtonSymbols{UpDownArrows, PlusMinus, NoButtons}`；箭头列 `18dp` 宽、内边距 `dp(2)`；`fieldRect()/buttonColumnRect()/upButtonRect()/downButtonRect()` 公开；`LineEditStyle` 被改成全透明（底色与边框由 SpinBox 自己画，`notifyStyleChanged()` 里重设）

**Splitter（`include/nakedui/widgets/splitter.h` + `src/widgets/splitter.cpp`）**

- **尺寸存份额不存像素**：`weights_`（double）记比例，每次 `relayout` 按 `round(avail*cumWeight)` 重算。第一版按像素反复乘比例，窗口来回缩放会攒下 1–2px 累计误差，改成份额制后消除
- **拖动只挪相邻两格、总长守恒**：`lo = minA`、`hi = total - minB`，`hi < lo` 退化成均分防负数。`childrenCollapsible` 默认 false（每格最小取 `minimumSizeHint`），true 时最小 0
- **一个 bug 值得记**：`normalize()` 原来只看 `sizes_.size() != n` 判"没初始化"，`addWidget` 时尺寸被算成 `{0,0}` 后所有 pane 宽 0、`handleRect` 全 0。改成 `weights_.size() != n` 判空后解决
- 握把画三颗 `dp(3)` 圆点（间距 `dp(6)`），热态 `controlHover` 底 + `textSecondary` 点；`setHandleWidth` 默认 6dp；`handleRect(i)`/`handleAt(pos)` 供测试

回归：`--verify` 0 / 8294400 px differ，10 套单测全绿（新增 `spinbox_test` 7 组、`splitter_test` 5 组），零告警；gallery 加「数字输入」卡（`120 mm` step 5 / `Qty 42` wrapping / `0` 用 ±）与「分隔器」卡（三分栏 `setSizes({220,520,260})` + 底部 echo 报 `sizes()`）。真机验过：点框选中数字、敲 200 回车 → `200 mm`，↑ 连点 5 次 → `145`，点第二个框敲 7 → `Qty 7`，echo 三个值同步。

### v1.37 交互打磨：焦点环 / 悬停态 / 握把底色（2026-12-12）

没加控件，全部来自真机截图上的"看着不对"，五条小改，但两条有真语义。

- **SpinBox 点进去没有焦点框**：`SpinBox::paint` 里读 `edit_->hasFocus()`，可焦点变化只把内部 `LineEdit` 标脏，父控件不重画 —— 于是"点进去没框、鼠标一移开才补上"。`SpinField::focusInEvent / focusOutEvent` 里补 `parent()->update()`。**规律**：父控件画焦点环、焦点落在子控件上的组合，都要显式转发一次脏标记
- **表头漏斗 hover**（`tableview.h/cpp`）：原先表头一个悬停态都没有。新增 `headerHoverCol_`，`mouseMoveEvent` 表头分支用 `filterIconAt(e.pos().x)` 记列号（与点击判定同源，能点中就能悬停），变化时 `updateHeaderBand()` 只重画表头带；`paintHeader` 里 `hot` 时给漏斗垫 `dp(4)` 圆角底（`controlHover`）、图标提到 `textPrimary`。移到表体或 `leaveEvent` 清 `-1`
- **筛选面板按钮 hover**（`filterpanel.h/cpp`）：原来只有按下态，且工具行写死 `st.hovered = (i == pressedTool_ || i == 2)`，第三枚「清除筛选」永远亮着。改成 `hoverTool_ / hoverFooter_` 由 `mouseMoveEvent` 算、`leaveEvent` 清，按钮与「仅筛选此项」补 `Hand` 光标
- **Splitter 握把底色开关**：`setHandleBackgroundVisible(bool)`（默认 `true`），关掉后只留三颗握把点，分隔条与两侧同色。`handleRect / handleAt` 与拖动手感不受影响。`splitter_test` 第 6 组用 `DisplayListCanvas` 数指令：开 → 握把矩形上恰有 1 条 `FillRect` + 3 条 `FillRoundRect`，关 → `FillRect` 归零、圆点仍 3
- **有色分栏块的一圈黑边**：不是 `Splitter` 的问题，是 `Panel` 的主题边框（1px 细线，给卡片用的）套在纯色块上被看成黑边。`paintPanelVisual` 对 `border.a == 0` 直接跳过描边，所以 gallery 的 `makeColorPane` 只加一句 `setBorderColor(Color(0,0,0,0))` 就是"只填充不描边"，不用另造 API

回归：`--verify` 0 / 8294400 px differ，10 套单测全绿（`splitter_test` 5 组 → 6 组），零告警。真机验过：点 SpinBox 不动鼠标即出蓝焦点环且数字段被选中；表头漏斗悬停处像素 35,39,46 → 47,53,63（同排未悬停漏斗不变）；筛选面板「清空」38,43,51 → 47,53,63、「确定」76,141,255 → 107,161,255；分栏块边缘只剩抗锯齿的半像素过渡，没有 1px 暗线。

**踩坑**：验证表头悬停时先按旧截图的坐标点 (149,602)，结果命中的是上方的查找框（页面滚动后整卡位置变了），一度以为"点漏斗选中了行"。**结论：页面滚动后一切局部坐标都要重新从当帧截图里量，不能复用上一帧的数字。**

### v1.38 基础部件：Toolbar（2026-12-12）

顺手把"控件都不建子控件"这条设计推到工具条上：**一个按钮 = 一次绘制 + 一个矩形命中**，50 个按钮是 50 个 `Rect`，不是 50 个 `Button`；只有 `addWidget()` 挂进去的才是真控件（搜索框、下拉框照常吃鼠标与焦点）。六种条目 `Button / Toggle / DropDown / Separator / Spacer / Widget`，`ButtonStyle{IconOnly, TextOnly, TextUnderIcon, TextBesideIcon}` 与 `QToolBar::ToolButtonStyle` 同名同义，横竖两朝向，信号 `clicked(id) / toggled(id, checked) / menuTriggered(itemId, menuId)`。

- **溢出照 Qt 的 extension button 语义**：末尾「»」把装不下的收进菜单。算法顺序只有一种——先按"全放得下"排，放不下才把「»」的宽预留出来重排，隐藏时从末尾往前、先丢尾部 `Spacer`。反了就是「»」压在最后一项上
- **`sizeHint()` 报"全放得下的宽"**（`QToolBar` 也这样），所以工具条不会因为容器窄而自己收窄；要看到「»」必须由外部布局限宽（gallery 用 `GridLayout::setColumnWidth(0, dp(520))`，`setFixedSize(300)` 在垂直布局里没用）
- **布局缓存要带高**：原来只比 `width()`，`setItemHeight(44)` 或 `TextUnderIcon` 让高度变了但 y/项高不重算 → 文字被底板切掉一截。`cachedWidth_ + cachedHeight_` 都记
- **菜单锚到"这一格"**：新增 `Menu::popupAt(owner, anchorRect, items, pref)`，`anchorRect` 是窗口客户区矩形，工具条用 `itemRect(i)` / `overflowRect()` 拼。用整条当锚点的话，1600 宽的条会把菜单弹到最左边
- **单项 tooltip 要自己叫一次**：`Window::scheduleToolTip()` 只在命中控件变化时排气泡，同一条内换项不会重排 → `Window::refreshToolTip()`，`hovered_` 一变就调
- **键盘**：`←/→`（竖条 `↑/↓`）跳过分隔条、Spacer 与收起项，`Enter/Space` 触发；一收到导航键就 `setFocusVisible(true)`，否则"鼠标点进来再按方向键"永远看不到焦点环
- **自动换行与「»」共存**：`setWrapEnabled(true)` 后摆不下就往侧面换行，**高度用完还没放下才收进「»」**，且「»」贴在被截断那一行的末端。行数由高度推：`rowsFit = (cross-crossItem)/(crossItem+gap)+1`；`setPreferredRows(n)` 让 `sizeHint` 报 n 行高（否则外层永远只给一行，换行开关看着像没生效），`setMaxRows(n)` 封顶，`rows()` 读实际行数；`rowsFit<=1` 时直接走老的单行路径，逐像素不变

回归：`--verify` 0 / 8294400 px differ，17 套单测全绿（新增 `toolbar_test` 9 组），零告警。真机验过：hover 圆角 chip；单条 tooltip（"保存"）；`导出` 菜单锚在按钮下方三项；窄容器出现「»」且点开列出被收起项；`点第 1 项 + →×3 + Enter` → `toggled id=4 → 开`，焦点环只框第 4 项。

**踩坑**：截图前必须先把窗口 `SetWindowPos` 归位 + resize（`winshot.ps1`），否则 1778 宽的窗口在 1688 的截图里"右边被裁掉"，一度误判成溢出按钮丢失。

### v1.39 复合控件：Ribbon（2026-12-12）

从 `PipeUI` 的 Qt 版 `ribbon/` 搬语义、重写绘制：页签条自绘（矩形命中），每页一个真 `RibbonPage`（切页只 `setVisible`），分组不是控件（标题贴底边 + 可选 dialog launcher），大项（图标上、文字下，独占一列）和小项（图标在左，一列两行）都是"画一次 + 一个矩形"。`addLargeButton / addLargeToggle / addSmallButton / addSmallToggle / addSeparator / addWidget`，信号 `clicked / toggled / dialogLauncherClicked / currentChanged`。

- **页高只有一个来源**：`RibbonStyle::pageHeight`（70）。项区 = `contentHeight` 50 在"页高 − 标题条 14"里居中；**别再自己算 `contentHeight + titleHeight + 4`**，两处各算一套就会出现"sizeHint 报 68、布局按 70 排"的错位
- **组内按列摆**：大项 / 分隔 / 真控件是整高格子（碰到就换新列），小项在列内往下堆、堆满 `rows = (contentHeight+itemGap)/(smallRowH+itemGap)` 换列；组宽 = `groupPadX×2 + maxRight`（尾部 `gap` 不算进宽，否则每组凭空宽 2dp）
- **溢出整组收进「»」**：先按全放得下算，放不下才扣掉 `overflowWidth` 再数一遍能留几组，从末尾往前收；点「»」弹菜单、按组分段（`组名 · 项名` + 分隔线）
- **`sizeHint()` 报自然宽**（所有组一字排开），窄了自己收组 —— 所以想看到「」必须由外部限宽；反过来，**别把 `RibbonBar` 塞进只有一格的 `GridLayout`**：列宽会按 `minimumSizeHint` 给（实测 ~340dp），四个组全被收进「」。纵向布局直接 `addWidget(bar)`，宽按可用、高按 `sizeHint().h`
- **双击页签折叠整条**（Office 语义），折叠后 `sizeHint().h` 只留页签条
- **`TabWidget` 的悬停同步改成灰下划线**：`TabStyle` 新增 `hoverUnderline`，悬停只画与选中指示条**同几何**的灰线，不再铺整块 `tabBgHover`；按下仍给 `tabBgPressed` 底片（要有区别）
- **大项图标与文字叠一起 = 图标居中算错了**：居中 lambda 只收一个 `box`，横竖都用 `(box-px)/2`，大项横向盒子是整列宽、纵向却只该是 `iconLarge`，于是图标被往下推 15px 压住文字。改成 `boxW/boxH` 分开传
- **`ribbon.h` 里事件返回值写错**：`mouseMoveEvent` 基类是 `bool`（悬停返回 `false` 让外层继续感知），写成 `void` 编译期就报 conflicting return type

回归：`--verify` 0 / 8294400 px differ，12 套单测全绿（新增 `ribbon_test` 6 组），零告警。真机验过：三页切换（选中线跟着走）、悬停页签只有灰下划线、悬停小项出圆角 chip、480dp 窄条把末尾两组收进「»」且菜单按组列出、双击页签折叠整条。

**踩坑**：`ribbon.cpp` 是"先 truncate 到一半、再整段补写"的产物，`Write` 又因为"文件在读取后被修改"被拒过一次 —— 后来真踩了硬写，把前 460 行整个覆盖掉，只能照 `ribbon.h` 重写。**教训：整文件重写前先 `Read`，或者干脆一开始就一次写完。**

### v1.40 Ribbon 进阶：密度 / 溢出两档 / 组折叠 / Quick Access / 画廊（2026-12-12）

把 Ribbon 的高阶档位补齐，语义仍来自 PipeUI 的 `ribbon/`：

- **密度三档**进 `resolveRibbon(theme, density)`，成为度量的唯一来源。`Loose` 3 行（页高 104）、`Normal` 2 行（70，**每个数字与 v1.39 相同**，老断言与像素基线不漂）、`Compact` 1 行且不画组标题（46）。行数仍从 `contentHeight` 反推，所以显式改 `style.contentHeight` 也认
- **两种溢出策略**：`AutoCollapse`（默认）先把末尾整组折成"组名按钮"（竖排逐字，因为 Canvas 没有 rotate），放不下才退回「」兜底；`ScrollCompact` 不折叠、大项压成单行、超宽出左右箭头 + 滚轮。**"组被收进「」"现在只在极端窄时出现**，`ribbon_test` 的溢出用例因此重写成两段（260 宽 → 折叠；150 宽 → 「」）
- **组折叠**：双击组标题折叠、单击组名按钮开组面板（`RibbonChipPopup`，与画廊展开共用）、双击恢复；悬停画"中间向两边展开"的下划线
- **Quick Access** 贴页签条右端（NakedUI 没标题栏），第 0 个最右、往后往左排；勾选态外置，点击只发 `quickAccessClicked`
- **画廊**：一整高格子，首屏 2 列 × 至多 `rows` 行，条目超出时右侧多一个「展开」角标，点开是网格弹层（`columns` 默认 4、按 `section` 分节）
- **坑 1**：Compact 档 `largeW=0`，布局主分支若仍按整高排，大项会拿到 `Rect(x, y, 1, 40)`（宽 `max(1,0)`）。改成统一判据 `largeAsSmall() = compactRow() || dp(largeW) <= 0`，绘制/命中/布局三处共用 —— 这条是单测抓出来的
- **坑 2**：`Layout` 在没有 stretch 时把富余高度**均分给每个孩子**（`each = extra / count`），示例卡加了一行密度切换按钮后，功能区下方凭空多一条空白。给卡末尾 `addStretch(1)` 解决
- **坑 3**：改密度/溢出要一起 `layoutPages() + updateGeometry()`，只 `update()` 时页面几何还是旧的

回归：`--verify` 0 / 8294400 px differ，12 套单测全绿（`ribbon_test` 从 6 组扩到 11 组：tabs / groups / click / overflow / style / paint / density / scrollMode / groupCollapse / quickAccess / gallery），零告警。真机验过：密度三档切换、插入页画廊首屏 2 列 + 「展开」角标、Quick Access 两个图标贴右端、480dp 窄条把末尾四组折成竖排「组名按钮」、点它出组面板。

### 下一步的候选（按价值排）

0. **Dock 已落地（2026-12-13 夜，第三轮），先看 `docs/DOCK_REVIEW.md`**
   第三轮（"脱离 Qt 收尾"）：页签溢出改滚动键 «/» + 全名 tooltip（`TextEllipsis`）、
   `Ctrl+Tab`/`Ctrl+Shift+Tab` → `focusNextDock`、浮窗关闭走 `Window::aboutToClose` 回调（`animate` 轮询留作兜底）、
   浮窗原位（`FloatOrigin` + `nodePath`/`splitterAt`，快照里多存 `floating[].origin/originIndex/originSizes`）、
   `saveStateToFile/loadStateFromFile`、`clearLayout`（保留中央工作区）、
   **真旋转 90° 文字**（`TextRotate90` + `Rasterizer::blitCoverageRot90`，自动隐藏条改用它）、
   空容器提示、**跨 HWND 拖拽**（`platformWindowAtPoint` / `platformRaiseWindow`，主窗 ↔ 浮窗双向）、
   `Window::raiseToFront()`。
   性能压测：`build/ut/dock_bench.exe`（32 面板：落点 0.8us、页签切换 5us、存快照 75us、恢复 259us、
   整窗一帧 0.62ms；浮出建窗 ~10ms 是 HWND 创建成本）。
   旧提法留档：`D:\QtProject\PipeUI\lib` 下的 `dock/` 是 Qt 版参考实现，**只读不写**（改 PipeUI 要先经用户授权）。
1. **继续补基础部件**：已完成 `TabWidget`(v1.33)、`ProgressBar`、`Switch`(v1.34)、`SpinBox`、`Splitter`(v1.36)、`Toolbar`(v1.38)、`RibbonBar`(v1.39–v1.40)。同档还缺 —— `StatusBar`、`Breadcrumb`、`GroupBox`、`DateEdit`；`SpinBox` 若要小数位得加 `decimals`（当前只支持整数）
2. **复合控件**：对话框 / 分页器 / 树形表格 / 日期选择器 —— 等基础部件补齐再上（`OverlayPolicy::Modal` 与 `Dialog` / `Toast` 已经落地：模态阻断、焦点锁定、浮层内 Tab 循环都有；现在缺的是树表、日期选择器和文件/取色对话框）
3. **位图倒排索引**：低基数列（≤32 值）建位图，104 万行把筛选从 16–24 ms 压到 1 ms 以内；重扫复杂度才是真正的下一道坎
4. **`TableDelegate` 抽象**：`cellPaint` 已能整格接管，等真有第二个消费者再抽（编辑器的工厂化跟它一起做）
5. **查找到列索引**：排序已有 key 预抽取，查找还是 O(行数) 逐行比串
6. **§5.2 的 P1/P2 债务**：菜单真投影、Win11 Snap Layouts、框选拖出视口自动滚动

Table 这条线本身可以收尾了。

---

## 四、十条注意事项

按"最容易犯"排序。

### 1. 别在两层各乘一次 `dp`

这个坑踩过两次。`Canvas` 的 `strokeRect/strokeRoundRect/strokeEllipse/drawLine` 的 `width` **已经是设备像素**，内部不乘 `dp`。控件层统一写 `visualStroke(c, n)`。

写错了在 125% 屏上看不出来，到 150% 屏上边框就粗一倍。

### 2. `Canvas` 坐标就是设备像素

`toDevice()` 只平移、不缩放。所以写 `1` 就是 1 个物理像素 —— 这是好事，但意味着**任何"看起来 1px"的东西都要自己保证是 1 个设备像素**，不能指望缩放层。

### 3. 内核不许出现 `windows.h`

`src/core`、`src/raster`、`src/text`、`include/nakedui` 全部不行。平台相关只能进 `src/platform/win32/`。

这是这个项目能跨平台的唯一依据，破一次就回不去了。

### 4. 样式函数不读控件状态

`paintButtonVisual` 这类自由函数内部不能调 `theme()` / `isEnabled()` / `hasFocus()`，一切经参数进来。

Table 的委托完全靠这条活着 —— 一列 300 个"按钮"是 300 次函数调用、0 个对象。

### 5. 改完必须零告警

`-Wall -Wextra -Wno-unused-parameter`，一个都不留。

### 6. 视觉验收别只信肉眼

用 PowerShell 截图 + `NearestNeighbor` 放大 8–12 倍 + `GetPixel` 读 RGB。抗锯齿很容易让人误判"已经对了"或"还是错的"。

截图前必须 `SetWindowPos(HWND_TOPMOST)` + `SetForegroundWindow` + 等 ≥1s，否则截到旧帧。

**另外两件事，本轮各踩一次**：

- 截图用的 PowerShell 进程必须 `SetProcessDpiAwarenessContext(-4)`。不然 `GetWindowRect` 拿到的是被 DPI 虚拟化过的坐标（125% 缩放下比真实值小 0.8 倍），`CopyFromScreen` 就只截到窗口左上角 —— 于是"滚动条一条都看不见"其实是**右边缘和底边根本没被截进来**。本轮在这个假象上排查了很久
- `Get-Process gallery | Select-Object -First 1` 可能命中残留僵尸（`MainWindowHandle == 0`），随后 `GetWindowRect` 全返回 0。要按 `MainWindowHandle -ne 0` 过滤、再按 `StartTime` 取最新那个
- 光标停在同一个点不动时不会再产生 `WM_MOUSEMOVE`，`SetCursorPos` 到原位置等于没动；测悬停要先移动几像素再回来（抖动一下）

### 7. 脏区模型有硬约束

"控件矩形即脏区"。任何要画到控件矩形**外面**的效果（外投影、光晕），都要三套坐标（裁剪区 / 脏区 / tile 对齐）逐像素一致，否则必然单侧漏画。

菜单的真投影就是因此放弃的。要重新做，先想清楚这个前提。

### 8. DPI 变化要走完整链路

`frameDpiChanged` → `notifyStyleChanged()` + `invalidateAll()`。少一步就是"边框变粗"或"控件尺寸不跟着换"。

### 9. 命中测试只有矩形

`Widget::childAt()` 按 `geo_.contains()` 判定。圆形按钮、环形滑块现在都是矩形近似。Table 里没问题（网格天然是矩形），但做非矩形控件要注意。

### 10. 改 `Word`/`PPT` 那种大改前先说清改哪一层

这个项目的 bug 几乎都能定位到 core / raster / widgets / platform 四层之一。定位错了，会改出新回归 —— `--verify` 会告诉你，但排查成本高。

---

## 五、环境约束

| 项 | 值 |
|---|---|
| 工作目录 | `D:\QtProject\NakedUI` |
| 编译器 | `D:\CppToolchain\mingw64_V16.1.0\bin\g++.exe`，`-std=c++20 -O3` |
| 构建 | `pwsh -NoProfile -File build.ps1` |
| 产物 | `build\gallery.exe`、`build\dock_demo.exe`、`build\nakedui_bench.exe`、`build\libnakedui.a`、`build\libnakedfont.a`、`build\ut\*_test.exe`（24 套） |
| Shell | **只能用 PowerShell**，Bash 在这个环境不可用 |
| 平台 | 必须是 Windows 本机（要访问 `D:\`） |
| 自研子模块 | `third_party/nfont`（自己实现的 TTF 解析，独立静态库目标 `nakedfont`，与 `D:\QtProject\NakedFont` 手工同步，**不算第三方**）；`NAKEDUI_FONT_ENGINE=gdi` 可切回 GDI 引擎做 A/B |
| 依赖 | **第三方库 0**；JSON 是自研的 `src/core/json.h`（`nui::Json`，只在 Dock 两个 TU 里 include），字体是自研的 `third_party/nfont` |

---

## 六、可以直接粘给新会话的开场

> 项目在 `D:\QtProject\NakedUI`。先读 `docs/HANDOFF.md`（这篇）和 `docs/DEVELOPMENT.md`（架构与已完成项）。
> 构建 `pwsh -NoProfile -File build.ps1`；改完必须跑 `build\nakedui_bench.exe --verify`（期望 `0 differ`），再把 `build\ut\` 下 24 套单测全跑一遍（`json` / `layout` / `table_model` / `scroll` / `table_view` / `tabwidget` / `progressbar` / `switch` / `spinbox` / `splitter` / `toolbar` / `ribbon` / `dock` / `subpixel` / `text_tuning` / `vertical_text` / `bidi_text` / `text_caret` / `text_cache` / `text_decoration` / `font_engine` / `color_glyph` / `font_catalog` / `variable_axis`；全部期望 `fails=0`），并且零告警。`build\ut\undo_test.exe` 是遗留二进制（源文件已删），别再当验收项。
> 下一步候选与顺序见 `DEVELOPMENT.md` §10.3：① Dock 尾项收口（`DOCK_REVIEW.md` 的 P1-3 / P1-4 / P2-1 / P2-2、删掉 `clearLayout`/`collectWidgets` 两个空声明、R6 页签溢出下拉、R8 的 Ctrl+Tab）；② 文本层收尾（`text_decoration` 折算、`drawTextRotated`、竖排/双向接进控件）；③ Ribbon A 档（键盘光标 / 搜索匹配 / 变更信号 / 页 id）；④ Ribbon B1+B5（布局覆盖、导入不销毁页对象、稳定 key）；⑤ 基础部件（`TreeView` → `PlainTextEdit` → `GroupBox` / `Expander` / `SegmentedControl` / `BreadcrumbBar` / `StatusBar`）；⑥ 取色系 + Popover → `effects`。
> **动手前先记住**：删任何控件都别忘 `Window::forgetWidget`（`~Widget` 与 `Widget::releaseChild` 里都要调），否则窗口的焦点/抓取指针悬空、下一次 `setFocusWidget` 必崩。
> 环境是 Windows 本机，Bash 不可用，只用 PowerShell。


