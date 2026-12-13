# NakedUI 交接文档：下一步做什么

> 这份文档只回答两件事：**下一步做什么、即将实现的部件长什么样**。
> 能力总览、尾项全表、已完成部件的已知缺陷，见 `docs/OVERVIEW.md`。
>
> 基线：2026-12-13，`master`（`7115804`）。接手前先跑一遍第五节的四条命令，确认基线是绿的。

## 一、当前进度判断

- **Ribbon**：能力面已到 90% 左右。R1–R8 全部收口；R9（平台面：UIA、i18n）当时就定为"可后置"，至今未开。加上已明确排除的动画、就地拖拽、特效，剩下的全是集成面：UIA、i18n、布局差量节流、`effects` 消费方。
- **Dock + 字体引擎**：两块底座已落地（分割树、四步落点、浮窗拖拽、Flyout、JSON 快照；GDI 与自研 TTF 双路径）。
- **TreeView**：第一版已落地（模型/视图分离、多列、三态勾选、固定行高虚拟化），但离"高级功能全面覆盖"还差一批。
- **真正的空白**：`PlainTextEdit`（多行编辑）、取色系、`effects`、UIA、i18n。

所以下一步的主线是 **TreeView 高级能力**，做完再转 `PlainTextEdit`，之后才是 Ribbon 的集成面。

## 二、下一步主线：TreeView 高级能力

### 2.1 已经具备的（不要重做）

`TreeModel` 抽象 + `VectorTreeModel` 内置实现；视图只认模型。摊平式虚拟化（`rebuild()` 迭代 DFS → `rows_`/`depths_`，绘制只处理可见区间，行命中 O(1)）。多列（`setColumnWidth`，0 吃剩余，第 0 列是树列）。三态勾选（聚合策略在 Model）。基本键盘导航。信号齐全。

**五条不变式**：① 固定行高，命中 O(1)；② 一行不建控件，全在 `paintContent` 自绘；③ 展开归视图、勾选归 Model；④ 第 0 列是树列；⑤ `cellText` 返回 `string_view`，View 不许缓存。只有 C2 会推翻 ①、B10 会修订 ②，改的时候必须同步改 `treeview.h` 顶部注释。

### 2.2 缺口清单

| # | 缺口 | 落地要点 | 成本 | 批次 |
|---|---|---|---|---|
| A1 | 惰性加载 | `hasChildren` / `fetchChildren` / `isLazy`，默认实现走 `childCount`，老模型不改 | 中 | 3 |
| A2 | 过滤 / 排序代理 | `FilterTreeModel`（保留有子孙命中的祖先并自动展开）、`SortTreeModel`（同层排序），都是包一层 `TreeModel*` | 中 | 2 |
| A3 | 结构变更细粒度通知 | `nodeInserted` / `nodeRemoved`，视图增量插删 `rows_` | 中 | 3 |
| A4 | 每列视觉差异 | `cellIcon` / `cellForeground` / `cellBackground` / `cellFont`，全带默认实现 | 小 | 1 |
| B1 | 多选 | `SelectionMode{Single,Multi,Extended}` + `selectedIds()` + `selectionChanged`；`current` 是焦点行，与 selection 分离 | 中 | 2 |
| B2 | 列头 | 自绘表头：标题、点击排序（接 A2）、拖拽调宽、双击自适应、右键显示/隐藏列 | 大 | 2 |
| B3 | 列宽拖拽 | 边界 ±4dp 命中，双击按内容量宽；可独立于 B2 先做 | 小 | 1 |
| B4 | 行内编辑 | `setEditable` / `editItem` / `commitEdit` / `cancelEdit` + `editCommitted`；Enter 提交、Esc 取消、失焦提交 | 中 | 2 |
| B5 | 右键菜单 | `contextMenuRequested(id, col, 屏幕点)` | 小 | 1 |
| B6 | 键盘补全 | type-ahead、Ctrl+A、Shift 扩选、`*` / `+` / `-`、F2 | 小 | 1 |
| B7 | 拖拽换序/改父 | 行间插入线 + 拖到行上成为子节点 + `nodeMoved`；**需单独拍板** | 大 | 4 |
| B8 | 截断提示 | 悬停给该单元格全文 tooltip | 小 | 1 |
| B9 | 点击行为细化 | 双击空白折叠全部、点箭头收起子树、点勾选框不改 `current` | 小 | 1 |
| B10 | 单元格内嵌真控件 | 见 2.3；与 B4 共用浮层宿主 | 大 | 2 |
| C1 | 增量摊平/真虚拟化 | 依赖 A3；10 万节点以上才必要 | 大 | 3 |
| C2 | 可变行高 | 前缀和 + 二分命中；推翻不变式 ① | 大 | 4 |
| C3 | 层级引导线 + 交替底色 | 纯绘制 | 小 | 1 |
| C4 | 网格线 / 列分隔线 | 纯绘制 | 小 | 1 |
| C5 | 结构变化后滚动保位 | 记首行 id，重建后回定位 | 小 | 1 |
| C6 | 单元格"伪控件"片 | 进度条/胶囊/开关/迷你按钮：`setCellDecorator(col, fn)`，点击走 `cellClicked` | 小 | 1 |
| D1 | 状态持久化 | `saveState`/`restoreState`（展开集合、列宽、滚动、选中）+ JSON | 小 | 1 |
| D2 | UIA provider | 与 Ribbon 无障碍同批 | 大 | 独立 |
| E1 | 布局树拖拽换序 | 复用 B7；属此前"明确不还原 PipeUI 目录树拖放"的范围，要重新拍板 | 中 | 4 |

### 2.3 B4 + B10：单元格浮层宿主（关键设计）

`TreeView` 继承 `ScrollView`，而 `ScrollView` 已经解决了三件事：`childOffset()` 让子控件按内容坐标摆、滚动自动跟随；`paintChildrenInView()` 按可见区剔除并裁剪；`childAt()` 屏蔽视口外命中。所以真控件不用自己算滚动，`addChild` 到内容坐标系即可。

真正要补的三件：

1. **挂载与回收**：不能每行建控件。`CellWidgetFactory(id, col)` 按需造，滚出可见区即隐藏并放回池，换行复用同一实例。
2. **几何重排**：滚动、展开折叠、列宽变化、行高变化、窗口尺寸变化五处统一走 `layoutCellWidgets()`，别各写一份。
3. **焦点与命中优先级**：`mousePressEvent` 先 `childAt` 再判行，否则点控件会被当成选行；Tab 进入、Esc 退出、焦点移走提交，与 B4 的编辑协议一致。

接口草案：

```cpp
using CellWidgetFactory = std::function<Widget*(int id, int col)>;
void setCellWidgetFactory(CellWidgetFactory f);
Widget* cellWidget(int id, int col) const;
void setCellWidget(int id, int col, std::unique_ptr<Widget> w);
void removeCellWidget(int id, int col);
```

验收点：滚一万行过程中子控件数量恒定；半行可见时控件被裁掉而不是盖在表头；点控件不触发选行；模型删节点时对应控件被回收。

### 2.4 批次

| 批 | 内容 | 出口标准 |
|---|---|---|
| 1 | C6、B3、B5、B6、B8、B9、C3、C4、C5、D1、A4 | 全是小件，补齐"手感"；加 4–6 组用例 |
| 2 | B1 + 浮层宿主（B4 + B10）+ A2 + B2 | 列头排序依赖 A2；编辑与控件嵌入共用宿主 |
| 3 | A1 + A3 + C1 | 10 万节点树打开/增删不明显掉帧 |
| 4 | B7、C2、E1 | 每条单独确认再动 |

依赖：A2 在 B2 前，A3 在 C1 前，B7 在 E1 前，B4 与 B10 必须同做。

## 三、后续排队（按价值）

1. **TreeView 高级能力**（本轮）。
2. **`PlainTextEdit`** —— 多行编辑是脚注、备注、日志窗的前提。
3. **Ribbon 集成面** —— UIA provider、i18n、`effects` 消费方、`setRole` 发信号、批量入口。
4. **Dock 尾项** —— 旧清单大半已落地（透明度、Esc、浮窗原位、整组浮动、键盘轮换、页签溢出都做了）。只剩两条要拍板：浮窗是否改"带系统标题栏"、落点预览是否改置顶分层窗；另加一次落点偏移实测。清单见 `OVERVIEW.md` §4.2。
5. **Popover + 取色系** —— 属性面板要用。
6. **容器与导航件** —— `GroupBox` / `Expander` / `SegmentedControl` / `BreadcrumbBar` / `StatusBar`。
7. **`effects` 与控件级动画编排** —— 最后做。

## 四、即将实现的部件：功能需求

### 4.1 TreeView（高级档）

目标：PDF 结构树、图层树、书签树、自定义对话框布局树都能直接用它，不需要拼 `VirtualList`。

必须有的能力：惰性子节点、过滤/排序代理、多选、列头（排序 + 调宽 + 显隐）、行内编辑、右键菜单、type-ahead、内嵌真控件、内嵌伪控件、状态持久化。可选：拖拽换序、可变行高、UIA。

非功能要求：10 万节点打开 < 100 ms；滚动帧率与 `TableView` 同档；可见区外常驻子控件为 0（复用池）。

### 4.2 PlainTextEdit

目标：多行纯文本编辑，够做脚注、备注、日志、简单脚本输入。

必须有的能力：

- 文本模型：按行存储 + 行长度前缀和，只排版可见行；10 万行不卡。
- 编辑：插入/删除、选区（拖动 / 双击选词 / 三击选行 / Shift 扩展 / Ctrl+A）、撤销重做、剪切复制粘贴（走系统剪贴板）。
- 输入法：组字串、候选窗定位、上屏替换（复用 `LineEdit` 的 IME 路径）。
- 导航：↑↓←→ / Home / End / Ctrl+Home / Ctrl+End / PgUp / PgDn；光标移动自动滚进视口。
- 换行：软换行（按宽度断行）与硬换行两档，`\n` / `\r\n` 归一。
- 只读模式、最大长度、Tab 宽度、行号栏（可选）。
- 信号：`textChanged`、`cursorPositionChanged`、`selectionChanged`。

接口草案：`setPlainText` / `plainText` / `insertPlainText` / `appendPlainText` / `setReadOnly` / `setWordWrap` / `setTabWidth` / `setLineNumbersVisible` / `cursorPosition` / `setCursorPosition` / `selectAll` / `selectedText`。

验收：10 万行滚动帧率与 `VirtualList` 同档；IME 组字过程中不丢字符；撤销栈在 1 万次编辑后内存不爆。

### 4.3 Popover + 取色系

`Popover`：非模态浮层，内容可以是任意控件（`Menu` 做不到这点）。`popupAt(owner, anchorRect, content)`、`dismiss()`、点外/Esc 关闭、贴边翻转、层级在 `Menu` 之下、`Toast` 之上。

取色系四件：`ColorButton`（色块 + 下拉箭头，点开弹 Popover）、`ColorEditor`（RGB / HSV / Hex / Alpha 四种输入，互相同步）、`ColorPickerPanel`（饱和度-明度板 + 色相条 + 透明度条 + 预设色格）、`ColorPickerPopup`（把 Panel 装进 Popover）。

验收：HSV 与 RGB 互转往返误差 ≤ 1；拖动色板时只脏色块区域；Alpha 与预乘 alpha 口径一致（出口必须是 `Color`，不允许调用方自己拼通道）。

### 4.4 Ribbon UIA + i18n

UIA：先做最小可用集——`role` / `name` / `state` / 焦点矩形四件，模式覆盖 `Invoke`（按钮）、`Toggle`（切换项）、`ExpandCollapse`（折叠组、下拉）、`Selection`（页签、画廊）。验收用 `Inspect.exe` 能看到整棵 Ribbon 树，方向键移动光标时焦点矩形跟着走。

i18n：字符串表（key → 多语言），`tr(key)` 取值，语言切换发一次全局信号，`Ribbon` / `Menu` / `Dialog` / `Toast` 接入；默认语言仍是中文，切换语言不重建控件（只刷文案）。

### 4.5 AboutDialog / FileExplorerDialog

`AboutDialog`：产品名、版本、构建时间、许可、第三方声明（当前为零）、可滚动正文、一个"确定"。

`FileExplorerDialog`：左侧目录树（用 `TreeView`）+ 右侧文件列表（用 `TableView`）、路径面包屑、文件名输入、过滤器、系统文件图标（`SHGetFileInfo` 取图标后转位图）、双击进入目录、确定/取消。

## 五、开工前五分钟

```powershell
cd D:\QtProject\NakedUI

# 1. 编译（约 30 秒）
& "D:\CppToolchain\Ninja_V1.13.2\ninja.exe" -C build

# 2. 像素基线 —— 期望 单线程/多线程 0 px differ, max delta = 0
.\build\nakedui_bench.exe --verify

# 3. 相关单测 —— 期望 fails=0
.\build\ut\treeview_test.exe
.\build\ut\ribbon_test.exe
.\build\ut\dock_test.exe

# 4. 看一眼 gallery
.\build\gallery.exe
```

若 `ninja` 报 `CreateProcess failed` 指向旧 CMake，先重新生成：

```powershell
& "D:\CppToolchain\CMake_V4.5.1\bin\cmake.exe" -S . -B build
```

## 六、不能碰的

- **PipeUI 源码**（`D:\QtProject\PipeUI`）只读，改一行都要先申请授权。
- **其他模块的文件**：动 `ribbon` / `dialog` / `dock*` / `window` / `platform` / 字体之前，先说明"改哪个文件、为什么非改不可、影响哪些调用方"，拿到授权再动。上一轮 Ribbon / Dialog 的授权范围（`ribbon.h/.cpp`、`ribbonform.h/.cpp`、`dialog.h/.cpp`、`nakedui.h`、`tests/ribbon_test.cpp`、`examples/gallery/main.cpp`）已用完并提交，**新开工要重新申请**。TreeView 主线当前可改：`treeview.h/.cpp`、`tree_model.h/.cpp`、`vector_tree_model.h`、`tests/treeview_test.cpp`、`docs/*`、`CMakeLists.txt` 的新增行。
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