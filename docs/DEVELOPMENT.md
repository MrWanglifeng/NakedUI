# NakedUI 开发文档

> 这份文档是项目的知识库：**架构思想、已完成项、待完成清单、硬约定、已知坑**。
> 想知道"今天该做什么"，看 `docs/HANDOFF.md`。

---

## 一、项目定位

自研内核的 C++20 通用 UI 框架。**只调用系统 API，内核不含任何平台头文件。**

> 依赖口径（v1.60 起）：**零第三方依赖**。`nkfont` 是自己写的字体子模块（模块就在仓库内，是唯一真源）；Dock 快照用的 JSON 也是自研的 `src/core/json.h`（`nui::Json`，够用即止：建对象/数组、按 key 取、遍历、`dump(2)`、容错解析不抛异常）。公共头 `include/nakedui/*` 不含平台头，也不含任何外部类型。

设计参照 Qt 的骨架 —— 保留模式控件树、绘图接口抽象、盒式布局、信号槽、浮层链 —— 但去掉了 moc、元对象系统、QML、QStyle 和样式表。

目标场景是工业软件级桌面界面（表单、列表、编辑器、属性面板），不是炫技演示。这条定位直接决定了后面所有取舍：**宁可少一个动效，也不要多一层抽象。**

---

## 二、架构思想

### 2.1 四层结构

```
┌─────────────────────────────────────────────────────┐
│ 公共 API   include/nakedui/*.h                      │
│ 纯头文件，零平台依赖，UTF-8 字符串                    │
└────────────────────┬────────────────────────────────┘
                     │ 只依赖抽象接口
┌────────────────────▼────────────────────────────────┐
│ 内核       src/core  src/raster  src/text  src/widgets│
│ 控件树 / 布局 / 事件 / 软件光栅 / 文本排版 / 30 个控件     │
│ 这一层放哪都能编译，没有 hwnd、没有 HDC                │
└────────────────────┬────────────────────────────────┘
                     │ 通过 WindowImpl 反向回调
┌────────────────────▼────────────────────────────────┐
│ 平台层     src/platform/win32                        │
│ 窗口过程 / 消息循环 / DPI / DWM / BitBlt 上屏          │
└─────────────────────────────────────────────────────┘
```

**关键约束**：`include/nakedui/` 和 `src/core|raster|text` 里**不能出现 `windows.h`**。平台相关全部收在 `src/platform/win32/`。`Window` 通过 `detail::WindowImpl` 与后端交互，后端反过来通过 `framePaint / framePointer / frameKeyPress` 回调进控件树。

这条边界是未来跨平台的唯一依据，也是这个项目能被复用的原因。**每次改动都要问一句：我有没有把平台概念漏进内核。**

### 2.2 一条绘制链路

```
Win32 WM_PAINT
  → Engine 算脏区（256×256 tile 网格）
  → 每个脏 tile 起一个任务（ThreadPool，20 线程）
      → Widget::paintTree 遍历控件树
          → DisplayListCanvas 录制指令（fillRect / drawText / strokeRoundRect ...）
      → Renderer 把指令转成轮廓（圆角、椭圆、任意 Path）
      → Rasterizer 扫描线填充，写进 Surface（预乘 alpha）
  → 全部 tile 完成，合成窗口位图
  → BitBlt 上屏
```

**必须记住的一条**：`Canvas` 的坐标**就是设备像素**（`toDevice` 只平移、不缩放），`dp()` 在录制阶段就把逻辑值换成了物理值。

后果有两个方向：

- 好处 —— 写 `1` 就是 1 个物理像素，跨任何 DPI 都不变粗。这是窗口边框能恒定的依据。
- 代价 —— **任何宽度都不要在两层各乘一次 `dp`**。这个坑踩过两次（v1.13、v1.20）。

### 2.3 三个技术底座

| 底座 | 具体 | 买到什么 | 付出什么 |
|---|---|---|---|
| **软件光栅** | 扫描线 + 4× 垂直超采样 + 解析式水平覆盖率，全部自写 | 像素完全可控，不依赖 D2D/GDI+，抗锯齿自己说了算 | 纯 CPU，靠 tile 并行摊平；复杂效果贵（组透明是单色的 55 倍） |
| **预乘 alpha** | 全链路预乘，合成一次乘法 | 组透明不会二次衰减，重叠区域颜色一次到位 | 接口上的颜色必须成对处理，不能随手拆通道 |
| **平台隔离** | 内核零平台头文件，Win32 只做"取字形轮廓 + BitBlt 上屏" | 换平台只换后端；内核能在 Linux 上编译 | 每个平台能力都要自己补（GDI 只给轮廓，排版全自建） |

### 2.4 与 Qt 的映射

| Qt | NakedUI | 差异 |
|---|---|---|
| `QWidget` | `nui::Widget` | 保留模式控件树，裸指针父子持有，析构级联删除 |
| `QPainter` | `nui::Canvas` | 纯虚绘图接口；`save/restore/translate/clipRect/clipRoundRect` 语义对齐 |
| `QBoxLayout` | `nui::Layout` | 单类盒式布局，伸缩因子 + 最小尺寸回退 |
| `QObject` 父子树 | `Widget::addChild` | 省掉 moc |
| `signal/slot` | `nui::Signal<Args...>` | `std::function` 列表，`connect` 返回 ID 可断开 |
| `QApplication` | `nui::Application` | 进程级初始化、消息循环、自实现定时器、全局主题 |
| `QStyle` | 样式函数（`visuals.cpp`） | **自由函数，脱树可调**，这是比 Qt 强的一点 |

刻意不抄：元对象系统、QML、样式表、隐式共享、属性系统动画。这些是 Qt 的重量来源，与"零第三方依赖"的口径直接冲突。

---

## 三、关键设计决策

| # | 决策 | 理由 | 代价 |
|---|---|---|---|
| 1 | **双缓冲 + 自维护 Surface** | GDI 下唯一可靠防闪烁方案；拿到像素指针后软件 alpha 才可能 | 一次整帧内存拷贝 |
| 2 | **tile 脏区（256×256）** | 整帧重绘在 4K 上太贵；脏区后 64×64 只要 0.05 ms | 脏区判定失误会漏画，三套坐标（裁剪/脏区/tile）必须逐像素对齐 |
| 3 | **事件冒泡 + 隐式捕获** | 按下被接受即建立 grab，滑块拖出窗口仍能收到事件 | 控件必须正确 `accept()`，否则父控件会重复处理 |
| 4 | **布局脏标记，不每帧算** | `Layout::apply()` 只在尺寸变化时跑 | 改子控件尺寸必须 `updateGeometry()` |
| 5 | **`PER_MONITOR_AWARE_V2`** | 多屏不同 DPI 下坐标不乱 | DPI 变化时必须 `notifyStyleChanged() + invalidateAll()`，漏一处就"边框变粗" |
| 6 | **对外 UTF-8** | 公共 API 不携带 Windows 字符类型 | GDI 边界要转 UTF-16 |
| 7 | **样式函数与控件解耦** | 同一外观可以在任意矩形、任意次数出现，不需要对象 —— 表格委托的前提 | 函数内不能读 `theme()/isEnabled()/hasFocus()` |
| 8 | **样式 token 三级覆盖** | 主题 → 作用域 → 控件，运行期可切 | 覆盖链要维护，排查"为什么这个颜色不对"要多查一层 |
| 9 | **SVG 矢量图标（36 个内置）** | 不依赖图标字体，任意尺寸清晰 | `iconGeometry` 要做包围盒归一化缓存 |
| 10 | **控件不建控件式虚拟化** | `VirtualList` 5 万行常驻 10 个控件 | 每行内容必须能用数据描述，复杂行要池化控件 |
| 11 | **自定义窗口（无边框）** | 自绘标题栏、圆角、描边完全可控 | 必须自己实现 `WM_NCCALCSIZE`、`WM_NCHITTEST`、Snap 等系统行为 |
| 12 | **exe 全静态链接** | `exe + assets\` 拷走即跑，无运行时 DLL | 体积 0.9 → 1.41 MB |

---

## 四、已完成项

### 4.1 按模块

| 模块 | 状态 | 具体 |
|---|---|---|
| **渲染内核** | 完成 | 软件光栅（扫描线 + 4× 垂直超采样 + 解析式水平覆盖率）、预乘 alpha、tile 并行、Prim 缓存、图层缓存 |
| **绘制能力** | 完成 | 矩形 / 圆角 / 椭圆 / 线 / 折线 / 任意路径 / 文字 / 图片，全部抗锯齿；渐变；圆角裁剪（2 层）；组透明 |
| **文字** | 完成 | `GGO_NATIVE` 取轮廓 + 自建字形图集 + 排版 + 16× 垂直超采样（解决发虚） |
| **控件树** | 完成 | 父子所有权、坐标链、命中测试、事件冒泡与捕获、焦点链、`visible/enabled` 继承 |
| **布局** | 完成 | 盒式布局（横/纵、伸缩、间距、边距）+ `GridLayout`（`Fixed`/`Stretch`/`Content` 轨道、跨行列、子项访问器） |
| **样式体系** | 完成 | token 表、两套主题（`darkModern` / `darkIndustrial`）、三级覆盖、样式函数、tween 14 条缓动 |
| **浮层** | 完成 | 菜单级联、Tooltip、Esc/点外关闭、翻转定位（贴边自动改方向） |
| **滚动** | 完成 | `ScrollView`（视口裁剪 + 平移）、`ScrollArea`、`VirtualList`（池化 + 变高前缀和）；滚动条 v1.35 重做：`BarPolicy` 三态 × `BarPlacement` 两态、静止 4dp / 显形 9dp 的 tween、`Bar::zone` 宽判定带、`observePointerMove` 旁听通道 |
| **窗口** | 完成 | 无边框窗口、自绘标题栏（五段布局 + 插槽）、窗口按钮、缩放边、跨 DPI、1px 描边 |
| **资源** | 完成 | SVG 路径解析（36 个图标）、PNG 解码、位图、九宫格 |
| **控件（22 个）** | 完成 | `Panel` `Label` `Button` `Slider` `LineEdit` `Menu` `ScrollArea` `ScrollView` `VirtualList` `TableView` `TitleBar` `Image` `CheckBox` `RadioButton` `ComboBox` `TabWidget` `ProgressBar` `Switch` `SpinBox` `Splitter` `Toolbar` `RibbonBar` |
| **标签页** | 完成（v1.33） | `TabWidget`：标签条自绘（一个标签 = 一次绘制 + 一个矩形命中，不建 N 个 Button）、页面是真控件（切页只 `setVisible`，状态与滚动位置原样保留）、只画当前页；选中态为底部 accent 指示条 + 文字提亮；三档宽度分配（自然宽 → 保下限等比铺满 → 排到放不下为止）；图标 / 可关闭 / 禁用 / hover / 按下 / 焦点环；`←/→/Home/End` + `Ctrl+Tab`（回绕、跳禁用）；`addTab/insertTab/removeTab/clearTabs` + `currentChanged/tabClicked/tabCloseRequested` |
| **进度条** | 完成（v1.34） | `ProgressBar`：确定态 / 不确定态（45° 滚动条纹）/ 条尾文字三形态；`setRange` 交换倒序参数、值自动夹进范围、`min==max` 不除零；**输出控件**（不吃鼠标、不进焦点链、不画焦点环）；动画帧只在不确定态挂上；`barRect/textRect/displayText` 公开，测试与外部命中用同一套几何 |
| **开关** | 完成（v1.34） | `Switch`：胶囊轨道 + 圆形滑块，开态 = 滑块位置 + 轨道染色两个信号；`setChecked` 静默落位、`toggle()/点击/Space` 播 140ms 动画并发 `toggled`；hover 轨道微提亮、按下再压一档；禁用态滑块留在原位只转暗；焦点环只框轨道不框文字 |
| **数字输入** | 完成（v1.36） | `SpinBox`：内部挂一个真 `LineEdit`（IME / 选区 / 撤销全复用），自身 `acceptsFocus()==false`；点进去只选中数字段（前后缀保留），直接敲即替换；`setRange` 倒序交换、`setValue` 也发 `valueChanged`（QSpinBox 语义）、非法提交退回上一个有效值、超范围夹边界；`singleStep/pageStep`、`wrapping` 取模回绕、`accelerated` 连发、`keyboardTracking`；`ButtonSymbols` 三档、`fieldRect/buttonColumnRect/upButtonRect/downButtonRect` 公开 |
| **分隔器** | 完成（v1.36 / v1.37 补 API） | `Splitter`：横向 / 竖向；尺寸存 `weights_` 份额（缩放不攒累计误差）；拖动只挪相邻两格、总长守恒、`lo=minA / hi=total-minB`；`childrenCollapsible` 默认 false；握把自绘三颗圆点（热态换底与点色）、`setHandleWidth` 默认 6dp、`setHandleBackgroundVisible` 可关底色；`sizes/setSizes`、`handleRect/handleAt`、`splitterMoved` |
| **工具条** | 完成（v1.38） | `Toolbar`：条目自绘不建控件（50 个按钮 = 50 个 `Rect`），`addWidget()` 才是真控件；`Button/Toggle/DropDown/Separator/Spacer/Widget` 六种条目，`ButtonStyle` 对齐 `QToolBar::ToolButtonStyle`，横/竖朝向；溢出按 Qt extension button 语义（末尾「»」菜单收纳，先丢 Spacer）；下拉按钮箭头区独立命中，菜单锚到条目；`clicked/toggled/menuTriggered`；`←→/↑↓ + Enter/Space`；`itemRect/dropDownArrowRect/overflowRect/itemAt/isOverflowing/hiddenCount` |
| **功能区** | 完成（v1.39） | `RibbonBar` + `RibbonPage`：页签条自绘（矩形命中，选中 = 底部强调线、未选中悬停 = 灰线不铺底色）、每页一个真 `RibbonPage`（切页只 `setVisible`）、分组不是控件（标题贴底边 + 可选 dialog launcher）、大项（图标上文字下，独占一列）/ 小项（图标在左，一列两行）都是"画一次 + 一个矩形"；`addLargeButton/addLargeToggle/addSmallButton/addSmallToggle/addSeparator/addWidget`；溢出把末尾整组收进「»」并按组列菜单；双击页签折叠整条；`clicked/toggled/dialogLauncherClicked/currentChanged` |
| **表格** | 完成（v1.32 通用化收口，v1.35 列宽对齐 QHeaderView） | `TableView : ScrollView` 纯虚拟化：固定行高（可选自动行高 + 懒量）、O(1)/二分可见区间、默认委托、`cellChanged` 只脏一格；表头钉住、三态排序（升→降→取消）、列宽 `ResizeMode` 四态（Interactive / Fixed / Stretch / ResizeToContents）+ `stretchLastSection` + `resizeContentsPrecision`，拖拽为 Qt 单列语义（右侧整体平移）、横向滚动、框选；单元格编辑（编辑态才建 1 个 `LineEdit`，严格贴齐单元格）、自动换行、查找/替换、列级对齐（左/中/右/分散）；排序算法 8 种 + 比较器接口；`FilterTableModel` 值集合筛选代理 + 常驻值索引（级联）；滚动条默认浮层 + 按需（静止不画、悬停显形加宽）；104 万行现算 Model 一帧 0.015–0.023 ms、常驻子控件 0 |
| **输入** | 完成 | `LineEdit` 含 IME、选区、撤销/恢复、复制粘贴 |

### 4.2 版本索引

| 版本 | 主题 |
|---|---|
| v0.1–v0.2 | 窗口 / 双缓冲 / 控件树 / 事件 / 布局 / 信号槽 → 推翻 GDI 后端，改自写软件光栅 |
| v0.3–v0.4 | tile 并行、线程池、动画帧时钟、脏区重绘、Prim 缓存、浮层链 |
| v0.5–v0.6 | 翻转定位、Tooltip、自实现定时器、滚动视图 |
| v0.7–v0.8 | `ScrollView` 基类、`VirtualList`、图层缓存、`LineEdit` + IME、菜单级联 |
| v1.0–v1.2 | 无边框窗口、自绘标题栏、渐变/圆角裁剪/组透明、样式 token 与 tween |
| v1.3–v1.5 | SVG 图标、PNG 解码、勾选/单选/下拉 |
| v1.6 | 样式函数：外观与控件解耦（Table 委托的前提） |
| v1.7–v1.12 | 观感缺陷修复：窗口边缘、圆形单选、白边、客户区铺满、字体变实 |
| v1.13–v1.15 | 标题栏量化、`visualStroke`、窗口按钮迁客户区、双击吞点 |
| v1.16–v1.17 | 半选方块、菜单黑三角、勾选/圆点标记放大 |
| v1.18–v1.20 | exe 全静态、窗口 1px 描边跨 DPI 恒定、描边宽度语义统一 |
| v1.21 | `Layout` 子项访问器 + `GridLayout`（Table 的地基） |
| v1.22 | Table 数据层（`TableModel` / `VectorTableModel`）、gallery 整页滚动、`mapToGlobal` 符号修正 |
| v1.23 | `TableView` 纯虚拟化（5 万行 × 6 列、常驻控件 0）；gallery 加表格卡；bench 加表格场景并回填 §4.3 |
| v1.24 | Table 第 4 步：表头（钉住 + 排序指示）、列宽拖拽、横向滚动、框选；修正 `adjusted()` 内边距符号（单元格右内边距一直没生效） |
| v1.25 | Table 第 5 步：单元格编辑、自动换行、查找/替换、`FilterTableModel` 值集合筛选代理；gallery 与 bench 换 1000 万行现算 Model |
| v1.26 | Table 实测缺陷五项：双击编辑后闪退（`Window` 焦点/抓取悬空）、编辑框不随列宽、表头边界双击自动列宽、窄列换行失效、编辑框不支持换行 |
| v1.27 | 格内部件（`CellLayout` 定容布局树，容器可嵌套）+ 表头三件套（文字 / 带线排序箭头 / 筛选漏斗）；`paintCheckVisual` 抽取（CheckBox 与 RadioButton 共用一条绘制路径，像素零变化）；压测基准 1000 万 → 104 万行 |
| v1.28 | 观感与交互收口：表头图标改走矢量图标管线（`IconId::Funnel` 新增，箭头/漏斗一体、不再歪）、`TextEllipsis` 真正生效 + 新增 `TextClip` 硬裁剪、窄列逐字符换行兜底、末列铺满（`setStretchLastColumn`）与表格右侧不再画网格线、格内编辑框改直角 + 四周留边距 + 左右缩进、有 `CellLayout` 的格子不进编辑 |
| v1.29 | 表头图标不再按列宽隐藏（漏斗 / 排序箭头永远在，文字让位、让不开就压字）、删掉 `headerSlots` 与表头 hover 档；修 `LineEdit::textArea()` 的 `adjusted()` 符号错（右内边距没生效 → 编辑框文字右端溢出被裁） |
| v1.30 | 同族 `adjusted()` 误用清扫（`combobox` 行 hover、`widget/window` 脏矩形外扩、`tooltip` 气泡与文字区）；勾选/单选标记改白优先（`readableOn` 的 `minWhiteContrast=2.0`，暗色主题上不再选黑字）；`FilterPanel` 表头漏斗值集合面板（overlay 子控件 + `FilterValueProvider` 协议）；格内三层嵌套布局演示（容器套容器 + 徽标/竖排标签/勾选/按钮按可用宽度分档退化） |
| v1.31 | 筛选面板「勾选全空 = 0 行」语义（`TableFilter::none` + `applyColumnNone`，修 `rowMatches` 两处把空当"不筛"的漏判）；面板值列表排序与行内「仅筛选此项」；gallery 关掉末列铺满（铺满 → 页面最小宽反馈 → 再铺满的膨胀）；徽标圆角按字宽算 |
| v1.32 | **表格通用化收口**：三态排序（`SortOrder::None` 回原始顺序，`VectorTableModel` 改 `order_` 置换表）；核心层排序组件 `sort.h`（`CellComparator` 三实现 + 8 种自实现算法 + key 预抽取，104 万行归并 109 ms）；`FilterTableModel` 常驻值索引（FNV-1a 去重，104 万行长文本列 153 ms / 840 值）与级联候选；`ColumnStretch{None,LastColumn,Proportional}` 默认铺满、列分割两侧对分 + `minimumColumnWidth` 最小宽；自动行高（前缀和 + 超限懒量）与列宽实时重算；列级对齐覆盖（含 `TextJustify`）；`ScrollView::setScrollBarOverlay`（表格默认浮层滚动条：常亮、半透明、不占视口）；悬停高亮改为单格；编辑框严格贴齐单元格；checkbox 半选方块 50% |
| v1.33 | **基础部件第一块：`TabWidget`**（标签条自绘 + 页面真控件 + 只画当前页）；新增 `TabStyle` + `resolveTab`；三档宽度分配（自然宽 / 保下限等比铺满 / 排到放不下为止）；`removeTab` 返回页面所有权、`currentChanged` 按"当前页变了"发信号；键盘 `←→ Home End` + `Ctrl+Tab` 回绕并跳过禁用；gallery 首屏加标签页卡；新增 `tests/tabwidget_test.cpp`（8 组） |
| v1.34 | **基础部件第二块：`ProgressBar` + `Switch`**；新增 `ProgressStyle` / `SwitchStyle` + `resolveProgress` / `resolveSwitch`，外观进 `paintProgressVisual` / `paintSwitchVisual`；进度条支持确定态、45° 滚动条纹的不确定态、条尾百分比（按"100%"预留宽度）、成功色靠样式覆盖；开关为胶囊轨道 + 圆形滑块，140ms 位移动画，`setChecked` 静默、`toggle/点击/Space` 发 `toggled`；gallery 加「进度与开关」卡（含滑块串联进度条）；新增 `tests/progressbar_test.cpp`（5 组）、`tests/switch_test.cpp`（6 组） |
| v1.35 | **滚动条重做 + 列宽对齐 `QHeaderView`**：`BarPolicy{AsNeeded,AlwaysOn,AlwaysOff}` × `BarPlacement{Reserved,Overlay}`，Reserved 预留格子恒 9dp 而绘制粗细按 `reveal_` 在 4↔9dp 插值（视口不抖），浮层静止一条不画；`Bar::zone` 宽判定带 + `Widget::observePointerMove` 旁听通道（边缘带压在格内容上也能显形）+ 显形后 `childAt` 接管命中、`TableView` 把表头段让回拖列宽；`ScrollArea::updateContentGeometry` 改三趟收敛；`TableView` 加 `ResizeMode` 四态 / `stretchLastSection` / `minimumSectionSize` / `maximumSectionSize` / `resizeContentsPrecision` / `resizeSections()`，拖拽改 Qt 单列语义（右侧整体平移、总宽变），删掉 `clearColumnStretch/applyColumnStretch/freezeColumnStretch/applySplitResize`；默认值改为 Interactive + 不铺末列、滚动条两轴 AsNeeded |

| v1.36 | **基础部件第五、六块：`SpinBox` + `Splitter`**；`SpinBox` 内部是一个 `LineEdit`（只截 Up/Down/PgUp/PgDn 与失焦提交），自身不吃焦点；`setValue` 也发 `valueChanged`、非法提交退回上一个有效值、`wrapping/accelerated/keyboardTracking` 齐备；**点进去只选中数字段**（前缀后缀保留，否则在后缀里打字必成非法串、回车又弹回）；`Splitter` 尺寸存 double 份额而非像素，拖动只挪相邻两格、总长守恒，修复 `normalize()` 用 `sizes_.size()` 判空导致 pane 全 0 的 bug；gallery 加「数字输入」「分隔器」两卡；新增 `tests/spinbox_test.cpp`（7 组）、`tests/splitter_test.cpp`（5 组） |

| v1.37 | **交互打磨**：`SpinField` 焦点进出 `parent()->update()`（父控件画焦点环时必须显式转发脏）；`TableView` 新增 `headerHoverCol_` + `updateHeaderBand()`，漏斗悬停垫 `dp(4)` 圆角底；`FilterPanel` 补 `hoverTool_ / hoverFooter_`（删掉写死的 `i == 2` 恒 hover）+ `Hand` 光标；`Splitter::setHandleBackgroundVisible(bool)`；`Panel` 边框 alpha=0 即跳过描边，gallery 的有色分栏块改用 `setBorderColor(Color(0,0,0,0))` 消掉黑边；`splitter_test` 5 组 → 6 组（用 `DisplayListCanvas` 数指令验握把底色开关） |
| v1.38 | **基础部件第七块：`Toolbar`**（条目自绘 + 矩形命中 + `addWidget` 真控件槽位 + 「»」溢出收纳）；新增 `ToolbarStyle` + `resolveToolbar`；条目 `Button/Toggle/DropDown/Separator/Spacer/Widget`，`ButtonStyle` 对齐 `QToolBar::ToolButtonStyle`，横/竖两朝向，信号 `clicked/toggled/menuTriggered`；布局照 QToolBar「先全排 → 放不下才预留溢出宽 → 从末尾丢、先丢 Spacer」，缓存键补高度；`Menu::popupAt(owner, anchorRect, ...)` 让菜单锚到具体条目；`Window::refreshToolTip()` 解决同条内换项不弹提示；键盘 `←→/↑↓ + Enter/Space`，键盘一动即 `setFocusVisible(true)`；gallery 加「工具条」卡（三行：图标条 + 下拉 + Spacer + 右端设置 / TextUnderIcon / 520dp 窄容器溢出）；新增 `tests/toolbar_test.cpp`（9 组） |
| v1.39 | **复合控件第一块：`RibbonBar` + `RibbonPage`**（从 PipeUI 的 Qt 版移植语义、重写成自绘）；新增 `RibbonStyle` + `resolveRibbon`；页签条自绘（选中 = accent 底部指示条，未选中悬停 = 同几何灰线，**不铺整块底色**）；每页一个真 `RibbonPage`（切页只 `setVisible`）；分组不是控件（标题贴底边 + dialog launcher），大项独占一列 / 小项一列两行，行数由 `contentHeight` 反推；溢出把末尾整组收进「»」并按组列菜单；双击页签折叠整条；`TabWidget` 的悬停同步改成灰下划线（与 Ribbon 页签同口径）；gallery 加「功能区」卡（三页 + 480dp 窄条看「»」）；新增 `tests/ribbon_test.cpp`（6 组） |

### 4.4 格内部件与表头筛选（v1.27）

**要解决的问题**：一格里的"勾选框 / 按钮 / 徽标 / 状态灯"要不要建控件？答案是**不建**，沿用 v1.6 就定下的外观函数路线——但那时的 `cellPaint` 只能整格自绘，摆不了几个部件，更摆不了"容器里再套几个部件"。

**协议（`include/nakedui/table_model.h`）**：

- `CellKind`：`Container` / `Label` / `Button` / `Check` / `Dot` / `Badge` / `Custom`。框架按 kind 调对应的 `paintXxxVisual`，颜色从 Theme 来，"长什么样"由样式函数统一管。
- `CellNode`：`rect`（**相对父节点**）、`text`（`string_view`，本帧有效）、`parent`、`id`（命中标识，0 = 纯装饰）、`kind`、`flags`。
- `CellLayout`：**定容 24 节点**，`add()` 超限返回 -1 且不扩容——一扩容就退化成每帧堆分配，虚拟化白做。`absoluteRect(i)` 沿父链累加。
- `cellLayout(row, col, CellMetrics{w,h,padX,gap}, out)`：纯几何，**只依赖行/列/当前列宽，不许缓存**。拖完列宽还拿着旧矩形，点击位置就全错。
- 绘制顺序固定：布局树 → `cellPaint`（Model 可叠加）→ `cellText`（**仅当布局为空**才画默认文字，否则会盖住按钮）。
- `cellPartActivated(row, col, id)` 返回 true 表示 Model 自己处理了（勾选列就是这么写的：改自己的状态 + `cellChanged` 一格），View 不再发 `cellPartClicked`。

**命中**：与绘制同一棵树，取"包含该点、且 `id != 0` 的最后一个节点"（后写在上、子盖父）。按下记 `pressPartRow_/Col_/Id_`，松开时必须在同一部件上才算一次点击（拖出去松手 = 取消）。`mouseMove` 只对**当前这一格**建树算 hover，行/列/id 都没变就不重画。

**表头三件套**：`[ 文字 …… ↑ 漏斗 ]`。漏斗贴最右、箭头在其左。**v1.28 起两枚图标都走矢量图标管线**（`iconGeometry`：SVG 路径 → 描边转填充 → 一次 `fillPath`），形状是一体的、按 `(图标, 像素, 线宽)` 缓存；漏斗图形 `dp(18)`、箭头 `dp(16)`。

**图标永不隐藏（v1.29 定的规矩，别再改回去）**：位置先定死——漏斗永远贴在列右端（`funnelRect`），排序箭头永远贴在漏斗左边 `kIconGap`（`sortRect`，没开筛选时就贴右内边距）；文字再往这块里让。

- 躲得开就躲：`iconLeft - kHeaderTextGap - 文字左边` 还剩 `dp(24)` 以上，就把文字右边界收到图标左边，整齐好看。
- 躲不开就不躲：文字照常画到列右内边距，被图标压住一部分——**宁可字被压住，也不许按钮消失**（用户原话）。`TextClip` 兜底，越界部分裁掉，不会串到隔壁列。
- 只有"量出来真放不下"才补 `…`（`c.measureText` 比一下），放得下就整词显示，别没事加省略号。
- v1.28 那套 `headerSlots(colWidth, sorted, hovered)` 的"按宽度降级 / 窄列 hover 才出漏斗"已经整块删掉：它会让 80dp 的"数量"列连漏斗都没有，用户不认。

命中优先级写死：**漏斗 > 列边界(±2dp) > 点列排序**——漏斗区特意和列边界错开，否则点漏斗会拉出一根拖拽线。`filterEnabled` 默认 false，关掉时右端不画漏斗、点它是排序（`--verify` 的像素不受影响）。

### 4.5 观感与交互收口（v1.28）

八条实测反馈，根因只有四个半：

1. **排序箭头"歪、不是一体"** → 原来是两条 `drawLine` 拼的 V 头 + 独立竖杆，接缝处必然断开，而且 `r.w/2` 的半像素落点会让它偏一格。改走图标管线：`IconId::ArrowUp/ArrowDown` 的几何经 `strokeToFill` 变成**一个填充轮廓**，抗锯齿、居中、按尺寸缓存。
2. **漏斗偏小** → `dp(18)` 方框（旧版是 `18×12` 折线）；顺手把折线也换成图标（新增 `IconId::Funnel`，路径 `M3 4h18l-6 8.5V20H9v-7.5z`，一笔闭合）。
3. **"标题压到表头" / 窄列的字越过竖线** → 根因是光栅端**根本没实现 `TextEllipsis`**：`emitText` 把 `TextEllipsis` 当装饰标记，字形照着原宽画到矩形外面。现在 `emitText` 按 `rect.w` 真裁（留 `…` 的位置、从尾部丢字形、补省略号），并新增 `TextClip` 标志把字形硬裁在文本矩形里（表格的格子和表头都带上它）。
4. **窄列自动换行仍不成功** → `layoutText` 只按"断行单元"（CJK 一个字 / 一串西文词）折行，`DN150×100` 这种词比整行还宽时永远放不下，直接溢出。现在单元本身超宽就退化成**逐字符断行**；`LineEdit::measure` 同一条规则（编辑框里也一样）。
5. **末列按窗口宽 / 右侧空白不画线** → `setStretchLastColumn(true)`：列宽合计小于视口时把差量补给最后一列（增量记在 `lastStretch_`，重排/拖列宽前先收回，不然会越叠越多）。同时 `paintRow`/`paintHeader` 的底色与底线只画到 `totalColumnWidth()`，没开铺满时右边就是纯空白、**不再拖出一条没有数据的网格线**。
6. **编辑框**：`LineEdit::setCornerRadius()` 覆盖样式半径（格内编辑框 `0` = 直角），几何四周各缩 `dp(1)`（边框不跟网格线糊在一起），左右内边距仍是 `kCellPadX`；换行同第 4 条逐字符。
7. **内嵌部件的格子不进编辑**：`beginEdit()` 先 `buildCellLayout()`，非空直接返回 false——那格里摆的是勾选框/按钮，盖一个输入框上去部件既看不见也点不到。

`TextClip` 为什么不是默认行为：有的调用方故意传 `w=1` 的矩形当"不限宽"（`LineEdit` 的滚动文本就是这么画的），一律裁剪会把整段文字抹掉。所以做成显式标志，只给需要"字不许出格"的地方。

**表头两枚图标的取舍（v1.29 定稿）**：只有一条规矩——**图标永不隐藏，文字让位**。

- 漏斗（开着筛选就有）贴列右端；排序箭头贴漏斗左边（没开筛选就贴右内边距）。两者位置先定死，跟列有多宽无关。
- 文字右边界：躲得开（`iconLeft - 8dp - 文字左边 ≥ 24dp`）就收到图标左边；躲不开就照常画到右内边距，被图标压住一部分也认。
- 别加没必要的省略号：`c.measureText` 量一下，真放不下才 `TextEllipsis`，否则纯 `TextClip`。
- 教训：v1.28 那一版按"图标拿完还剩多少文字区"决定画不画图标，结果 80dp 的"数量"列漏斗直接没了，100dp 的"单价"列一排上序箭头也没了 —— 用户看到的是"按钮会自己消失"，这比"字挤一点"难接受得多。

**筛选面板**：见 §4.6（v1.30 已实现，宿主窗口 overlay 子控件，不画在 `paintContent` 里——那是视口坐标，面板会被滚走、也会被格子的裁剪矩形切掉）。

**索引评估（判定：暂不做，留作可选）**：用户机器上跑的独立探针 `build/index_probe/probe.cpp`（不在 CMake 里）。

| 方案 | 1000 万行构建 | 查询 | 内存 | 104 万行构建 |
|---|---|---|---|---|
| 全扫（现状） | — | 154.7 ms | 0 | 16.0 ms |
| 位图倒排（低基数列） | 6.7 ms | 3.6 ms | ~1.3 MB / 列 | 0.58 ms |
| 哈希（低基数） | 77.8 ms | 4.6 ms（需归并） | 65.4 MB | 7.8 ms / 5.2 MB |
| 哈希（高基数） | 外推 2.4 s | — | 外推 1.1 GB | — |

结论：**低基数列用位图倒排**（比哈希快 11 倍构建、省 13 倍内存、天然升序免归并），高基数列不建索引，基数上限 32 值；编辑一格同步翻一位，整表 `changed` 才重建。但 104 万行下全扫 16 ms 已经够"即时生效"，所以索引降级为可选优化。sqlite 与"零第三方依赖"的口径冲突，不进内核，只能做 examples 里的可选 `SqliteTableModel`（那时 WHERE 即筛选）。

### 4.6 表头筛选面板与勾选色（v1.30–v1.31）

**面板放哪**：`Window::addOverlay` 加一个 `FilterPanel` 子控件，`placeOverlay` 贴到表头那格下沿（下面放不下自动翻上方），`OverlayPolicy::DismissOnOutsideClick`。三条否决过的方案：①画在 `paintContent`（视口坐标，跟着滚动跑、还被格子裁剪矩形切）②独立 `Window`（多一个 HWND、焦点/层级/DPI 三处都要重做）③格内自绘（点不到、也不该由 `TableView` 管面板内部）。

**协议（`table_model.h`）**：`FilterValueProvider` 四个纯虚 —— `filterValues(col, sorted)` / `columnFilter(col)` / `applyColumnFilter(col, values)` / `applyColumnNone(col)`。做成独立接口而不是往 `TableModel` 加虚函数：纯展示的 Model 不必被迫实现筛选，`TableView` 只 `dynamic_cast`，拿不到就只发 `filterClicked`（旧行为不变）。

**`empty()` 的双重含义（本版最大的坑）**：`TableFilter.columns[c]` 是空 vector，本来只有一个意思——"这列不筛"，`rescan()` 还拿 `filter_.empty()` 当"没筛、连索引表都不建"的快速路径。但"面板里把勾全取消"在数据结构上也是空 vector，于是被当成"不筛" → 用户全取消，表格一行不少。现在多一个 `std::vector<char> none`：`setColumnNone(c)` 置位 + 清空 values，`columnBlocked(c)` 查询，`empty()` 把 none 也算"有筛"，`accepts()` 先查 blocked。**判序很重要**：`rowMatches()` 里必须先 `columnBlocked` 再 `columns[c].empty()`，反了就是"全不选 = 全表"。

**踩了两次同一条**：修完 `TableModel::rowMatches()` 还是没反应——gallery 的 `SyntheticTableModel` 为了快把 `rowMatches` 覆写成算术查表版，里面照样 `columns[c].empty() → continue`。教训：**同一语义有第二份实现，就等于有两个 bug**。已给 `tests/table_model_test.cpp` 补 §9（`setColumnNone` → `empty()==false` → `rowMatches` 挡住 → 代理模型 0 行 → `clearFilters` 恢复），这条语义以后有单测钉着。

**即时生效与"全选不写进 filter"**：勾选一变就 `applyNow()`（不等确定）。但"全勾"不把 8 个值塞进 `TableFilter`——那会让 104 万行白扫一遍还多存一张索引表，所以全勾 = 空 values = 清筛。确定 / 取消 / 点外部关闭三条路都回滚到打开时的快照（`onCancel` / `onCancelNone` / `onDismiss`）。

**勾选后标记变黑**：`CheckStyle::mark` 取 `theme.textOnAccent`，`Theme::setAccent` 用 `readableOn()` 按 WCAG 对比度二选一 —— 暗色主题 accent `0x4C8DFF` 上白字 3.2:1、黑字 6.6:1，于是选了黑。改为**白优先**（`readableOn(bg, minWhiteContrast = 2.0f)`：白字有 2:1 就用白，只有浅黄/浅青这类亮底才退黑）。勾选框、三态方块、主按钮文字走同一条路径，一起变白。

**格内三层嵌套**（验证 `CellLayout` 的边界）：`root` 容器 → ①「A 级」徽标 ②竖排子容器（两个 Label：复检 / 免检）③勾选 ④按钮（确认 ↔ 撤销）。两条硬规矩：**全左对齐**（右对齐时末列被视口切掉会整块看不见）、**按可用宽度分档退化**（`needFull` / `needMid` / `needMin` 对照 `avail = m.w - m.padX*2`，窄到放不下就少放一级，而不是画到格子外面）。

### 4.7 表格通用化收口（v1.32）

这一轮的目标只有一句：**把 TableView 从"能演示"推到"能当通用表格用"**。六条线（排序 / 筛选 / 列宽 / 行高 / 对齐 / 滚动条）各自补齐，并统一了两条原则：

- **索引与状态常驻**：值索引建一次就一直留着，别每次点漏斗重扫。
- **布局算一次算干净**：改列宽 → 行高 → 内容尺寸 → 滚动条，在同一个入口里一次算完，不留"滚一下才对"的中间态。

#### 1. 三态排序：升 → 降 → 取消

- `sort.h` 新增 `SortOrder{None, Ascending, Descending}`（旧的 `bool asc` 只能表达两态）。
- 点表头（`TableView::applyHeaderSort`）：**新列 → 升序；同列升 → 降序；同列降 → `None` 取消**。`None` 时 `sortCol_ = -1`、`sortAsc_ = true`，并 `sortChanged.emit(col, None)`。
- "取消"必须真能回到导入顺序，否则第三下点了没反应。`VectorTableModel` 因此不再物理搬 `rows_`，改成**物理行 + `order_` 置换表**：`phys(row)` 做映射，`cellText/cell/setCell` 全走 `phys`；`None` 清空 `order_`；`setRowCount/clear` 也清。`FilterTableModel::sortByColumn` 去掉 `None` 的提前 return，把它原样转发给源模型。
- 开关与扩展：`setClickSortEnabled(false)` 回到"只发 `headerClicked`"；`setSortComparator(shared_ptr<const CellComparator>)` 把自定义比较器原样传给 Model（空 = `SmartComparator`）。
- **踩过的坑**：gallery 里自己维护 `sortCol/sortAsc` 的 `headerClicked` 处理器，会在 View 清掉排序后又把指示器设回去，表现就是"永远只在降序 / 取消之间跳"。演示代码只能接 `sortChanged` 更新状态栏，不许再自己管排序状态。

#### 2. 排序算法与比较器放核心层（架构判断：合理）

`include/nakedui/sort.h`：

```cpp
class CellComparator { virtual int compare(string_view a, string_view b) const = 0; };
// TextComparator / NumberComparator / SmartComparator

enum class SortAlgorithm { Stable, Merge, Quick, Heap, Shell, Insertion, Selection, Bubble };

bool sortRowsByColumn(std::vector<int>& rows, const TableModel& model, int col,
                      const CellComparator& cmp, SortOrder order,
                      SortAlgorithm algo = SortAlgorithm::Stable);
bool columnLooksNumeric(const TableModel& model, int col, int sampleLimit = 64);
```

为什么这样分层：算法本身只认 `(行号, 列, 比较器)`，跟数据存在哪儿无关，放核心层谁都能复用；但"把第 3 行搬到第 1 行"只有 Model 自己知道怎么搬（vector / 游标 / SQL 的 `ORDER BY`），所以 **View 只发意图，不直接动数据**。

三条实现约定：

- **key 只取一次**：进算法前把这一列的 key 抽成 `string_view` / `double`，之后所有比较都在 key 上做；数值列只存 `std::vector<double>`。不这么干，`n log n` 次比较每次都回调 Model 拼串，104 万行就是几千万次堆分配。
- **相等按行号兜底**：保证结果可复现（同样的输入两次排序结果一致）。
- **`SmartComparator` 不能乱用**：它按"两边都能当数字才比数值"来比，半列 `10`、半列 `DN80` 时**不满足传递性**，直接排序是未定义行为。内置模型排序前先用 `columnLooksNumeric()` 决定整列走数值还是文本，保证一列只有一套序。

实测（`table_model_test` 自计，104 万行）：数值列归并排序 **109 ms**。

#### 3. 值索引常驻 + 级联候选

`FilterTableModel` 新增：

```cpp
void buildValueIndex(int col = -1) const;       // col < 0 = 所有列
void invalidateValueIndex(int col = -1) const;
bool hasValueIndex(int col) const;
int  valueIndexSize(int col) const;             // 去重值个数（未建 = -1）
```

- 去重用 **FNV-1a 哈希**（不是 `std::set<std::string>`：104 万行 × 150 字的长文本列，红黑树每次插入都比一串，实测慢一个量级）。
- **按列懒建、建好常驻**：点开「规格」只扫规格这一列；排序、改筛选都不作废。行数变化自动失效；行数不变但整批换数据（同规模重载）要显式 `invalidateValueIndex()`。
- 想要"点开面板零等待"，导入完成后调一次 `buildValueIndex()`。
- 实测：104 万行、约 150 字长文本列 → 唯一值 840、构建 **153 ms**（第一次点开才有这个代价，之后是 0）。
- 级联：`uniqueValues(col, cascade = true)` 只统计"其它列仍然通过"的行，**本列自己的条件不计入**（否则越筛候选越少，面板里就选不回来了）。`TableView::setFilterCascadeEnabled(false)` 则永远给全量值（最快）。

#### 4. 筛选面板行为定稿

面板语义对齐 PipeUI 的 `FilterTableWidget`，但**不是所有动作都即时生效**：

| 动作 | 生效时机 |
|---|---|
| 普通勾选 / 取消勾选 | 只改面板状态，**点「确定」才写回筛选** |
| 行内「仅筛选此项」 | 点下立即生效并关面板 |
| 工具行「清除筛选」 | 点下立即写回（= 全选 → 空 values → 清掉这一列的条件）+ 清空搜索词，**并直接关面板** |
| 工具行「全选 / 清空」「反选」 | 只作用于**搜索结果里当前可见**的行（PipeUI 同款语义），不写回筛选 |
| 「取消」/ Esc / 点外部 | 丢弃本次勾选（模型从头到尾没被动过，不需要回滚） |

- 搜索框过滤后点「确定」，写回的是**搜索结果那一批值**，不是全量值。
- 三态勾选（全选 / 半选 / 未选）；半选方块取勾选框边长的 **50%**（`paintCheckVisual` 里 `box.w * 50 / 100`），这个比例对全部 checkbox 生效。
- 值列表虚拟化（上千候选值不建控件），右侧滚动条可鼠标拖动；面板宽度不再吃掉滑块命中区（列表项宽度收窄、滑块加宽）。
- 勾选全空 ≠ 不筛：走 `applyColumnNone` → `TableFilter::none` → 0 行（语义见 §4.6）。

#### 5. 列宽：三种铺满 + 两侧对分 + 最小宽

```cpp
enum class ColumnStretch : std::uint8_t { None, LastColumn, Proportional };
void setColumnStretch(ColumnStretch);      // 默认 Proportional
void setStretchLastColumn(bool);           // 兼容旧接口：true = LastColumn
void setMinimumColumnWidth(int logicalPx); // 默认 24
```

- **默认 `Proportional`**：按各列设计宽度的占比分配差量、余数给末列，只改 `widths_`、不回写 `columnLogical_`（否则来回缩放会把设计宽越叠越大）。
- **拖分割线 = 两侧对分**：按下时 `freezeColumnStretch()` 把铺满增量烘进 `widths_` 并冻结铺满；拖动时 `applySplitResize()` 左列加、右列减、**两列之和不变**，后面的列不重排 → 分割线严格跟鼠标；两侧各自夹 `minimumColumnWidth()`；松手解冻并补一次铺满。
- **"拖完偶尔变成没铺满"的根因**：`onModelChanged()` 原来无条件 `syncMetrics()`，按 `columnLogical_` 重建 `widths_`（排序、筛选都会发 `changed`），铺满增量就此丢失。现在只在 `model_->columnCount() != metricsCols_` 时才重建度量。
- **自动列宽（表头边界双击）算的是"内容外接矩形"**：表头粗体文字 + 右端图标条（漏斗 + 箭头永不隐藏，得留位）+ 可见 200 行的文字宽 + **格内部件的叶子节点外接矩形**。量部件时给一个很宽的可用宽度（`dp(4000)`），量出来的是"内容本身需要多宽"，不是"当前列宽下被压成什么样"；容器节点跳过（它只是布局盒，会把每列顶到上限）。结果 clamp 到 `[最小列宽, 480dp]`。

#### 6. 自动行高：前缀和 + 超限懒量

```cpp
void setAutoRowHeight(bool);
void setAutoRowHeightLimit(int rows);   // 默认 5000
int  rowHeightAt(int row) const;
```

- 开着时按"每格折行后的最大行数"逐行算，`rowTops_` 存前缀和，`rowIndexAt()` 改二分——变高行也还是 O(log n) 定位。
- 行数超过 `autoRowHeightLimit` 走**懒量**：只量视口附近这一段，其余先按固定行高；`rowMeasured_` 记"这一行在当前列宽下量过"，`lazyWidths_` 记"这批高度对应的列宽"——**列宽一变就整批作废重算**。
- **所有改列宽的入口都必须调 `recomputeRowHeights()`**：`setColumnWidth(s)`、`applyDeviceWidth`、`applySplitResize`（拖拽中每帧）、自动适配、样式 / DPI 变化、换模型、筛选排序后的 `changed`。少一处，表现就是"调完列宽要滚一下行高才对"——那是滚动时的补量把状态补上了，不是布局真的算了。

#### 7. 列级对齐覆盖

```cpp
void setColumnAlignment(int col, int flags);   // AlignLeft|AlignHCenter|AlignRight|TextJustify (+ AlignVCenter)
int  columnAlignment(int col) const;           // 没设过 = -1
void clearColumnAlignments();
```

覆盖优先于 `TableModel::cellAlign`（Model 的说法只作为默认值）；表头文字始终左对齐，不受影响。`TextJustify` 在光栅端实现（`renderer.cpp` 把每行的多余宽度平均摊到字间空隙，首字贴左、末字贴右；**末行也分散**，与浏览器默认的"末行不分散"不同，要改就改那一处）。

#### 8. 浮层滚动条（常亮 + 半透明 + 不占视口）

```cpp
void setScrollBarOverlay(bool on);   // ScrollView 默认 false；TableView 构造里开成 true
bool scrollBarOverlay() const;
```

- `false`（历史语义）= 常驻预留：滚动条占一条边，视口扣掉它。
- `true` = 浮层：**不扣视口**，半透明压在内容上；只要开着就一直显示，没可滚范围时滑块撑满整条滑轨（表示"到头了"），不会忽隐忽现。
- 配色：浮层轨道静止 alpha 90 / 悬停 140，滑块 150 / 215；无可滚范围时滑块 60 / 100（只留一条淡轨，避免像分割线）。是否高亮只看光标是否**压在滚动条上**（`barHover_`），不再"鼠标在表里就点亮"。
- 顺带消除一个抖动源：横条不再改视口高度，也就没有"拖列宽 → 横条出现 → 视口变矮 → 再判一次"的来回。
- 注意：`ScrollView` 的默认值保持 `false`，否则所有老控件的几何断言全变；只有 `TableView` 主动开。

#### 9. 交互细节（这一轮顺手收掉的）

- **悬停高亮改成单格**（`hoverCol_`）：不再整行铺色，选中行与悬停格是两件事。
- **编辑框严格贴齐单元格**：`positionEditor()` 去掉 1dp inset，`setGeometry(cellRect)` 与格子同宽同高同位置，不再有细缝。
- **状态列是 `CellLayout` 的按钮节点，不是控件**：点击走 `cellPartActivated`，Model 返回 true 就自己改状态 + `cellChanged` 一格；所以"状态列点不动"要么是节点 `id == 0`（纯装饰），要么是 Model 没实现 `cellPartActivated`。
- **checkbox 半选方块 50%**：三个尺寸（勾选框边长、半选方块、行高等）都随 DPI 走 `dp()`，改比例只改 `paintCheckVisual` 一处。

### 4.8 标签页 TabWidget（v1.33）

**要解决的问题**：表格那条线走完之后，缺的是"简单基础部件"这一档。`TabWidget` 是第一个，也是这类控件的模板。

**三条取舍（写在头注释里，改之前先读）**：

1. **标签不建控件**。一个标签 = 一次绘制 + 一个 `Rect` 命中。N 个标签是 N 个矩形，不是 N 个 `Button`，所以没有 N 条 hover tween 在跑、标签多也不撑大控件树。这是本项目一贯的做法（同 v1.6 的样式函数、v1.27 的 `CellLayout`）。
2. **页面是真控件**。每页一棵子树，切页只 `setVisible`，不销毁不重建 —— 页里的输入框内容、滚动位置、勾选状态原样留着。
3. **只画当前页**。非当前页 `visible=false`，`paintTreeCulled` 与命中都原生跳过，所以"切页"的代价与页面里有几个控件无关。

**与 Qt 对齐的几处语义**：

- `removeTab` 返回 `Widget*`：页面 `releaseChild` + 隐藏，所有权还给调用方，**不 delete**。要删自己删，因为调用方可能只是把它挪到别处。
- `tabCloseRequested` 只发信号，删不删由调用方决定；槽里**别直接 delete 这个 TabWidget**（这里没有 `deleteLater`）。
- `addTab` 对已经挂在别的容器里的页面返回 `-1`，不做"悄悄抢过来"。
- `currentChanged` 只在**当前页真的变了**时发（见下面坑表第一条）。

**标签条绘制**：`barBg` 铺标签条（与页面同色调）→ 1px `divider` 分隔 → 每个标签画 hover/pressed 底片（`hoverInset` 让底片不贴边）→ 图标 + 文字（放不下 `TextEllipsis`）→ 关闭叉（`closeGlyph`，悬停换 `closeBgHover` 圆底）→ 选中项底部 `indicatorHeight` 的 accent 指示条 + 文字换 `textSelected`。

**选中态为什么不是整块底色**：标签条与页面同色调时，铺一块浅色底会显得脏（像"另一个面板"）。改成"底部 accent 条 + 文字提亮"，视觉上是一根短线，与页面的连接处不产生第三种灰度。

**宽度算法（三档）**，`ensureWidths()` 里一次算完并缓存，文字只量一次：

| 情况 | 处理 |
|---|---|
| 自然宽装得下 | 每标签 = `2*padX + 文字宽 + (图标 iconSize+iconGap) + (可关闭 closeRoom)`，从左往右排 |
| 装不下 | 每标签先拿 `minTabWidth` 下限，余量按"**超出下限的部分**"等比分配，整除误差补给最后一个有余量的标签 → 严格铺满整条 |
| 连下限都装不下 | 从左往右排到放不下为止，后面的标签宽度记 **0**：不画、`tabAt` 返回 -1，但键盘仍然可达（用户能 Tab 切到它，把窗口拉宽就看得见） |

文字区在压缩后仍按 `TextEllipsis` 出省略号，所以"挤成 44dp"的标签不会变成一条被裁掉一半的字。

**命中**：`tabRect(i)` / `closeRect(i)` / `tabAt(local)` 三个查询都开在 public（单测与外部逻辑共用同一套几何，不另开一个 `hitTest` 口子）。关闭叉的矩形**扣在**标签矩形内，所以"点叉"先判叉、再判标签。

**键盘**：`←/→` 前后切、`Home/End` 首末、`Ctrl+Tab` / `Ctrl+Shift+Tab` 循环（跳过 `enabled=false`）；到端点回绕。禁用标签鼠标点不动但键盘也跳过它，语义统一。

**坑表**：

| 坑 | 现象 | 根因/修法 |
|---|---|---|
| 用"下标变了"判断要不要发 `currentChanged` | 单测首跑唯一 FAIL：删掉当前页（无论首个还是末个）时**下标没变但页面换了**，信号没发，外面挂着的页面状态就对不上 | 删除前记 `oldPage = pageAt(oldCurrent)`，删后 `if (current_ != oldCurrent \|\| pageAt(current_) != oldPage) emit`。语义是"当前**页**变了"，不是"当前**序号**变了" |
| 给"只读属性"顺手写个 `isTabClosableImpl` | 编译不过（根本没这个函数） | 直接读 `tabOrNull(index)->closable`；声明了没实现的 `layoutPage` 也删掉 —— 这类"以为有"的辅助函数改完一定要编译一遍 |
| 页脚状态标签放在 `addStretch(1)` 之后 | gallery 截图里看不见（被内容总宽推到窗口外） | 内容总宽 > 窗口宽时，任何"贴右"的东西都会跑出可视区；要放左边就排在 stretch 前面 |
| 每帧每标签各量一次文字 | 标签多时录制变慢（`measure` 是这条线里最贵的一步） | 宽度、起点都在 `ensureWidths()` 里一次算完并缓存，`widthsDirty_` 只在改文字/图标/可关闭/DPI 时才置位 |

**单测**（`tests/tabwidget_test.cpp` → `build\ut\tabwidget_test.exe`，8 组，`fails=0`）：空表、增删页与所有权、`removeTab` 的当前页语义、切页与 `currentChanged` 次数、命中与点击（含关闭叉）、宽度压缩三档（150 → 50/50/50 严格铺满；100 → 44/44/0）、键盘（含回绕与跳禁用）、样式与 `sizeHint`（`max(标签总宽, 页面 sizeHint.w)` × `36 + 页面 sizeHint.h`）。测试用 `StubFontEngine`（每字 10px、行高 16、ascent 12），所以宽度期望值是整数。

### 4.9 进度条与开关（v1.34）

同一档的两个"小控件"。共同点：都是**薄控件**——外观函数进 `visuals.cpp`（`paintProgressVisual` / `paintSwitchVisual`），控件本体只管几何、状态与事件。这样它们能被别处复用（表格单元格里画一条进度、筛选面板里放一个开关），不必为了一次绘制 new 一个控件。

#### ProgressBar

**它是输出控件，不是输入控件。** `acceptsFocus()` 恒 false、不吃鼠标、不画焦点环。这决定了三件事：

1. 没有 `valueChanged` —— 值只由调用方推，没有任何路径是它自己改的。加一个永远不发的信号只会让人以为"拖一下会通知"
2. 与 `Slider` 不共用基类 —— 滑块的旋钮、拖动、键盘步进那一堆字段对它全是废字段
3. 动画帧只在不确定态挂上（`setAnimated` 跟着 `setIndeterminate` 走），确定态零成本

**三种形态**：确定态（填充段 = 轨道宽 × progress）、不确定态（45° 滚动条纹，进度值被忽略）、条尾文字（`textVisible`，条自己让出右侧宽度）。

**两处"用裁剪代替算几何"**：填充段先 `clipRoundRect(trackRect)` 再 `fillRect`（很窄的填充不必自己算末端圆角）；条纹带本来就会伸出轨道两端，也只有裁剪兜得住。

**条纹斜度**：斜移量取**条高**，所以改 `thickness` 时"斜度"不变；相位是 0..1 的循环小数，掉帧只会跳一下，不会跳回起点。

#### Switch

**与 `CheckBox` 同语义、不同外形**，但不继承它：`CheckStyle` 的盒子尺寸、圆角、mark 颜色对开关全是废字段。语义完全对齐：

| 入口 | 播动画 | 发 `toggled` |
|---|---|---|
| `setChecked(bool)` | 否（直接落位） | 否 |
| `toggle()` | 是 | 是 |
| 点击（按下+松开都在控件内） | 是 | 是 |
| `Space` | 是 | 是 |

- 开态 = **滑块位置 + 轨道染色**两个信号同时给，不靠"文字变不变"；所以它没有 `check01` 那种勾选进度，只有 `knob01` 的位移
- **禁用态滑块留在原位、只转暗**：用户要能区分"关掉了"和"不能用"
- 焦点环只框轨道（外扩 2dp），不框文字 —— 否则标签一长，环就是一条横贯的框
- `setChecked` 会先 `anim::cancelFor(this)` 摘掉在飞的 tween，否则下一帧它会把 `knob01_` 写回旧目标（`CheckBox` 的 `check01_` 同理，只是那个入口没被这样触发过）

**单测**：`progressbar_test`（5 组：范围与钳制 / 文案与取整 / 几何让位 / sizeHint 与样式覆盖 / 不确定态动画开关）、`switch_test`（6 组：`setChecked` 静默 / 禁用 / 鼠标含"松手在控件外不切换" / `Space` 与其他键 / 几何 / 样式覆盖），均 `fails=0`。

环境：3840×2160，20 硬件线程。数据来自 `nakedui_bench.exe` 原始输出（v1.32 两条由单测自计，已在表内注明）。

| 场景 | 数字 |
|---|---|
| 整帧（1041 条指令） | 2.118 ms，单线程 3,916 MPix/s |
| 1 → 16 线程 | 15.334 → 1.748 ms（**8.77×**） |
| 整帧重绘 | 2.047 ms（135 tiles） |
| 单个 256×256 tile | 0.116 ms |
| 64×64 小块 | 0.051 ms |
| 1920×1080 单色铺满 | 0.199 ms（10,433 MPix/s） |
| 渐变铺满 | 0.274 ms（单色的 1.38×） |
| 圆角遮罩 + 单色 | 2.106 ms（单色的 10.6×） |
| 组透明 0.5 + 单色 | 11.031 ms（单色的 55.5×） |
| `ButtonStyle` 解析 | 0.006 µs / 次 |
| 换主题重解析 | 0.005 ms（一次性，非每帧） |
| hover 混色 | 1.35 ns / 次 |
| 对比度 `darkModern` | 正文 13.59 / 次要 6.50 / 主按钮字 6.56 |
| 表格 5 万行 × 6 列（带表头）· 录制一帧 | 0.011 / 0.011 / 0.012 ms（185–195 条指令，画 17–18 行）；横滚一半时 0.018 ms / 233 条 |
| 表格 · 光栅一帧（900×600） | 0.095 / 0.095 / 0.096 ms（顶 / 中 / 底）；横滚一半时 0.099 ms |
| 表格 · 滚一行（**真滚**，从中间起） | 0.230 ms / 帧（重录 + 光栅） |
| 表格 · 停在同位置重复画（已到底被夹住） | 0.116 ms / 帧 |
| 表格 · 横滚 1/4 屏 | 0.115 ms / 帧 |
| 表格 · 同样场景换成 50 行 | 0.106 ms，与 5 万行同口径（差值是噪声） |
| 表格 1000 万行 × 7 列（现算 Model）· 录制一帧 | 0.013 ms（顶 / 第 500 万行 / 底 / 横滚一半全一样，185–195 条指令，画 17–18 行） |
| 表格 1000 万行 · 滚一行（真滚） | 0.205 ms / 帧（重录 + 光栅），与 5 万行的 0.230 同量级 |
| 表格 1000 万行 · 筛选 状态=已入库（命中 250 万） | **154.7 ms**（一次性）；同条件用默认 `rowMatches` 165.9 ms —— 只差 7% |
| 表格 1000 万行 · 清筛 | 0.31 ms（无筛选走恒等映射，不留索引表） |
| 表格 1000 万行 · 查找一格（只扫 1 列） | 436.9 ms（扫到第 940 万行，约 2.3 万行/ms） |
| 表格 1000 万行 · 替换一格（值变了、掉出筛选结果） | 0.60 ms（只 erase 结果表一行，不重扫） |
| 表格 1000 万行 · 自动列宽（表头边界双击，每列量 200 行） | 0.60 ms / 7 列（≈86 µs 一列，量 200 次 + 1 次表头）；本机行高 33px 下的列宽 `139 120 141 69 69 86 263` |
| **表格 104 万行（v1.27 基准，bench 与 gallery 同量）· 录制一帧** | 0.0154 ms（顶 / 底一样，185 条指令，画 17 行） |
| 表格 104 万行 · 光栅一帧 | 0.117 / 0.090 ms（顶 / 底） |
| 表格 104 万行 · 滚一行（真滚） | 0.194 ms / 帧（重录 + 光栅） |
| 表格 104 万行 · 筛选 状态=已入库（命中 26 万） | 16.0 ms（一次性）；换筛选 15.8 ms；清筛 0.055 ms |
| 表格 104 万行 · 查找一格（只扫 1 列） | 35.6 ms（扫到第 85 万行） |
| 表格 104 万行 · 替换一格 | 0.07 ms（掉出结果才整表重扫） |
| 表格 104 万行 · 自动列宽 | 0.78 ms / 7 列 |
| **表格 104 万行 · 带格内部件（一屏 4 节点/行）** | 0.0286 ms / 帧，画格 90、部件节点 54、常驻控件 0（v1.28 复测） |
| 表格 104 万行（v1.28 复测，同日机器负载略高）· 录制一帧 | 0.0225 ms（顶 / 第 52 万行一样，195 条指令，画 18 行） |
| 表格 104 万行 · 筛选 / 换筛选 / 清筛（v1.28 复测） | 23.7 / 19.6 / 0.069 ms |
| 表格 104 万行 · 查找一格（v1.28 复测） | 42.5 ms（扫到第 85 万行） |
| **表格 104 万行 · 值索引构建（v1.32，长文本列 ≈150 字，唯一值 840）** | **153 ms**（`table_model_test` 自计；建一次常驻，之后点漏斗 0 成本） |
| **表格 104 万行 · 数值列归并排序（v1.32，key 预抽取）** | **109 ms**（`table_model_test` 自计；`SortAlgorithm::Merge`） |

**四个数字连起来看**：整帧 2 ms 说明还有 8 倍余量；脏区后 64×64 只要 0.05 ms，说明脏区机制真在起作用；组透明是单色的 55 倍，说明**大面积半透明是当前最贵的操作**，要慎用；表格 5 万行一帧 0.095 ms、换成 50 行还是 0.106 ms，说明**虚拟化的开销只跟视口有关，跟总行数无关**（这正是第 3 步要证的那件事）。

滚动那两行要一起看：**真滚 0.230 ms、原地重画 0.116 ms**，差的那一倍就是"新进视口那一行的文字首次排版/光栅"。第 3 步记的 0.097 ms 其实是后者——当时循环接着 `measure("bottom")` 往下滚，每次都被 clamp 回原地，量到的是同一帧重复画。第 4 步加横滚时发现这个坑（`scrollY` 前后没变），改成从中间起滚，才拿到真实数字。结论没变（0.23 ms 仍然远低于 16.7 ms 的帧预算），但**验收数字必须验明"它真的动了"**。

表格这组数字顺带否掉了一个直觉：304 格如果每格都建控件，按 20,000 行控件 2.2 ms 的录制成本外推，单帧就得上百毫秒；而纯数据路径连 0.1 ms 都不到。

**1000 万行这组（v1.25 历史基线；bench 自 v1.27 起改为 104 万行，数字见上表）要连着看三个数**：

1. 一帧 0.013 ms、滚一帧 0.205 ms，跟在第 3 步 5 万行、在 50 行上量到的数字**一模一样**。虚拟化的结论这次是拿 200 倍的量级差验证的：成本只跟视口有关，跟总行数无关。
2. 筛选 155 ms 是**一次性**成本，不是帧成本。而且覆写算术 `rowMatches` 只比默认实现快 7%（155 vs 166）——原先注释里写的"算术能压到毫秒级"是想当然，被自己的 bench 打脸：真正的成本是 1000 万次逐行判定本身和 250 万行结果表的增长，不是"拼不拼字符串"。要真压下去只能上索引/倒排，换函数体没用。
3. 查找 437 ms 说明**虚拟化救不了查找**：查找必须扫行，O(行数)。界面上给用户的反馈因此是"用时 xxx ms"而不是假装瞬间完成；要快同样得先建索引。

---

### 4.10 滚动条重做与列宽对齐 QHeaderView（v1.35）

用户提了两件事：① 滚动条要"需要滚才出现、**窗口缩小时仍在窗口内**、平时可隐藏、鼠标移到滚动条位置才显示、平时窄悬停加宽"；② 表格列宽逻辑与 Qt 一致，**先读透 Qt 再动手**。

#### 归属先分清（这是本轮最重要的一步）

| 归 `ScrollView` 本体 | 归派生控件（`ScrollArea` / `TableView`） |
|---|---|
| 策略 `BarPolicy`、摆放 `BarPlacement` | 只回答"内容有多大"：`contentSize()` |
| 粗细 `barIdleLogical_=4` / `barShownLogical_=9`、显形 tween | 内容是否要横向滚动由列宽总和决定 |
| 边缘判定带 `Bar::zone`、命中接管 | 表头段让位给"拖列宽"（`TableView::childAt`） |
| `Reserved` 时把那条边让出（`viewport()` 扣宽度） | — |

顺手删掉了 `TableView::updateScrollBars()` 里"浮层就常亮横条"的逻辑 —— 它会把调用方显式设的 `AlwaysOn` 覆盖回 `AsNeeded`（实测踩到的 bug）。

#### 四个容易做错的细节

1. **"始终显示"不是"永远画一条粗条"**。用户的原话是"窗口缩小时容不下内容，滚动条仍在窗口中可见，而不是被内容挤到不可见区域"。这只能靠 `Reserved`（把那条边让出去，条子画在控件自己的矩形里）实现；`Overlay` 永远可能被内容盖住。`barNeeded()` 也必须用**未扣条的整幅**跟内容比，否则扣完条再判会来回抖
2. **加宽不能让视口抖**。`Reserved` 下预留格子恒为 `barReserveThickness() = 9dp`，只有**绘制**粗细按 `reveal_` 在 4↔9dp 插值并向内居中。否则每帧 hover 都要重排一次内容
3. **捕捉带要比画出来的粗得多**。默认 `setBarHitThickness(20)`：条子静止只画 4dp，但命中按 20dp 的整条边缘带算，滑块抓取区也按带算（只保留 thumb 的上下范围）。浮层按下的 `live` 判定必须带 `barHover_`（不只 `reveal>0.35`），否则"移过去立刻按下"会被内容吃掉 —— 这是用户反馈"难捕捉"的真正根因。

4. **边缘带会被格内容吃掉**。滚动条的边缘带常压在格内的按钮/勾选上，正常事件派发到不了 `ScrollView`。解决办法是 `Widget::observePointerMove()`：窗口在每次 `MouseMove` 时沿"窗口 → 目标控件"链逐个回调（不管事件最后被谁吃掉），`ScrollView` 在这里判 `hitBarZone()` 并推进显形；条子真显形后 `childAt()` 再把边缘带接管回来（等价 Qt 里滚动条是独立子控件），隐藏期不抢，避免在表格边上点一下莫名跳页

#### Qt(QHeaderView) 的事实（查证自 `https://doc.qt.io/qt-6/qheaderview.html`）

| 概念 | 语义 |
|---|---|
| `Interactive`(0) | 用户可拖、尺寸持久、默认 `defaultSectionSize` |
| `Fixed`(2) | 用户不能拖，只能代码改 |
| `Stretch`(1) | 自动填满，用户和代码都改不了 |
| `ResizeToContents`(3) | 按内容最优，用户和代码都改不了 |
| `minimumSectionSize` | 所有模式都遵守 |
| `maximumSectionSize` | **除 Stretch 外**都遵守 |
| `stretchLastSection` | 默认 false；true 时**覆盖末列自己的 resizeMode**（`QTreeView` 横向表头默认 true，`QTableView` 不设） |
| `resizeContentsPrecision` | 默认 1000；**0 = 只看可见区，-1 = 全表** |

落地：`TableView::resizeSections()` 两趟算 —— 各模式定基础宽（Stretch/ResizeToContents 先按内容或最小值），有 Stretch 段就平分"视口 − 其它列"、余数给最后一个 Stretch 段且不吃上限；否则 `stretchLast_` 让末列吃满。拖拽从"左加右减、总宽不变"的 Excel 分割线语义改成 **Qt 单列语义：只改被拖那一列，右侧整体平移，总宽会变**。旧 `ColumnStretch` 保留成兼容映射。

#### 验收

- `--verify` 0 / 8294400 px differ，8 套单测全绿，零告警
- 截图实测（1200×800 缩窗）：静止竖条 5px（4dp）@ `#565d67`，悬停 11px（9dp）@ `#878f9d`，位置在窗口内（x=1185..1195，窗口宽 1200）
- 表格浮层条：静止一条不画 → 光标进边缘带 130ms 淡入到 9dp；表头列边界在条子显形后照样能拖

---

### 4.11 数字输入与分隔器（v1.36）

同一批交付，一个是"值 + 文本两个视图"，一个是"拖动 + 几何守恒"。

#### SpinBox：不重写文本编辑

| 决定 | 理由 |
|---|---|
| 内部挂一个 `SpinField : LineEdit`（匿名命名空间） | IME、选区、撤销、双击选词、水平滚动全部复用；重写一遍只会引入新的一批边界 bug |
| `SpinBox::acceptsFocus()` 返回 **false** | 焦点永远在内部编辑框，Tab 进去就是"可以打字"的状态；`editor()` 把它暴露出来 |
| `SpinField` 只做三件事 | `specialKey` 拦 Up/Down/PageUp/PageDown（LineEdit 不处理这几个键，而按键先给它、不会冒泡到父控件）；`blurHook` 在 `focusOutEvent` 提交；`clickHook` 在按点摆好光标后重设选区 |
| 边框与底色由 SpinBox 画 | `LineEditStyle` 全透明（bg / border / borderFocus 透明、radius 0、padX 6），`notifyStyleChanged()` 里重设 |

语义对齐 `QSpinBox`：

- 值恒在 `[min, max]`，`setRange` 倒序自动交换，`setValue` **也发** `valueChanged`（与 `ProgressBar`/`CheckBox` 的"程序设置静默"相反，头注释已写明）
- `singleStep` / `pageStep`（默认 1 / 10）；`wrapping` 按 `range` 长度取模；`accelerated` 按住 400ms 后 60ms 一拍、>8 拍后步长递增到最多 10；`keyboardTracking` 时输入中解析出的数在范围内即实时改值
- 提交解析失败（缺前缀 / 非数字 / 串没吃完）**退回上一个有效值**；超范围夹到边界再规范化

**这一轮真正的坑：点进去必须只选中数字段。** 文本 = 前缀 + 数字 + 后缀，如果按落点摆光标，用户点到后缀里再打字就得到 `"120 mm9"`——整串非法，回车一律退回原值，手感是"点了打字没反应"。`clickHook` 把选区设成 `[prefix.size(), prefix.size()+std::to_string(value_).size())`，敲一个数字就替换数字段、前后缀原样留着。

> 单测只喂 `editor()->keyPressEvent` / `setText` 是**看不见**这个问题的（它绕过了"光标落在哪"），必须真机点一下才算验过。真机验证脚本用 `mouse_event` + `keybd_event`（`PostMessage` 的客户区坐标在无边框窗口 + 125% DPI 下会落偏，别用）。

#### Splitter：尺寸存份额

| 决定 | 理由 |
|---|---|
| `weights_`（double 份额）而非像素 | 每次 `relayout` 按 `round(avail*cumWeight)` 重算。按像素反复乘比例，窗口来回缩放会攒 1–2px 累计误差 |
| 拖动只挪相邻两格、总长守恒 | `lo = minA`、`hi = total - minB`；`hi < lo` 退化成均分，防负数尺寸 |
| `childrenCollapsible` 默认 false | 每格最小取子控件 `minimumSizeHint`；true 时最小 0（Qt 的"拖到 0 折叠 / 双击展开"整套语义尚未实现） |
| 握把不建控件 | `paint` 画三颗 `dp(3)` 圆点（间距 `dp(6)`），热态 `controlHover` 底 + `textSecondary` 点；`handleRect(i)` / `handleAt(pos)` 供测试与命中 |

**一个值得记的 bug**：`normalize()` 原来用 `sizes_.size() != n` 判"没初始化"，而 `addWidget` 时尺寸被算成 `{0,0}`，于是它认为已经初始化过 —— 所有 pane 宽 0、`handleRect` 全 0、23 条断言全红。改成 `weights_.size() != n` 判空才修好。

#### 验收

- `--verify` 0 / 8294400 px differ，10 套单测全绿（`spinbox_test` 7 组 / `splitter_test` 5 组），零告警
- 真机：点框 → 选中 `120` → 敲 `200` + 回车 → `200 mm`、echo `mm=200`；点第二个框敲 `7` → `Qty 7`；↑ 连点 5 次 `120 → 145`；分隔器拖动后 echo 报 `sizes()`

---

### 4.12 交互打磨：焦点环 / 悬停态 / 握把底色（v1.37）

五条都来自真机截图上的"看着不对"，代码量很小，但两条有真语义。

| 现象 | 根因 | 改法 |
|---|---|---|
| 鼠标点进 SpinBox 没有焦点框，鼠标移开才出现 | `SpinBox::paint` 读 `edit_->hasFocus()`，但焦点变化只把内部 `LineEdit` 标脏，父控件没重画 | `SpinField::focusInEvent / focusOutEvent` 里 `parent()->update()` |
| 表头漏斗鼠标压上去没反应 | 表头压根没有 hover 态（只有按下） | 新增 `headerHoverCol_` + `updateHeaderBand()`；只重画表头带 `Rect(0,0,w,headerHeight())` |
| 筛选面板按钮没有悬停态，且「清除筛选」永远亮着 | 绘制里写死 `st.hovered = (i == pressedTool_ \|\| i == 2)` | `hoverTool_ / hoverFooter_` 由 `mouseMoveEvent` 算、`leaveEvent` 清，并给 `Hand` 光标 |
| 分栏块四周有一圈黑边 | `Panel` 的主题边框（1px 细线，为卡片设计）套在纯色块上 | 不是 Splitter 的事：`setBorderColor(Color(0,0,0,0))`，边框 alpha=0 时整条描边跳过 |
| 分隔条底色想关掉 | — | `Splitter::setHandleBackgroundVisible(bool)`，默认 true |

**为什么"悬停底"用 `Rect::fromLTRB` 而不是 `adjusted`**：`Rect::adjusted(l,t,r,b)` 的语义是"往里收"，负值只是把矩形整体平移，不会放大。要往外扩一圈必须显式算四边。

**焦点环的通用规律**：父控件画焦点环、焦点落在子控件上时，子控件的 `focusInEvent / focusOutEvent` 必须显式通知父控件脏。`SpinBox`（画框的是父、吃焦点的是 `SpinField`）和"容器 + 内部输入框"这类组合都适用。

**验收**（像素级，肉眼看不见这些差异）：

- 表头漏斗悬停：同一点 35,39,46 → 47,53,63；同排未悬停漏斗不变
- 筛选面板「清空」38,43,51 → 47,53,63；「确定」76,141,255 → 107,161,255
- `splitter_test` 第 6 组用 `DisplayListCanvas` 数指令：开 → 握把矩形上 1 条 `FillRect` + 3 条 `FillRoundRect`；关 → `FillRect` 归零、圆点仍 3
- 分栏块边缘只剩抗锯齿的半像素过渡（`38,43,51 → 47,93,80` 之间没有更暗的一行）

---

### 4.13 工具条 Toolbar（v1.38）

`Toolbar` 是"一个控件装一堆按钮"的典型，取舍与 `TabWidget` / `TableView` 同源：**条目不是控件**，只有 `addWidget()` 挂进来的是真控件。

**条目模型**

| 类型 | 来源 | 交互 |
|---|---|---|
| `Button` | `addButton(id, text, icon, tooltip)` | 点 → `clicked(id)` |
| `Toggle` | `addToggle(...)` | 点 → 翻转 + `toggled(id, checked)`；选中态用 style 的 `bgChecked` 自画（`VisualState` 里没有 checked 字段） |
| `DropDown` | `addDropDown(id, text, icon, items)` | 点主体 → `clicked`；点右侧箭头条 → 弹菜单；选中 → `menuTriggered(itemId, menuItemId)` |
| `Separator` / `Spacer` | `addSeparator()` / `addSpacer()` | 分隔条不可交互；Spacer 吃剩余空间（把后面的项顶到另一端） |
| `Widget` | `addWidget(w)` | 真控件：`setParent` 接管所有权，照常吃鼠标与焦点，工具条只摆几何 |

id 对应 `QAction`，`clicked/toggled` 对应 `triggered/toggled`；`ButtonStyle{IconOnly, TextOnly, TextUnderIcon, TextBesideIcon}` 与 `QToolBar::ToolButtonStyle` 同名同义。

**布局算法（照 QToolBar 三条规则，顺序不能换）**

1. 先按"全部放得下"排：主轴从 `padX` 起按 `naturalLength` 累加、`gap` 之间留缝；`Spacer` 宽度先记 0，排完把剩余空间全给它（多个 Spacer 平分）。
2. 放不下且开了 `overflowEnabled_` → **把溢出按钮的宽度预留出来**（`overflowWidth`），在剩余宽度里重排一次，从末尾往前隐藏（先丢尾部 Spacer，它不占信息量），被隐藏的项 `rects_` 置空。
3. 溢出按钮贴主轴末端、竖向居中，`hidden_` 至少一个才画。**顺序反了的症状**：预留的「»」压在最后一项上面。

`sizeHint()` 报"全放得下的宽"，与 `QToolBar` 一致——所以工具条自己不会因为容器窄而收窄；要看到「»」必须由外部布局限宽（gallery 用 `GridLayout::setColumnWidth(0, dp(520))`）。`setFixedSize(300)` 在垂直布局里无效，照样被拉满。

**尺寸缓存必须带高**：`ensureLayout()` 原来只比 `width()`，`setItemHeight(44)` 或 `TextUnderIcon` 让高度变化时 y 与项高不重算，表现为文字被底板切掉一截。现在 `cachedWidth_ + cachedHeight_` 都记。

**下拉菜单锚到哪一格**：`Menu::popup(anchor, ...)` 用 `anchor->windowRect()`，拿整条工具条当锚点 → 1600 宽的条把菜单弹到最左边。新增 `Menu::popupAt(owner, anchorRect, items, pref)`：`owner` 只用于取窗口与"关掉后把焦点还回去"，`anchorRect` 是**窗口客户区坐标**的一块矩形，工具条用 `itemRect(i)` / `overflowRect()` 拼。`popup()` 现在转调 `popupAt(anchor, anchor->windowRect(), ...)`，老调用点行为不变。

**溢出菜单里的名字**：IconOnly 的按钮没有 text，菜单里统一显示「(图标)」等于没信息。取 `text → tooltip → "(图标)"`。

**单项 tooltip 要自己叫一次**：`Window::scheduleToolTip()` 只在命中控件变化时排气泡；同一条工具条内换项，命中控件一直是工具条 → 只有第一项弹。`Window::refreshToolTip()`（public，内部就是 `scheduleToolTip()`）由 `Toolbar` 在 `hovered_` 变化时调用。

**键盘与焦点环**：`←/→`（竖条 `↑/↓`）走项，跳过分隔条、Spacer 与收起项，到头停住不绕圈；`Enter/Space` 触发当前项。焦点环只在 `hasFocus() && focusVisible()` 时画、且只框当前项；鼠标路径统一把 `focusVisible` 置 false，所以 `keyPressEvent` 里一收到导航键就 `setFocusVisible(true)`——否则"鼠标点进来再按方向键"永远看不到环。

**自动换行（与「»」共存）**：`setWrapEnabled(true)` 打开后，主轴摆不下就往侧面换一行（横向条往下换、竖向条往右换），直到**给到的高度**用完；这时还没放下，才在最后一行预留「»」并把剩下的收进去。要点：

| 项 | 口径 |
|---|---|
| 行数从哪来 | 第一行要 `crossItem`，之后每行多要 `gap + crossItem`：`rowsFit = (cross - crossItem) / (crossItem + gap) + 1`，再被 `maxRows_` 封顶 |
| 高度谁给 | 换行必须有高度。`setPreferredRows(n)` 让 `sizeHint().h = n*height + (n-1)*gap + dp(6)`，`minimumSizeHint` 仍按一行（可以缩） |
| 两趟排 | 与单行同一个顺序：先 `packRows(false)` 全塞满排，装不下才 `packRows(true)` 在**最后一行**预留「»」再排一遍 |
| 「»」位置 | 贴在被截断那一行的末端（`overflowRect()` 的 y 跟最后一行走），不是永远贴顶层基线 |
| 整块居中 | `usedRows`（实际用到几行）决定块高，在 cross 方向居中——只用到一行时 y 正好回到 `(cross-crossItem)/2`，与单行路径一致 |
| 弹性空白 | 只吃**它所在那一行**的剩余宽度（中间行本来就被下一项顶满了，余量为 0） |
| 单行退化 | `rowsFit <= 1` 直接走 v1.38 的单行逻辑，逐像素不变 |

**验收**（`toolbar_test` 第 10 组，宽 200 / 高 68、10 个图标按钮）：两行装下 10 项、`rows()==2`、无「»」；第 6 项落在 `Rect(6,35,32,28)`；缩到宽 120 → 两行只装 5 项、`hiddenCount()==5`、「»」在 `Rect(92,35,22,28)`；`setMaxRows(1)` 退回单行 + 溢出；`setPreferredRows(2)` → `sizeHint().h == 64`；弹性空白在换行时占 `Rect(176,20,18,28)`。

**度量口径**（stub 字体 advance=10、scale=1.0，单测就按这个断言）

| 项 | 值 |
|---|---|
| IconOnly 按钮宽 | 32 = `btnPadX(8)×2 + iconSize(16)` |
| TextBesideIcon "保存"+图标 | 58 = 8 + 16 + iconGap(6) + 20 + 8 |
| 分隔条宽 / 条高 | 7 / 28 + 2×3 = 34 |
| 溢出 4×32 按钮、宽 120 | `hiddenCount=2`，溢出按钮 `Rect(92,3,22,28)` |

**验收**

- `ut\toolbar_test.exe` 10 个测试函数（items / layout / overflow / click / keyboard / spacer / childWidget / paint / style / wrap）末行 `fails=0`
- 真机：hover 圆角 chip、单条 tooltip、`导出` 弹出三项菜单（锚在按钮下方）、窄容器出现「»」且点开列出被收起项、`点击第 1 项 + →×3 + Enter` 得到 `toggled id=4 → 开` 且焦点环只框第 4 项；**换行条** 520dp 两行装 28 项、第 29/30 项收进第二行末端的「»」，点开菜单选中生效（`换行条 clicked id=214` 由第二行第一个按钮发出）

---

## 4.14 功能区 Ribbon（v1.39）

**从哪来**：`D:\QtProject\PipeUI` 的 Qt 版 `ribbon/`（`RibbonBar` 30KB + `RibbonPage` 8KB + `RibbonGroup` 7KB + `RibbonTabBar` 11KB + `RibbonGallery` 7.5KB + `RibbonTypes` 8KB）。移植口径只有一条：**搬语义与布局算法，绘制重写成自绘**，不照搬 `QWidget` 结构（PipeUI 一个按钮一个 `QToolButton`，这里一个按钮一个 `Rect`）。PipeUI 那套是数据驱动（JSON 布局 + 命令目录 + 四种密度 + 三种溢出策略），NakedUI 只留"代码里加项"这一条路，能力按版本加。

**分层**（为什么这么切）：

| 层 | 是什么 | 为什么 |
|---|---|---|
| `RibbonBar` | 页签条 + 当前页 | 页签条自绘（同 `TabWidget`），页面是真控件 → 切页只 `setVisible`，页内状态不丢 |
| `RibbonPage` | 一页 = 若干组 | 每页一个控件，`sizeHint` 报自然宽，窄了由它自己收组 |
| 分组 | **不是控件**：一段绘制 + 一个矩形 | 组只有"标题 + 边框 + 是否有 launcher"，建控件纯亏 |
| 项 | **不是控件**：一次绘制 + 一个矩形 | 与 Toolbar 同一取舍；只有 `addWidget()` 挂的是真控件 |

**几何口径**（改之前先看这张表，所有数字都在 `RibbonStyle`）：

| 项 | 口径 |
|---|---|
| 页高 | `pageHeight`（70）是**唯一来源**；不要再自己算 `contentHeight + titleHeight + 4`，两处各算会出现"sizeHint 报 68、布局按 70 排"的半个像素错位 |
| 项区 | 在 `页高 - 标题条` 里居中，所以组标题永远贴底边；`contentTop = (h - titleHeight - contentHeight) / 2` |
| 小项行数 | `rows = (contentHeight + itemGap) / (smallRowH + itemGap)`，默认 `(50+2)/(24+2) = 2` 行 |
| 大项 | 独占一整列，宽 `largeW`(58)、占满项区高；图标 24 在上、文字一行在下 |
| 小项 | 宽 = `kSmallPad(6)×2 + 图标(14+6) + 文字宽`，高 `smallRowH`(24)，列内往下堆 |
| 组宽 | `groupPadX×2 + 内容宽`；组间只画一根 divider，不加额外缝 |
| 分隔 | 组内竖线宽 `kSepW`(7)，占满项区高 |

**分组打包算法**（`packGroup`，纯函数，`ensureLayout` 与 `naturalWidth` 共用）：大项/分隔/真控件 = 整高格子，碰到就把半截的列收尾、从新列起；小项在列内堆，`colRows >= rows` 就换列；组内容宽取 `maxRight`（不把尾部的 `gap` 算进去，否则每组凭空宽 2dp）。

**溢出**（v1.40 起两种策略，默认 `AutoCollapse`）：先按"全放得下"算总宽；放不下就**从末尾往前把整组折成"组名按钮"**（省下 `width - foldW` 的宽，`foldW = max(compactGroupW, 最宽单字 + 2×kSmallPad)`），直到放得下为止；连折叠按钮都排不下，才把「»」的宽（`overflowWidth`）从预算里扣掉再数一遍能留几组、**从末尾往前整组收起**。收起的组 `groupRect()` 返回空、`collapsedGroupCount()` 数得到、`isGroupAutoCollapsed()` 分得清"被空间挤的"与"手动折的"；点「»」弹出菜单，按组分段（`组名 · 项名`）+ 分隔线，选中回落到 `activate()`。`ScrollCompact` 走另一路：不折叠、单行、左右箭头 + 滚轮。

**踩过的坑**（都是"看着对、画出来错"这一档）：

1. **大项图标和文字叠在一起**：图标居中的 lambda 只收一个 `box`，横竖都用 `(box - px)/2` 算偏移；大项横向盒子是「整列宽」，纵向却只该是 `iconLarge`，于是图标被往下推了 15px 正好压住文字。改成 `boxW / boxH` 分开传。判据：文字与图标中心重合，就是这里错了
2. **页面高两处各算一套**：`pageHeightHint()` 原来用 `contentHeight + titleHeight + 4`，`RibbonStyle::pageHeight` 白摆着没人用；后来 `ensureLayout` 走的是"控件实际高"，`sizeHint` 走的是前者，项在页里偏上半像素。现在 `pageHeight` 是唯一来源
3. **`GridLayout` 单列会把条压到 `minimumSizeHint`**：gallery 一开始把 `RibbonBar` 塞进一格 `GridLayout` 想固定行高，结果列宽按最小宽给（~340dp），四个组全被收进「»」。**纵向布局直接 `addWidget` 就行**：宽按可用宽、高按 `sizeHint().h`
4. **`ribbon.h` 里 `mouseMoveEvent` 写成了 `void`**：基类是 `bool`（返回"吃不吃事件"），编译期才发现。悬停返回 `false`，外层的分栏拖动才能继续感知
5. **`Write` 之前先 `Read`**：这个文件是先截断再整段补写的，工具拒写"读取后被修改"的文件，硬写会把前半段整个覆盖掉（本轮真踩了一次，重写 460 行）

**度量口径**（stub 字体 advance=10、scale=1.0、主题 `controlHeight=34 / padX=14 / gapSmall=6` → `resolveRibbon` 得 `tabHeight 34 / tabPadX 14 / contentHeight 50 / titleHeight 14 / smallRowH 24 / largeW 58 / groupPadX 8 / itemGap 2`）

| 项 | 值 |
|---|---|
| 页签宽（"开始"） | 48 = max(48, 20 + 14×2) |
| 页签条高 / 页高 / 整条高 | 34 / 70 / 104 |
| 两组：2 大项 + 2 小项 | 组宽 134 = 8+58+2+58+8；68 = 8+52+8；大项 `Rect(8,3,58,50)`；小项 `Rect(142,3,52,24)`、`Rect(142,29,52,24)` |
| 溢出（宽 260、4 组各 74） | 自然宽 296 > 260：末尾两组折成 `Rect(192,3,44,50)` 的组名按钮，合计 236，**没有「»」**、`collapsedGroupCount()==0` |
| 再窄（宽 150、同 4 组） | 折叠后仍放不下 → 扣掉 22 后只留两组（88 ≤ 128），`collapsedGroupCount()==2`，「»」`Rect(128,3,22,50)` |
| 滚动档（宽 260、5 组各 58） | 大项退成小项（每组 8+42+8=58），自然宽 290；左右箭头 `Rect(0,3,20,50)` / `Rect(240,3,20,50)`，`scrollOffset` 上限 30 |

**验收**

- `ut\ribbon_test.exe` 11 个测试函数（tabs / groups / click / overflow / style / paint / density / scrollMode / groupCollapse / quickAccess / gallery）末行 `fails=0`；全套 12 套单测 `fails=0`，`--verify` 0 / 8294400 px differ
- 真机：三页切换（选中线跟着走）、悬停页签只有灰下划线、悬停小项出圆角 chip、480dp 窄条把末尾四组折成竖排「组名按钮」、点它出组面板、画廊首屏 2 列 + 「展开」角标、Quick Access 两个图标贴右端

还没做（PipeUI 有、按版本排）：折叠动画、`SplitButton` / `DropDown` 子项、KeyTip、`RibbonLayoutOverride`、自定义模式。

---

## 4.15 功能区 Ribbon 进阶（v1.40）

**加了什么**：密度三档、两种溢出策略、组折叠成"组名按钮" + 弹层、Quick Access、画廊。

**密度是度量的唯一来源**：`resolveRibbon(theme, density)`。Normal 档的每个数字都与 v1.39 逐项相同，所以老断言和像素基线不漂。

| 密度 | rows | smallRowH | contentHeight | titleHeight | pageHeight | largeW |
|---|---|---|---|---|---|---|
| Loose | 3 | 26 | 82 | 16 | 104 | 60 |
| Normal | 2 | 24 | 50 | 14 | 70 | 58 |
| Compact | 1 | 24 | `max(smallRowH, controlHeight) + gapSmall` = 40 | 0 | 46 | 0 |

**行数仍从 contentHeight 反推**：`rows = (contentH + gap) / (rowH + gap)`，所以调用方显式改 `style.contentHeight` 也认；Compact 的 40 就是"一整行 + 上下呼吸"，因为 `smallRowH` 比 `controlHeight` 小得多，直接用 controlHeight 才不会把项挤扁。

**大项什么时候退成小项**：`largeAsSmall() = compactRow() || dp(largeW) <= 0`。判据取"还有没有整高可给"，而不是判密度名——自定义样式把 `largeW` 收成 0 同样成立。这条是单测抓出来的：Compact 档 `largeW=0`，布局主分支若仍走 `fullHeight`，大项会拿到 `Rect(x, y, max(1, 0), contentHeight)`，宽是 **1px**。

**组名按钮**：Canvas 没有 rotate，所以组名**逐字竖排**（`splitChars` 按 UTF-8 逐字切）；悬停画"从中间向两边展开"的下划线（PipeUI 的 `groupTitleUnderline`）；单击开组面板、双击恢复、双击组标题也能折叠。弹层与画廊展开共用一个内部类 `RibbonChipPopup`（`Entry{id,text,icon,checked,enabled,section}`，`section` 变了就画小节头），`placeOverlay(..., Placement::Below)` + `OverlayPolicy::DismissOnOutsideClick`，`Esc` 关闭。

**折叠优先、「»」兜底**：折叠省得更多且可逆，所以"组被收进「」"现在只在极端窄时出现。溢出用例改成两段：260 宽 → 末尾两组变按钮、没有「」；150 宽 → 两组收进「」。

**Quick Access**：放在页签条**右端**（NakedUI 没有标题栏），第 0 个贴最右、往后往左排，`x = width - 6 - (index+1)*itemW`（`itemW = iconSmall + 14`）。勾选态外置（`setQuickAccessChecked`），点击只发 `quickAccessClicked(id)`——不做 `quickAccessToggled`，否则"控件自己记状态"和"外部命令目录记状态"会打架。

**画廊**：`Kind::Gallery` 是一整高格子；首屏 `kGalleryCols=2` 列 × 至多 `rows` 行（`visibleItems` 可覆盖），`chip = max(48, chipWidth(最长文字))`；条目多于首屏时右侧多 16dp「展开」角标（用 `hoveredChip_ == -2` 表示它）。点首屏 chip 走 `activateEntry()`（切换自己的条目态 + `clicked(entryId)`），点角标开弹层网格（`columns` 默认 4）。

**踩过的坑**

1. **Compact 档大项宽 1px**：见上，`largeAsSmall()` 只算滚动档时漏掉了"密度把 largeW 收成 0"这一路
2. **`Layout` 没有 stretch 时把富余高度均分给每个孩子**（`layout.cpp` 的 `each = extra / count`）：示例卡加了密度切换行之后，功能区下方凭空多出一条空白。给卡末尾 `addStretch(1)` 就好；真窗口里功能区通常由外层给固定高度/靠顶摆放，不受影响
3. **改密度/溢出要一起 `layoutPages() + updateGeometry()`**：只 `update()` 时页面几何还是旧的。`setDensity` 一直是对的，`setOverflowMode` / `setGroupTitlesVisible` 本轮补上

**新增度量**（`RibbonStyle`，全部进 `operator==`）：`compactGroupW=44`、`scrollArrowW=20`、`popupPad=8`、`popupGap=4`、`popupIcon=16`、`popupBg`、`popupBorder`、`chipBgHover`。

**验收**：`ut\ribbon_test.exe` 11 个测试函数全 `fails=0`；`--verify` 0 / 8294400 px differ；真机看密度三档、480dp 折叠按钮 + 组面板、画廊角标。

---

## 五、待完成清单

### 5.1 Table（v1.21–v1.32 已收口；本节保留设计记录）

> **Table 这条线到 v1.32 收口了**：五步施工 + v1.26–v1.31 的缺陷与观感修复 + v1.32 通用化（三态排序、核心层排序算法、常驻值索引与级联、列宽三模式与两侧对分、自动行高、列级对齐、浮层滚动条）。下面的接口草案与施工表是**历史设计记录**，落地形态以 `include/nakedui/` 里的真实头文件和 §4.4–§4.7 为准，别照着草案改代码。
>
> 还剩的事都在 §5.2（没有 P0/P1 的表格阻塞项），另有两件属于"下一步才开始"的新组件：位图倒排索引（把筛选从 O(n) 压到毫秒级）与 `TableDelegate` 抽象（等第二个消费者再抽）。

三条决策已定，不要重新论证：

1. **数据模型独立成层**（不是 `QTableWidget` 那种控件即数据）
2. **默认固定行高**，可变行高做成开关
3. **单元格不建控件**，委托直接画；只有进入编辑态才建那一个控件

目标分层：

```
TableModel（纯虚）→ VectorTableModel（内置）
        ↓ 只读查询 + 变更通知
TableView : ScrollView
  可见区间 / 列宽表 / 选择模型 / 表头 / 委托调用点
        ↓ paint(c, cellRect, CellState)
TableDelegate（默认实现 + 可替换）
```

核心接口（精简版，完整签名实现时补）：

```cpp
struct CellState { bool selected, hovered, focused, enabled; float hover01; };

class TableModel {
public:
    virtual ~TableModel() = default;
    virtual int rowCount() const = 0;
    virtual int columnCount() const = 0;
    // 返回 view 而非 string：10 万格每帧各拷一次就是 10 万次堆分配
    virtual std::string_view cellText(int row, int col) const { return {}; }
    // 不实现按 text 画；实现了完全接管这一格
    virtual void cellPaint(int row, int col, Canvas& c, const Rect& cell, const CellState& st) {}
    virtual int cellAlign(int row, int col) const { return AlignLeft | AlignVCenter; }
    virtual std::string_view headerText(int col) const { return {}; }
    Signal<> changed;                // 整表失效
    Signal<int, int> cellChanged;    // 只脏这一格
};

class TableView : public ScrollView {
public:
    void setModel(TableModel* m);              // 不持有，只观察
    void setRowHeightMode(RowHeightMode m);    // Fixed（默认）/ Variable
    void setColumnWidths(std::vector<int> dp);
    void setSelectionMode(SelectionMode m);    // None/SingleRow/SingleCell/MultiRow/Range
    void setDelegate(TableDelegate* d);        // nullptr = 内置
    // 供委托使用
    int firstVisibleRow() const, lastVisibleRow() const;
    int firstVisibleColumn() const, lastVisibleColumn() const;
    Rect cellRect(int row, int col) const;     // 内容坐标
};
```

固定行高的可见区间（O(1) 定位）：

```cpp
first = scrollY() / rowH;
last  = std::min(rowCount, (scrollY() + view.h + rowH - 1) / rowH + 1);  // +1 补跨界行
```

**五步施工顺序**：

| 步骤 | 内容 | 验收 | 预估 |
|---|---|---|---|
| 1 ✅ | `Layout` 加子项访问器（`itemCount/itemWidget/itemStretch/itemSpacingAfter`）+ 新增 `GridLayout` | `build\ut\layout_test.exe` 断言 3×3 网格每个子控件矩形；gallery 加网格卡 | 半天（已完成） |
| 2 ✅ | `TableModel` 纯虚 + `VectorTableModel`（不碰渲染） | `table_model_test.exe`：越界保护、`cellChanged` 触发次数与参数、空表不崩 | 半天（已完成） |
| 3 ✅ | **`TableView` 纯虚拟化**（固定行高、纵向滚动、单行选择、默认委托） | 5 万行 × 6 列滚动不掉帧，常驻控件 0；bench 加场景实测光栅耗时并回填本表 | 1–1.5 天（已完成） |
| 4 ✅ | 表头、列宽拖拽、横向滚动、框选 | 排序交给 Model（View 只发信号）；拖列宽相邻列不抖；滚到尽头不越界 | 1.5 天（已完成） |
| 5 ✅ | 单元格编辑 + 自动换行 + 查找/替换 + 值集合筛选（`FilterTableModel` 代理） | 编辑态才建 1 个 `LineEdit`、点别处自动提交；16 组单测全绿；gallery/bench 换 1000 万行 | 1 天（已完成） |

**第 1 步的落地形态**（已实现，供第 3 步直接调用）：

```cpp
// 盒式布局：只读遍历，不变式 pos(i+1) = pos(i) + extent(i) + itemSpacingAfter(i)
int itemCount() const;
Widget* itemWidget(int i) const;      // 间距项返回 nullptr
int itemStretch(int i) const;
int itemSpacingAfter(int i) const;    // spacing + 紧随其后的间距项占位
bool itemIsSpacer(int i) const;
int itemFixedSize(int i) const;       // 间距项自身占位，控件项返回 0

// 网格：与盒式平行实现，共用宿主控件 / 外边距 / apply 入口
class GridLayout : public Layout {
    void addWidget(Widget* w, int row, int col, int rowSpan = 1, int colSpan = 1, int stretch = 0);
    void setColumnMode(int col, TrackMode m, int value = 0);   // Fixed | Stretch | Content
    void setRowMode(int row, TrackMode m, int value = 0);
    Rect cellRect(int row, int col) const;                      // 最近一次 apply 的结果
    int columnPos(int col) const, columnWidth(int col) const;
};
```

语义要点：

- `Fixed` 恒等于 value，内容不撑开；`Content` 取该轨道单格的 preferred（`sizeHint` 与 `minimumSize` 取大）再与 value 取大；`Stretch` 基础尺寸 = value，剩余空间按 `addWidget` 的 stretch 因子分
- 跨行列的格子所需尺寸超过跨到的轨道之和时，缺口平摊给跨到的非 Fixed 轨道；全是 Fixed 时压到最后一列
- 没有 `Stretch` 轨道时剩余空间留在右下侧；空间不足按可压缩量等比削减，压到 `minimumSize` 为止（与盒式同口径，不硬挤）
- 单测源码在 `tests/layout_test.cpp`，已在 `CMakeLists.txt` 建了 `layout_test` 目标，产物落 `build\ut\`

**第 2 步的落地形态**（数据层，不含渲染）：

```cpp
struct CellState { bool selected, hovered, focused, enabled; float hover01; };

class TableModel {                       // 纯虚，View 只认这个
    virtual int rowCount() const = 0;
    virtual int columnCount() const = 0;
    virtual std::string_view cellText(int row, int col) const;   // 默认空串
    virtual void cellPaint(int row, int col, Canvas&, const Rect&, const CellState&); // 整格接管
    virtual int cellAlign(int row, int col) const;               // 默认 Left|VCenter
    virtual std::string_view headerText(int col) const;
    Signal<> changed;                    // 整表失效
    Signal<int, int> cellChanged;        // 只脏这一格
};

class VectorTableModel : public TableModel {   // 内存实现，std::vector<std::string> 后端
    void setRowCount(int n);  void setColumnCount(int n);   // → changed
    void setHeaders(std::vector<std::string>);              // 表头数量即列数 → changed
    bool setCell(int row, int col, std::string text);       // 值真变了才发 cellChanged
    void setRow(int row, std::vector<std::string> texts);   // 逐格发，只脏变了的
    void setColumnAlign(int col, int align);                // 整列重画 → changed
    void clear();
};
```

语义约定：

- `cellText` 返 `string_view` 只在**一帧内**有效；写入会让旧视图失效（`vector` 扩容）。改数据必须先发通知、后重绘
- `setCell` 值没变就不发信号 —— 上层不用自己判重，脏区也不会被无意义地刷
- 越界（负下标、超行列）一律 `return false`，不崩、不发信号
- 接口只有"整表"和"单格"两种粒度；排序/筛选属于 Model 内部换顺序的场景，发 `changed` 即可

**第 3 步的落地形态**（虚拟化渲染，源码 `src\widgets\tableview.cpp`）：

```cpp
class TableView : public ScrollView {
    void setModel(TableModel* m);                  // 不持有，只连 changed / cellChanged
    void setRowHeight(int logicalPx);              // 逻辑像素，设备像素缓存进 rowH_
    void setColumnWidths(std::vector<int> logical);
    void selectRow(int row);  int selectedRow() const;
    Rect rowRect(int row) const, cellRect(int row, int col) const;   // 内容坐标
    int firstVisibleRow() const, lastVisibleRow() const;             // 含半截行
    int firstVisibleColumn() const, lastVisibleColumn() const;
    int paintedRows() const;      // 上一帧真画了几行
    int liveChildren() const;     // 常驻子控件数，恒 0（验收用）
    Signal<int> rowSelected, rowClicked;
};
```

语义约定：

- 行 i 的 y 恒等于 `i * rowH`，可见区间是两次除法，**5 万行和 50 行同一代价**
- 一帧只录视口里的行；`paintContent` 里按行矩形与 `view` 求交，视口外一条指令都不录
- 常驻子控件 0 —— 选中/悬停只是两个 `int`，滚动不改几何（继承 `ScrollView` 的"滚一帧只改两个整数"）
- 脏区两档：`changed` 整表、`cellChanged(row,col)` 只脏那一格，且**格子在视口外就直接丢掉**，不做无效重绘
- 行高/列宽按**逻辑像素**设置，`dp` 换算在 setter 与 `notifyStyleChanged` 里各做一次，不进帧循环
- 默认委托规则：先调 `Model::cellPaint`（可整格接管），再画非空的 `cellText`；要接管就把 `cellText` 返回空
- 键盘：↑↓ Home End PageUp/PageDown；没有选择时上下键先落到视口第一行（与 Qt 一致）
- 第 3 步**不做** `TableDelegate` 类：`cellPaint` 已经能整格接管，等真有第二个消费者（比如"进度条列"和"色块列"要各自可替换）再抽，免得先造一层没人用的间接
- 表头、列宽拖拽、横向滚动、框选都在第 4 步（已落地，见下）

**第 4 步的落地形态**（表头 / 列宽 / 横滚 / 框选，源码 `src\widgets\tableview.cpp`）：

```cpp
enum class SelectionMode { None, SingleRow, Range };
struct CellRange { int top, left, bottom, right; bool valid() const; };

void setHeaderVisible(bool);  bool headerVisible() const;   // 默认自动：Model 有任一头文字就显示
void setHeaderHeight(int logicalPx);  int headerHeight() const;   // 生效高度，隐藏时为 0
void setSortIndicator(int col, bool ascending);  void clearSortIndicator();
void selectRange(const CellRange&);  CellRange selection() const;  bool isCellSelected(int row, int col) const;
int columnIndexAt(int contentX) const;
Signal<int> headerClicked;                    // 点表头：View 只发信号，排序由 Model 换顺序后发 changed
Signal<int, int> columnResized;               // (col, 设备像素宽)，松手才发
Signal<int, int, int, int> rangeChanged;      // top,left,bottom,right
```

语义约定：

- **坐标**：表头钉在视口顶部，行内容的 y = `headerHeight() + row*rowH`（`rowTop()`）；`contentSize().h = rows*rowH + headerHeight()`；`rowIndexAt(contentY)` 先减表头高再除行高。表头画在内容坐标 `(scrollX, scrollY)` 处、**在行之后画**，才能盖住滚到它下面的行
- **表头高度**被 clamp 到 `viewport().h - 1`；`headerVisible()` 默认由 `syncHeaderAuto()` 按"Model 有没有非空 `headerText`"自动判，显式 `setHeaderVisible()` 一次后就不再自动
- **列宽拖拽**：命中区是表头内距列边界 `dp(3)` 内（`columnEdgeAt` 只认视口内的边界），按下记 `resizeStartX_/resizeStartW_`，拖动用 `applyDeviceWidth(col, resizeStartW_ + 总位移)`——**绝对量，不做 +=**，所以来回拖不会积累误差、相邻列不会抖；最小宽 `dp(24)`
- **横向滚动**：`updateScrollBars()` 在列宽/模型/样式/尺寸变化时调，规则就一条 `totalColumnWidth() > viewport().w`；`contentSize().w = max(1, viewport().w, totalColumnWidth())`，所以滚到尽头一定正好贴边
- **框选**：`anchor`（按下那格）+ `active`（拖动到那格），`selection()` 规范化成矩形；Range 模式下逐格 `fillRect(cell, selection)`，同时把行选中也设上，键盘可以接着用；Shift+方向键从锚点拉区域，无 Shift 折叠成单格
- **框选不做自动滚动**：拖出视口只夹到首/末可见行（`rowAtLocalClamped`）。真要做要在拖拽里滚 + 重算选区，先记在 §5.2
- **排序**：View 只有 `setSortIndicator` 这个"画个三角"的接口，不碰顺序。gallery 里的做法是点表头 → 重排一份数据 → 新建 Model → `setModel` → 恢复列宽与指示器，**不是**在原 Model 上逐格 `setCell`（5 万行 × 7 列会打 35 万次 `cellChanged`）

**第 5 步的落地形态**（编辑 / 换行 / 查找替换 / 筛选代理，源码 `tableview.cpp` + `filter_table_model.cpp`）：

```cpp
// 数据层新增两个虚函数：默认"只读 / 逐格比字符串"
virtual bool setCellText(int row, int col, std::string text);            // 默认 false = 只读
virtual bool rowMatches(int row, const TableFilter& f) const;

// 值集合筛选（对齐 PipeUI FilterTableWidget 的语义：每列一组值、列间 AND）
struct TableFilter {
    void setColumn(int col, std::vector<std::string> values);
    void clearColumn(int col);   void clear();
    bool empty() const;   bool accepts(std::string_view text, int col) const;
};

class FilterTableModel : public TableModel {      // 夹在 View 与源 Model 之间
    void setSource(TableModel* src);
    void setFilter(TableFilter f);  void setColumnFilter(int col, std::vector<std::string>);
    void clearFilters();
    int sourceRow(int displayRow) const;   int displayRowOf(int sourceRow) const;   // 二分
    std::vector<std::string> uniqueValues(int col, bool cascade = true) const;
};

// View 侧
void setEditable(bool);  bool beginEdit(int row, int col);  bool commitEdit();  void cancelEdit();
void setCellWrap(bool);
struct FindSpec { std::string text; int column = -1; bool matchCase = false, wholeWord = false, backwards = false; };
int findNext(const FindSpec&, int fromRow);        // 命中会自动滚动并选中，-1 = 没找到
bool replaceAt(int row, int col, const std::string& find, const std::string& with, bool matchCase);
int replaceAll(const std::string& find, const std::string& with, bool matchCase, int column = -1, int limit = 0);
Signal<int, int> editStarted;   Signal<int, int, const std::string&> editCommitted;
```

语义约定（都是踩过才知道的）：

- **编辑**：编辑态才 `new LineEdit`，几何用**内容坐标**的 `cellRect()` 摆（滚动交给 `ScrollView::childOffset`）；`ScrollView` 自己的 `paintTreeCulled` **不画子控件**，派生类必须在 `paintContent` 末尾自己调 `paintChildrenInView`。还要在 `hitTestContent` 里把编辑框的矩形交出去（默认返回 nullptr），否则点击落到 View 上 → 编辑框失焦 → 光标不闪、选区停在全高亮
- **编辑时的键盘**：焦点在 `LineEdit` 上，而 `Window` 的按键**只发给焦点控件、不沿父链冒泡**，所以 `TableView::keyPressEvent` 收不到 Esc。Esc 取消由派生出来的 `CellEditor`（`tableview.cpp` 匿名 namespace）自己接住；回车走 `returnPressed` → `commitEdit()`
- **提交**：点别的格子先 `commitEdit()`；只有文本真变了**且** `setCellText` 返回 true 才发 `editCommitted`；`setModel` 与 `changed` 到来时先 `cancelEdit()`（行号已不可信）
- **换行**：`setCellWrap(true)` 只把文字 flags 换成 `TextWordWrap`，**行高不变、超出仍按格子裁**。行高若随内容长高就破坏 `row = y / rowH` 的 O(1) 定位，与三条决策冲突；真需要就得上 `VirtualList` 那种前缀和，属于另一个工程量
- **筛选**：无筛选时 `rows_` 留空走恒等映射（不为 1000 万行留 4000 万字节索引表）；源 Model 的 `cellChanged` 必须**按行号翻译**再转发——掉出结果就 erase + `changed`，新进来才 `rescan()`
- **查找方向**：`fromRow` 先 clamp 到 `[0, rows-1]`，所以"从最后一行往后找"会先命中最后一行本身、不是绕回第 0 行；绕回只在"扫到底还没命中"时发生（单测按这个语义写）
- **替换范围**：`replaceAll` 的 `column` 传 -1 才是全列；传了具体列就只扫那一列（`column >= cols` 时会退化成扫所有列，见 §5.2）
- **编辑框跟随列宽**（v1.26）：`setColumnWidths` / `setColumnWidth` / `applyDeviceWidth` 末尾都要 `positionEditor()`。只在样式变化时摆一次，拖列宽时编辑框就停在旧宽度上
- **表头边界双击 = 自动列宽**（v1.26）：`mouseDoubleClickEvent` **开头**先判表头区（`hh > 0 && y < hh`）再判 `editable_`，否则连表头双击都被"不可编辑就 return"挡掉。`autoFitWidth(col)` = 表头（粗体）+ 可见行 `cellText` 量一遍，`kAutoFitRows = 200` 行封顶、`clamp(dp(24), kAutoFitMax = 480)`，排序时再留 `dp(14)` 给指示三角。量字走 `measureTextStandalone`，不依赖画布
- **窄列换行**（v1.26）：`paintRow` 的内边距要夹一遍 `cellPad = min(padX, max(0, (w - dp(4)) / 2))`。列窄到 `w - 2*padX <= 0` 时 `drawText` 拿到 `maxWidth <= 0`，`layoutText` 的 `wrap && maxWidth > 0` 门槛直接判"不换行"。`LineEdit::innerPadding()` 是同一个坑，同样夹
- **编辑器换行**（v1.26）：`LineEdit` 有 `setWrap(bool)` / `setInnerPadding(int)` / `lineCount()`。`TableView::beginEdit` 建框时把 `kCellPadX` 和 `wrap_` 传下去，`setCellWrap` 若正在编辑要同步 `editor_->setWrap()`。换行模式才启用 Up/Down（`moveLine`）和行首/行尾的 Home/End；空文本与占位仍走单行路径，为的是保住像素回归

**1000 万行怎么放的**：`VectorTableModel` 存不下（1000 万 × 7 个 `std::string` ≈ 2 GB 起步，建表十几秒）。gallery 与 bench 都改用"现算 Model"：一行都不存，`cellText` 现拼进一个复用 `std::string`，只把**被编辑过的格子**记进 `unordered_map`。这是 NakedUI 里第一个真正验证"数据可以从别处算出来"的 Model。

**第 1 步当初为什么是前置条件**：`layout.h` 的 `items_` 是 private，原来只有 `addWidget/clear`，委托算列布局绕不过去。访问器已经补上，这条不再阻塞。

Table 的取舍（已定）：

| 议题 | 决定 | 理由 |
|---|---|---|
| `cellText` 返 `string_view` | 采用 | 避免每帧每格堆分配；代价是 Model 必须持有真实存储且改数据先通知 |
| 脏区粒度 | 选中/悬停按行、`cellChanged` 按格 | 选中/悬停只影响 1–2 行，一次刷新 < 3 万像素；单格变化没必要连整行重录 |
| 冻结列 | **不做**，留 `firstVisibleColumn()` | 打破"视口是一个矩形、按 clip 顺序推进"的前提，要改多裁剪区 |
| 排序/筛选 | 放 Model | View 做排序就得自己持顺序数组，跟数据源脱节 |
| 斑马纹 | 默认关闭 | 等级库编辑器明确要求不要隔行上色 |
| 与 `VirtualList` 关系 | 平行实现，不继承 | 一个是"行是控件"、一个是"行是数据"，硬合并两边都复杂 |
| 自动换行 | 行高不变，超出裁掉 | 保 O(1) 定位；变高要前缀和，属于另一套（§5.2） |
| 筛选 | 代理 Model + 值集合 | View 一行不改，源 Model 也不用改存储；代价是重扫 O(源行数) |
| 筛选的筛选项 | 由调用方给（`ComboBox` / 代码） | 没有浮层勾选列表的基础设施，先不做漏斗弹层（PipeUI 那边是 Qt 的 QMenu） |
| 查找/替换 | 放在 `TableView` 上 | 需要访问"逐列 `cellText` + 选中 + 滚动"三件事，放 Model 反而绕 |
| 编辑控件 | 只支持 `LineEdit` | 下拉/日期等编辑器等真有需求再抽象成工厂，不预设 `QItemDelegate` 那一套 |
| 自动列宽取数范围 | 表头 + 可见 200 行，上限 480dp | 全 1000 万行扫一遍要按"查找一格 437 ms × 7 列"算，双击等不起；200 行已能反映内容宽度。代价见 §5.2 |
| 编辑框换行 | 跟 `setCellWrap` 走，不独立开关 | 单元格换行了编辑框不换，文字立刻两副样子；行高不变的约束两边一致 |

### 5.2 其他债务

| 优先级 | 项 | 说明 |
|---|---|---|
| P1 | **Win11 Snap Layouts 丢失** | v1.14 把窗口按钮迁到客户区后，悬停最大化不再弹贴边面板。要恢复得自己实现 |
| P1 | **菜单没有真投影** | v1.16 放弃外投影改"背景层次 + 1px 边框"。做真投影要先解决"控件矩形即脏区"与外扩绘制的冲突 |
| P2 | **字体 gamma** | 深底浅字偏灰，是否再提一档未定 |
| P2 | **表格框选拖出视口不自动滚动** | 目前夹到首/末可见行（`rowAtLocalClamped`）。要做就得在拖拽里滚 + 重算选区，并解决"选区在视口外时怎么画" |
| P2 | **位图倒排索引（可选优化）** | 值集合索引已常驻（v1.32），但**重扫本身仍是 O(源行数)**：104 万行 16–24 ms、1000 万行 155 ms。低基数列（≤32 值）建位图倒排能把查询压到 1 ms 级，高基数列不建 |
| P2 | **查找仍是 O(行数)** | `findNext` 逐行 `cellText` 比串，1000 万行 437 ms、104 万行 36–43 ms。排序已有算法层与 key 预抽取（109 ms / 104 万行），查找还没有对应的列索引 |
| P2 | **自动行高在超限行数下是"量到才准"** | ≤ `autoRowHeightLimit`（默认 5000）全量算前缀和；超了走懒量，只保证视口附近的行高准确，滚动时逐段补量。全表精确行高 = 全表量一遍文字，1M 行几十秒，不做 |
| P2 | **`replaceAll` 的列号越界会退化成全列** | `column >= cols` 时 `c != column` 恒真、条件失效，于是扫所有列（不影响正确性，只多干一倍活） |
| P3 | **编辑只支持 `LineEdit`** | 下拉/日期/数值校验等编辑器没有抽象层，需要时再加工厂（`TableDelegate` 那条线的邻居） |
| P2 | **自动列宽只量可见 200 行** | `kAutoFitRows`。行宽分布不均时可能偏窄；要做准得按列采样或建"最大宽度"索引。v1.32 已把格内部件的叶子外接矩形算进去，但取样范围没变 |
| P3 | **自动列宽没做行缓存** | 每次双击都重量 200 行（0.6 ms / 7 列，实测不痛）；要连点几十次才有必要缓存 |
| P2 | **布局动画** | tween 有了，布局变化还没接动画 |
| P2 | **焦点链（Tab 顺序）** | 目前是简单顺序，没做完整的 Tab 循环与无障碍 |
| P3 | **Android 后端** | `NativeActivity` + `ANativeWindow`，内核不动，只需新后端 |
| — | gallery 调试残留 | "项目"/"设置"按钮的点击计数器（`win->setTitle()`）可以删 |

### 5.3 明确不做

已经拍过板，不要再提：

- QML / 声明式 UI
- 运行时样式表解析（QSS / CSS 变量）
- 属性名字符串动画
- 每帧重算样式
- 把控件做成"模板"而不先讲架构
- 嵌入 Qt 或宿主驱动
- 像素级跨平台一致（各平台用各自原生字体与度量）

---

## 六、硬约定

1. **内核不许出现平台头文件**。`src/core`、`src/raster`、`src/text`、`include/nakedui` 里不能有 `windows.h`。
2. **颜色一律预乘 alpha**。用 `Color` 提供的接口，不要手工拆通道再拼。
3. **`dp()` 只在录制阶段用一次**。`Canvas` 的 `strokeRect/strokeRoundRect/strokeEllipse/drawLine` 的 `width` **已经是设备像素**，内部不再乘 `dp`；控件层统一走 `visualStroke(c, n)`（向下取整、保底 1px）。
4. **样式函数不读控件状态**。`paintButtonVisual` 这类自由函数内部不能调 `theme()` / `isEnabled()` / `hasFocus()`，一切经参数进来。破了这条，脱树调用（表格委托靠它）就拿不到真状态。
5. **改完必须零告警**。`-Wall -Wextra -Wno-unused-parameter`，一个都不能留。
6. **样式不写死在控件里**。颜色、圆角、线宽全部来自 `Theme` token；控件只读不定义。

---

## 七、质量基线

每次改动都要跑：

```powershell
cd D:\QtProject\NakedUI
pwsh -NoProfile -File build.ps1
& .\build\nakedui_bench.exe --verify   # 期望 0 / 8294400 px differ (0.0000%), max delta = 0
& .\build\ut\undo_test.exe             # 以下十个都期望 fails=0
& .\build\ut\layout_test.exe
& .\build\ut\table_model_test.exe
& .\build\ut\scroll_test.exe
& .\build\ut\table_view_test.exe
& .\build\ut\tabwidget_test.exe
& .\build\ut\progressbar_test.exe
& .\build\ut\switch_test.exe
& .\build\ut\spinbox_test.exe
& .\build\ut\splitter_test.exe
```

全部都必须过。任何一条变红说明渲染路径或数据层被改坏了。

视觉类改动另外用 gallery 截图比对，**别只信肉眼**：

1. `Add-Type` 声明 `user32` 的 `SetWindowPos` / `SetForegroundWindow`，**并且先 `SetProcessDpiAwarenessContext(-4)`**
2. 置顶并等 ≥1s（少于这个时间截到的是旧帧）
3. `Graphics.CopyFromScreen` 存图
4. `Clone` + `NearestNeighbor` 放大 8–12 倍看细节
5. `GetPixel` 读具体 RGB 值

只看放大的图不看像素值，很容易被抗锯齿骗过去 —— 这个坑踩过。

**v1.35 又踩了三个截图坑，全是假象**：

- 截图进程不声明 DPI 感知 → `GetWindowRect` 拿到虚拟化坐标（125% 下比真实小 0.8 倍）→ 只截到窗口左上角。本次"滚动条一条都看不见"查了很久，实际是**右边缘 356px 和底边 229px 根本没截进来**
- `Get-Process gallery | Select-Object -First 1` 可能拿到残留僵尸（`MainWindowHandle == 0`）→ `GetWindowRect` 全 0。要按 `MainWindowHandle -ne 0` 过滤再按 `StartTime` 取最新
- 光标原地不动不会产生 `WM_MOUSEMOVE`，`SetCursorPos` 到当前位置等于没动；测悬停必须"移过去 → 移开 2–3px → 再移回"
- 窗口要摆在屏内（如 2048 宽屏上 x=120、宽 1778 刚好），否则右边缘在屏幕外，悬停根本落不上去

**v1.36 验证交互时又踩到一个坑**：要测"点击 + 打字"，`PostMessage(WM_LBUTTONDOWN)` 给的客户区坐标在**无边框窗口 + 125% DPI** 下会落偏（标题栏是画在客户区里的，你按窗口矩形算出来的 y 其实对不上），结果是"点在表格上、回车落在别处"。真机点击要用 `SetCursorPos` + `mouse_event`，键盘用 `keybd_event`，并且**每次重启 gallery 后的第一次点击可能只用于激活窗口**——先点一下空白处，再点目标控件。

---

## 八、已知坑

| 坑 | 现象 | 根因 |
|---|---|---|
| `WS_POPUP` 拿不到动画与阴影 | 窗口无动画、无阴影 | 必须 `WS_OVERLAPPEDWINDOW + WS_CLIPCHILDREN` |
| `WM_NCCALCSIZE` 放行 | 客户区外多一圈边框 | 非最大化直接 `return 0`，最大化用 `MONITORINFO.rcWork` |
| `WM_NCACTIVATE` 不传 `lParam=-1` | 每次激活重画非客户区 | 必须传 -1 |
| DWM 边框盖最外圈 | 自绘描边整条看不见 | `DWMWA_VISIBLE_FRAME_BORDER_THICKNESS` 被 clamp 到 1 **逻辑** px，要内缩 `round(scaleFactor())` |
| 描边宽度乘两次 DPI | 4K 屏上边框粗一倍 | 调用方和 Canvas 内部各乘一次 `dp`，150% 下 `round(1.5)=2` |
| 双击吞点 | 连点丢一部分 | `CS_DBLCLKS` 让第二次按下变 `WM_LBUTTONDBLCLK`，无人接受就丢；内核有"退化成一次 Press"的兜底，控件别把这个兜底吞掉 |
| 诊断代码放错位置 | 误判"命令没生效" | 放在背景填充之前会被整窗覆盖 |
| 边框比底色暗 | 按下态四边出暗线 | 底色提亮后固定边框相对反转，要让边框跟底色混合 |
| 圆角切口没描边 | 窗口四角断线 | 四条直角 `fillRect` 各断一截，要用圆角环 |
| 外部投影与脏区冲突 | 阴影单侧漏画 | "控件矩形即脏区"模型下，外扩绘制要三套坐标（裁剪/脏区/tile）逐像素对齐，代价极高 |
| `mapToGlobal` 与 `childOffset` 符号 | 滚动后的控件菜单/气泡飘出 2×滚动量 | `mapToGlobal` 里写成 `r -= off`，而绘制用的是 `translate(-scroll)`、`windowRect` 用的是 `p += off`；统一为 `+=` |
| 内容宽度超过"视口减滚动条" | 纵向滚动时还能横向蹭 10px（Shift+滚轮） | `ScrollArea` 的视口按滚动条宽度预留，内容最小宽度若更大就横向溢出；`hbar` 默认关，只是看不见滚动条 |
| `TableView` 列宽总和超过视口 | 第 3 步：最右一列被直接裁掉，没有横向滚动条 | 当时 `hbar` 关着，`contentSize().w` 虽取 `max(视口, 列宽和)` 但滚不到右边。**第 4 步已修**：`updateScrollBars()` 按 `totalColumnWidth() > viewport().w` 自动开关 |
| 表格最后一列右侧没竖线 | 表格看起来"没封口" | 网格线只画相邻列之间；外框留给表头阶段一起画（第 4 步仍在） |
| 每帧在格子里 `setFont` | 文本指令不成批，录制变慢 | `setFont` 会打断文本分批；`paintContent` 里一帧设一次，格子内只 `drawText` |
| `Rect::adjusted(l,t,r,b)` 传负数 | 右内边距完全不生效，右对齐数字直接贴到列边界（"100.0已入库"） | 四个参数是**往里缩**的量，右边也必须传 `+padX`；传 `-padX` 等于把矩形向右扩了 `padX`。`lineedit.cpp:197`、`combobox.cpp:74` 是同样写法，属存量问题，改它们要另做视觉核对 |
| 表头钉在视口顶 | 行 y 少减个表头高 → 第一行被表头盖住；`contentSize().h` 不含表头高 → 末行滚不出来 | 行内容 y = `headerHeight() + row*rowH`；`contentSize().h = rows*rowH + headerHeight()`；点击坐标统一走 `rowAtLocal()` |
| 在"已到底"的位置测滚动耗时 | 每帧 `scrollBy` 都被 clamp 回原地，量到的是"同一帧重复画"（0.097 ms），比真滚（0.230 ms）便宜一半 | 验收循环必须从中间起滚，并打印 `scrollY` 前后值确认它真的动了 |
| `ScrollView` 派生类以为自己会画子控件 | 编辑态的 `LineEdit` 完全不出现（键盘光标在闪、屏幕上啥也没有） | `ScrollView::paintTreeCulled` **只画自己的 `paintContent`**，不遍历子控件；派生类必须在 `paintContent` 末尾自己 `paintChildrenInView(c, view, nullptr)` |
| 派生 `ScrollView` 忘了覆写 `hitTestContent` | 编辑框能画出来、光标也闪，但点一下就"死"：光标不闪、文本还停在全高亮 | `hitTestContent` 默认返回 nullptr（那是给虚拟列表的），点击会落到 View 上、View 抢走焦点。要把编辑框矩形交出去 |
| 以为键盘会像鼠标那样冒泡 | 编辑中按 Esc 没反应（焦点在 `LineEdit` 上，`Window::frameKey` 只调焦点控件的 `keyPressEvent`，不沿父链传） | 子控件自己接住并用信号/回调通知父控件；`TableView` 为此专门派生了 `CellEditor` |
| 双击进编辑顺手 `selectAll()` | 一进编辑整格文字全蓝，用户以为选中了就要被覆盖 | 双击应当"光标落在点到那个字之间"：把这次按下转给编辑框，让它自己算落点；`selectAll` 只留给 F2 / 回车 |
| 编辑框按控件坐标摆 | 一滚动编辑框就跟内容错位 | 摆的是**内容坐标**的 `cellRect()`，滚动由 `childOffset()` 统一平移；样式变了要 `positionEditor()` 重摆一次 |
| 想当然认为"覆写 `rowMatches` 就能把筛选压到毫秒" | 注释里写了"1000 万行 30 ms 级"，实测 155 ms，覆写只比默认快 7% | 成本在"逐行判定 1000 万次 + 250 万行结果表"上，不在拼不拼字符串；写性能注释前先跑 bench |
| 查找也以为能靠虚拟化变快 | 1000 万行找一格 437 ms | 虚拟化只省"画"，不省"扫"。查找天然 O(行数)，要么如实报耗时，要么先建索引 |
| 控件析构时不清 `Window` 的焦点/抓取 | **双击进编辑后再点别处直接闪退**（`0xC0000005`，`setFocusWidget` 里 `old->focusOutEvent()` 打在已释放对象上） | `~Widget` 只摘树，`Window::focus_ / mouseGrab_ / hover_` 还指着它。而且 `destroyEditor` 是 `releaseChild(e); delete e;`，`releaseChild` 先把 `parent_` 置空 → `~Widget` 里 `window()` 返回 nullptr，兜底也兜不住。修法：`Window::forgetWidget(w)`（判子树、只清指针、不调事件防重入），`~Widget` 和 `releaseChild` **两处**都要调 |
| 列窄到内边距吃满 | 列拖得比两边内边距还窄，文字不换行、直接没了 | `drawText` 的 `maxWidth <= 0` → `layoutText` 的 `wrap && maxWidth > 0` 不成立，整段当"不换行"画。内边距必须夹：`min(padX, max(0, (w - dp(4)) / 2))` |
| 单测没有字体引擎 | `LineEdit` 的换行/自动列宽这类"要量字宽"的逻辑，测试里一条断言都过不了或者始终走 early-return | `measure()` 拿不到 `FontEngine` 就直接返回空度量。单测开头 `setFontEngine(&stub)`，桩引擎给固定字宽/行高（`table_view_test.cpp` 的 `StubFontEngine`：每字 10px、行高 16、ascent 12、`outline` 返回 false） |
| 双击表头也走"不可编辑就 return" | 表头列边界双击没反应 | `mouseDoubleClickEvent` 第一行是 `if (!editable_) return false;`，表头逻辑必须放在它**前面** |
| 只在样式变化时摆编辑框 | 拖列宽时编辑框宽度不动（最后一列尤其明显） | `positionEditor()` 要在所有改列宽/改宽度的入口都调：`setColumnWidths`、`setColumnWidth`、`applyDeviceWidth` |
| 筛选代理漏转新虚函数 | 一开筛选，格内部件（勾选/按钮）整列消失，行数却对 | `FilterTableModel` 是 View 眼里的 Model，必须逐条转发 `cellLayout` / `cellPartActivated`。加任何新 `TableModel` 虚函数，**先想代理转发了吗** |
| 命中反查行号 | 拖完列宽或滚动后点不中部件 | 命中禁止"反查"，行列号只能由 `rowAtLocal` / `columnIndexAt` 现算；布局树每帧按当前列宽重建，绝不缓存 |
| 把筛选面板画在 `paintContent` 里 | 面板跟着滚动漂、或者被视口/格子裁剪矩形切掉 | 面板必须是**宿主窗口的 overlay 子控件**（`Window::addOverlay` + `placeOverlay` + `DismissOnOutsideClick`），画布坐标 ≠ 视口坐标，这一层不能糊 |
| 表头漏斗与列边界判定的先后 | 点漏斗却拉出一根拖列宽的线 | 漏斗区要**故意和列边界容差错开**，命中优先级写死：漏斗 > 列边界(±2dp) > 点列排序 |
| 程序里 `setCurrentIndex` 当作会发信号 | 点漏斗改了状态，筛选却没生效；下次点又对不上 | 不保证发 `currentIndexChanged`。两个入口（下拉框 / 漏斗）必须调同一个函数，并用"已应用值"挡重复 |
| 列宽合计 × 缩放 > 视口 | 最后一列（操作列）被竖滚动条压掉一半，里面的按钮点不到 | 演示表的列宽要按 `dp` 缩放后的设备像素算总量，留出滚动条宽度；否则不是 bug，是"真看不见" |
| 单测里表头高度是 0 | 点表头的用例全部落到第 0 行 | `headerVisible` 由"模型有没有表头文字"推导：测试模型要先 `setHeaders({...})`，否则 `headerHeight()==0` |
| 用 `PostMessage` 直接发 `WM_LBUTTONDOWN` | 点击像没反应（打点一行都不出） | 平台层按下前先靠 `WM_MOUSEMOVE` 建立 hover/路由，脚本里必须先发一次 move（`table_actions_shot.ps1` 的 `click` 就是这么做的） |
| `TextEllipsis` 只是个"标记" | 表头"数量 ↑"里箭头压在字上、窄列的 `DN200` 越过竖线到隔壁列——`TextEllipsis` 从 v1.5 起就写在标志里，光栅端**从来没实现过** | `emitText` 必须按 `rect.w` 真裁：留 `…` 的宽、从尾部丢字形、补省略号；再叠一层 `TextClip`（`p.clip ∩ cmd.rect`）兜住半像素 |
| 把 `TextClip` 设成默认行为 | `LineEdit` 的滚动文本整段消失 | 它故意传 `w=1` 的矩形当"不限宽"画；硬裁剪必须做成显式标志 |
| 表头图标按列宽"降级" | 80dp 的"数量"列漏斗直接没了、100dp 的"单价"列一排上序箭头也没了 —— 用户看到的是"按钮会自己消失" | 图标位置定死、**永不隐藏**，文字让位、让不开就压在图标下面；宽度只决定"字躲不躲"，不决定"图标画不画" |
| 折线拼箭头 | 竖杆和两条斜线接缝断开，看着"歪、不是一体"，`r.w/2` 的奇偶还会让它偏一格 | 图标一律走 `iconGeometry`（描边转填充 → 一次 `fillPath`，几何按尺寸缓存），别再用 `drawLine` 手搓小图标 |
| 按"词"折行 | `DN150×100` 这类词比整行还宽时永远放不下，直接溢出格子 | 单元宽度 > 行宽就退化成**逐字符**断行（`layoutText` 与 `LineEdit::measure` 各一份，规则要一致） |
| 末列铺满的增量累加 | 窗口每 resize 一次末列就宽一截 | 增量记在 `lastStretch_`，`syncMetrics` / `applyDeviceWidth` / 重排前先 `clearLastStretch()` 收回去，再按当前视口重算 |
| 行底色/网格线画满 `rowRect` | 列宽合计比视口窄时，右边一大片空白里还有网格线（"像多了几个空格子"） | `paintRow` / `paintHeader` 的底色与底线一律只画到 `totalColumnWidth()` |
| 部件格也能双击编辑 | 输入框盖上去，勾选框/按钮既看不见也点不到 | `beginEdit()` 先 `buildCellLayout()`，非空直接返回 false |
| 私有辅助函数与公有 getter 同名 | `void stretchLastColumn()` 与 `bool stretchLastColumn() const` 构成重载，非 const 对象调到 void 那个，单测编译不过 | 动作型函数带 `apply` 前缀（`applyLastColumnStretch`），getter 保持原名 |
| `check()` 里塞带副作用的表达式 | 单测打印 `idle` 却是 PASS：`v.beginEdit(...)` 和 `v.isEditing()` 都在参数里，求值顺序不定 | 先把结果存变量，再断言 |
| 用 `PostMessage(WM_MOUSEMOVE)` 测 hover | 截图上"什么反应都没有"，以为 hover 逻辑坏了 | 合成 move 到不了悬停链路；要真 hover 就 `SetCursorPos` 挪两跳（先偏 3px 再落点），`hover_shot.ps1` 就是这么干的 |
| `Rect::adjusted()` 的 r/b 传负数 | `LineEdit` 的编辑框文字右端一直溢出、被自己的裁剪切掉半行：`adjusted(pad, 0, -pad, 0)` 不会变窄，只是把 x 右移了 pad、宽度原样 | `adjusted(l, t, r, b)` 的 r/b 是"从右/下边往里收"的**正数**，收两边就写 `adjusted(pad, 0, pad, 0)`。同族错误一次清干净：`combobox.cpp` hover 行、`widget.cpp` 的 `update()` 脏矩形外扩、`window.cpp` 的 `addOverlay/closeOverlay`、`tooltip.cpp` 的气泡与文字区——**负数外扩 = 整块矩形平移，不是放大** |
| 空 `std::vector` 同时表示"不筛"和"一个值都不许" | 筛选面板里把勾全取消，表格一行不少（还以为面板没接上） | 加 `TableFilter::none`（`columnBlocked/setColumnNone`），`empty()`/`accepts()`/`rowMatches()` 三处都要认；`rowMatches` 里 **blocked 必须先于 `columns[c].empty()` 判** |
| 同一语义有第二份实现 | 修好 `TableModel::rowMatches()` 仍然没反应 —— gallery 的算术版 `rowMatches` 里还留着同一段 `empty() → continue` | 覆写性能版逻辑时，把语义和原实现**逐条对齐**；本次给 `table_model_test.cpp` 补了 §9 单测，覆盖 none → 0 行 → 恢复 |
| 带前后缀的输入框按落点摆光标 | 点进 `SpinBox` 打字毫无反应、回车又弹回原值 | 光标可能落在后缀里，打出 `"120 mm9"` 这种整串非法的文本；提交只能整串退回。`SpinBox` 的 `clickHook` 在按点摆好光标后**重设选区为数字段**（前缀后缀保留），敲一下就替换 |
| 单测直接喂 `editor()->keyPressEvent` | 单测全绿、真机点了打字没反应 | 这条路绕过了"光标落在哪 / 焦点在谁身上 / 窗口怎么派发"，只覆盖了控件内部逻辑。交互类控件必须补一次真机点按（`mouse_event` + `keybd_event`） |
| `Splitter::normalize()` 用 `sizes_.size() != n` 判空 | 所有 pane 宽 0、`handleRect` 全 0，23 条断言全红 | `addWidget` 时尺寸被算成 `{0,0}`，长度已经等于 n，"没初始化"判断失效。改判 `weights_.size() != n` |
| 暗色主题上按 WCAG 对比度二选一取文字色 | CheckBox/RadioButton 勾选后标记是**黑的**，蓝底黑勾像没选中 | `readableOn(bg, minWhiteContrast=2.0f)` 改**白优先**：白字 ≥2:1 就用白，只有浅黄/浅青这类亮底才退黑；`setAccent` 与勾选样式共用这一条 |
| 末列铺满 + 页面最小宽度互相反馈 | gallery 页面宽度一轮轮膨胀到 2547，末列被拉到 1127px，表头漏斗跑到窗口外（看着像"漏斗没画"） | `applyLastColumnStretch` 把差值全给末列 → 表格 `minimumSizeHint` 变大 → 页面变宽 → 再铺满。演示页 `setStretchLastColumn(false)` 规避；**库层正解**：`TableView::minimumSizeHint()` 返回"未铺满的逻辑总宽" |
| `PostMessage` 送的是 DIP 坐标，截图是物理像素 | 125% 缩放下"点不中格内部件、点了勾选框却选中第 3 行" | 脚本里 `CX = (x - clientOffsetX) / scale`、`CY` 同理（偏移 7,7、scale 1.25）；hover 还得用真 `SetCursorPos`，合成 mousemove 到不了悬停链路 |
| 调用方自己维护排序状态 | 表头点了只有两态（降序 / 取消），第三次点永远回不到升序 | gallery 里残留的 `headerClicked` 处理器在 View 清掉排序后又把指示器设回去。**排序状态的唯一出口是 `sortChanged`**，调用方只管显示 |
| 想靠"物理搬行"实现取消排序 | 三态里的 `None` 无路可回（原顺序已经丢了） | 改成"物理行 + `order_` 置换表"，`phys(row)` 做映射；`None` 清空 `order_` 即回导入顺序。`setRowCount/clear` 也要清 |
| `SmartComparator` 当通用比较器 | 半列 `10`、半列 `DN80` 时排序结果不稳定（比较不满足传递性，属未定义行为） | 排整列前先用 `columnLooksNumeric()` 定"这列按数值还是按文本"，一列只允许一套序 |
| 排序时每次比较都回调 Model 拼串 | 104 万行排序慢到不可用（几千万次堆分配） | 进算法前把 key 抽成 `string_view` / `double` 存数组，之后只比 key；相等按行号兜底保证可复现 |
| `onModelChanged()` 无条件重建列宽 | 排序或改筛选之后，横向铺满"偶尔"没了（右侧留一条空白） | `changed` 是排序/筛选也会发的；只在 `columnCount() != metricsCols_` 时才 `syncMetrics() + applyColumnStretch()` |
| 拖列宽时重排所有列 | 拖的是右边界，左边几列跟着变，分割线追不上鼠标 | 按下即 `freezeColumnStretch()` 把铺满增量烘进 `widths_` 并冻结铺满；拖动走 `applySplitResize()` 左加右减、总和不变，松手解冻再补一次铺满 |
| 只在滚动时才量行高 | "调完列宽行高不对，滚一下就好了" | 那是滚动回调里的补量把状态补上了。所有改列宽入口（含拖拽中每一帧）都要 `recomputeRowHeights()`，`lazyWidths_` 一变就整批重算 |
| 自动列宽只量 `cellText` | 有按钮/徽标的列双击后还是太窄，部件被压成一团 | 表内部件的**叶子节点外接矩形**也要量（给 `dp(4000)` 可用宽得到"固有宽"）；容器节点跳过，否则每列都被顶到上限 |
| 值索引跟着筛选/排序作废 | 每点一次漏斗都重建索引，第一次打开面板明显卡一下 | 索引常驻、按列懒建，只有**行数变化**（或显式 `invalidateValueIndex()`）才失效 |
| 浮层滚动条仍去扣视口 | 开了浮层，内容区还是窄了一条，横条出现/消失时视口高度来回跳 | `viewport()` 在浮层模式**不扣**滚动条；`layoutBars()` 的 `always=true`，无可滚范围时滑块撑满滑轨，别让它忽隐忽现 |
| 用"下标变了"判断选中项变了 | 删掉当前标签页时（首个或末个）界面停在新页上，但 `currentChanged` 一次都没发，外面的标题/状态对不上 | 删前记 `oldPage = pageAt(oldCurrent)`，删后按"下标或页面任一变了"发信号。凡是"删一个元素导致下标可能不变"的容器（列表、栈、标签页）都有这个坑 |
| 卡片页脚/状态文字排在 `addStretch(1)` 之后 | gallery 里那行字根本看不见（内容总宽超过窗口宽，被推到可视区外） | 内容比窗口宽时，任何"贴右"的元素都会跑出去；要贴左就排在 stretch 前面，别依赖"窗口够宽" |
| `sizeHint` 按"当前值"量文字 | 进度从 9% 走到 10% 时宽度变一截，外层布局跟着重排，整条进度条左右抖一下 | 尺寸提示按**最宽那一档**预留（进度条固定按 `100%` 量），当前值只影响绘制，不影响尺寸 |
| 父控件画焦点环、焦点在子控件上 | 点进去没有焦点框，鼠标移开才补上（`SpinBox` 实测） | 焦点变化只把子控件标脏。子控件的 `focusInEvent/focusOutEvent` 要 `parent()->update()` |
| 复用上一帧量的局部坐标 | 点"表头漏斗"命中上方的搜索框，误判成"点漏斗选中了行" | 页面一滚，卡片在窗口里的位置整段位移。**每次点击/悬停前从当帧截图重新量坐标**，别信历史数字 |
| 输入型控件的状态用 `setXxx` 也发信号 | 回填数据时触发一串业务回调，形成"设值→回调→再设值"的环 | 程序入口静默落位（`setChecked` / `setValue`），只有用户路径（`toggle` / 点击 / `Space`）才发信号 |
| 布局缓存只比宽度 | `Toolbar::setItemHeight(44)` 或切到 `TextUnderIcon` 后文字被底板切掉一截（y 与项高没重算） | 缓存键带上高度：`cachedWidth_ + cachedHeight_` 两个都记，任一变化才重排 |
| 溢出按钮的宽度后预留 | 窄容器里「»」压在最后一项上面，或者最后一项半截露在外面 | 顺序只有一种：先按"全放得下"排 → 放不下才把 `overflowWidth` 预留出来重排 → 从末尾往前丢（先丢 Spacer） |
| 想靠 `setFixedSize` 让工具条溢出 | 垂直布局照样把工具条拉满，永远看不到「»」 | `sizeHint()` 报"全放得下的宽"（`QToolBar` 也是），要溢出必须由外部布局限宽（`GridLayout::setColumnWidth`） |
| 菜单锚点用整个控件 | 1600 宽的工具条点「导出」，菜单弹到条的最左端 | `Menu::popupAt(owner, anchorRect, ...)` 收的是一块**窗口客户区矩形**，用 `itemRect(i)` / `overflowRect()` 拼 |
| 以为 tooltip 会跟着条目换 | 同一条工具条里只有第一项弹提示，后面几项都静默 | `Window::scheduleToolTip()` 只在命中控件变化时排气泡；条目换项要叫 `window()->refreshToolTip()` |
| 鼠标点过再按方向键看不到焦点环 | 焦点环只在 `focusVisible()` 时画，而鼠标路径把标志压成 false | 键盘导航键一进来就 `setFocusVisible(true)`（`QWidget` 的 focus reason 语义） |
| `GetWindowRect` 当可视区用 | 截图里右侧内容"被裁掉"，误判成溢出按钮丢失 | 窗口比屏幕可视区宽时截不到右边。截图前先 `SetWindowPos` 归位 + resize（`winshot.ps1` 就是干这个的） |
| 工具条换行但永远不换 | 只打开 `setWrapEnabled(true)`，外层仍给一行高，`rowsFit` 恒为 1，看着像开关没生效 | 换行靠**高度**：`setPreferredRows(n)` 把 `sizeHint().h` 报到 n 行，或由外层布局直接给足够高；`rows()` 可以自查实际用了几行 |
| 换行时把「»」当成单行的位置 | 「»」跑到第一行右端、与第二行内容错位 | 溢出按钮贴**被截断那一行**的末端：`rowOrigin = start + lastRow*(crossItem+gap)`，`lastRow` 取所有可见项里最大行号 |
| 换行时弹性空白按整块算 | 中间行出现一段莫名的空档（那行本来被下一项顶满，余量应为 0） | 空白只吃**它所在那一行**的剩余宽度：先按行分组，再逐行算 `leftover` |

---

## 九、代码地图

```
src/
├── core/        控件树、布局、事件、样式、主题、窗口、信号槽
│   ├── widget.cpp      控件树 / 坐标系 / 事件分发 / 绘制遍历
│   ├── window.cpp      无边框窗口外壳 + framePaint
│   ├── theme.cpp       darkModern / darkIndustrial
│   ├── style.cpp       token → ButtonStyle 等结构
│   ├── layout.cpp      盒式布局
│   ├── table_model.cpp         VectorTableModel（vector<string> 后端）+ CellLayout 协议实现
│   ├── sort.cpp                比较器 + 8 种排序算法 + sortRowsByColumn（key 预抽取）
│   └── filter_table_model.cpp  值集合筛选代理（行号映射 + 重扫 + 常驻值索引）
├── raster/      软件光栅（引擎心脏）
│   ├── display_list_canvas.cpp   绘制指令录制
│   ├── renderer.cpp              指令 → 轮廓 → 扫描线（含 TextEllipsis / TextClip / TextJustify）
│   ├── rasterizer.cpp            扫描线填充 + 覆盖率
│   └── surface.cpp               预乘 alpha 位图
├── text/        字形获取 / 排版 / 字形缓存
├── widgets/     20 个控件 + visuals.cpp（样式函数）+ filterpanel.cpp（表头漏斗面板）
└── platform/win32/   窗口过程 / DWM / NCHITTEST / 上屏
```

| 要看什么 | 去哪 |
|---|---|
| 一个控件怎么画 | `src/widgets/visuals.cpp` |
| 控件怎么响应鼠标 | `src/core/widget.cpp` 事件分发 + 具体控件 |
| 像素怎么产生 | `src/raster/renderer.cpp` → `rasterizer.cpp` |
| 窗口为什么是这样 | `src/platform/win32/win32_backend.cpp` |
| 颜色从哪来 | `src/core/theme.cpp` + `style.cpp` |
| 图标怎么画 | `src/core/svg.cpp` + `src/widgets/*` 的 `iconGeometry` 调用 |
| 控件被删了但窗口还指着它 | `Window::forgetWidget`（`src/core/window.cpp`）+ `~Widget` / `Widget::releaseChild`（`src/core/widget.cpp`） |
| 表格编辑框 / 自动列宽 / 换行 | `src/widgets/tableview.cpp` 的 `beginEdit`、`positionEditor`、`autoFitWidth`、`paintRow`；换行的行模型在 `src/widgets/lineedit.cpp` |
| 格内部件怎么摆 / 怎么点 | 模型侧 `include/nakedui/table_model.h` 的 `CellLayout`/`CellNode`/`CellMetrics`；View 侧 `tableview.cpp` 的 `buildCellLayout`、`hitCellNode`、`paintCellLayout`、`paintCellNode`；样式复用 `visuals.cpp` 的 `paintButtonVisual`/`paintCheckVisual` |
| 表头漏斗 / 排序箭头 / 命中优先级 | `tableview.cpp` 的 `funnelRect`、`sortRect`、`filterIconAt`、`paintFunnel`、`paintSortArrow`、`paintHeader`；两枚图标都在 `src/core/icon.cpp`（`IconId::Funnel` / `ArrowUp` / `ArrowDown`），位置定死、永不因列窄而隐藏 |
| 文字为什么被裁掉了 / 为什么有省略号 | `src/raster/renderer.cpp` 的 `emitText`（`TextEllipsis` 截断 + `TextClip` 硬裁剪）、`src/text/font.cpp` 的 `layoutText`（单元超宽 → 逐字符断行） |
| 列宽不够铺满 / 右侧空白有没有线 | `src/widgets/tableview.cpp` 的 `resizeSections`（两趟：各模式定基础宽 → Stretch 平分余量 / `stretchLast_` 铺末列）、`storedWidth`、`columnUserResizable`、`paintRow` 的 `band`；旧名字 `setColumnStretch/applyColumnStretch` 只剩兼容映射 |
| 排序为什么是这个顺序 / 怎么换算法 | `src/core/sort.cpp`（`sortRowsByColumn` + 8 种算法）、`src/widgets/tableview.cpp` 的 `applyHeaderSort`（三态）、`src/core/table_model.cpp` 的 `order_` 置换表 |
| 筛选面板候选值从哪来 / 为什么点开很快 | `src/core/filter_table_model.cpp` 的 `buildValueColumn` / `ensureValueColumn` / `uniqueValues`（级联）；面板本体 `src/widgets/filterpanel.cpp` |
| 改列宽后行高怎么重算 | `tableview.cpp` 的 `recomputeRowHeights` / `rowHeightAt` / `lazyWidths_`（懒量） |
| 滚动条怎么浮在内容上 / 为什么窗口缩小还在窗口内 | `src/widgets/scrollview.cpp` 的 `barThickness` / `barReserveThickness` / `barNeeded` / `layoutBars` / `paintBar` / `syncBarReveal` / `observePointerMove` / `barZoneSteals`；`Reserved` 让边在 `viewport()`（扣 `barReserveThickness()+barMargin()`） |
| 滚动条边缘带为什么能被"隔空"感知 | `src/core/window.cpp` 的 `framePointer`（移动时沿"窗口→目标"链回调 `Widget::observePointerMove`）+ `include/nakedui/widget.h` 的默认空实现 |
| 光标压到表格右边缘为什么不跳页 | `ScrollView::childAt` / `barZoneSteals`：浮层静止 `reveal≤0.35` 不抢命中；`TableView::childAt` 再把表头段让回拖列宽 |
| 标签条怎么排宽 / 怎么命中 / 为什么标签不是控件 | `src/widgets/tabwidget.cpp` 的 `ensureWidths`（三档宽度 + 缓存）、`tabRect` / `closeRect` / `tabAt`、`paint`、`syncPages`；样式 `src/core/style.cpp` 的 `resolveTab` |
| 进度条怎么画条纹 / 为什么没有 valueChanged | `src/widgets/visuals.cpp` 的 `paintProgressVisual`（裁剪填圆角 + 45° 条纹带）、`src/widgets/progressbar.cpp` 的 `barRect` / `textRect` / `sizeHint`（按 100% 预留）、`animate`；样式 `resolveProgress` |
| 开关为什么不是 CheckBox 子类 | `src/widgets/visuals.cpp` 的 `paintSwitchVisual`（轨道插值 + 滑块位移 + 只框轨道的焦点环）、`src/widgets/switch.cpp` 的 `toggle` / `setChecked`（静默落位 + 先 cancelFor 再落值） |
| 数字输入怎么复用文本编辑 / 点进去为什么选中数字 | `src/widgets/spinbox.cpp` 的 `SpinField`（`specialKey` / `blurHook` / `clickHook`）、`SpinBox::parseText` / `commitFromText` / `refreshText` / `applyValue` / `fieldRect` / `buttonColumnRect`；`clickHook` 里 `selectRange(prefix_.size(), +digits)` |
| 分隔器为什么存份额不存像素 / 拖动怎么夹取 | `src/widgets/splitter.cpp` 的 `weights_`、`normalize`、`relayout`、`applySizes`、`handleAt`、`mouseMoveEvent` 的 `lo/hi` 夹取 |






## 4.16 功能区对 PipeUI 的逐条还原（v1.41）

- **几何全部走 `RibbonMetrics`**：`resolveRibbonMetrics(theme, style, density, showTitles, fontHeight, lineSpacing, scale)` 逐条照 PipeUI 的 `RibbonMetrics.hpp`（`tabHeight` / `largeIcon` / `largeButtonHeight` / `contentHeight` / `groupHeight` / `pageHeight` / `separatorWidth` …），`RibbonStyle` 只留颜色与字号。页签宽 `max(42, 粗体字宽 + 9*2)`、整排居中；QAT 挂在页签行最左。
- **组内按列落位**：大项独占一列垂直居中；中项一列 2 行、小项一列 3 行，行高 `contentHeight / 容量` 除满、末行吸收余量；放不下的组从末尾往前折成竖排「组名按钮」，再窄才收进「»」。
- **滚动档 = PipeUI 的 Auto 小档**：`ScrollCompact` 下所有项一律按 Small 排（图标 + 文字），所有组一行排开、不折叠；相邻两档 `forceSmall()`（滚动档 → Small）与 `largeAsSmall()`（Compact 密度 → Medium）互不复用，混用会把大项画成挤在两行里的中项。
- **滚动偏移按"可视区"算**：滚动档两侧各留一条箭头（`max(18, contentHeight/2)`），`viewportWidth_ = width - 2*(pageSidePadding + arrowW)`；`setScrollOffset` 的上限必须是 `contentWidth - viewportWidth`（用页宽会退化成 0，出现"有箭头但点不动"）。翻页箭头**按下即滚**（半屏一步），内容按可视区 `clipRect`，不会压到箭头上。
- **图标几何直接搬 PipeDraw**：`src/core/glyphs.cpp` 由 `build/gen_glyphs.py` 从 `PipeDraw/src/symboleditor/ToolIcons.cpp` 生成（91 个 Glyph），`<rect>/<circle>/<ellipse>/<polygon>` 折成等价 path，`fill="@C@"` 的实心点打 `filled` 标记后直接填、不描边。`IconId` 里语义重叠的项（Save/Undo/Redo/ZoomIn/ZoomOut/Grid）一律改用这份几何，保证功能区与 PipeDraw 长得是同一个东西。
## 4.17 功能区的"看着不像"逐条收口（v1.42）

- **页底板是卡片，不是整块铺色**：PipeUI RibbonPage::paintEvent 里 contentRadius（默认 8）+ contentSideMargin（默认 10）—— 卡片左右各留 10、圆角 8、**只描上/左/右三边**，底边不描（描了会和内容区交界出现一条细线）。RibbonStyle 里对应 contentRadius / contentSideMargin；组布局的 sidePad 也要把这块留白算进去（contentSideMargin + pageSidePadding），否则组会压在圆角上。
- **页签带与页面之间不画分隔线**：两者同底色，由卡片自己的上边框收口；再补一条就是双线。
- **按钮圆角随尺寸现算**：max(2, min(base*factor, height*hFactor))（大 1.0/0.25、中 0.72/0.16、小 0.50/0.14），底片按 
ect().adjusted(1,1,-1,-1) 内缩。
- **同列上下两行只隔 3dp**：行高先扣缝再均分（(contentHeight - 3*(cap-1))/cap），不能"每行缩 1px"，否则两行和三行的缝看起来不一样。
- **dialog launcher 只有"右下箭头"**：短箭尾 + 两条垂直短线（side = max(8, min(w,h)*0.78)、headSize = max(4.4, side*0.52)），不描方框；之前那个"斜线 + 小方块"是错的。
- **页签条右端常驻收起箭头**：RibbonBar::collapseButtonRect()（贴右沿、边长 controlSide、竖向居中），悬停有底片，展开态箭头朝上、折叠态朝下；点击 setCollapsed(!collapsed)。
- **图标按 24 viewBox 整格落位**：PipeUI 是"按 24 网格缩放直接画"，不做 ink 包围盒重居中。iconGeometry 对 glyph 图标跳过重居中（只对内置 path 保留），否则每个图标的留白被改写，一排图标看着就不齐。
- **铺满整行是宿主的责任**：RibbonBar::sizeHint().w 只报页签条宽，宿主必须用 ddWidget(bar, 1)（stretch=1）才铺满；stretch=0 时布局只给它 sizeHint 那么宽，页签仍居中、但页面区比行窄，组就会被提前折叠 —— 这不是折叠算错。
## 4.18 折叠组"回到原位"+ 真组面板（v1.43 / v1.44）

PipeUI 的 `RibbonPage::relayout` 是一趟 `for (组序) setGeometry(x, ...)`：折叠只是把这一组的宽度换成 `compactWidth`，**位置不动**。原来的实现"先把完整组摆完、再把折叠组均分到右侧"，于是折叠组全被搬到末尾，已按单趟摆放改掉。

| 项 | 口径（对 PipeUI 源码） | 位置 |
| --- | --- | --- |
| 折叠组宽度 | `max(compactGroupMinWidth, fmAdvance(title) + spacing*2 + 10)`，横排整串字宽 | `RibbonPage::foldedWidth` |
| 折叠组按钮几何 | `(x, contentTop, compactWidth, contentHeight)` —— 只占项区，不含标题行 | `RibbonPage::ensureLayout` |
| 折叠组绘制 | 横排组名居中于"项区顶 ~ 箭头上沿-2"；底部居中 14×8、2dp 圆头 chevron；hover 底片 + 组名下方短下划线；文字 alpha 0.65 / hover 0.85 | `RibbonPage::paint` |
| 图标线宽 | 24 网格约 2.4（默认 `sizePx/10`），ribbon 内三处调用同步 | `iconGeometry` |
| 滚动档箭头 | 整块按钮（`max(18, contentHeight/2)` 宽）内缩 3px 画 chevron：`halfW = min(w*0.42, h*0.62)`、`halfH = min(h*0.34, halfW*0.55)`、线宽 1.2 逻辑像素 | `RibbonPage::paint` |
| 组面板 | 不再是 chip 列表，而是"真组 + flow"：项按原档位横排、排不下换行、行高 = 内容高度、底部画组名；宽 = `clamp(组自然宽, 240, 屏宽-80)` | `RibbonGroupPanel` |

## 4.19 页底板纯色、圆角口径、QAT 下拉与命令搜索（v1.45）

- **页底板只填不描**：`RibbonStyle::pageSurface`（`resolveRibbon` 里 `Color::lerp(surface, textPrimary, 0.045)` —— 暗色抬亮一档、亮色压灰一档），`RibbonPage::paint` 只 `fillRoundRect`（`contentRadius`、左右各 `contentSideMargin`），四条边都不描线。**与 PipeUI 有意偏离**：PipeUI 描上/左/右三边，用户要求改成纯色填充，靠与内容区的明度差分区。
- **圆角用档位标称行高，不用拉伸后实际高度**：`cornerRadiusFor` 原来按按钮实际高度封顶，同一页里 3 行一列算出 ~2.5px、2 行一列算出 4px，看着大小不一。改成 large→`contentHeight`、medium→`max(smallRowHeight, contentHeight/2)`、small→`smallRowHeight`，factor 1.0/0.72/0.50、heightFactor 0.25/0.16/0.14。
- **快速访问栏尾部「▾」**：`quickAccessDropRect()` = QAT 末项后 `spacing + 2 + n*quickItemWidth() + 2`，两段线画小三角；点击弹 `RibbonChipPopup`（标题"快速访问栏"），选中回发 `quickAccessClicked`。`tabRect()` 的 `lead` 要把这块宽算进去，否则页签居中会偏。
- **页签行右端放大镜**：`commandSearchRect()` 贴在折叠箭头左侧，绘制 = `strokeEllipse` + 斜柄；点击走 `openCommandPalette()`（遍历三页所有项，条目文本 `页名 · 项文本`，选中切页并 `activateIndex`）。`tabRect()` 的 `rightReserve` 要计入它。
- **独立试台工程**：`D:\QtProject\RibbonLab`（链 `build\libnakedui.a` + `build\nkfont\libnkfont.a`，不编译 examples/tests），三页功能区 + 五个密度档位按钮 + 回显行，专用来对照 PipeUI 看视觉差异。


## 4.20 命令注册表、KeyTip 徽标、下拉/拆分、菜单滚动（v1.46）

这一轮把 PipeUI 功能区剩下的"能力项"补齐，顺手修掉两个通用坑（子控件绘制顺序、组里真控件的重排）。

- **KeyTip 徽标必须由页面自己画**：原先在 `RibbonBar::paint` 末尾画，`RibbonPage` 是它的子控件 —— 父控件先画、子控件后画，徽标刚画完就被页面整块盖掉，表现是"按了 Alt 什么也没有"。改成 `RibbonPage::setKeyTipBadges(bool, filter)` 把状态推给页面（`RibbonBar::pushKeyTipState`），页面 paint 收尾时自己画。切页、折起、键入序列变化都要重新推。
- **徽标落位逐条照 PipeUI**：字体 = 本控件字体**加粗**、字号 `max(7.5, base*0.85)`；高 = 行高 + 4、圆角固定 3；定位 = 按钮**底部居中**，按钮高 `< 徽标高 + 10`（一行高的小按钮放不下）改**右上角内缩 1px**；最后整体夹进页面矩形。填充 `accent`、字 `textOnAccent`。
- **组里放真控件**：`addWidget` 只是登记，几何在 `ensureLayout` 才算。原来只在各 `setXxx` 里 `syncWidgets()`，那时页面还没有几何（`width()==0`）→ 全部判成不可见被 `hide()`，组里空一块。补 `RibbonPage::resizeEvent` 里 `layoutDirty_ = true; syncWidgets();`。另外真控件高度取 `minimumSize().h`（一行高）并**纵向居中**，不能撑满 `contentHeight`（输入框会被拉成两行高）。
- **菜单太高就自己滚**：`Menu::popupAt` / `openSubmenu` 把高度截到 `窗口高 - 12`；`maxScroll() = sizeHint().h - height()`，滚轮按行滚（`wheelEvent`），键盘上下走 `ensureRowVisible`；绘制时 `clipRoundRect` + `translate(0, -scrollY_)`，命中 `indexAt` 加回滚动量。自定义快速访问栏那种几十条命令的列表才不会撑出屏幕。
- **菜单勾选单占一列**：原来 ✓ 画在左边距里跟文字叠着。改成"有条目勾选时统一把文字右移 16dp"，✓ 用两段线描出来。
- **关菜单顺手收气泡**：`Menu::overlayClosing` 里先 `window()->hideToolTip()` —— 否则从菜单项上带出来的提示会一直挂着。
- **拆分按钮要有"能分开点"的样子**：`setItemSplit(id, true)` 后，箭头区与主体之间补一条 `alpha 46` 的分隔线（大项横线在底部箭头带上沿、小项竖线在箭头区左侧）；主体照旧发 `clicked`，只有箭头区弹菜单。非拆分的下拉按钮整颗弹菜单（`openItemMenu`）。
- **命令注册表**：`RibbonCommandRegistry`（`add/remove/setEnabled/setChecked/setText/setIcon/keyTipOf/deriveKeyTip`），`RibbonPage::addCommand(group, id, ItemSize, toggle)` 直接从注册表取文本/图标/提示/勾选态 —— 同一个命令出现在多个页只记一份。
- **命令搜索面板**：`RibbonCommandPalette`（浮层，顶部真 `LineEdit` 输入框 + caret，键入即过滤、上下选择、回车执行、Esc 关、最多 8 行，右侧显示所属页名）。
- **布局导出/导入**：`exportLayout()` 文本（`ribbon 1` / `page` / `group` / `item <id> <kind> text=.. icon=.. checked=.. enabled=.. check=..`）与 `importLayout(text)` 闭环，导入前先清页再重建，末尾发 `layoutImported`。
- **RibbonLab 示例铺满**：新增"输出"组（拆分按钮 导出 ▾：PDF / 图片 / SVG）、"查找"组（真 `LineEdit` 入组）、勾选项（网格/标尺/吸附/侧栏/状态栏/自动换行）、可关闭的"绘图"页（8 个修改命令 + 6 个标注命令，用来压出滚动档与折叠）、快速访问栏 7 项 + 上限 5（演示 `⋯` 溢出）、底部一排"宽松/常规/紧凑/滚动档/折起整条/KeyTip/导出/导入/加快捷访问项"。

*仍未做*：折叠/切页/悬停的过渡动画（用户已同意暂缓）；`RibbonLayoutOverride` 的**拖拽重排**（目前只有文本级 export/import，没有条目拖动换位）；`RibbonCustomizeDialog` 那种独立对话框形态的自定义界面（现在是 `▾` 下拉 + 勾选 + 溢出 `⋯`）。

## 4.21 页签字号派生、焦点被抢回、KeyTip 自隐、菜单滚动条（v1.47）

七条都是"用起来不对"的细节，逐条定位到了具体的那一行。

- **页签字号按字号派生 +2 号，整条跟着长高**：`RibbonStyle::tabPt`（0 = 派生），`RibbonBar::tabPointSize()` 返回 `tabPt > 0 ? tabPt : fontPt + 2`；`metrics()` 用这个字号**另量一次字高** `tfh`，把它作为新参数传给 `resolveRibbonMetrics(..., tabFontHeight)`。几何：`tabHeight = max(controlHeightMedium, tfh) + spacing`、`tabBarHeight = tabHeight + spacing`、`controlSide = tabHeight - spacing/2`（QAT / 搜索 / 折叠箭头随之变大）、`tabIcon = controlSide - 6`（QAT 图标与放大镜同大）。页签自己的小图标仍按 `iconSmall + 2`，不跟着按钮图标放大。`tabRect`/`sizeHint`/`paint` 三处量宽画字统一走 `tabPointSize()`。
- **搜索面板输入框"点不动、打不进字"**：不是面板的问题，是 `Window::framePointer` 的锅 —— 按下时先 `dispatchMouseTo`（RibbonBar 在 press 里 `openCommandPalette()`，浮层 `addOverlay` 里 `setFocus()` 拿到焦点），回来之后窗口又把焦点重新算给按下的控件，浮层立刻被顶掉。改成 `if (focus_ && hasOverlay(focus_))` 时不再改焦点。菜单不受影响（菜单不需要键盘），所以这个坑一直没暴露。
- **KeyTip 点空白不自隐**：`RibbonBar` 只能收到自己矩形内的按下。给 `Window` 加通用的**按下监听**：`addPressListener(std::function<void(const Point&)>) / removePressListener(token)`，`framePointer` 在 `MousePress` 时回调（回调前先拷一份列表，允许回调里注销自己）。`RibbonBar::setKeyTipsVisible(true)` 挂、收起和析构时摘。
- **QAT 容量 10，且不按容量占位**：`quickMax_` 默认 10（RibbonLab 放 12 项专看 `⋯` 溢出）。页签左起点 `tabRect()` 的 `lead` 只按 `visibleQuickCount()` 算，删到 10 个以下时 `⋯` 消失、页签自动回中。
- **QAT 自定义面板：限高 + 滚动条**：`Menu::popupAt` 的最大高从"窗口高 - 12"改成 `min(窗口高 - 12, 320dp)`（几十条命令不再一路铺到底）；`Menu::paint` 收尾按 `maxScroll() > 0` 在右侧画一条 3dp 细轨 + 按比例滑动的滑块（`alpha 32 / 130`），没有它用户不知道下面还有。
- **面板勾选跟真 CheckBox 一致**：原来是两段细线拼的 ✓，在面板底色上既虚又没有分量。改成 14dp 圆角方块填 `theme().accent` + `textOnAccent` 对号（线宽 2dp），禁用项整体降透明度。
- **组里嵌的真控件不再越界**：子控件是页面树的真控件，canvas 的 `clipRect` 管不到它。`syncWidgets()` 现在三判：组被 `hiddenGroup_` 隐掉、组被折叠（`collapsedRects_` 非空）、项落在滚动视口之外（`viewportLeft_/viewportWidth_`）→ 一律 `setVisible(false)`；恢复时重新 `setGeometry`。单测 `[13] 嵌入真控件` 覆盖"展开可见 / 折叠隐藏 / 恢复重现 / 滚出视口不显示"。
- **验收**：`build.ps1` 零 error 零 warning；`nakedui_bench --verify` = `0 / 8294400 px differ`；13 套单测全 `fails=0`（`ribbon_test` 新增第 13 组）。
## 4.22 放大镜与 QAT 圆角、勾选列常显、菜单真正能拖（v1.48）

继续收 Ribbon 的"看着不对"，顺带把菜单滚动条从"画出来看看"变成"能抓"。

- **放大镜总宽对齐 QAT 图标**：QAT 图标是 `metrics().tabIcon` 见方；放大镜原来"镜圈 = tabIcon"再往外挂 4dp 手柄，总宽就比 QAT 大一圈。改成 `总宽 = tabIcon`：`handleLen = max(4dp, iconPx*22/100)`、`box = iconPx - handleLen`，镜圈在按钮里居中。手柄必须从**圆周上的 45° 点**（外接方框内缩 `box*15/100`）起笔 —— 从方框右下角起笔正好落在圆外，中间会断出一道缝，看着像根脱落的短棍。
- **QAT 按钮圆角**：`min(w,h)*28/100`（28px 按钮上约 8dp，像一排圆胶囊）改成 `*14/100`（约 4dp），与 `▾`/搜索/折叠按钮同一档；`⋯` 溢出按钮同步。
- **QAT 容量改 8**：`RibbonBar::quickMax_` 默认 10 → 8，RibbonLab 的 `setQuickAccessMaximum(8)` 与注释同步（示例仍放 12 项看 `⋯`）。
- **面板每行都有勾选框**：新增 `Menu::setCheckable(bool)`（+ `isCheckable()`）。`checkable_` 时勾选列常显，未勾选的也画空框；否则维持"有条目勾选才腾出这一格"。`RibbonBar::openQuickCustomize()` 弹出后调 `setCheckable(true)`。
- **面板勾选框不再自己画**：`Menu::paint` 直接调 `paintCheckVisual(...)` —— 就是 `CheckBox` / `RadioButton` / 表格 `Check` 单元格共用的那个外观函数（`src/widgets/visuals.cpp`），`CheckStyle` 走 `resolveCheck(theme())`，`boxSize` 用 `visualDp`。之前手画"方块 + 两段线对号"，圆角、边框、hover 提亮、对号几何都是另一套，自然跟真 CheckBox 不一样。
- **菜单滚轮方向**：`scrollY_ + delta` → `scrollY_ - delta`。Win32 的 `wheelDelta` 正值 = 滚轮向上（内容往下露、偏移减小），跟 `ScrollView`/`RibbonPage` 一致；原来反着走。顺带把 `notch` 夹到 ±3，外部塞进来的非 ±120 倍数不会再让 `横高 * delta` 溢出。
- **菜单滚动条能抓**：原来只有绘制、没有命中。新增 `scrollTrackRect()`（右侧 12dp 的**击区**，比 3dp 的可见轨道宽四倍）、`scrollThumbRect()`（可见滑块）、`scrollFromThumbY()`（拖拽/点轨道的唯一换算）。`mousePress` 先判滑块（起拖，记 `dragOffsetY_`）再判轨道（滑块中心瞬移到点击点并接着可拖），两者都不中才判行；`mouseMove` 拖拽中直接改 `scrollY_`；`mouseRelease` 收 `draggingThumb_`。绘制也用这两个矩形，保证"看得见的地方抓得到"。拖拽中滑块 `alpha 130 → 190`。
- **单测**：`ribbon_test` 新增第 14 组"菜单滚动与勾选列"——滚轮向下/向上、点轨道翻页、抓滑块拖到顶归零、松手后不再跟鼠标、`setCheckable` 开合。
- **验收**：`build.ps1` 零 error 零 warning；`nakedui_bench --verify` = `0 / 8294400 px differ`；14 套单测全 `fails=0`。

## 4.23 大项排版、Alt 全局化、中文输入、箭头统一（v1.49）

这一批 8 条里，有 3 条是"看着就差一两像素"，但根因都在几何口径上；另外 1 条是真正的功能缺失。

- **大项（Loose 3 行里的方块按钮）不再多留一行文字带**：以前按 `largeTextLines(=2)` 预留两行文字高度，可组里的标签永远是单行（长的走省略号），第二行那 20 多个像素就变成图标与文字之间的空洞 —— 看起来正是"图标偏左上、文字偏下、整块偏上"。现在按"实际一行"排版：`textH = textLineH`、`iconBox = iconLarge + 3dp`（图标再大一档）、`gap = max(1dp, largeTextGap - 1dp)`，整块 `(iconBox + gap + textH)` 在按钮矩形里垂直居中并 +1dp 光学补偿。
- **横排项（中项/小项）整体 +1dp**：汉字没有下伸部，单行文字按行框居中时墨迹天生偏上约 1px；图标同样跟着 +1dp，整排按钮才不是"都高了一点点"。
- **KPI 级修复：Alt 是窗口级快捷键**。新增 `Window::addKeyListener(std::function<bool(int,int)>) / removeKeyListener(token)`，在 `frameKeyPress` **最前面**跑，返回 true 就吃掉这次按键、不再发给焦点控件。`RibbonBar` 在构造函数里挂上（父链此时已通），只消费 `VK_MENU`：不用先点一下功能区、焦点在表格或输入框里也能开 KeyTip。
- **页签不再画焦点环**：`hasFocus() && focusVisible()` 那圈 `focusRing` 会被误读成"当前页被圈出来了"（按 Alt 时最明显）。键盘导航的可见反馈交给 KeyTip 徽标 + 页签底部强调线。
- **命令搜索框打不进中文**：`WM_IME_*` 走的是 `compositionEvent`（组字串），`RibbonCommandPalette` 只实现了 `charInputEvent`，所以 ASCII 能进、拼音一个都不出来 —— 用输入法搜命令的用户看到的就是"搜索框根本打不进字"。补 `compositionEvent(preedit, commit)`：`commit` 时把组字串并进 `query_` 并重过滤，未上屏时把 `preedit_` 画在光标位置并带下划线；同时补 `inputMethodRect()` 让候选窗贴着光标。点搜索框也会 `setFocus()`，先点列表行再回来敲字不会打空。
- **下拉箭头只剩一套画法**：`paintChevron(box, color, lw, up)` 在两个 `paint` 里各定义一次（`RibbonPage` 与 `RibbonBar`，它们不在同一个类里），几何照 PipeUI `paintChevron`：`halfW = min(w*0.42, h*0.62)`、`halfH = min(h*0.34, halfW*0.55)`。下拉按钮箭头（14×8 / 2dp，与折叠组箭头同尺寸）、QAT「▾」、页签条折叠箭头全部改成调它 —— 以前四处各写一套系数，粗细和开角互不相同。
- **SplitButton 分隔线通长**：大项横向线由 `ir.x + 6dp`、宽 `ir.w - 12dp` 改成两侧各留 1dp；小项纵向线同理（上下各留 1dp）。以前两端各缩进，看着像一段短横杠。
- **折叠组箭头离底边远一点**：`bottomPad` 3dp → 6dp。贴着底线时箭头跟组名挤在一起，像被切掉下半截。
- **组启动器箭头直角化**：箭嘴的两条边不用 `drawLine`（端头带圆角，放大看箭尖是圆的），改成两条实心 `fillRect`，右边缘与下边缘各是一刀切的直线，交角天然 90°；箭杆仍走 2dp 斜线（1dp 在 125% 下会被抗锯齿抹成虚线）。
- **QAT 自定义面板**：`kMinWidth` 130 → 150dp（面板偏窄）；要滚的时候行底片/分隔线/文字整体让出右侧 14dp 的滚动条通道（"清单项做窄一点，右侧给滚动条空间"）；滚动条平时 4dp、鼠标压上去或拖动时加宽到 8dp（击区仍是 12dp，和表格一个口径），`Menu::leaveEvent` 复位。`MenuItem` 新增 `showCheck`（放在结构体**最后**，否则到处用的聚合初始化会被顶错位），"清空快速访问栏"这类动作行不再摆勾选框。
- **面板宽度的隐藏 bug**：`Menu::sizeHint()` 以前没把常显勾选列的 16dp 算进宽度，开 `setCheckable(true)` 后长标签直接被挤出去。
- **单测**：`ribbon_test` 第 14 组补"悬停加宽 / 离开复位 / 滚动条通道"；新增第 15 组"Alt 全局 KeyTip + 动作行无勾选框"（`win.setFocusWidget(nullptr)` 后 `frameKeyPress(0x12)` 仍要能开）。
- **验收**：`build.ps1` 零 error 零 warning；`nakedui_bench --verify` = `0 / 8294400 px differ`；14 套单测全 `fails=0`（`font_engine_test` 无 fails 行，历史遗留）。
## 4.24 箭头随布局、大项再加宽、启动器路径化、命令面板换真控件（v1.50）

这一批 7 条里，④（搜索框打不进字）和 ⑥（折叠组里的真控件）根因都是一句话：“自绘的假输入框扛不住输入法”。

- **下拉箭头位置跟着布局走**：新增 `RibbonPage::bottomArrow(Kind)` = 只有 `density_ == Loose` 且是 `Large` 项、且没被压成小项（`!largeAsSmall() && !forceSmall()`）时才走 Bottom，两行/一行档与所有中/小项一律 Right —— 与 PipeUI `RibbonDropDownButton::effectiveArrowPlacement` 同口径。箭头带宽度 `arrowStripW() = max(16dp, smallRowHeight*2/3)`（PipeUI `trailingSpace`）。`itemMenuRect` 跟着分两路：Bottom 用 `Rect(ir.x, ir.bottom()-hh, ir.w, hh)`（`hh` 夹 14~16dp），Right 用 `Rect(ir.right()-side, ir.y, side, ir.h)`。
- **SplitButton 分隔线只在 hover 时画**：`if (it.split)` → `if (it.split && hov)`。平时按钮是一整块，鼠标压上去才现出“主体 / 箭头”的分界，跟 PipeUI 一致。
- **大项图标再加大、按钮再加宽**：`largeIconBase = max(38dp, iconMedium + sp/2 + 10dp)`（原 `max(28, …+2)`），Normal 档 `largeIcon = max(30, base-4)`，`largeButtonWidth = largeIcon + sp*4 + 2dp`。125% 下 `largeIcon 38→48`、`largeButtonWidth 78→90`、`largeButtonHeight 106→116`。副作用：开始页“缩放”组真的放不下了，自动折成组名按钮 —— 这是空间不足的真实结果，不是退化。
- **组启动器改用整块路径数据**：不再 `drawLine` + 两个 `fillRect`（端头带圆角、放大看箭尖是圆的），改成 `PathData` 拼 **3 个同向轮廓**（横边、竖边、45° 斜杆）后 `fillPath`，非零环绕取并集，拐角天然封闭成直角。几何：`side = max(9, min(w,h)*0.92)`、`t = clamp(side*0.16, 1.4, 2.2)`、`arm = max(side*0.55, t*3)`、`head = center + 0.30*side`、`tail = center - 0.18*side`；`launcherSize` 提到 `max(12dp, fontHeight/2 + 6dp)`。
- **命令面板的搜索框换成真 `LineEdit`**：自绘输入框要自己维护光标、选区、组字串，中文输入法一律接不住。现在 `RibbonCommandPalette` 里挂一个真 `LineEdit`（`styleEdit()` 把输入框自身的底/边/圆角全设透明，只留文字、占位色、光标，视觉上仍是一整条搜索框），`textChanged → refilter()`、`returnPressed → activate()`；↑↓/回车改走 `Window::addKeyListener`（按键只发焦点控件、不冒泡，所以必须窗口级截），析构时 `removeKeyListener`。`charInputEvent` 只做兜底，`compositionEvent` / `inputMethodRect` 直通 `LineEdit`。面板 `paint` 里那段自绘文字与光标整段删掉，放大镜再小 1dp、右侧留 3dp 让出文字。
- **页签关闭叉能关页**：`RibbonBar::mouseReleaseEvent` 命中 `tabCloseRect` 后 `pageCloseRequested.empty() ? removePage(i) : pageCloseRequested.emit(i)`（宿主接了信号就交给宿主，没接就自己关）。
- **折叠组弹层能承载真控件**：`RibbonGroupPanel::Entry` 加 `checkBox / field / widget / hint`。`field` 条目按 `resolveLineEdit(theme())` 画占位输入框（`bg` 填充 + hover 用 `borderFocus` 描边 + `hint` 用 `placeholder` 色），宽度 `max(140dp, sp*12)`、行高 `max(24dp, controlMedium)`；点它发 `fieldActivated(Widget*)`，`RibbonPage::openGroupPanel` 收到后 `setGroupCollapsed(group,false)` 并把焦点交回那个真控件。勾选项条目在面板里也走 `paintCheckVisual`。
- **勾选项统一走外观层**：页面 `drawIcon` 里 `it.checkBox` 分支原本手画“描边方框 + 两段线对号”，改成 `paintCheckVisual(...)`（`CheckShape::Box`、`vs` 取 `en && hov` 的 hover 值）—— 就是 `CheckBox` 自己用的那个函数，所以功能区和真 CheckBox 天然一致。面板小项分支的条件也从 `e.icon != None` 放宽成 `e.icon != None || e.checkBox`，否则没图标的勾选项整行不画。
- **单测**：`ribbon_test` 的“覆盖后大项宽”期望改成 `largeIcon + 48 + 2`；`[4] 溢出` 段原来写死“每组 74、折末尾两组”，度量变大后失效，改成断言**不变式**：折掉的一定是末尾连续一段、剩下的宽度之和放得下、少折一组就放不下（组名宽度逐组不同，用均宽模拟折数会假失败）。
- **验收**：`build.ps1` 零 error 零 warning；`nakedui_bench --verify` = `0 / 8294400 px differ`；14 套单测全 `fails=0`。真机（RibbonLab，125%）：搜索框敲 `abc` 出字并重过滤成“没有匹配的命令”；点 绘图 页的 × 后页签消失、回落到相邻页；视图-查找 组双击折叠 → 点组名弹出含“图层名…”输入框替身的面板 → 点替身整组展开且输入框拿到焦点；视图-面板 的勾选项与真 `CheckBox` 同色同形（`CheckBox` 对照组已加进实验室内容区）。## 4.25 搜索框缩进、三枚方按钮加大反箭头、KeyTip 走窗口级字符、非客户区收浮层、折叠组面板内嵌真输入框（v1.51）

- **搜索框文字离放大镜远一点**：`RibbonCommandPalette::layoutEdit()` 的 `left` 从 `box.x + 8dp + iconPx + 3dp` 改成 `box.x + 6dp + iconPx + 8dp`。放大镜的圈画在 `box.x + 6dp`、手柄还往右下探 4dp，原来那 3dp 让文字几乎贴在柄头上。
- **QAT / 搜索 / 折叠三枚方按钮加大**：`resolveRibbonMetrics` 里 `controlSide = max(18dp, tabHeight - sp/2 - 1dp)`（原 `max(16, tabHeight - sp/2 - 3)`）、`tabIcon = max(14dp, controlSide - 7dp)`（原 `max(12, controlSide - 8)`）。125% 下边长 +3px、图标 +4px。
- **折叠箭头方向反了**：`paintChevron(..., up)` 里 `up=true` 画的是 "^"，原来传的 `collapsed_` 让"展开态朝下、折叠态朝上"，改成传 `!collapsed_` —— 展开朝上、折叠朝下。
- **KeyTip 字符改成窗口级监听**：这是"点一下按钮再按 Alt 才生效"的真正根因。`Window::frameCharInput` 只把字符发给 `focus_ ?: this`，**不冒泡**；而 KeyTip 的字符处理原本只写在 `RibbonBar::charInputEvent` 里。点过空白后 `focus_` 被清空，字符直接落到 `Window`，永远到不了功能区；点过按钮时焦点在功能区的子控件上，才沿父链冒上来，所以看起来"要先点一下按钮"。改法：抽出 `RibbonBar::feedKeyTipChar(const std::string&)`（原 `charInputEvent` 的逻辑全部搬进去，`charInputEvent` 只转调），`ensureKeyListener()` 里那枚窗口级监听除 `VK_MENU(0x12)` 外，在 `keyTips_ && !collapsed_` 时把 `0x41–0x5A / 0x30–0x39` 直接转字符喂进 `feedKeyTipChar` 并吃掉本次按键。
- **点标题栏也要收浮层**：`WM_NCHITTEST` 把标题栏空白报成 `HTCAPTION`、四周报成 `HTLEFT/HTTOP/…`，真实鼠标走的是 `WM_NCLBUTTONDOWN`，压根不经过 `Window::framePointer`，所以"点外部关闭"在非客户区失效（用 `PostMessage WM_LBUTTONDOWN` 的合成点击会绕过 `WM_NCHITTEST`，之前的测试因此看不见这个洞）。`win32_backend.cpp` 的 `wndProc` 新增 `WM_NCLBUTTONDOWN / WM_NCLBUTTONDBLCLK / WM_NCRBUTTONDOWN / WM_NCMBUTTONDOWN`：先 `dismissAllOverlays()` 再 `break` 交给 `DefWindowProc`，拖动/缩放/双击最大化仍归系统。`closeOverlay` 内部按 `inEventDispatch_` 决定延迟删除，从 `startSystemMove()` 那条路进来也安全。
- **折叠组面板里能直接打字**：原来面板里只画一个"占位输入框"，点它走 `activate()` → `closeOverlay(this)` + `fieldActivated`，等于关面板、展开组、把焦点还给页面里的本体 —— 想"在面板里输入"根本做不到。`RibbonGroupPanel` 新增 `fieldEdit_ / fieldTarget_ / fieldIndex_`，`ensureFieldEditor()` 找第一个 `field` 且 `dynamic_cast<LineEdit*>` 成功的条目，挂一个真 `LineEdit`（占位取 `hint`、文字镜像本体、字号跟 `style().fontPt`），`layoutFieldEditor()` 在 `recompute()` 后把它摆到 `cells_[fieldIndex_]` 里；`paint` 的 `if (e.field)` 分支对这条 `continue`（不跟真框重影）；`activate()` 命中 `fieldIndex_` 就 `fieldEdit_->setFocus()` 并 return，**不关面板**。可行性依据是 `Window::overlayAt()` 本来就会 `o->childAt()` 往浮层的直接子控件里钻、`dispatchMouseTo` 沿父链分发。
- **验收**：`build.ps1` 零 error 零 warning；`nakedui_bench --verify` = `0 / 8294400 px differ`；14 套单测全 `fails=0`（`font_engine_test` 无 fails 行，历史遗留）。真机（RibbonLab，125%）：点空白 → Alt（徽标全亮）→ 敲 `N` → 回显 `clicked id=1`（"新建"被激活）；QAT ▾ 面板展开时点标题栏 → 面板收起；视图-查找 双击组标题折叠 → 点组名弹面板 → 点面板里的输入框 → 打 `abc` 进框且面板不关（蓝边聚焦）。
## 4.26 QAT 与清单同源、关叉常驻、启动器双击不折叠组、折叠组面板每格真控件（v1.52）

- **"清单里叫矩形、栏里叫绘制矩形"**：`RibbonBar::addQuickAccess(id, icon, label)` 的 `label` 允许为空，为空时退回命令的 `tooltip`；`openQuickCustomize()` 的勾选回调正是 `addQuickAccess(c->id, c->icon, c->tooltip)`，于是同一命令在清单里显示 `text`（矩形）、在栏里显示 `tooltip`（绘制矩形）。改法两条：勾选回调用 `c->text.empty() ? c->tooltip : c->text`；`refreshCommands()` 末尾按 id 把注册表里的 `text`/`icon` 拉回 `quick_`，宿主自己传错也不会漂。为可测性新增只读访问器 `quickAccessIcon(int)` / `quickAccessLabel(int)`。RibbonLab 原来 12 条硬编码 `addQuickAccess(id, 写死图标, 写死名字)` 全部改成按 id 查 `commands()`，其中"网格"被写成 `IconId::Rect` + "矩形"就是现场。
- **勾选后立即收起并生效**：`Menu::mousePressEvent` → 叶子项 `activate(i)` → `dismissChain()` → 再 `triggered.emit`，路径本身是"点行即收即生效"。真机手点（含面板滚动后点行）都复现不出延迟；怀疑点落在右侧 12dp 的滚动条击区只会滚动、不会勾选。为防止以后回退，`tests/ribbon_test.cpp` 加第 16 组 `testQuickSourceAndLauncher()`：开 `Window(900×700)`、注册 41/42、`addQuickAccess(41, None, "绘制矩形")` + `refreshCommands()` 后断言 `quickAccessLabel(0)=="矩形"`、`quickAccessIcon(0)==Rect`；点 `quickAccessDropRect()` 开清单、`dynamic_cast<Menu*>(win.topOverlay())`、点 `menu->geometry()` 第一行 → 断言行已收、`quickAccessToggled` id==41、`quickAccessCount()==0`。
- **页签关叉常驻**：新增 `setTabCloseAlwaysVisible(bool)` / `tabCloseAlwaysVisible()`（成员 `tabCloseAlways_`），`paint` 里叉的绘制条件从 `t.closable && (sel || hov || hoveredTabClose_ == i)` 加上 `tabCloseAlways_` 前置。
- **启动器双击折叠组**：`RibbonPage::mouseDoubleClickEvent` 先判 `collapsedRects_` 和 `groupTitleAt(p)`，而启动器 ↘ 与组标题同处底部一条，双击它命中标题矩形就整组折叠。改法：在 `groupTitleAt` 之前遍历 `launchers_[g]`，命中即 `return false`。
- **折叠组面板每格一个真控件**：原来只给第一个 `field` 挂真 `LineEdit`，其余仍手绘占位框，而 `paint` 的行 hover 底色按整格 `cells_[i]` 画（`adjusted(1,1,-1,-1)`）、真框却内缩 `(2,3,-2,-3)`，于是"hover 底色和输入框位置不同步"。改成 `fieldEdits_ / fieldCells_` 两组容器，`ensureFieldEditors()/layoutFieldEditors()` 遍历所有 `dynamic_cast<LineEdit*>` 成功的 `field` 各建一个（`textChanged` 单向镜像回页面本体）；新增 `fieldEditAt(cell)` / `isRealCell(cell)`，`paint` 循环开头 `if (isRealCell(i)) continue;` 整格交给子控件，`activate()` 命中真控件格只 `setFocus()` 不关面板；`mousePressEvent` 命中格子 → `setFocusWidget(this)`（把焦点从输入框收回），未命中（面板空白）→ `setFocusWidget(nullptr)` + `accept`，解决"点面板空白不失焦"。
- **一律库级**：以上全部落在 `ribbon.h` / `ribbon.cpp`，RibbonLab 只做演示与数据源修正，使用方不需要为自己的工程打补丁。
- **验收**：`build.ps1` 零 error 零 warning；`nakedui_bench --verify` = `0 / 8294400 px differ (0.0000%)`；14 套单测全 `fails=0`。真机（RibbonLab，125%）：三页 × 常驻；双击剪贴板启动器 ↘ 后组仍展开；视图-查找折叠组点开面板 → 点输入框打 `ab` 进框（蓝边），点面板空白 → 蓝边消失、再打 `cd` 不进入（焦点确实丢了）。
## 4.27 SplitButton 两半各亮各的、箭头区加宽、折叠组双击不再开/展（v1.53）

- **箭头区独立 hover**：以前 `hovered_ == i` 一颗按钮整体亮，鼠标压到箭头竖条上，整颗按钮跟着亮，看不出"这里能单独弹菜单"。PipeUI 的 `RibbonDropDownButton` 里箭头是一颗独立子按钮，主区底色只在 `_mainHovered && !_arrowHovered` 时给（`updateBorderTarget()`），两边各亮各的。改法：`RibbonPage` 新增 `int hoveredMenu_`（`mouseMoveEvent` 里只对 `split` 项算，命中 `itemMenuRect()` 才置位，`leaveEvent` 清零），`paint` 里 `arrowHov = hov && hoveredMenu_ == i && it.split`；主体底色条件改成 `hov && !arrowHov`；箭头那块单独亮时，用 `clipRect` 把整颗按钮的圆角底板裁到箭头区再填一遍（外侧两个圆角留着，靠里那条被切齐，正好跟 hover 时那条分隔线重合），不再需要第二套圆角几何。
- **箭头区加宽**：`arrowStripW()` 从 `max(16dp, smallRowHeight*2/3)` 改成 `max(20dp, smallRowHeight*3/4)`（125% 下约 34 设备像素）；`itemMenuRect` 的底部横带从 14/16 抬到 16/18。命中的那一条不再只有几像素，`tail` 也跟着多留，文字不会压到箭头上。
- **折叠组双击不再"弹/展"**：`mouseDoubleClickEvent` 原先命中折叠组名按钮就走 `setGroupCollapsed(g,false)` 展开整组。而 Windows 把双击的第二下单独发成 `WM_LBUTTONDBLCLK`（不伴随 `WM_LBUTTONDOWN` 的按下），框架在没人受理时会把它退化成一次按下 —— 于是"双击"= 单击一次（开面板）+ 再按下松手（又 `openGroupPanel` 一次），结果弹出面板/把刚展开的组再顶开。改法：命中折叠组名按钮时 `dismissAllOverlays()` 并 `accept()` 吃掉这一下，组状态不动；单击仍是开/关面板，双击到此为止。展开态下双击组标题折叠的行为保留。
- **测试**：`tests/ribbon_test.cpp` 的 [9] 把"双击组名按钮恢复"改成"双击组名按钮不再展开整组"，并补"展开态双击标题仍折叠"；[16] 新增"单击折叠组开面板 → 双击把面板收掉、不叠第二个、组仍折叠"（走真 press/release 与 `mouseDoubleClickEvent`）。
- **验收**：`build.ps1` 零 error 零 warning；`nakedui_bench --verify` = `0 / 8294400 px differ`；14 套单测全 `fails=0`。真机（RibbonLab，125%，3 行与 2 行两档）：悬停主体整颗亮、悬停箭头只有那一条亮；双击组名按钮后面板不弹、组不展；单击仍正常弹面板。
## 4.28 「另存为」图标重做（图形来源仍是 PipeDraw）

另存为 是唯一一个"两个图形挤在 24 格里"的图标（软盘 + 笔），旧版有两个毛病：整体左偏、笔没有笔尖。这次连同生成规则一起落到源头修：

- **左偏的根因**：图标横向按 24 网格原点对齐（不做包围盒居中，这样同排图标的左边线才齐），所以"墨迹包围盒中心 = 12"是唯一能让它看起来居中的几何条件。旧版墨迹 x 跨度 2.6…18.96 → 中心 10.78，往左偏了 1.2 格。新版软盘收到 x=2.8 w=12、笔挪到软盘右下角不交叉，墨迹 2.8…21.45 → 中心 12.1。
- **笔为什么没有笔尖**：图标描边宽按 px/12 派生，40px 下就有 3.3px；而 24 格里 1 格 ≈ 1.67px，所以**任何窄于约 3 格的笔画都会被自己的线宽填实，round 接头还会把尖角磨圆**。先试了"细笔 + 3.4 格收尖"，两种尺寸下都是一根圆头粗条。
- **解法**：这支笔改成实心多边形，走 ill="@C@"（生成脚本据此打 illed 标记，按填充绘制、不再描边），形状本身是轮廓 —— 笔尖约 31° 收尖，在任何尺寸下都是尖的。全库 illed 计数 32 → 33。
- 改的是 D:\QtProject\PipeDraw\src\symboleditor\ToolIcons.cpp 的 case Glyph::SaveAs，然后 python build\gen_glyphs.py 重新生成 src\core\glyphs.cpp（不要手改生成物）。
- **验收**：uild.ps1 零告警；
akedui_bench --verify =   / 8294400 px differ；14 套单测全 ails=0；RibbonLab 40px 截图里同排四个图标列中心对齐，笔尖可见。
## 4.29 带下拉按钮的列宽/箭头区，滚动箭头的归属与占位

四件事，都落在 RibbonPage：

- **列宽按最大宽，文本要显示全**：itemWidthPx 原来只按文字量宽，而绘制时文字区右边又要扣掉箭头带 —— 同一列里"带下拉那颗"文字被截、两颗宽度看起来还一样窄。现在 itemWidthPx 加上 menuTailW()（= 右侧竖条宽 + 2dp；底部横带的大项不加），列宽本来就是取列内最大，于是"带下拉 / 不带下拉"同列等宽、且两者的文字都放得下。
- **大项的箭头竖条收窄**：新增 rrowStripW(Kind)。大项走 max(16dp, smallRowHeight/2)，小/中项维持 max(20dp, smallRowHeight*3/4)。两行档里的大项是"图标 + 一行字"，竖条按小项口径走就把文字顶到箭头边上；大项绘制也改成在 w - 4 - menuTailW() 的盒子里居中图标与文字，不再压着箭头。
- **滚动箭头只在滚动档出现**：scrollMode（一行排开、不折叠）本来把"ScrollCompact"和"紧凑密度"并在一起，箭头就跟着在紧凑/折叠档里冒出来 —— 那两档根本滚不动，等于两颗死按钮。现在箭头条件单独判 compactRow()（即 ScrollCompact）且真的越界。
- **箭头不占布局、只压在内容上、限制在卡片内**：以前 iewLeft += arrowW / iewRight -= arrowW，第一组白白让出一条。现在视口就是卡片内沿（sidePad … w - sidePad），箭头矩形落在 contentSideMargin 以内。代价是箭头会盖住内容，所以补了 scrollLeftShown()/scrollRightShown()：**翻不动的那一侧连画都不画、命中也不收**（静止在左端时左箭头不再盖住第一组的图标与文字）。溢出「»」按"可以画在圆角矩形外"的约定，不参与这套限制。
- **测试**：	ests/ribbon_test.cpp 新增 [17]（同列等宽、带下拉比同文本普通颗更宽、紧凑密度无箭头、滚动档首组压在箭头下、静止只露右箭头、点右翻再点左回头）；14 套单测全 ails=0，
akedui_bench --verify = 0 px differ。
- **RibbonLab**：插入 页加「对齐演示」组（同列一颗带下拉、一颗不带下拉）；并支持 NUI_LAB=scroll|compact|normal|loose、NUI_LAB_PAGE=n 直接定档截图，省得点坐标受 DPI 影响点空。
## 4.30 滚动箭头的"翻页带"：与功能区同高、外侧圆角、内侧直角（v1.56）

- **挡片几何**：`RibbonPage::paint` 里两侧箭头不再画成浮在内容上的小圆角方块（`fillRoundRect(r, min(w,h)*0.28)`），改用 `edgePlatePath(Rect, radius, bool roundRight)` —— `PathData` 多边形 + 四分之一圆弧折线（`n = max(2, rr/2+2)` 段），**外侧两个角照搬卡片圆角、靠内容那一侧直角**。矩形同时从"内容区高"改成整页：`leftArrowRect_ = Rect(cardL, 0, arrowW, height())`、`rightArrowRect_ = Rect(cardR - arrowW, 0, arrowW, height())`，于是挡片从卡片顶边一直切到底边，看起来就是卡片边上一段翻页带。
- **怎么"融为一体"**：挡片填充色取 `pageSurface`（没有就 `pageBg`），跟页底板卡片同色、且不描边，所以除 chevron 之外看不出边界；不铺 hover 底片（一上色就成了按钮），hover 只把 chevron 从 `0.62` 提到 `0.9` 透明度。
- **顺带查出的真 bug：`Rect::adjusted` 的口径**。NakedUI 的 `adjusted(l,t,r,b)` 是 `fromLTRB(x+l, y+t, right()-r, bottom()-b)`，四个参数都得给**正数表示四边内缩**（像 `QMargins`）。而 ribbon.cpp 里有 7 处照 Qt 的 `adjusted(1,1,-1,-1)` 写法：负数不会缩小矩形，只会把**整个矩形平移** `(1,1)`。滚动箭头那条 `r.adjusted(inset, inset, -inset, -inset)` 因此把 chevron 整体挪低了 `inset`（125% 下 9px），看起来就是"chevron 偏下、不在卡片中线上" —— 单测里小页 `h=41` 时差值小、肉眼看不出来，才一直没定位到。全部改成正数内缩：`561`（折叠组格子 hover 底）、`571`（占位输入框）、`844`（**真控件 geometry**）、`2220`（折叠组名 hover）、`2386`/`2394`（按钮底板、箭头区亮片）、`2546`（箭头 chevron）。
- **`844` 那条最要紧**：`fieldEdits_[k]->setGeometry(box)` 的 `box` 原先也是 `adjusted(2,3,-2,-3)`，真 `LineEdit` 被整体挪到格子右下 (2,3)，而 hover 底色画在格子上 —— 正是"折叠面板里输入框 hover 状态与输入框位置不同步"的根因，跟面板是不是浮层无关。
- **测试**：`tests/ribbon_test.cpp` [17] 新增两条守着口径的断言 —— `adjusted 收正数四边内缩`（`Rect(0,0,40,40).adjusted(2,2,2,2) == Rect(2,2,36,36)`）与 `箭头 chevron 纵向居中`（`|cy*2 - pageH| <= 1`），顺便把上轮的临时 `printf` 去掉。
- **验收**：`build.ps1` 零 error 零 warning；`nakedui_bench --verify` = `0 / 8294400 px differ (0.0000%)`；14 套单测全 `fails=0`。真机（RibbonLab，125%，470×560 滚动档）：右侧 chevron 落在卡片中线上；点右翻之后左侧挡片出现、内容左移并裁在挡片边；两侧挡片与卡片同高、外角跟卡片圆角、内角直角。
## 4.31 v1.57：快速访问清单常开 / 另存为空心笔 / 圆角按实际高 / 中项居中 / 画廊导轨

- **快速访问下拉清单改成"勾一项不收"**：`Menu` 新增 `setKeepOpenOnCheck(bool)`；`Menu::activate()` 在
  `keepOpenOnCheck_ && 该行可勾` 时只翻自己那一行的 `checked`、`update()`、`triggered.emit(id)` 然后**直接
  return，不走 dismissChain**。`RibbonBar::openQuickCustomize()` 建清单时开这个开关。于是可以连着勾七八项，
  点面板外面（或 Esc）才收起；收起时不再改勾选。旧断言"点一行立刻收起"改成"勾一项面板还开着 / 点外面才收 /
  收起不再改勾选"三条。
- **`cornerRadiusFor(Kind, int h)` 改用实参高度**：以前忽略 `h`、一律套标称行高，于是宽松 3 行里矮一截的小
  按钮被画成大圆角。现在按 PipeUI `cornerRadiusFor(theme,size,height)` 的口径 `max(2, min(base * factor,
  h * hFactor))`，`h <= 0` 才回退标称。
- **页高再收紧一档**（`style.cpp resolveRibbonMetrics`）：`largeIconBase = max(D(35), D(iconMedium)+sp/2+D(9))`、
  Normal 档 `largeIcon = max(D(28), base-D(4))`、`largeButtonHeight` 尾垫 `D(6)->D(5)`、宽松档
  `groupTitleHeight` 的 `+D(3)->+D(2)`、`textLineH` 里的 `dp(6)->dp(5)`。100% 下宽松档页高 152 -> 147，
  Compact 档不动（41）。
- **中项列按 PipeUI 居中**：`ensureLayout` 里 kind 0 / kind 4 那条分支重写 —— `rows` 取实际项数、
  `rowH = (contentH - rowGap*(cap-1))/cap`、整块 `blockTop = contentTop + (contentH-blockH)/2` 居中，
  只有 `row == cap-1 && rows == cap`（真排满）才把最后一行撑到底。**三行档里的两行布局因此是"两块居中、
  底下留白"，与 PipeUI 一致**（PipeUI 按 `placeColumn` 的容量排，不做拉伸）。
- **画廊（RibbonGallery）改成 PipeUI 的结构**：首屏 = **一行**大按钮式格（图标在上、文字在下、格宽
  `max(48, largeButtonWidth)`、格间 3dp、四周留白 4dp），右侧一条导轨 `clamp(largeButtonHeight/5, 12, 14)`
  竖分三格：上翻 / 下翻 / 展开（紧凑档只留"展开"整格）。`Item::baseFirst` 记录首屏第一条下标，上/下翻一屏
  （`galleryPage`），`galleryChipRect` 的槽位 = `baseFirst + k`。展开格画成"上面一条短横 + 下面一个箭头"
  （PipeUI 原画法），格间有 1px 分隔线，hover 才铺 `btnBgHover`。几何全部公开给测试：`galleryRailRect /
  galleryUpRect / galleryDownRect / galleryExpandRect`。
- **另存为图标换成空心笔**（`PipeDraw/src/symboleditor/ToolIcons.cpp` 的 `case Glyph::SaveAs`，改完必须跑
  `python build\gen_glyphs.py`）：笔身 3.8 格宽、描边固定 2 格、内孔 1.8 格（40px 下约 3px 看得见空），
  笔身 7.4 格 + 笔尖 2.2 格收成 90° 尖（长宽比 2.5:1，不再是"菱形团块"），整组墨迹 x 包围盒仍关于 12 对称。
- **示例**：`RibbonLab` 的 `视图` 页新增「画廊」组（10 条：原色/暖色/冷色/灰阶/高对比/低饱和/复古/霓虹/
  单色/自定义，首屏 3 条 + 导轨，展开 4 列网格带「更多配色」小节），`插入-线型` 组本身就是一个 6 条画廊。
- **验收**：`build.ps1` 零 error 零 warning；`nakedui_bench --verify` = `0 / 8294400 px differ`；14 套单测
  `fails=0`（`[11]` 画廊一组重写成"首屏一行 / 导轨三格 / 上下翻一屏 / 展开格在最下方"）。
## 4.32 v1.58：画廊对齐 PipeUI / 大项文本不再压箭头 / 折叠组双击展开 / 面板输入框放大

- **画廊补齐 PipeUI 的整层画布**（`RibbonPage::paint` 的 `Kind::Gallery` 分支，逐条对照
  `PipeUI/lib/src/ribbon/RibbonGallery.cpp::paintEvent`）：① 底板 = `pageSurface` 圆角矩形，圆角仍走
  `cornerRadiusFor(Kind::LargeButton, 画廊高)`，四周 1px `divider` 描边（以前完全没有边框，画廊和功能区底板糊成一片）；
  ② 导轨底色 = `Color::lerp(pageSurface, divider, 0.16)`，用 `clipRoundRect(面板, 圆角)` 裁进面板里；
  ③ 内容区与导轨之间一条 1px 竖线，颜色按 PipeUI 的 `alpha*1.8、下限 0.45` 提亮；
  ④ 导轨三格的 hover/按下改成 **`fillRect` 满格、无圆角**（`tabIndicator` alpha 41 / 82），以前每格一个
  `fillRoundRect(r, 3dp)` 的小圆角块，跟"右侧一条竖直导轨"的观感对不上。
- **画廊几何按 PipeUI 的 sizeHint / galleryLayout 重算**：`gallerySlotW = galleryChipW + 3`（格间隙仍占位）、
  `galleryItemWidth = 留白*2 + n*slot + railW + 2`、条目区 `content = ir.adjusted(1+4, 1+4, -railW-1-4, -1-4)`；
  `galleryChipW` 在紧凑档（`forceSmall()`）收成 `clamp(contentHeight - 2 - 8, 20, 44)` 的近正方形，
  不再"只矮不窄"地被拉成长条。`galleryChipRect` 的宽 = 槽位宽 - 3。
- **大项文本不再压进底部箭头带**：`textLineH` 从"剩余高度平均分"改成实测单行高
  `max(dp(12), measureTextStandalone("Ag", font, scale).h)`（以前宽松档算到 34dp，把文字顶进了箭头带）；
  大项绘制里再按 `bandH = itemMenuRect(id).h` 把可用高收成 `ir.h - bandH` 后居中，图标+文字整体上移。
- **折叠组双击 = 展开整组**（`mouseDoubleClickEvent`）：命中 `collapsedRects_` 时先 `dismissAllOverlays()`
  再 `setGroupCollapsed(g, false)`——单击仍是"开/关面板"，双击是"回到三行"，与 PipeUI 一致。
  单测 `[9] / [16]` 的旧断言（"双击不展开"）改成"双击展开整组"。
- **折叠组 hover 下划线加粗**：`uw` 由 `dp(1)` 改成 `max(dp(2), lineW + dp(1))`（125% 下约 2.5px），宽度仍跟组名墨迹。
- **折叠面板里的真输入框放大**：`fieldH` 由 `max(24dp, controlMedium)` 提到 `max(32dp, controlMedium+8)`，
  格内内缩由 `(2,3,2,3)` 收成 `(2,2,2,2)`，字段自然宽 140dp -> 164dp；手绘占位框同步同一套内缩，两者不再错位。
  面板行高起始值也从 `contentH` 改成 `0`（以前一个只放输入框的组会被撑成一整块 87dp 的空面板，输入框浮在顶上、底下空一大片）。
- **另存为图标**：笔整体左移 1.2 格（笔尖 13.40,21.90 -> 12.20,21.90），笔身左下侧穿过软盘右边线
  （笔宽 3.8 格里有 2.4 格压在主体上，约六成），笔尖仍在软盘下边线之外；墨迹 x 包围盒 1.8..21.6
  （中心 ≈11.7，仍近似居中）。
- **示例 / 工具**：`RibbonLab` 加 `runshot.ps1`（起进程 + 带 `NUI_LAB*` 环境变量 + 截图一步到位），
  `NUI_LAB_PAGE` 在 `show()` 之后再落一次（首次布局会把它复位），`NUI_LAB_DEBUG` 增加每组
  `group rect / collapsed chip / 点击坐标` 打印。
- **验收**：`build.ps1` 零 error 零 warning；`nakedui_bench --verify` = `0 / 8294400 px differ (max delta 0)`；
  17 套单测 `fails=0`。
---

## 4.33 v1.59–v1.60：Dock 停靠系统 / 自研 TTF 字体引擎 / 文本层扩维

这两版不是"再加一个控件"，是两块底座同时落地：**Dock 把窗口层从"单窗单页签"推到"多面板工作站"**，**字体引擎把文字从"GDI 取轮廓"推到"内核自己解析 TTF"**。两份专项文档是权威：`docs/DOCK_REVIEW.md`（语义、差异、已知缺陷）、`docs/FONT_ENGINE.md`（度量口径、双路径切换、子集化）。

- **Dock 模块（6 个新部件）**：`docktypes`（`DockSide` / `DockSides` 位掩码 / `DockFeature` / 落点十字几何）、`dockwidget`（一块内容 + 标题 + 能力位）、`dockarea`（标题带四键 + 页签组）、`dockcontainer`（分割树 + 四步落点 + 落点预览 + JSON 序列化）、`dockmanager`（增删 / 浮动 / 自动隐藏 / 拖拽编排 / 快照 / 视角 / 右键菜单 / F6）、`dockautohide`（竖条 + Flyout）。语义照 PipeUI：根永远是 Splitter、同向插异向包、只摘不塌陷、落点四步优先级（压页签 → 容器四边 → 区域十字五格 → 页签条空白并组）、十字 `metric = max(40, 字高×3)` 且 ≤ 短边/3、容器级给 1/3、区域级给 1/2、中央块钉成只剩 `Closable`。
- **持久化 JSON v2**：`saveState()` 产出 `{"format":"nakedui.dock","version":2,...}`，`restoreState` 拒绝 version < 2。用**自研** `src/core/json.h`（`nui::Json`：null/bool/number/string/array/object，对象保插入顺序、数字整值按整数打印、`dump(2)` 带缩进、解析失败只返回 discarded 绝不抛、深度上限 64），只在 `dockcontainer.cpp` / `dockmanager.cpp` 两个 TU 里 include，公共头对外只有 `std::string` 边界。中途试过 nlohmann/json 3.11.3 单头（920KB / 24,765 行），核对完“只用到 5 个操作”后删掉，回归零依赖。
- **连带改的公共层**：`Window` 加 `OverlayPolicy::Modal`、Tab 焦点链（`focusChain` / `focusNext` / `collectFocusables`）、未处理键沿祖先链冒泡、模态关闭后焦点回填、`raiseOverlay`；`Widget` 加 `virtual bool overlayAboveModal()`；`Splitter` 加 `insertWidget` / `removeWidget` / `indexOf`（树要按位插拔）。
- **渲染与线程加固**：`ThreadPool` 重写（剩余任务项计数、嵌套 `parallelFor` 串行降级、每项就地吞异常、`job_` 归零进锁）；`Renderer` 加重入保护（`rendering_` + RAII `ReentryGuard`）。起因是浮窗那条"堆块越界"崩溃，按原条件已无法复现，是否要给 Surface 补 epoch 仍未定（见 `DOCK_REVIEW.md` P0-1）。
- **字体引擎双路径**：内核只认 `FontEngine` 接口。**默认走自研 `TtfFontEngine`**（`nkfont` 直接解析 TTF/TTC），设 `NAKEDUI_FONT_ENGINE=gdi` 才回退 `Win32FontEngine`。度量口径 `em = round(pt*scale*96/72)`，`ascent` / `lineHeight` / `advance` 全按 `unitsPerEm` 折算；`font_engine_test` 拿 GDI 做 A/B（4 族 × 3 字号 × 4 字重组合 × 110 码位 = 4848 字形，advance 超差 9 个、最大 3px）。族名 → 文件留在平台层注入，内核不碰注册表；`nkfont/` 保持独立静态库目标 `nkfont`，源码就在仓库内，可单独 `cmake -S nkfont` 配置跑单测。
- **文本层扩维**：`layoutTextVertical`（竖排）、BiDi + 行尾禁则、`textLineAt` / `hitTestText` / `caretX` / `caretRect` / `selectionRects`、布局缓存（`setLayoutCacheCapacity`，实测排版 15.6x）、`subsetFontForText`、下划线/删除线度量（`FontEngine::decoration`）。`text_decoration_test` 截至本记录还有 7 条未过（折算位置/粗细 + 一处"居中时左侧留白处不应有线"），正在修。
- **新增测试与示例**：`dock_test`、`vertical_text_test`、`bidi_text_test`、`text_caret_test`、`text_cache_test`、`text_decoration_test`、`font_engine_test`、`color_glyph_test`、`font_catalog_test`、`variable_axis_test`、`json_test`；示例新增 `examples/dock_demo`，`tests/text_render_demo.cpp` 做渲染演示。`build.ps1` 目标数 28（3 个可执行 + 24 套单测 + 1 个渲染演示）。
- **依赖口径**：**零第三方依赖**。`nkfont/` 与 `src/core/json.h` 都是自研代码；把它放成一个单独目录只是为了和主库解耦（有独立静态库目标 `nkfont`，能单独跑单测），不代表它是别人的代码。公共头不带任何外部类型。

---

## 十、收尾清单（v1.60 审计）

> 本节是 v1.60 之后"还剩什么"的唯一权威清单：**§10.1 Ribbon 差集 / §10.2 库级缺口 / §10.3 顺序建议**。
> §5.1 是 Table 的历史设计记录（已收口），§5.2 是横切债务（仍然有效，本节不重复），§5.3 是已拍板"不做"的项。
> 写法固定为"PipeUI 有什么 → NakedUI 现在有什么 → 落地要点"；验收统一是 `build.ps1` 零告警 + `--verify` 0 differ + 相关单测 `fails=0`（再补一条断言更好）。

现状基线（2026-12-13，v1.60）：36,902 行自有代码（`src` + `include`，150 文件）+ 9,885 行字体子模块（`nkfont`，48 文件），30 个控件，24 套单测 + 1 个渲染演示，Ribbon 到 v1.58、Dock 与字体引擎到 v1.60。

### 10.1 Ribbon：与 PipeUI 的剩余差集

先把**已经对齐、不要再翻**的列清楚：页签条（自绘、关闭叉可常驻、双击折叠整条）、密度三档、溢出两档（整组折叠成组名按钮 + 右端「»」兜底）、折叠组的真组面板（flow 排版 + 嵌部件真控件替身）与双击展开、快速访问栏（贴右端、下拉清单常开多选、`▾` 自定义、`⋯` 溢出、默认容量 8 可配）、命令搜索（真 `LineEdit` + ↑↓/回车/Esc）、`RibbonCommandRegistry`（含 KeyTip 派生）、KeyTip（Alt 触发、前缀收窄、中文输入、点空白自隐）、拆分按钮两半各 hover、下拉按钮箭头随布局 + hover 显分隔线、滚动箭头的翻页带（与功能区同高、外侧圆角内侧直角、折叠态不出现）、画廊（画布/导轨/三格/展开网格/紧凑档缩小）、组启动器图标（直角箭头路径）、布局导出/导入（人类可读文本）。

#### A 档：宿主能感知、不改架构就能补（建议先清）

| # | 项 | PipeUI | NakedUI 现状 | 落地要点 |
|---|---|---|---|---|
| A1 | 键盘光标导航 | `startKeyboardNavigation` / `stopKeyboardNavigation` / `moveKeyboardCursor(dx,dy)` / `activateKeyboardCursor` | **无**。只有 ←→/Home/End 切页 + Alt KeyTip | 每页维护 `cursorIndex_`；方向键按几何邻接（同列上下、跨列左右），Enter 触发 `activateIndex`，Esc 退出并把焦点还给宿主；焦点环复用按钮已有的 focus 绘制，不新造一套 |
| A2 | 命令搜索的匹配面 | 文本 / 分类 / id / 快捷键四路匹配 + NFKC 归一（全角折半角） | 只按项文本子串、忽略大小写 | `Row` 加 `category` / `shortcut` / `keyTip` 字段；匹配后按"文本前缀 > 文本子串 > 其它字段"加权排序；归一化抽成 `normalizeForSearch()` |
| A3 | 变更信号 | `densityChanged` / `collapsedChanged` / `overflowModeChanged` / `ribbonHeightChanged` / `groupTitlesVisibilityChanged` / `keyTipsVisibleChanged` / `layoutOverrideChanged` | 缺这 7 个（现有 `clicked/toggled/currentChanged/pageCloseRequested/layoutImported/...`） | 宿主要靠它们做配置持久化，一处 setter 里发一次，注意别在 `layoutPages()` 里重复发 |
| A4 | 页 id 与页操作 | `movePage` / `renamePage` / `restorePage` / `hiddenPageIds` + `pageOrderChanged` / `pageRenamed` / `pageRestored` | 只有 `insertPage` / `removePage` / `setPageTitle`，全靠索引 | 给页加稳定 `pageId`（导出/导入也改用它），页签行支持拖拽换序，关闭的页进"隐藏列表"可恢复 |
| A5 | 外观开关 | `RibbonAppearance`：`showAllText` / `groupTitleUnderline` / `tabStyle` / `effects` | 只有 `density` / `overflowMode` / `groupTitlesVisible` / `style` | `showAllText` 让中项也带文字（现在只有图标）；组名下划线开关；`TabStyle` 方角/圆角两档 |
| A6 | 角色与批量启停 | `setRole` / `role` / `setCommandEnabled` | 只有 `setEnabled(id)` 逐项 | `RibbonCommand` 加 `roles`，按当前角色批量算 enabled；会员/只读场景要用 |
| A7 | 无障碍 | UIA（Qt 侧天然带） | **0**（无 IAccessible） | 先做 `role` / `name` / `state` / 焦点矩形四件；与 A1 的键盘导航一起做，否则屏幕阅读器没有游标 |

#### B 档：布局与自定义（工作量中等，价值高）

| # | 项 | PipeUI | NakedUI 现状 | 落地要点 |
|---|---|---|---|---|
| B1 | 布局覆盖（基线与差量） | `RibbonLayoutOverride`：`applyLayoutOverride` / `currentLayoutOverride` / `clearLayoutOverride` / `hasLayoutOverride` / `resetLayout` / `resetPage` / `resetGroup` / `resetItem` | 只有 `exportLayout()` / `importLayout()` 整份重建（导入会删页重建，项 id 保留） | 加"默认布局"基线 + 差量叠加；`importLayout` 改成不销毁页对象（就地改），否则宿主持有的 `RibbonPage*` 会悬空——这是目前最危险的一处 |
| B2 | 就地拖拽自定义 | `RibbonLiveDragMime` + `setCustomizeMode` / `moveCustomizeItem` / `moveCustomizeGroup` | **无**（`drag` 在 `ribbon.cpp` 里 0 命中） | 自定义模式叠加层：拖项跨组、拖组换序，落点画插入线，松手写差量并发 `customizeLayoutEdited` |
| B3 | 自定义对话框 | `RibbonCustomizeDialog` | **无**（只有快速访问栏的勾选清单） | 左树（页→组）+ 右列表（项显隐/上下移），回写 B1 的差量 |
| B4 | 宿主扩展位 | `setCornerWidget` / `addTabRowWidget` / `addTabRowTrailingWidget` / `setTabRowSearchWidget` / `tabRowLeadingGap` / `tabRowTrailingGap` / `setTabRowHeight` / `setTabRowControlSize` | **无**，页签行布局写死在 `layoutPages()` | 页签行改成"左槽位 + 页签 + 弹性 + 快速访问 + 搜索 + 右槽位"，高度与控件尺寸可调（宿主常要把自己的按钮塞进来） |
| B5 | 布局定位的稳健性 | `pageId` / `groupId` / `itemKey` 三段定位 | 靠**页标题 / 组标题**定位 | 标题一改、导入就错位；A4 的 `pageId` 一起做，`group` 与 `item` 也补稳定 key |

#### C 档：外观合成与形态（可挂起，但要知道欠着）

| # | 项 | PipeUI | NakedUI 现状 | 落地要点 |
|---|---|---|---|---|
| C1 | 页签 hover 预览 | `openPreview` / `dismissPreview` / `animatePreview` / `positionPreview` | **无** | 折叠态悬停页签 300ms 弹整页缩略；未折叠时可选"只高亮" |
| C2 | 折叠 / 切页动画 | `startCollapseAnimation` / `playPageTransition` | **无**（已约定动画暂不做） | 用 `anim.h` 的 tween 接：折叠高度 120ms、切页淡入；先做折叠这一条 |
| C3 | `PipeRibbonForm` | Ribbon 与无边框窗口/标题栏合一 | **无** | 与 Dock 的浮动窗口同期做，避免两次改 `Window` 层 |

### 10.2 库级：对照 PipeUI 的缺口

口径：PipeUI `lib/include/PipeUI/widgets` 有 **41** 个头（不含 ribbon/dock/dialog 这些模块目录），NakedUI `include/nakedui/widgets` 有 **30** 个控件（含 6 个 Dock 部件，Dock 已从“整块缺”转为“已落地”）。

**已有的 30 个**：`Button`、`CheckBox`（含 `RadioButton`）、`ComboBox`、`Dialog`、`FilterPanel`、`Image`、`Label`、`LineEdit`、`Menu`、`Panel`、`ProgressBar`、`Ribbon`、`ScrollArea`、`ScrollView`、`Slider`、`SpinBox`、`Splitter`、`Switch`、`TableView`、`TabWidget`、`TitleBar`、`Toast`、`Toolbar`、`VirtualList`，以及 Dock 的六个部件 `DockTypes`、`DockWidget`、`DockArea`、`DockContainer`、`DockManager`、`DockAutoHide`。

#### 控件层缺口（按价值排）

| 优先 | 缺什么 | 为什么现在缺它疼 | 备注 |
|---|---|---|---|
| P0 | **`TreeView` / 树表** | PDF 结构树、图层树、书签树全靠它；现在 0 命中，只能用 `VirtualList` 拼 | 需要"节点前缀和 + 展开态"的可见行映射，和 `TableView` 的 O(1) 定位同构 |
| P0 | **`PlainTextEdit`（多行编辑）** | 只有单行 `LineEdit`（`setWrap` 也还是单行控件）；脚注/备注/日志窗没法做 | 选区、滚动、IME 三件比 `LineEdit` 复杂一档 |
| P1 | `GroupBox` / `CardGroupBox` / `ContentPanel` | 属性面板、设置页的容器语义 | 与现成 `Panel` 差别在标题带与边框口径 |
| P1 | `Expander` / `AccordionMenu` | 折叠段落（属性分组、工具窗） | 组折叠的逻辑 Ribbon 里已有，可复用 |
| P1 | `SegmentedControl` | 视图切换（单页/连续/双页） | 自绘一条即可 |
| P1 | `BreadcrumbBar` / `StatusBar` | 路径条、状态条 | 纯布局 + 自绘 |
| P2 | `Popover` / `PopoverButton` | 非模态浮层（取色、属性弹层）的地基 | `Menu` 不能塞任意控件 |
| P2 | `ColorButton` / `ColorEditor` / `ColorPickerPanel` / `ColorPickerPopup` / `ColorPickerLivePopup` | 取色是 PipeDraw 的刚需 | 依赖 P2 的 `Popover` |
| P2 | `CommandLinkButton` / `CommandGroup` | 向导、引导卡 | 低优先 |
| P3 | `Sidebar` / `NavigationBar` / `DockSidebar` | Dock 已落地，`DockSidebar` 可以顺手做 | 与 `dock/` 强耦合 |
| P3 | `LoadingSpinner` / `StatusBadgeWidget` / `NotificationBadge` / `IconWidget` / `ResizeGrip` / `RoundedFocusFrame` / `PipeToolButton` | 零碎但便宜 | 可打包成一个版本号 |
| P3 | `DocumentTabs` / `DocumentWorkspace` | 多文档区（PDF 多标签） | 与 Dock 标签化打通 |
| P3 | `AbstractItemListWidget` | PipeUI 的列表基类 | 我们有 `VirtualList`，只在需要"列表基类"时再抽 |

> `FilterTableWidget` 不算缺口：等价物是 `FilterPanel` + `FilterTableModel`（§4.6 已落地）。

#### 模块层缺口

| 模块 | PipeUI | NakedUI 现状 | 缺口 |
|---|---|---|---|
| `dock` | `DockManager` / `DockWidget` / `DockAreaWidget` / `DockSplitter` / `DockAreaTitleBar` / `DockTitleBarButton` / `DockTypes` / `DockExport` | **已落地**：6 个部件 + 分割树 + 四步落点 + JSON v2 快照 + Flyout 自动隐藏 + 真中央块 | 尾项见 `DOCK_REVIEW.md`：`P1-3` 浮窗关闭只靠轮询、`P1-4` 恢复快照后浮窗无原位、`P2-1` 页签 tooltip、`P2-2` `setTitle` 不刷新标题带、`R2` 跨 HWND 拖拽、`R5` 竖排逐字堆、`R6` 页签溢出无下拉、`R8` 键盘导航三条、`clearLayout`/`collectWidgets` 只有声明 |
| `text` / 字体 | PipeUI 靠 Qt/GDI 字体 | `TtfFontEngine` + `nkfont`（GPOS、CFF、可变字体、彩色字形、子集化、回退链），默认走自研引擎 | 缺 `drawTextRotated`（竖排只能逐字堆）、`text_decoration_test` 7 条未过 |
| `dialog` | `Dialog` / `AboutDialog` / `ColorPickerDialog` / `FileExplorerDialog` / `ShellFileIconProvider` / `ToastNotifier` / `Dialogs` | `Dialog`（含 `OverlayPolicy::Modal`）、`Toast` 已有 | 缺 `AboutDialog`、`FileExplorerDialog`（含系统图标）、常用 `Dialogs` 集合；`ColorPickerDialog` 依赖取色系 |
| `effects` | `GlowEffect` / `WidgetEffects` / `SurfaceEffects` / `NumericTicker` / `RowSweep` / `DropHighlight` / `EffectSpecRegistry` | **0** | 整块缺。先做 `WidgetEffects` 的 hover/按下浮起，其余按需 |
| `animation` | `WidgetAnimator` / `WidgetAnimation` / `WidgetAnimationManager` | 有 tween 内核（`anim.h` / `easing.h`），无控件级编排 | 缺"并行/链式动画 + 暂停恢复 + 目标销毁自动摘除" |
| `icons` | `IconPainter` / `IconInk` / `WindowIcons` | `IconId` + `glyphs`（91 图标 / 266 轮廓）+ `svg.h` | 缺多色/墨迹分层绘制与窗口按钮图标集（现在窗口按钮是手绘） |
| `paint` | `GlyphFit` / `PrimitiveUtils` / `PipeUIStyleOption` | 有 `visual_paint.h` / `canvas.h` | 缺"基元复用层"（虚线圆角框、箭头、对勾等），Ribbon 里已出现重复实现 |
| `utils` | `AutoIconColor` / `BadgeUtils` / `BlurUtils` / `ButtonVariant` | `ButtonVariant` 已有（`button.h`） | 缺 `AutoIconColor`（按底色算图标对比色）、`BadgeUtils`、`BlurUtils`（背景模糊） |
| `tools` | `ThemeEditor` | **0** | 主题可视化编辑，等主题变量稳定后再做 |
| `resources` | `ResourceInitialization` | exe + `assets\` 目录 | 缺资源打包/初始化（字体、图标一次性注册） |
| `frameless` | `frameless/core` + `frameless/widgets` | `Window` 已自带标题栏、拖拽、贴边、多屏 | 缺 Snap Layouts（§5.2 P1）、真投影（§5.2 P1）、浮动窗口宿主 |

#### 平台与工程层

| 项 | 现状 | 缺口 |
|---|---|---|
| 后端 | 只有 Win32（`src/backend` + `src/platform/win32`） | Android 后端（`NativeActivity` + `ANativeWindow`，内核不动） |
| 无障碍 | 0 | UIA provider（与 §10.1 A7 同一条） |
| 国际化 | 0，文案内嵌 | 字符串表 + 运行期切换（`Menu`/`Ribbon`/`Dialog` 都会用到） |
| 表格进阶 | 见 §5.2 | 冻结列、位图倒排索引、查找到列索引、`TableDelegate` 抽象 |
| 光标形状 | I 型/手型等 | 需要 `SetCursor` 的形状表（`LineEdit`/`Link`/`Splitter` 各自设） |

### 10.3 建议顺序

1. **Dock 尾项收口** —— `P1-3` 浮窗关闭改回调、`P1-4` 恢复快照后记住原位、`P2-1` 页签 tooltip、`P2-2` `setTitle` 刷新标题带、删掉 `clearLayout` / `collectWidgets` 两个空声明、`R6` 页签溢出下拉、`R8` 的 Ctrl+Tab / Alt+数字。语义已经对上 PipeUI，剩的全是手感与键盘面。
2. **文本层收尾** —— `text_decoration` 的两处折算与那处绘制越界、把竖排/双向真正接进 `Label` / `LineEdit`（`drawTextRotated` 已于 2026-12-13 落地：轴点在基线左端、图元包围盒扩到旋转后范围，见 `FONT_ENGINE.md` §55）。
3. **Ribbon A 档**（A1 键盘光标 + A2 搜索匹配面 + A3 变更信号 + A4 页 id/页操作 + A5 外观开关）——做完 Ribbon 才算“可用且可集成”。
4. **Ribbon B1 + B5**（布局覆盖、导入不销毁页对象、稳定 key）——正确性问题，越晚改代价越大；B2/B3 拖拽与自定义对话框后置。
5. **基础部件补齐**：`TreeView` → `PlainTextEdit` → `GroupBox` / `Expander` / `SegmentedControl` / `BreadcrumbBar` / `StatusBar`。
6. **取色系 + Popover**（属性面板要用），随后 `effects` 的 hover 浮起；`dialog` 补 About / FileExplorer，`PipeRibbonForm` 直接复用 Dock 的浮窗宿主。
7. **Ribbon C1/C2**（页签 hover 预览、折叠动画）。
8. **长期**：Android 后端、UIA、i18n、资源打包、`ThemeEditor`。

> 一句判断：**Ribbon 的功能面已经到 85% 左右**，剩下的是"键盘/信号/布局差量"这类集成面；Dock 与字体引擎两块底座已经落地；真正的大缺口是 `TreeView`、`PlainTextEdit`、取色系三块，Dock 剩下的是手感与键盘面。

> **2026-12-13 更新**：Ribbon 的逐项缺口清单与批次编排已单独成文，见 `docs/RIBBON_GAP.md`（范围：PipeUI Ribbon 的全部能力，除"自定义模式就地拖拽"）。R1（变更信号 + 页 id + 页操作）已落地：`pageId / insertPageWithId / movePage / renamePage / closePage / restorePage`，以及 density / overflow / 组标题 / 折叠 / KeyTip / 高度 / 页序 / 改名 / 关闭 / 恢复十个信号；导出格式带 `id=`，旧文件导入自动补 id。
> **2026-12-13 补充**：新增 `include/nakedui/timer.h` 的 `nui::Timer`——`Application::startTimer` 的对象化包装（一次性 / 周期、`stop` / `restart` / `clear`、析构自动停、换代号防旧回调误触发）。Ribbon 的 Alt 150ms 延迟已改用它，后续控件不必再各自存 timer id。

> **2026-12-13 框架对话框增强**：`Dialog` 补了宿主侧真正会缺的四个口子，默认消息框/确认框观感不变（像素基线 0 differ）。
> - `setCardWidth(px)` / `cardWidth()`：0 = 自动（仍 460dp 上限），非 0 夹到 [240dp, 可用宽]；宽版对话框不再被 460 卡死。
> - `setCardMaxHeight(px)` / `setBodyMinHeight(px)`：卡片限高与正文最小高度，避免两栏内容少时卡片忽高忽低、内容多时顶出屏幕。
> - `setBodyScrollable(bool)`：自定义正文装进 `ScrollArea`，超高自动出滚动条；开/关都可就地搬家（控件指针不变、不重建）。
> - `buttonAt(i)` / `setButtonEnabled(i,bool)` / `buttonEnabled(i)`：主按钮可置灰（“应用”无改动时）；置灰后回车不再触发默认按钮。
> - 顺带说明：本机工具链里 CMake 已从 `CMake_V4.3.2` 升到 `CMake_V4.5.1`，旧 `build/` 缓存里的 `CMAKE_COMMAND` 失效（`ninja` 报 `CreateProcess failed`）。用新路径跑一次 `cmake -S . -B build` 重新生成即可，源码无改动。

> **2026-12-13 Ribbon 自定义对话框（R8 · B7 续）**：`openCustomizeDialog` 从 400×340 的窄版换成 760dp 宽、720×430 正文的两栏视图。
> - 右列结构树直接读草稿 `RibbonLayout`（`exportLayoutModel()` 一份），页/组/项三级勾选；改动只落草稿，`应用` 按 `layoutEquals(draft, export)` 判定，没有差异就置灰，点「应用」才 `applyLayout`。
> - 两列各自滚动（左列命令清单常常比右列长）、各带细滑块，鼠标在哪个列滚哪个列。
> - 结构树支持 ↑/↓ 选行、空格/回车勾选，选中项自动滚进视野。
> - 左下角「恢复默认布局」只改草稿：走新增的 `RibbonBar::defaultLayoutModel()` 读默认基线，没记过基线时退化成"全部显示"。
> - 附带踩坑：`Dialog` 的按钮点击后一定关框，所以"恢复默认"这种非提交动作不能做成底部按钮，放进了视图内；另外单测里直接调 `Dialog::keyPressEvent` 会在事件分发标记为假时同步 delete 对话框（真机上走 `Window::frameKeyPress`，`inEventDispatch_` 为真，是延迟回收），测试改走 `win.frameKeyPress`。

> **2026-12-13 新控件 `TreeView`**：`include/nakedui/widgets/treeview.h`，`TreeView : public ScrollView`，复用滚动条/滚轮/焦点描边，行不建控件、全在 `paintContent` 里画。
> - 结构：`addNode/insertNode/removeNode/clear`、`parentOf/childCount/childIdAt/depthOf`；节点挂 `text/icon/data/dim`，调用方用 `data` 存自己的标识（Ribbon 里挂 `P|页id`、`G|页id|组号`、`I|页id|组号|项号`）。
> - 勾选：`CheckMode{None,Checkbox,TriState}`。**Checkbox 档父子各管各的**（勾父不连带子、子节点变动也不把父节点改成半选），TriState 档才由子节点汇总父节点。这条一开始写成"两种档都汇总"，结果 Ribbon 里勾一个叶子把整页连带取消，改掉后补了 `[6]` 用例。
> - 选择：`currentId/setCurrentId/currentChanged`，`activated` 走双击/回车；键盘 ↑↓ / PageUp/Down / Home/End / ←（先收再回父）/ →（先展再进首子）/ 空格勾选。
> - 度量：固定行高（默认 24dp）+ 缩进（默认 16dp）；文字走 `TextClip|TextEllipsis`，不横向滚。
> - 单测 `tests/treeview_test.cpp` 6 组，含绘制指令计数（描边框 → 勾选后变 `FillRoundRect`）与命中（点箭头/点勾选框/点整行）。

> **2026-12-13 Ribbon 自定义对话框切 TreeView**：右列的自绘结构树整块删掉，换成真控件 `TreeView`，视图不再自己算行高/滚动/命中。
> - 视图仍在 `paint` 里画左列命令清单与左下角「恢复默认布局」，右列由树自己填满 `Rect(leftWidth+1, 0, 余宽, 高)`，在 `resizeEvent` 里跟左列宽度一起算。
> - 勾选回写：`checkChanged` → 按 `Ref{node, page, group, item}` 找草稿下标改 `visible`；之后只刷新灰显（祖先隐藏 → `setDim`），**不重建树**，否则当前选中会丢。
> - 焦点口径：视图不抢焦点，`keyPressEvent` 把方向键/空格转给树，`Key_Return` 原样返回 false 交给对话框的默认按钮——否则在树里按回车只会“激活节点”，“应用”永远按不到。
> - 默认选中第一页（`selKey_` 为空时），否则一打开对话框按方向键第一步落在空处。测试在第二次打开对话框时踩到过这个。

> **2026-12-13 TreeView 拆出数据模型（与 TableView 同构）**：`include/nakedui/tree_model.h` 定抽象 `TreeModel`（结构 `rootCount/childCount/childAt/parentOf/indexOf`，行内容 `columnCount/cellText/columnAlign/nodeIcon/nodeDim`，勾选 `checkable/checked/indeterminate/setChecked`，信号 `changed/nodeChanged/checkChanged`），`include/nakedui/vector_tree_model.h` + `src/core/tree_model.cpp` 给内置的 `VectorTreeModel`。`TreeView` 只认 `TreeModel*`：外部模型生命周期归调用方，没设就用自带的那个（旧接口 `addNode/setText/setCheckState` 全部转发给它，外部模型下退化为空操作）。
> - 多列：`setColumnWidth(col, px)`，`0` = 吃剩余；列数来自 `Model::columnCount()`。第 0 列是树列（缩进/箭头/勾选/图标），其余列只画文字并按模型对齐；新增 `cellClicked/cellDoubleClicked(int id,int col)` 与 `nodeDoubleClicked(int id)`。
> - 勾选语义分两档：`Checkbox` 父子各管各的（`VectorTreeModel::setCheckAggregation(false)`），`TriState` 才汇总与级联。默认 `CheckMode::None`。
> - 单测 `tests/treeview_test.cpp` 6 组，`fails=0`。

> **2026-12-13 Ribbon 自定义对话框按 PipeUI `RibbonCustomizeDialog` 还原**：`RibbonCustomizeView` 整块重写，形态与 PipeUI 一致。
> - 顶部搜索框（占位「搜索命令…」）+ 一行说明；中间 `QSplitter` 等价物是并排两棵 `TreeView`。
> - 左树 = 命令目录：分类为不可勾父节点（`VectorTreeModel::setCheckable(catId,false)`），命令节点带勾选，勾 = 该命令在草稿里可见（`visible` 映射 PipeUI 的「在 working 里」）。注册表里没登记、但布局里出现的命令另挂「未登记的命令」分类，否则用户勾不到。搜索按分类/标题/id 折叠过滤。
> - 右树 = 布局结构，两列：第 0 列页/组/项描述（`文字：xx`、`间隔 60`、`柱状图（第 2 项）`），第 1 列尺寸（`自动/小/中/大`），`setColumnWidth(1, dp(76))`；页/组双击行内改名（`LineEdit` 浮在行上，空标题不接受），点第二列弹尺寸菜单。
> - 底部一排：`上移/下移/移除/恢复选中`，右端 `恢复全部默认`，最右 `应用`（只落实不关窗，`layoutEquals(draft, export)` 没差异就置灰）。对话框按钮只留 `取消` / `确定`（`确定` = 应用 + 关框，回车走它）。
> - 基线：`defaultLayoutModel()`，没记过就退化成「当前全显示」，恢复类按钮才有地方回。
> - 能力边界：`RibbonBar::applyLayout` 只处理已存在的页/组，**造不出新页新组**，所以 PipeUI 的 `新建页/新建组` 这一版没做（要做需给 `RibbonBar` 加页/组构造接口）。
> - 踩坑：左树 `setCheckState` 是在模型发信号的过程中，回调里再 `catalog_->clear()` 会把模型从脚下抽掉；改成回调不重建左树（勾选状态本来就是用户刚点出来的）。

> **2026-12-13 快速访问栏统一 / 画廊绑表 / RibbonForm 整壳**
> - `RibbonQuickAccessModel`（`Item{id,icon,tooltip,checked}` + `Signal<> changed`）成为 QAT 的唯一数据源：`RibbonBar` 内建那排与独立 `RibbonQuickAccessBar` 通过 `setModel` 指向同一个实例，几何公式没动。
> - `RibbonGalleryEntry::commandId` + `RibbonCommandRegistry::changed`：画廊条目绑到注册表后，文字/图标/勾选/可用性都现读表；页面内部统一走 `galleryCommand / galleryEntryIs*` 一组助手，绘制、tooltip、折叠组菜单、弹层、`activateEntry` 全走同一路径。`setGalleryCommandId / galleryCommandId` 用来显式绑/解绑。
> - `RibbonForm`（`include/nakedui/widgets/ribbonform.h`，`src/widgets/ribbonform.cpp`）：TitleBar + Ribbon + QAT + 搜索 + workspace 的组合壳。`ChromePlacement::TitleBar`（默认，QAT 与搜索都进标题栏）与 `TabRow`（QAT 左、搜索右）两种摆放，切换只摘不删；`setWorkspaceWidget` 接管正文几何，旧控件只 `releaseChild`；折叠走 `ribbonHeightChanged` 重排；整壳底板与标题带都用 `resolveRibbon(theme).tabStripBg`。
> - `RibbonBar::openCommandSearch()` 公有化转发 `openCommandPalette()`，外部入口不再依赖页签行上的搜索按钮。
> - 注册表语义：`RibbonBar` 仍持有值成员注册表，`RibbonForm::setCommandRegistry(reg)` 只做一次性镜像，之后统一用 `commandRegistry()` 改壳里那份（`changed` 已接全条刷新）。
> - 验证：`ribbon_test` 新增 `[10b] [11b] [32]`，`fails=0`；`treeview_test` / `dock_test` `fails=0`；`--verify` 0 / 8294400 px differ。

> **2026-12-13 RibbonForm 一体化 / 布局建页建组**
> - `RibbonForm::syncChromeMetrics()`：标题带高度 = 功能区页签行高（`tabHeight/scaleFactor` 折回逻辑像素），配合同底色与透明底边线，标题栏和功能区读起来是一条 chrome；换主题、换密度、折叠都会经 `ribbonHeightChanged` 重算。
> - `applyLayout` 现在会建页（`addPageWithId`）、建组（`RibbonPage::addGroupWithId`）、建项（`addCommand`），布局从"只能覆盖已存在结构"变成"结构权威"；轻量项（`label:`/`spacer:`）仍然只能由宿主自己加。
> - 自定义对话框补上 `新建页` / `新建组`，新页自带一个空组，建完进入行内改名；新命令的落点跟随当前选中的组。
> - 验证：`ribbon_test [32][33]`、`treeview_test`、`dock_test` 全 `fails=0`，`--verify` 0 / 8294400。
