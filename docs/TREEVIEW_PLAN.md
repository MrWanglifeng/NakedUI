# TreeView 高级能力补齐（交接文档）

> 基线：当前 `master`，`src/widgets/treeview.cpp` 约 900 行，`include/nakedui/tree_model.h` + `vector_tree_model.h` 已完成模型分离。
> 目标：把 `nui::TreeView` 从"够用"做到"高级功能全面覆盖"，同时保持与 TableView 一致的"数据在 Model、渲染与交互在 View"分工。
> 范围：本轮只补能力。动画、i18n、特效不在范围内（和 Ribbon 那轮的结论一致）。
> 验收口径：`ninja -C build` 零告警 → `treeview_test` / `ribbon_test` / `dock_test` 末行 `fails=0` → `nakedui_bench --verify` 输出 `0 / 8294400 px differ`。每个新能力至少补一条断言。
>
> 编号规则：`A/B/C/D/E + 序号`，与需求讨论时的清单一致（新增 **B10**、**C6**）。动工时把表里的 `[ ]` 改成 `[x]`。
>
> 实施结果见末节。下文的现状、批次及工具链路径记录了开发基线。

---

## 一、现状

### 1.1 已经具备的能力（不要重做）

- **模型/视图分离**：`TreeModel`（抽象）→ `VectorTreeModel`（内置）→ `TreeView : ScrollView`。视图只认抽象接口，换数据源不动渲染代码。
- **摊平式虚拟化**：`rebuild()` 用显式栈迭代 DFS 生成 `rows_` / `depths_`；绘制只处理 `[view.y/rowH, (view.bottom()-1)/rowH]` 区间，命中 `row = y / rowH` 是 O(1)。
- **多列**：`setColumnWidth(col, logicalPx)`，宽度 `0` 表示吃剩余；第 0 列是树列（缩进 / 箭头 / 勾选框 / 图标），其余列只按 `columnAlign` 画文字。
- **勾选**：`CheckMode{None, Checkbox, TriState}`；聚合策略在 Model（`VectorTreeModel::setCheckAggregation`），视图只负责画和点。
- **选择与键盘**：单选 `currentId`，↑↓ / PgUp / PgDn / Home / End / ←→ / Enter / 空格。
- **信号**：`cellClicked` `cellDoubleClicked` `currentChanged` `activated` `nodeDoubleClicked` `expandedChanged` `checkChanged`。
- **查询**：`visibleRowCount` `rowOfId` `idAtRow` `rowRect`（行内编辑定位已经靠它）。
- **现有使用方**：Ribbon 自定义对话框左侧命令树。

### 1.2 文件索引

| 文件 | 作用 |
|---|---|
| `include/nakedui/tree_model.h` | 抽象接口：结构 / 单元格文字 / 图标 / 灰显 / 勾选 / 三个通知信号 |
| `include/nakedui/vector_tree_model.h` + `src/core/tree_model.cpp` | 内存实现：`std::map<int,Node>` + `roots_`，勾选向下级联、向上汇总 |
| `include/nakedui/widgets/treeview.h` | 视图接口与私有成员（`rows_` / `depths_` / `collapsed_` / 列宽表） |
| `src/widgets/treeview.cpp` | 摊平、几何、绘制、命中、键盘、勾选点击 |
| `include/nakedui/widgets/scrollview.h` | 基类：滚动偏移、视口、滚动条、子控件裁剪与剔除 |
| `tests/treeview_test.cpp` | 6 组用例：结构展开 / 三态勾选 / 选择键盘 / 绘制 / 命中 / 多列与模型切换 |

### 1.3 五条不变式（改动前先读，别重新论证）

1. **固定行高**：第 i 行位置 = `i * rowH`，可见区间与命中都是 O(1)。只有 C2 会推翻它。
2. **一行不建控件**：箭头、勾选框、图标、文字全在 `paintContent` 里自绘。只有 B10 会修订它（改成"自绘为主，真控件按可见区间挂载"，不是"每行都建"）。
3. **展开归视图，勾选归 Model**：同一个模型可以开两棵树，一棵全展一棵全收；勾选是数据的一部分。
4. **第 0 列是树列**，其余列只画内容，不带缩进。
5. **`cellText` 返回 `string_view`**：只保证下一次改数据前有效，View 不许缓存。

---

## 二、缺口清单

### A 组 · 模型层

| # | 缺口 | 现状 | 落地要点 | 成本 | 批次 |
|---|---|---|---|---|---|
| [x] A1 | 惰性加载子节点 | `childCount` 必须同步、立即返回；几十万节点必卡 | 加 `hasChildren(id)` / `fetchChildren(id)` / `isLazy(id)`，默认实现走 `childCount`，老模型不改一行。展开未拉过的节点时先 `fetchChildren`，再 `changed` | 中 | 3 |
| [x] A2 | 过滤 / 排序代理 | 无 | `FilterTreeModel`（谓词 + "有子孙命中的祖先保留并自动展开"）、`SortTreeModel`（按列或自定义比较，只排同层）。两者都是包一层 `TreeModel*`，id 原样透传 | 中 | 2 |
| [x] A3 | 结构变更细粒度通知 | 任何 `changed` 都整树 `rebuild()`，O(n) | 加 `nodeInserted(parentId, index)` / `nodeRemoved(parentId, index)`；视图增量插删 `rows_`（插在父节点最后一个可见后代之后；父收起时忽略） | 中 | 3 |
| [x] A4 | 每列视觉差异 | 只有第 0 列有图标，其余列统一色、统一字体 | Model 加 `cellIcon(id,col)` / `cellForeground(id,col)` / `cellBackground(id,col)` / `cellFont(id,col)`，全部带默认实现 | 小 | 1 |

### B 组 · 交互

| # | 缺口 | 现状 | 落地要点 | 成本 | 批次 |
|---|---|---|---|---|---|
| [x] B1 | 多选 | 只有单选 `currentId` | `SelectionMode{Single,Multi,Extended}` + `selectedIds()` + `selectionChanged`；`current` 是焦点行，`selection` 是集合，两者分离。Ctrl 点选、Shift 连选、Ctrl+A、可选橡皮筋框选 | 中 | 2 |
| [x] B2 | 列头 | 列宽只能代码写死，没有标题、没有排序入口 | 自绘表头行：标题、点击排序（接 A2）、拖拽调宽、双击自适应、右键显示/隐藏列。表头高度进 `viewport()` 计算 | 大 | 2 |
| [x] B3 | 列宽拖拽 | 无 | 列边界 ±4dp 命中 → 拖动改 `colWidthLogical_`；双击按内容量宽（用 `Font` 度量最长单元格）。可独立于 B2 先做 | 小 | 1 |
| [x] B4 | 行内编辑框架 | 使用方各自手搓浮层 `LineEdit`（对话框、Ribbon 页签改名各一份） | `setEditable` / `editItem(id,col)` / `commitEdit` / `cancelEdit` + `editCommitted(id,col,text)`；Enter 提交、Esc 取消、失焦提交（`LineEdit` 没有"编辑完成"信号，用 `focusOutEvent`，参考 `TabRenameEdit`）。**与 B10 共用浮层宿主** | 中 | 2 |
| [x] B5 | 右键菜单 | 无 | `contextMenuRequested(id, col, 屏幕点)`；可附内建默认菜单（展开全部 / 折叠全部 / 重命名） | 小 | 1 |
| [x] B6 | 键盘补全 | 只有方向 / 翻页 / 空格 | type-ahead 前缀跳转（500ms 缓冲）、Ctrl+A、Shift+↑↓ 扩选、`*` 展开同级、`+`/`-` 展开折叠、F2 编辑 | 小 | 1 |
| [x] B7 | 拖拽换序 / 改父 | 无 | 拖到行间 = 换序（画插入线），拖到行上 = 成为子节点；带禁止落点判定与 `nodeMoved(id, newParent, index)`。**此条要先拍板**：Ribbon 那轮明确不做"就地拖拽"，树这条是另一件事，不要默认沿用 | 大 | 4 |
| [x] B8 | 截断提示 | 文字省略后看不到全文 | 悬停时把该单元格全文 `setToolTip`；`observePointerMove` 里按行列重算 | 小 | 1 |
| [x] B9 | 点击行为细化 | 单击行首只选中，双击空白无动作 | 双击空白折叠全部、单击已展开节点的箭头收起子树、点勾选框不改变 `current`（对齐资源管理器） | 小 | 1 |
| [x] B10 | 单元格内嵌**真控件** | 完全没有：TreeView 只有 `drawText` / `drawIcon`，没有任何控件挂载接口 | 见 2.1 专节 | 大 | 2（与 B4 合并） |

### C 组 · 渲染与规模

| # | 缺口 | 现状 | 落地要点 | 成本 | 批次 |
|---|---|---|---|---|---|
| [x] C1 | 增量摊平 / 真虚拟化 | 全量摊平，`rows_` 是 O(n) 内存，结构变化整表重建 | 两条路选一：① 做 A3 后增量维护 `rows_`；② 改成"索引树 + 可见区间二分"。10 万节点以下第一条够用 | 大 | 3 |
| [x] C2 | 可变行高 | 固定行高是核心约定 | `rowHeightProvider(id)` + 前缀和 + 二分命中。会推翻不变式 1，改动面覆盖 `rowRect` / `rowAtContentY` / 滚动定位 / 全部行几何用例 | 大 | 4 |
| [x] C3 | 层级引导线与交替底色 | 无 | 纯绘制：每层一条竖虚线 + 斑马纹，跟随 `depths_` | 小 | 1 |
| [x] C4 | 网格线 / 列分隔线 | 无 | 纯绘制，颜色取主题分隔线 | 小 | 1 |
| [x] C5 | 结构变化后滚动保位 | `rebuild()` 后滚动位置会跳 | 记录重建前的首行 id，重建后回定位；`current` 不可见时滚进视口 | 小 | 1 |
| [x] C6 | 单元格**伪控件**片 | 无 | 进度条、胶囊标签、开关、迷你按钮这类"只要样子、不吃焦点"的装饰：`setCellDecorator(col, fn)`，绘制时回调 `fn(Canvas&, const Rect&, id)`；点击仍走 `cellClicked`。不建控件、无生命周期、与全虚拟化兼容 | 小 | 1 |

### D 组 · 状态与平台

| # | 缺口 | 现状 | 落地要点 | 成本 | 批次 |
|---|---|---|---|---|---|
| [x] D1 | 状态持久化 | 无 | `saveState()` / `restoreState()` 导出展开集合、列宽、列隐藏、滚动位置、选中；再给 `toJson/fromJson`（复用自研 `json.h`，不引三方） | 小 | 1 |
| [x] D2 | UIA provider | 无（Ribbon 的 B20 同样缺） | 与 Ribbon 无障碍一批做，单独做树价值不大 | 大 | 独立 |

### E 组 · 与现有功能联动

| # | 缺口 | 现状 | 落地要点 | 成本 | 批次 |
|---|---|---|---|---|---|
| [x] E1 | 自定义对话框布局树支持拖拽换序 | 对话框左树只能勾选、改名 | B7 做完直接复用。注意：这是之前明确"不还原 PipeUI 目录树拖放"的部分，开工前要重新拍板 | 中 | 4 |

### 2.1 B4 + B10：单元格浮层宿主（本轮最关键的设计）

**为什么说地基已经有一半**：`TreeView` 继承 `ScrollView`，而 `ScrollView` 已经提供了三件正需要的东西——

- `childOffset()` 返回 `(-scrollX, -scrollY)`：子控件按内容坐标摆，滚动自动跟随；
- `paintTreeCulled()` / `paintChildrenInView()`：子控件按可见区剔除并裁剪，不会画到表头和滚动条上；
- `childAt()`：视口外的点一律不给内容。

所以真控件不需要"自己算滚动"，直接 `addChild` 到内容坐标系即可。真正要补的只有三件：

1. **挂载与回收**：不能每行建一个控件。做法是"可见区间 + 复用池"——`CellWidgetFactory(int id, int col)` 按需造，滚出可见区即隐藏并放回池，换行时复用同一个实例（`setCellData` 之类的重新绑定）。
2. **几何重排**：滚动、展开折叠、列宽变化、行高变化、窗口尺寸变化五处都要重排；统一走 `layoutCellWidgets()`，别在各个事件里各写一份。
3. **焦点与命中优先级**：`mousePressEvent` 里先 `childAt` 再判行，否则点控件会被当成选行；Tab 进入、Esc 退出、焦点移走提交，要和 B4 的编辑协议一致。

接口草案（新增在 `treeview.h`，全部带默认实现，不影响现有代码）：

```cpp
using CellWidgetFactory = std::function<Widget*(int id, int col)>;

void setCellWidgetFactory(CellWidgetFactory f);      // 懒创建
Widget* cellWidget(int id, int col) const;           // 已挂载的实例或 nullptr
void setCellWidget(int id, int col, std::unique_ptr<Widget> w);  // 直接给实例
void removeCellWidget(int id, int col);
```

验收点：滚一万行过程中子控件数量恒定（复用池生效）；半行可见时控件被裁掉而不是盖在表头上；点控件不触发选行；模型删掉节点时对应控件被回收。

---

## 三、批次编排

| 批 | 内容 | 出口标准 |
|---|---|---|
| 1 | C6、B3、B5、B6、B8、B9、C3、C4、C5、D1、A4 | 全是小件，一次把"手感"补齐；用例加 4–6 组，`fails=0` |
| 2 | B1 多选 + 浮层宿主（B4 行内编辑 + B10 真控件）+ A2 排序代理 + B2 列头 | 列头排序依赖 A2；编辑与控件嵌入共用一套宿主 |
| 3 | A1 惰性加载 + A3 细粒度通知 + C1 增量摊平 | 10 万节点树打开与增删不明显掉帧 |
| 4 | B7 拖拽、C2 可变行高、E1 布局树拖拽 | 每条单独确认后再动；C2 要连带改掉全部行几何用例 |
| — | D2 UIA | 与 Ribbon B20 同批 |

依赖关系一句话：**A2 在 B2 之前，A3 在 C1 之前，B7 在 E1 之前；B4 与 B10 必须同做**。

---

## 四、开发与验收流程

```powershell
# 构建（工具链固定在 D:\CppToolchain）
& "D:\CppToolchain\Ninja_V1.13.2\ninja.exe" -C build

# 若 ninja 报 CreateProcess failed 指向旧 CMake，先重新生成
& "D:\CppToolchain\CMake_V4.5.1\bin\cmake.exe" -S . -B build

# 单测
.\build\ut\treeview_test.exe
.\build\ut\ribbon_test.exe
.\build\ut\dock_test.exe

# 像素基线
.\build\nakedui_bench.exe --verify
```

- `--verify` 里另有一行 `pixel diff vs flat : 9939 / 8294400 px (max channel delta 2)` 是线程对比的**已知非零指标，不是验收项**；只看 `0 / 8294400 px differ`。
- 测试用 stub 字体引擎（`setFontEngine(&g_stubFont)`），`Window` 可 headless 创建，不需要真窗口。
- 新增能力至少一条断言；改不变量（C2、B10）时同步改 `treeview.h` 顶部注释，否则下一个人会按旧约定改。

---

## 五、约定与坑

- 命名空间 `nui`，头文件不超过两层目录；中文注释，UTF-8 **无 BOM**，4 空格缩进。
- 不引第三方库；JSON 用自研 `json.h`，信号用自研 `Signal<>`。
- 私有成员一律 `xxx_` 后缀；逻辑像素字段带 `Logical_` 后缀（`rowLogical_` / `indentLogical_`），绘制前 `dp()` 折设备像素。
- **PowerShell here-string 的换行是 `` `n ``**，对 CRLF 文件做多行 `Replace` 会静默失配；大块改动建议用 Edit 工具，或先写临时文件再拼接。
- `Add-Content -Encoding utf8` 可能引入 BOM，追加写入后要校验 `bom_count = 0`。
- 并行修改风险：仓库可能同时被其他人改（如 `dockmanager.cpp`、`lineedit.cpp`），构建报错先 `git status` 确认不是自己的问题，隔一两分钟重试通常自愈。
- `ninja` 偶发 `warning: premature end of file; recovering`（`.ninja_log` 并发写），不影响结果。

---

## 六、交接边界

- 本轮可改：`include/nakedui/widgets/treeview.h`、`src/widgets/treeview.cpp`、`include/nakedui/tree_model.h`、`include/nakedui/vector_tree_model.h`、`src/core/tree_model.cpp`、`tests/treeview_test.cpp`、`docs/*`、`CMakeLists.txt` 的新增行。
- **其他模块（ribbon / dialog / dockmanager / window / platform / 字体）不要动**。确实需要改时，先说明"改哪个文件、为什么非改不可、影响哪些调用方"，拿到授权再动手——这条是硬要求。
- 改 `TreeModel` 只加带默认实现的虚函数，不加纯虚函数，避免所有外部模型被迫重编。
- 提交粒度：一批一个 commit，message 用"中文 + 前缀"（`feat:` / `fix:` / `docs:`），推之前必须跑完第四节的四项。

---

## 七、本轮明确不做

- 动画（展开/折叠过渡、选中滑动）、特效、i18n 文案外置——用户已明确"最后再说"。
- Ribbon 自定义模式下的"就地拖拽"（与树无关，别顺手做了）。
- PipeUI 目录树的"可拖出 + 布局树接收拖放"——E1 若要开，需重新拍板。

## 八、实现说明

- **A1–A4**。外部模型能发布单节点插入、删除或整批 `changed`。细粒度通知在数据提交后发出，移除使用旧下标。惰性模型在 `fetchChildren` 完成后发布结构通知，`setAllExpanded(true)` 只展开已加载的分支。过滤保留命中路径并展开其祖先，取消过滤后恢复原来的折叠设置。排序按同级稳定排序，代理保留节点 id。过滤或排序生效时禁用对应代理的手动换序。
- **B1–B10**。表头、行内编辑、默认右键菜单、框选、拖拽和装饰线按需启用。表头列宽支持拖动和双击量宽。编辑器在内置模型上写回文本，外部模型由调用方处理 `editCommitted`。可见真控件与编辑器使用同一个裁剪和命中区域。复用工厂实例时传入绑定函数，为新 id 更新控件数据。框选可从空白起拖，也可在行内按住 Alt 起拖。
- **C1–C6**。普通增删和分支展开只替换受影响的可见行，必要时更新后续行号。没有可变行高提供函数时仍用除法命中。可变行高用前缀和二分，重排时优先保留首行及行内偏移。绘制只访问视口内的行。
- **D1–D2**。状态对象可通过自研 JSON 往返，按模型的稳定 id 恢复。Win32 UI Automation 通过 HWND 提供 TreeView 节点及 Ribbon 的页签、组和命令，支持名称、角色、状态、屏幕位置、键盘焦点和相应操作。客户端查询经过窗口消息转到 UI 线程。[Microsoft UI Automation 服务器端提供程序](https://learn.microsoft.com/en-us/windows/win32/winauto/uiauto-serversideprovider)
- **E1**。Ribbon 自定义对话框右树可拖动页、组及命令调整各自的同级顺序。「应用」将草稿写入实际功能区，重复命令的布局标识随原命令移动。命令目录维持勾选入口。

### 单元格工厂示例

```cpp
tree.setCellWidgetFactory(
    [&](int id, int col) -> nui::Widget* {
        return col == 1 ? new nui::Button(tree.text(id, col)) : nullptr;
    },
    [&](nui::Widget& widget, int id, int col) {
        auto* button = dynamic_cast<nui::Button*>(&widget);
        if (!button || col != 1) return false;
        button->setText(tree.text(id, col));
        return true;
    });
```

工厂和绑定函数在 UI 线程上执行。绑定函数只更新实例数据，避免在绑定时修改树结构。列宽、高度和缩进 API 使用逻辑像素，`rowRect` 和 `cellRect` 使用内容坐标。转换到控件坐标时加上 `childOffset()`。

### 验证入口

`treeview_test` 覆盖代理、惰性加载、十万节点增删、可变行高、拖拽、编辑、状态往返和一万行控件回收。 `ribbon_test` 通过对话框的实际鼠标分发验证草稿和应用。Windows 下的 `treeview_uia_test` 由独立 COM 客户端线程通过真实 HWND 验证模式、焦点和屏幕坐标。

本机 MinGW GCC 16.1 Release 干净构建完成，零告警。MinGW 和 MSVC 的 TreeView、Ribbon、Dock、ScrollView、TableView 及 UIA 测试均为 `fails=0`，像素基线均为 `0 / 8294400 px differ`。十万节点用例记录打开树、末尾追加和删除的本机耗时，一万行滚动用例创建了 5 个工厂实例。

构建和像素日志位于 `build/treeview-mingw-release.log`、`build/treeview-msvc-final.log` 和 `build/treeview-bench-*-final.log`。MinGW 与 MSVC 的测试日志分别位于 `build/mingw-release/ut` 和 `build/ut`。
