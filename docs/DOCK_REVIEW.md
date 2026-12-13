# Dock 模块移植 · 审查清单

日期：2026-12-13 夜（第二轮）
范围：把 `D:\QtProject\PipeUI\lib\{include,src}\...\dock\*` 的停靠系统按语义 1:1 搬到 NakedUI（纯 Win32、零依赖、自绘），
同时补上库里缺的三块基础能力：**Tab 键盘导航 / 模态对话框 / Toast**。
PipeUI 源码全程只读，未改一行。

状态：能编译（零告警）、单测全绿、像素回归 0 differ、四张现场图都对。
本轮新增的三件事都落地了：**JSON 快照 / 真中央块 / Toast 抬到模态之上**；P0 那条踩堆**按现条件无法复现**，
已改成"三处纵深防御"，详见 §4。

---

## 0. 怎么跑

```
.\build.ps1
.\build\ut\dock_test.exe                  # 8 组 dock 用例，末行 fails=0
.\build\ut\json_test.exe                  # 8 组 JSON 用例（往返/转义/坏数据/深度），末行 fails=0
.\build\nakedui_bench.exe --verify        # 像素回归，应为 0 / 8294400 px differ
.\build\dock_demo.exe                     # 停靠示例（常规四向布局）
.\build\dock_demo.exe --demo-float        # 起来就把「属性」浮出成独立窗口
.\build\dock_demo.exe --demo-json         # 存快照 → 恢复 → Toast 报字节数与结果
.\build\dock_demo.exe --demo-autohide     # 起来就把「属性」收进右侧竖条
.\build\dock_demo.exe --demo-toast --demo-dialog   # 三条 Toast + 一个模态框
```

截图（都在 `docs/images/`）：`dock-overview.png` 常规布局 + JSON 恢复提示、`dock-float.png` 浮窗、
`dock-autohide.png` 自动隐藏、`dock-dialog-toast.png` 对话框 + Toast。

---

## 1. 交付物

新增（Dock 本体）：

- `include/nakedui/widgets/docktypes.h` + `src/widgets/docktypes.cpp`
  DockSide / DockSides 位掩码 / DockFeature / DockDropTarget / 十字落点几何（metric、areaCrossCells、containerCrossCells、cellHit、occupancyRect）
- `dockwidget.h/.cpp` — 一块内容 + 标题 + 能力位，只管"被谁收养"
- `dockarea.h/.cpp` — DockTitleBar（页签条 + 菜单/自动隐藏/浮动/关闭四键）+ DockArea（页签组）
- `dockcontainer.h/.cpp` — 分割树、四步落点判定、落点预览、落点应用、摘/挂区域、**JSON 布局序列化**
- `dockmanager.h/.cpp` — 面板增删、浮动、自动隐藏、拖拽编排、**JSON 状态快照 v2**、真中央块、视角、右键菜单、F6
- `dockautohide.h/.cpp` — 竖条（DockAutoHideBar）+ 弹出层（DockFlyout）
- `dialog.h/.cpp` — 模态对话框 + `showMessageDialog` / `showConfirmDialog`
- `toast.h/.cpp` — ToastHost 浮层 + `Toast::show/success/warning/error/clear`
- `examples/dock_demo/main.cpp`、`tests/dock_test.cpp`

新增（基础能力，第二轮）：

- `src/core/json.h` + `src/core/json.cpp` — **自带的极简 JSON**（147 + 360 行，含注释；零依赖，内部头不进公共 API）。
  只做快照需要的那点事：null/bool/number/string/array/object（对象保插入顺序）、容错解析（失败返回 discarded，永不抛）、
  `dump(indent)`、`parse(text)`；深度上限 64、`\uXXXX` 与代理对、坏数据全拒。`tests/json_test.cpp` 8 组 40+ 断言。
  > 曾短暂 vendored 过 nlohmann/json 3.11.3（MIT，24,765 行 / 920KB），核对完"只用到 5 个操作"后删掉，回归零依赖。

改动：

- `window.h/.cpp` — `OverlayPolicy::Modal`、Tab 焦点链（`focusChain/focusNext/focusNextWithin/collectFocusables`）、
  未处理键沿祖先链冒泡、模态关闭后焦点回填、**新增 `raiseOverlay`（把已挂着的浮层挪到链尾）**
- `widget.h` — **新增 `virtual bool overlayAboveModal() const`**，默认 false
- `splitter.h/.cpp` — `insertWidget/removeWidget/indexOf`（树要按位插拔）
- `src/core/thread_pool.{h,cpp}` — 重写（剩余任务项计数 + 嵌套串行降级 + 每项吞异常）
- `src/raster/renderer.{h,cpp}` — 重入保护（`rendering_` + RAII guard）
- `CMakeLists.txt` — 源列表 + `dock_test` + `dock_demo` + `third_party` 的 PRIVATE include

---

## 2. 与 PipeUI 一致的部分（照抄的不是代码，是语义）

- **根永远是一个 Splitter**；只有一块区域时根只有 1 个子项。
- **同向插、异向包**：新区域与参照区域父分割器同向就插在参照前/后；异向才把参照区域包进一层新分割器。
- **只摘不塌陷**：摘掉区域后父分割器剩 1 个子项也留着，只有 0 子项的空壳才上收。
- **落点四步优先级**：① 压页签 → 插到该页签前/后；② 容器四边 → 贴边新建；③ 区域十字五格；④ 页签条空白 → 并组。
- **十字几何按 `DropIndicator.cpp` 复刻**：区域级 = 中心方阵 + 四向各推一格；容器级 = 四条等厚边带 + 中心方阵。
  `metric = max(40, 字高×3)`，且不超过宿主短边 1/3，最小 20。
- **新区域占比**：容器级落点给 1/3，区域级给 1/2。
- 关闭/重开面板保留对象与内容状态；浮出/停回不重建内容。
- 双击标题带空白 = 浮出/收回；标题带右键菜单含 浮动/自动隐藏/分隔/关闭/关闭其他/关闭全部。
- F6 / Shift+F6 在区域间轮换焦点。
- **中央块**：不许并页签、不许浮出、不许自动隐藏、不许拖走；四周贴边新建可以，戳到它身上就只能并页签。

---

## 3. 需要你拍板的差异（逐条）

### R1 布局持久化：JSON v2 ✅ 已按你的指示实现，且 JSON 是自己写的（零依赖）

先回答"JSON 库有多大 / 能不能自实现"：**能，而且已经换掉了。**

| 方案 | 规模 | 结论 |
|---|---|---|
| nlohmann/json 3.11.3 | **24,765 行 / 920KB** 单头（非注释非空 18,815 行） | 我们用到的只有 5 个操作，其余全是模板器械 |
| RapidJSON | 头文件 ~2 万行 + 少量源码 | 快，写树却更啰嗦 |
| simdjson | 需编译、绑指令集 | 只读不写，还得再找一个写库 |
| **自实现（现已采用）** | **json.h 147 行 + json.cpp 360 行 ≈ 500 行（连注释）** | 快照这点需求 500 行足够，坏数据行为自己说了算 |

自实现的边界（写在 `src/core/json.h` 顶部注释里）：值类型只有 null/bool/number(double)/string/array/object，
对象保持插入顺序（dump 稳定、可比对），解析支持标准语法 + `\uXXXX` + 代理对、深度上限 64，
**不支持**注释、尾逗号、单引号字符串——手改文件时这几样会直接判坏数据。
`parse()` 永不抛异常，失败返回 `isDiscarded()`；`operator[]` 缺 key / 越界一律给 null，不崩。

换完的验证：**同一份布局 dump 出来仍是 1952 字节**（与 nlohmann 逐字节相同的输出），
`tests/json_test.cpp` 8 组 40+ 断言全绿，`dock_test` 的 JSON 用例（往返、坏数据、浮窗/自动隐藏恢复）全部通过。
`third_party/nlohmann/` 已删除，`CMakeLists.txt` 里那条 PRIVATE include 也撤了——**依赖数回到 0**。

格式（`saveState` 产出，`dump(2)`）：

```json
{
  "format": "nakedui.dock",
  "version": 2,
  "central": "__central__",
  "tree": { "type": "split", "orientation": "h", "sizes": [300, 900], "children": [
      { "type": "area", "current": 0, "docks": [{ "id": "project", "title": "项目" }] },
      { "type": "split", "orientation": "v", "sizes": [560, 280], "children": [
          { "type": "area", "current": 2, "docks": [
              { "id": "props", "title": "属性" }, { "id": "layers", "title": "图层" }, { "id": "history", "title": "历史" }] },
          { "type": "area", "current": 0, "docks": [{ "id": "output", "title": "输出" }] }] }] },
  "docks": [{ "id": "props", "title": "属性", "mode": "floating" },
            { "id": "layers", "title": "图层", "mode": "autohidden", "side": "right" }],
  "floating": [{ "docks": ["props"], "active": 0, "rect": [620, 240, 374, 298] }],
  "autoHide": { "left": [], "right": ["layers"], "top": [], "bottom": [] }
}
```

恢复顺序（`restoreState`）：① 所有 Floating/AutoHidden 面板先停回容器并清记忆 → ② 按 `tree` 重建分割树 →
③ 还原中央块钉住状态 → ④ 按 `autoHide` 各边收回侧条 → ⑤ 按 `floating` 逐组浮出并覆写窗口几何。

**V1 那套 `D1|A|...` 文本格式已彻底删除**，不接受读旧数据（快照只在内存里，没有磁盘遗留）。

差异（如实记）：快照里**没有存"浮出前它在树里的位置"**。所以恢复后再手动"停回"，位置是"追加到根分割器末尾"，
不是它浮出前那一格。要彻底对齐 PipeUI 得在 `floating[]` 里加一个 `origin`（分割器路径 + 索引），估 30 行。

### R2 浮窗是独立的无边框 Window，不是 QDockWidget 顶层窗

内容还是同一块 DockArea（不复制），所以滚动位置、选中项不丢。
代价：**跨 HWND 拖拽不支持** —— 浮窗里的页签不能拖回主窗，主窗也不能把页签直拖进浮窗。
现状兜底：浮窗双击标题带 / 右键菜单「停回」。要做真拖拽得有全局鼠标捕获（`SetCapture` 跨线程不可靠）或 `WH_MOUSE_LL` 级钩子。
**建议**：先按现状，把「停回」做成浮窗标题带上的一个显式按钮，别只靠双击。

### R3 自动隐藏用 Flyout 浮层，不是 AutoHideDockContainer

PipeUI 是"再挂一个容器窗口"；这里是挂在主窗上的 `DismissOnOutsideClick` 浮层（300×360dp），点外面就收。
好处：不引入第二个 HWND。代价：弹出层不能拖到屏幕别处、不能并排两个。
**建议**：保留。真要多面板同弹，改成"钉住"多开浮层即可。

### R4 Toast 与模态的关系 —— 你问的"模态期间"是什么意思 ✅ 已按"抬层"实现

**指的是：模态对话框已经开着的时候，代码里又调 `Toast::show(...)`。**
第一轮的做法是"检测到窗口有模态浮层就直接 return"，也就是说对话框弹着的时候 Toast **被静默吞掉**，用户什么也看不到。
问题是现实里最常见的 Toast 恰恰是"对话框里点了删除 → 失败/成功提示"，吞掉就等于没反馈。

现在的做法（两处小改）：
1. `Widget` 加一个虚函数 `overlayAboveModal()`，默认 false，只有 `ToastHost` 返回 true；
2. `Window::addOverlay` 在挂模态层时，把已经挂着且 `overlayAboveModal()` 的浮层重新挪到链尾；
   Toast 自己 show 时也调一次 `Window::raiseOverlay(host)`。

于是视觉顺序是：内容 → scrim → 对话框卡片 → **Toast**（压在遮罩上方、能看清），
但 Toast 仍然 `InputTransparent`，点它下面的对话框按钮照样点得着，模态阻断也不受影响（单测有三条断言锁这个）。
**待你拍板**：Toast 该不该压在遮罩之上？PipeUI 里 Toast 是顶层窗，天然在上面；这里按"看得见 + 不抢输入"处理了。

### R5 竖排文字：Canvas 没有 rotate，用逐字堆叠近似

`DockAutoHideBar` 的竖标签是"一个字一行"画出来的，不是旋转 90°。中文看着还行，英文/数字会很怪（`P` `r` `o` `p` 一列）。
**建议**：给 Canvas 补一个 `drawTextRotated`（D2D 有 `SetTransform`），或者竖条只显示图标 + tooltip。

### R6 页签溢出：只压宽 + 裁切，没有滚动/下拉

宽度 `clamp(文字+24, 76, 190)`，压到 76 还放不下就裁掉尾巴，看不到的页签只能靠 Ctrl+Tab / 左右键找。
**建议**：加一个「溢出下拉」（标题带末尾一个 ▾，列全部页签）。这是 PipeUI 也有的东西，值得补。

### R7 `setCentralWidget` ✅ 已按"真做"实现

不再是把内容塞进第一块区域就完事。现在：

- 中央工作区是**一枚普通 DockWidget**，id 固定为 `DockManager::CentralDockId`（`"__central__"`），登记进 `docks_`；
- 首次调用时建出来放进 `firstArea()`（没有区域就 `addDockWidget(Center, ...)`），`setCentralWidget(nullptr)` 撤掉并把能力位还原；
- `applyCentralState()` 把能力位钉成**只剩 `Closable`**，`setAllowedSides(DockSidesAll)`，
  所以标题带上自动少掉"浮动 / 自动隐藏"两个键（`DockTitleBar::buttonRect` 本来就按能力位决定画不画）；
- 守卫落在 PipeUI 相同的五处：`setDockWidgetFloating`（on）、`setDockWidgetAutoHidden`（on）、`beginDockDrag`、
  `DockContainer::addDockWidget` 的 `side==Center` 分支（只挡"并页签"，旁边切一刀仍允许 —— 和 PipeUI 原注释一致）、
  以及 `dropTargetAt` 里原有的 `underIsCentral`（页签/十字/容器中心三处）。

**待你拍板**：我把 `Closable` 留着了（PipeUI 的中央块也能关，关掉后容器塌成空的）。如果你要"钉死到不能关"，说一声，一行改掉。

### R8 键盘导航只做了这几件事

已实现：Tab/Shift+Tab 焦点链（含模态内循环）、F6/Shift+F6 区域轮换、标题带上的左右键切页签、Ctrl+W 关当前页、下键把焦点交给内容。
没做：Ctrl+Tab / Ctrl+Shift+Tab 跨区域切页签、Alt+数字 跳第 N 块面板、方向键在区域间移动焦点。
**建议**：这三条是"体感"分水岭，尤其 Ctrl+Tab。要不要一次补齐，你定优先级。

---

## 4. 已知缺陷

### P0-1 浮窗绘制踩堆 —— **本轮按原条件无法复现**，已改为三处纵深防御

第一轮 gdb 抓到的现场是 `Heap block modified ... past requested size of 8`，
栈在 `scanContours<Rasterizer::fill(...)>` ← `Rasterizer::fill` ← `Renderer::drawPrim` ← `Renderer::drawTile` ← `ThreadPool::workerLoop`。

本轮复现尝试（全部存活、无堆破坏）：

1. 最小宿主（Center + Right 两页签 + `setFloating(true)`），单线程 / 多线程（`engineConfig().multithreaded` true/false）各跑 4s；
2. 完整 demo 树 `--demo-float` 连跑 8 次；
3. 鼠标扫过浮窗 200 次；
4. `SetWindowPos` 改尺寸 120 次。

所以按"真实缺陷也修、纵深防御也加"两路补：

- **`ThreadPool` 重写**：原来 `remaining_ = workers + 1` 按"参与者"计数、`job_ = nullptr` 在锁外裸写、无重入保护。
  现在 `std::atomic<int> remaining_` 记**剩余任务项**，`ItemGuard` 析构减到 0 才 `done_.notify_all()`；
  每项就地 `try/catch(...)` 吞异常（异常逃出去会让调用线程跳过 `done_.wait`，正是踩堆入口）；
  `job_ = nullptr` 移进锁内；新增 `std::atomic_flag running_`，嵌套 `parallelFor` 直接串行降级。
- **`Renderer` 重入保护**：新增 `bool rendering_`，`render()` 开头 `if (rendering_) return;` + RAII `ReentryGuard`，
  防止同一窗口第二条 paint 路径在 worker 读 `prims_` 时就地清空它。
- **浮窗自身**：`floatArea` 换宿主后显式 `area->setVisible(true)`（见下条）。

**尚未证伪的猜想**：`WM_DPICHANGED` 让第二个 HWND 的 Surface 重建时，排队 tile 还拿着旧指针。
真凶若在这儿，得给 Surface 加 generation/epoch。现在没法复现，就没动 Surface。

### P1-1 ✅ 已修：多页签组里浮出一个，停回会掉到最前

`takeAreaFor` 造出来的 solo 区域**还没入树**，直接 `detachArea` 只能拿到 `index=-1`，停回被夹到 0。
现在浮出前先记下参照区域的父分割器与索引，把 solo 临时插到它后面再摘，placement 就带正确的 `index`。
单测断言 `index=1`（`停回位置不是最前`）。

### P1-2 ✅ 已修：浮窗里一片空白（看不到标题带、看不到内容）

`detachArea` 里有 `area->setVisible(false)`（防"摘下来还在原处画一遍"），但浮出路径换完宿主没有再露出来，
于是浮窗只有一个背景框。修法一行：`floatArea` 里 `setParent(w)` 之后 `area->setVisible(true)`。
`docs/images/dock-float.png` 是修好后的现场（标题带「属性」+ 四个键 + 正文）。

### P1-3 浮窗关闭只靠轮询

`DockManager::animate()` 里每帧检查 `floatWindows_` 的窗口是否还在，靠这个把 Alt+F4 关掉的面板收回来。
能用，但意味着**导航器必须每帧跑**（`setAnimated(true)` 常驻）。更干净的是接 `frameClose` / 关窗回调。

### P1-4 恢复快照后浮窗没有"原位"记录

见 R1 末尾。恢复出来再手动停回，位置是"追加到根分割器末尾"。

### P2-1 页签标题没有 tooltip

宽度压到 76 之后标题会被省略号截断，鼠标悬停没有完整标题。PipeUI 是有的。

### P2-2 `DockWidget` 的 `title()` 改动不会触发 `area->titleBar()->update()`

`setTitle` 里只 `update()` 了自己，页签上的字要等下一次重绘才更新（拖动/悬停时看起来像"没生效"）。

### P2-3 窗口标题只显示一个字符

`Window::Window(const std::string&)` 传 `"NakedUI · Dock 停靠系统演示"`，`GetWindowText` 拿到的是 `N`。
不是 Dock 的问题，是 `Window` 的窄→宽转换在第一个非 ASCII 字节处断了，顺手记一笔。

---

## 5. 只有声明、没有实现的

- `DockManager::clearLayout()`、`DockManager::collectWidgets(Widget*)` —— 头文件里挂着，`.cpp` 里没有，目前也没人调。
  要么实现（清空所有面板/收集所有可停靠控件），要么从公开 API 里删掉。**建议删**，等真有需求再加。

## 6. 常量与默认值（要你确认的手感）

| 项 | 值 | 备注 |
|---|---|---|
| 标题带高 | 32dp | 和 PipeUI 一致 |
| 标题带按键宽 | 28dp | 四个键 = 112dp |
| 页签宽 | clamp(文字+24, 76, 190) | 压不动就裁 |
| 自动隐藏条宽 | 28dp | 单个竖标签长 96dp |
| 拖拽起手阈值 | 5dp | 小于它算点击 |
| Flyout 尺寸 | 300×360dp | R3 |
| Toast | 最多 4 条，淡入 120ms / 淡出 180ms | R4 |
| Dialog 入场 | 140ms | |
| 十字 metric | max(40, 字高×3)，≤ 短边/3，≥20 | 照 DropIndicator |
| 浮窗最小尺寸 | 320×240dp | `floatArea` 里的 `dp(320)/dp(240)` |
| 浮窗初始落点 | 主窗左上 + (120,80)dp | 避免完全盖住原位置 |

命名上还想听你一句：`showDockContextMenu` / `focusNextArea` / `scheduleDelete` 这几个要不要进公开头文件？现在都在 `DockManager` 的 public 区。

---

## 7. 验证记录

- `build.ps1`：29 个目标全绿、零告警。
- 单测：`build/ut/` 下 26 个可执行全跑；`dock_test` 末行 `fails=0`（含 `testJsonSnapshot` / `testCentralWidget` /
  Toast 模态期 3 条 / 浮窗可见性 3 条 / 停回位置 1 条），新增 `json_test` 8 组 `fails=0`。
- 像素回归：`nakedui_bench --verify` → `0 / 8294400 px differ (0.0000%), max channel delta = 0 [threads=20]`；
  单线程/多线程逐像素 0 差异。
- 人工出图：`dock-overview.png`（中央块只有菜单+关闭键、右侧三页签、底部 Toast「快照 1952 字节：恢复成功」）、
  `dock-float.png`（浮窗有标题带和正文）、`dock-autohide.png`、`dock-dialog-toast.png`。

开发中真踩到的坑（都已经在代码里修掉）：

1. `DockArea::addDockWidget` 的 `index=-1` 被 `clamp(-1,0,n)` 夹成 0 → 新页签永远插到最前。
2. 同一面板重复 add 会插两份 → 加"已在本组则调页序"分支。
3. 跨区域搬面板时旧区域名册残留 → add 前先 `prev->removeDockWidget(dock,false)`。
4. `becameEmpty` 没人连 → 空区域不收 → 在 `createArea/makeArea` 里统一连 `removeArea`。
5. ToastHost 既当子控件又当浮层 → 窗口析构双重 delete → 改成 `Widget(nullptr)` + `adoptTransient`。
6. 键盘不沿祖先链冒泡 → 焦点在按钮上时 Esc 关不掉对话框。
7. `detachArea` 藏了区域，浮出后没露出来 → 浮窗一片空白（P1-2）。
8. 恢复快照时面板还没进树、`dock->area()` 为 null → 自动隐藏/浮出前先 `makeArea` 造壳；
   同组多页签只收走一个 → `count()>1` 时先 `takeAreaFor(dock)`。

---

## 8. 明天建议的审查顺序

1. 走一遍自研 JSON 与快照（`json_test` 已有 8 组断言），以及要不要补 `floating[].origin`（P1-4）。
2. 拍 R7 的"中央块能不能关"，和 R4 的"Toast 压在遮罩之上"是否符合你的审美。
3. 手感走查：页签压到 76 的裁切（R6）、竖排英文（R5）、跨 HWND 拖拽（R2）。
4. 清 API 面：删 `clearLayout/collectWidgets`，定 P2 那几条小修要不要一起做。
5. P0 若在真机复现，先把 `WM_DPICHANGED` 前后的 `Renderer::render` 调用顺序打出来（`rendering_` 已有重入日志位）。
---

## 9. 第三轮（脱离 Qt 收尾，2026-12-13 凌晨）

这一轮把上一轮清单里"Dock 还缺什么"全部补齐，口径仍然是 PipeUI 的语义，不是另设计一套。

### 9.1 页签溢出改滚动键（对齐 `PipeTabBar`）

`DockTitleBar` 不再把页签硬压到 76dp 挤成一排，而是：

- 放得下 → 平铺，页签宽 = 文本宽 + 24dp，夹在 76~190dp；
- 放不下 → 两端各让 18dp 给 `‹` / `›`，页签保持自然宽从 `scroll_` 起铺，铺到边界就停；
- 滚到头那一侧的箭头画 `textDisabled`，悬停另一侧高亮 `controlHover`；
- 标题一律走 `TextEllipsis`，悬停页签 `setToolTip(全名)`（PipeUI 的 `elidedText` + tooltip 同一套）；
- 当前页变化 / 区域尺寸变化都会 `ensureTabVisible`，所以拖完分割条不会出现"当前页签自己滚出去"。

现场图：`docs/images/dock-tabs.png`（左栏 9 页签，两端 «/»，标题"扩展面…"）。

### 9.2 Ctrl+Tab / Ctrl+Shift+Tab

`DockManager::focusNextDock(delta)`：在所有**可见**面板之间轮换（跨区域、含浮窗、含自动隐藏），
跳过去会激活它那一页、把焦点给标题带；自动隐藏的面板直接弹层（弹层自己吃焦点，不再抢）。
单面板时返回 false，不吞键。`F6/Shift+F6` 仍是区域级轮换（`focusNextArea`），两条互不干扰。

### 9.3 浮窗关闭回调

`Window` 新增 `Signal<> aboutToClose`，`Window::close()` 里先 emit 再 hide。
`DockManager::floatArea` 连它做 `dockAreaBack` + 清 `floatWindows_`；
`animate()` 里那段 `!isShown()` 轮询保留当兜底（外部 `DestroyWindow` 时还能救回来）。
单测「关浮窗后停回主窗」就是走这条路，不 pump 也过。

### 9.4 浮窗"原位"（关掉浮窗 / 重启后停回原来那一格）

- 浮出时记 `FloatOrigin{path, index, sizes}`：`path` 是父分割器在树里的下标串（`DockContainer::nodePath`），
  `index`/`sizes` 是插回位置与比例；停回时用 `splitterAt(path)` 找回同一个分割器。
- 快照 `floating[]` 多写三个字段：`origin` / `originIndex` / `originSizes`；
  `restoreState` 把它们转成 `placements_[dock]`，所以"恢复快照 → 关浮窗"也能停回原位。
- 路径失效（树结构变了）就退化成"并到根分割器末尾"，不崩不丢面板。
- 单测：「停回后布局逐字相同」（`saveLayout()` 前后字符串相等）。

### 9.5 存盘 / 读盘 / 清空

- `saveStateToFile(path)` / `loadStateFromFile(path)`：`fopen_s` + `fwrite`，一次动作一次 IO，
  没有后台写、没有定时写（与 PipeDraw 的日志口径一致）。demo 加 `--demo-save` 可直接验。
- `clearLayout()`：所有面板摘下来隐藏、区域收掉，**中央工作区保留**（它不是可关面板）；
  容器空了会画一行提示"把面板拖到这里，或从「视图」菜单重新打开"（`DockContainer::paint`）。
  现场图：`docs/images/dock-empty.png`。

### 9.6 竖排文字：真旋转 90°

以前是"一码点一行"的假竖排（中文勉强像，英文变成一列字母）。现在：

- `Canvas` 新增 `TextRotate90 = 0x8000`：整段逆时针转 90°（等价 `painter.rotate(-90)`），只支持单行，多行退回正常方向；
- `Rasterizer::blitCoverageRot90`：字形图集转置贴图（`目标(dx,dy) ← 源(cw-1-dy, dx)`），不复制旋转缓冲；
- 省略号按"矩形高度"算（转过来以后长度沿竖直方向）；
- 自动隐藏条 `drawVerticalText` 直接用它，字头朝左、自下而上读，与 `DockAutoHide.cpp` L419–423 一致。
- 彩色字形（emoji）不参与旋转：宁可不画也不画歪。

现场图：`docs/images/dock-autohide.png`（左边缘"属性"是侧躺的）。

### 9.7 跨 HWND 拖拽

- 平台层新增两个函数：`platformWindowAtPoint(x,y)`（`WindowFromPoint` + `GWLP_USERDATA` → `Window*`）
  与 `platformRaiseWindow(void*)`；`Window` 公开 `raiseToFront()`。
- 拖拽起手窗口 = 面板自己的顶层窗口（`dock->window()`），所以从浮窗拖也能画 ghost。
- 落点判定：指针不在本容器内时，看命中的是哪个窗口 ——
  主窗 → `crossToMain_`（在容器坐标系里照常算落点；主容器空着也认，落回去并到中央）；
  某个浮窗 → `crossFloatArea_`（并成那个浮窗的一页）。
  跨窗口时**不画十字预览**（预览是主窗的浮层，画到别人窗口上会错位），只留 ghost。
- 松手：浮窗 → 主窗走 `applyDrop`（或空容器 `addDockWidget`）；主窗 → 浮窗走 `removeDockWidget` + `addDockWidget`；
  源区域空了由 `releaseAreaIfEmpty` 收拾（树里的 `removeArea`，浮窗的直接关窗 + 排队销毁）。
- 单测「[10] 跨 HWND 拖拽」两个方向都过：主窗面板拖进浮窗、浮窗面板拖回主窗（后者要先把主窗 `raiseToFront`）。

### 9.8 性能压测

`tests/dock_bench.cpp` → `build/ut/dock_bench.exe [--fast]`，7 组场景，末行 `SUMMARY`。
本机（Windows 11 / 125% DPI / Release / MinGW 16.1）实测，32 个面板铺成 25 块区域、1280×820：

| 场景 | 单次开销 | 备注 |
| --- | --- | --- |
| 建 32 面板树 | 20 us/面板 | 含区域创建与 `relayoutTree` |
| `dropTargetAt` | 0.8 us | 拖拽时每帧都要算，够便宜 |
| `setCurrentIndex` | 5 us | 含 `ensureTabVisible` |
| `saveState` | 75 us | 快照 17,812 字节 |
| `restoreState` | 259 us | 重建整棵树 |
| 自动隐藏 收+弹 | 109 us | 含条的重排 |
| 浮出建窗 | ~10 ms | **HWND 创建 + DWM，不是本库代码** |
| 停回 + 排队销毁 | ~4 ms | |
| 整窗一帧 | 0.62 ms | 录指令 176 us + 光栅化 449 us，325 条指令 |

结论：拖拽、切页、快照都在微秒~几百微秒级；唯一"毫秒级"的是真建浮窗，属于系统成本，
PipeUI 每次浮出也一样要建 `QWidget` 顶层窗口。要做优化的话是"浮窗池预热"，进候选清单。

### 9.9 单测 / 回归

- `build\ut\dock_test.exe`：10 组，末行 `fails=0`（新增 [9] 快捷键/存盘/原位、[10] 跨 HWND 拖拽）。
- `build\ut\json_test.exe`：8 组 `fails=0`。
- `build\nakedui_bench.exe --verify`：`0 / 8294400 px differ`，`max channel delta = 0`，单/多线程一致。
- 全库 `build.ps1` 零告警。
- 现场图新增：`dock-tabs.png`（页签溢出）、`dock-empty.png`（空状态）。

### 9.10 明天要你拍板的（按要紧程度）

1. **`clearLayout` 保不保留中央工作区**：我现在保。若你认为"重置视图"该连视口一起清，我改回来只要一行。
2. **跨窗口拖拽不画十字预览**：主窗 → 浮窗时只留 ghost。要预览得给每个浮窗也挂一个 overlay，成本与收益你定。
3. **浮窗池预热**：浮出一次约 10 ms（建 HWND）。要不要维护一个空闲浮窗池（首次浮出仍慢，之后复用）？
4. **`TextRotate90` 只支持单行**：多行时退回正常方向。要不要补多行旋转（要动 `layoutText` 的块几何）？
5. **`focusNextDock` 的遍历顺序**：现在按 `docks_` 注册顺序（= 创建顺序），不是屏幕位置顺序。
   PipeUI 走 `dockWidgetsMap` 顺序，语义一致；若你要"按视觉位置"，得按区域树先序遍历，我改。
6. **`dock_bench` 要不要进 CI**：现在只有 `--fast` 档能塞进秒级；正式跑一遍约 2 秒。
7. **`aboutToClose` 的命名**：`Window` 里已有 `closing_` 布尔位，所以信号叫 `aboutToClose`，避免撞名。
   若你要统一成 `closing`，我把布尔位改名。

## 10. 拖拽跟手物与分隔条（按实机反馈修）

你在演示里试出的两个问题，都已改并重新出图验证。

### 10.1 拖动页签时跟手的不是面板，只有一张小标签 + 拖影

原因有两处，都修了：

1. **拖影（真 bug，在 `Widget::setGeometry`）**：脏区一直只按控件"现在的矩形"标，
   控件挪走之后老位置没人重画，屏幕上的旧像素就留在那儿，跟手物一移动就拖出一串残影。
   现在改 `geo_` 之前先取一次 `windowRect()`，改完再把老矩形（连同阴影外扩）补标一次脏区。
   这条修的是所有会移动的控件，不只是 ghost。
2. **跟手物只有一张小卡片（`DockDragGhost`）**：PipeUI 拖页签时离开标题带就
   `detachToFloatingWindow`，跟手的是那扇真浮窗（窗口透明度 0.88），所以看着是"整块面板在走"。
   我们这边没有第二份可画的内容快照，就把 ghost 改成按真窗画的整块：
   标题带（`surfaceAlt` + 1px 下边线）+ 正文底色（`surface`）+ 圆角描边 + 标题文本；
   尺寸取被拖面板的屏幕大小等比缩进"宿主窗口一半"的上限框（最小 220×150 dp），
   摆位是左上角压在光标左下 `(40, 14)`，并夹回宿主窗口内（ghost 是宿主窗口的浮层，越界会被裁）。
   不透明画：半透明叠在大面积上会二次叠色，看着反而脏。

### 10.2 分隔条不要底色，只要三个点

`DockContainer` 里新建 `Splitter` 的地方统一走 `makeSplitter()`，它把
`setHandleBackgroundVisible(false)`，于是分隔条只剩中间三颗握把点
（悬停时点从 `textDisabled` 变 `textSecondary`，光标仍是 SizeWE / SizeNS）。
`Splitter` 本身的能力没动，别的场景想画底色照样能开。

### 10.3 验证

- `build.ps1` 零告警。
- `dock_test` / `splitter_test` / `tabwidget_test` / `scroll_test` / `json_test`：`fails=0`。
- `nakedui_bench --verify`：`0 / 8294400 px differ`，单/多线程 0 差异。
- 实机拖拽截图（`docs/dragshot.ps1` 用 SendInput 真按下去拖着截的）：
  `docs/images/drag-ghost4.png` —— 整块「属性」灰面板跟着光标，无残影；
  `docs/images/crop-split.png` —— 分隔条放大 4 倍，只有三颗点，没有底色条。

### 10.4 还没对齐 PipeUI 的一点（要你定）

PipeUI 是**离开标题带就立刻脱成真浮窗**，跟着光标走的就是那扇窗（内容是真控件，看得见内容）。
我们现在是"面板留在原地不动，浮层画一块空壳预览，松手才真正搬"。
差别在于：拖动过程中**看不见面板内容**，而且浮层越不出窗口边界（拖到桌面别处会贴边）。

要做到 100%：在 `updateDockDrag` 里离开标题带时调 `floatArea` 把区域真脱出去、
按 0.88 透明度跟着光标、松手命中落点再停回去。代价是拖拽状态机要重写一遍
（`dragSourceArea_` 会在拖拽中途变成浮窗区域，跨 HWND 那套判定也得跟着改），
现有 10 组 dock_test 要重录。这条我没擅自做，等你点头。

## 11. 第四轮：拖出窗外崩溃 / 落点箭头 / 图标与按钮 / 竖排

### 11.1 "拖到窗口外松手，程序退出了" —— 是真崩溃，已修

不是截图脚本杀的，是我们自己的 bug，`0xC0000005`。用带符号的 `build-dbg` 挂在 gdb 下
（模拟真实鼠标：按下 `属性` 页签 → 拖到主窗外的桌面 → 松手）抓到了崩点：

```
Thread 1 received signal SIGSEGV, Segmentation fault.
nui::detail::platformWindowAtPoint (x=..., y=...) at src/platform/win32/win32_backend.cpp:1162
```

根因在 `platformWindowAtPoint()`：它沿 `WindowFromPoint` → `GetParent` 往上爬，
每爬到一个 HWND 就把 `GWLP_USERDATA` 强转成 `Win32WindowImpl*` 再调 `owner()`。
指针还在主窗口里的时候，命中的永远是我们自己的窗；一旦拖到主窗外，`WindowFromPoint`
返回的是桌面/别的程序的窗，那块 `GWLP_USERDATA` 里装的是别人的私货，强转之后立刻炸。

修法：加 `isOwnWindow(HWND)` —— 类名必须是 `NakedUI.WindowClass`、进程号必须是本进程，
两条都满足才认 `GWLP_USERDATA`，否则跳过继续往上爬。改完同样的脚本复跑：
`before-up alive=True` → `still alive`，不再退出；浮窗正常出现（`docs/images/r6-drop-float.png`）。

顺带两个跟这次崩溃同一条链路的改进：

- 跟手块改成**独立抬头窗**（`WS_EX_LAYERED|TRANSPARENT|NOACTIVATE|TOOLWINDOW` +
  `SetLayeredWindowAttributes` + `HWND_TOPMOST`），所以它能真的走到主窗外的桌面上，
  不再被宿主窗口裁掉。
- 抬头窗透明度从 0.90 降到 **0.72**：整块面板正好压在落点十字上，太实会把指示箭头盖死
  （你反馈"没有拖动指示箭头"，一半原因就是这个）。
- 拖到容器外松手，浮窗现在落在**松手的位置**（`floatDropPos_`），不再固定弹回"主窗左上 +120,80"。

### 11.2 落点指示：容器四边条 + 区域十字 + 页签插入光标

按 PipeUI `DropIndicator.cpp` 重写（`DockContainer::paintDropPreview`）：

- 容器四边的"切一刀"三角（`fillTriangle` 走 `PathData`，`len=clamp(thick*0.44,6,64)`、
  `halfW=clamp(len*0.60,4,40)`、贴边内缩 2px）；
- 区域十字四格 + 中央格（中央格画"并进这一组"的十字：小方框 + 朝向四外的四个三角）；
- 落在页签上只画一条 2px 插入光标，x 夹在首末页签之间；
- 命中格"长大"成即将占用的那块（区域级切 1/2、容器级切 1/3）。

真机上现在能看到的：`docs/images/r6-drag-2.png` —— 左边那块的十字四箭头 + 中央十字、
容器上/下/左/右四条三角都在。

### 11.3 标题带图标与按钮布局，照 PipeUI 抄

- `IconId` 新增 `DockBack / DockPin / DockPinBand`，路径按 PipeUI 的 SVG 一个点一个点换算
  （`dock_back.svg` 的 `translate(12,12) scale(1.2) translate(-12,-12)`、`stroke-width 1.667`
  都已经算进坐标里）；这两枚图钉**不做包围盒重居中**（`gridAnchored`），否则轮廓和实心带会错开。
- 线宽：SVG 那派 `max(1, side/12)`；Close/Restore 那派 `max(1.5, side*0.09)`；图标档位 12dp。
- 按钮顺序左→右：`Dock / Pin / Float / Close`，最右永远是关闭；宽度 22dp（PipeUI
  `max(iconSizeExtraSmall+10, 字高-spacing/4)`），常态不铺底色、hover 才叠内缩 1px 圆角块。
- 该隐藏就隐藏：浮窗与自动隐藏浮出层只有 `Dock + Close`；中央区按 PipeUI 同一条
  "摘能力位"规则把图钉和浮动都摘掉，只剩 `✕`。原来的「≡」菜单键删了
  （PipeUI 的 dock 里没有 contextMenuEvent，右键点页签才是我们加的入口）。
- 截图：`docs/images/r4-icons.png`、`docs/images/r4-icons-zoom.png`（6 倍放大看形状）。

### 11.4 自动收起标签改竖排

`dockautohide.cpp::drawVerticalText` 从 `TextRotate90`（整条旋转）换成 `TextVertical`
（Canvas 已有的逐字竖排），仍带 `AlignHCenter|AlignVCenter|TextEllipsis|TextClip`。

### 11.5 验证

- `build.ps1` 干净；`dock_test` / `tabwidget_test` / `splitter_test` / `scroll_test` / `json_test` 全 `fails=0`。
- `nakedui_bench --verify`：`0 / 8294400 px differ`，单线程 vs 20 线程 0 差异。
- 崩溃复现脚本 `docs/_dropfar.ps1`（无 Kill）：改前 `EXITED code=-1073741819`，改后 `still alive`。

### 11.6 这一轮还没做完 / 要你拍板的

1. **浮窗落点差一点**：拖到 (3151,916) 松手，浮窗实际出现在约 (3200,1080)，纵向偏了 160 多像素。
   大概率是 `dp()` 折算和屏幕物理像素混用了（125% 缩放下暴露），要按 `Window::scaleFactor()`
   统一一遍。不影响功能，纯位置手感。
2. **跟手块里没有内容**：现在画的是"空壳面板"（标题 + 底色），不是真控件快照。
   要做到和 PipeUI 一样"拖动时看得见面板内容"，只能走 §10.4 那条"真脱窗"的路。
3. **ghost 还是 0.72 半透明**：如果嫌淡/嫌厚，这个数就是一个常量，说一声我改。
4. **DockPinFolded（图钉转 90°）没做**：目前 UI 里没有折叠态入口，等真要折叠态再补。
5. 这轮排查用的临时脚本和 `build-dbg/`（带符号的 gdb 构建）都删了，只留两份能复跑的：
   `docs\dropoutside.ps1`（无 Kill 的"拖出窗外松手"回归：`still alive` 为通过）、
   `docs\dragshot.ps1`（拖拽中截图，`-FullScreen` 看跨窗）。


---

## 12. 第五轮（真窗外拖 / 落点共存 / 图标归一 / 正文换行）

### 12.1 拖拽彻底改成"起手即真浮窗"

上一轮的 0.72 ghost 是分层假窗：圆角、外框、内容都得自己画，天生和真面板对不齐
（你那张 543×417 的截图就是"外框是落点格、里面才是 ghost"）。这一轮整段删掉
`DockDragGhost` / `ghostSizeFor` / `placeGhost`，改成：

- `beginDockDrag`：记下原尺寸 → 记 `floatDropPos_ = 光标 - (28,14)` → 记 `pendingFloatSize_`
  → 走既有 `setDockWidgetFloating(dock, true)` 造出**真 DockFloatWindow** → 加
  `WS_EX_NOACTIVATE`（长得和普通浮窗一样，但点它不抢激活，鼠标捕获还留在主窗）。
- `updateDockDrag`：整扇窗跟着光标 `setGeometry`。它就是真控件，内容/标题带/圆角/描边
  天然一致，DWM 的圆角、阴影、上屏动画照常 —— 和主窗口同一个观感。
- `endDockDrag` 三支：并进别的浮窗 / 停回主容器（按落点摆）/ 哪儿都不是就留作正式浮窗
  （`setNoActivate(false)`，去掉"不激活"它才能正常点）。
- `cancelDockDrag`（Esc、拖拽中断）把本次拖出来的窗按原位停回去。

新平台能力：`WindowImpl::setNoActivate(bool)`（只切 `WS_EX_NOACTIVATE`，不叠
`LAYERED/TOOLWINDOW`，否则 DWM 动画会变味）、`WindowImpl::setOpacity(float)`
（`WS_EX_LAYERED + LWA_ALPHA`，本轮最后没用上，留给以后"半透明跟手"备选）。

### 12.2 跟手真窗与落点指示怎么共存

PipeUI 的 `DropIndicatorOverlay` 是**独立置顶窗**（`Qt::ToolTip | WindowStaysOnTopHint |
WindowTransparentForInput`），所以它压在跟手浮窗上面也看得见。本库的预览是主窗内的浮层，
被真窗一盖就全瞎 —— 这是"看不到箭头"的真正原因。口径：

- 指针压在某块停靠区上（`dropTargetAt` 命中格或至少 `hoverArea` 非空）→ 跟手窗 `hide()`，
  只留箭头；
- 指针在中央区 / 容器空当（PipeUI 那儿本来就不摆十字）→ 窗照旧跟手、不透明；
- 出了主容器（桌面、别的浮窗）→ 它就是那扇正常浮动窗口。

要真做到"面板跟手 + 箭头压在上面"，得把预览也做成独立置顶 + 逐像素 alpha 的分层窗
（`UpdateLayeredWindow` + 预乘位图）。列进待拍板。

顺带修了两个真问题：

- **`platformWindowAtPointBesides()`**：跟手窗压在指针底下，`WindowFromPoint` 只会返回它，
  于是"主窗面板拖进浮窗"永远判不到落点。改成 `GetTopWindow + GW_HWNDNEXT` 按 z 序枚举、
  跳过自己那扇、只认 `isOwnWindow()` 的窗口。
- **中央区不再被当成落点**（撤掉我一度加过的"并成页签"分支）：PipeUI 的
  `DockContainerWidget::dropTargetAt()` 明确把 centralDockArea 从 ①③④ 三处全排除，
  注释写着"别的面板也不许切进/并进它"。demo 里"往这里拖页签只会并成页签"的文案是我
  上一轮写错的，已改成"别的面板停不进来"。

### 12.3 图标按墨迹框归一 + 按钮正方形

`dockarea.cpp` 新增 `InkBox` / `inkBoxOf(IconId)` / `GlyphFrame` / `glyphFrameFor()`：
目标墨迹边长 = `min(dp(22), min(w,h) - dp(4))`，按 `k = 目标 / max(inkW, inkH)` 反推
24 格坐标系下的绘制尺寸，再按墨迹中心对齐按钮中心；线宽统一
`max(1.5f, 1.25f * scaleFactor())`。图钉的实心带与轮廓共用同一个 frame，
所以两者粗细一致。`buttonRect()` 改成正方形（`side = max(8, min(dp(22), height()))`，
垂直居中，从右往左贴边）。

### 12.4 切分 / 拖完分割条后正文叠字（顺带修）

`Layout` 竖向排布用的是 `sizeHint().h`，而 `Label` 的换行 `sizeHint()` 是按 320dp 宽折算的；
区域一变窄，字实际要多一行，高度却少算一行 → 两块字叠在一起、标题被挤出可视区。
补了 `Widget::heightForWidth(int)`（默认 -1）＋ `Label` 覆写（按真实宽度量），
`Layout::apply` 竖向时优先用它；`Label::setWordWrap` 也补了 `updateGeometry()`。

### 12.5 验证（本轮）

- `build.ps1` 全量干净；`build\ut\*.exe` 里所有带 `fails=` 的用例全 0
  （dock / tabwidget / splitter / scroll / json / layout / ribbon / table / toolbar / undo …）。
- `nakedui_bench --verify`：`0 / 8294400 px differ`，单线程 vs 20 线程 0 差异。
- `dock_bench --fast`：build32 46.1 µs、dropTargetAt 0.8 µs、saveState 101.5 µs、
  restoreState 318.5 µs、autoHide×2 264.6 µs、float→窗口 9.1 ms、stop→停回 4.2 ms、
  整帧 664 µs（record 112 + render 553）。
- 合成鼠标（`docs\droprepro.ps1`）：拖到 240,300（项目区）/ 730,300（工作区）/
  1500,700（主窗外）/ 240,495（项目区十字中心，并成页签）/ 296,495（右侧切一刀）/
  1180,78（容器上沿新建一条）/ 拖出窗外（`dropoutside.ps1`）—— 全部 `still alive`。
- 截图：`docs/images/r7-plain.png`（基线）、`r7-final-left.png`（压住项目区：箭头全露、
  跟手窗让位）、`r7-final-center.png`（压住中央区：窗照旧跟手、只有容器四边箭头）、
  `r7-drop-cross.png`（十字中心松手 → 并成第二枚页签）、`r7-drop-split3.png`
  （右侧切一刀 + 正文换行正确）。

### 12.6 本轮还没验证 / 要你拍板的

1. **"放到停靠区就崩"没能在合成鼠标下复现**：12/13 09:27:05 事件日志里那两条
   `0xc0000005` / `0xc000041d`（模块 `dock_demo.exe`，偏移 `0x230984`）是上一版
   ghost 路径的现场，那条路径已整段删除，新路径 7 组落点全部存活。你下次手拖要是再崩，
   记一下当时往哪儿放、我按新构建重建 `build-dbg` 抓栈。
2. **箭头压不住跟手窗**（§12.2）：现在是"进停靠区就收窗"。要做 PipeUI 那种"窗和箭头同时在"
   得把预览改成置顶分层窗，工程量中等，等你点头。
3. **拖拽中的窗要不要半透明/带阴影**：现在是不透明普通窗（`setOpacity` 能力已就绪，
   改一行常量就能变 0.4）。
4. **跟手窗抓取点**固定在标题带左端 `(28,14)`，没跟着实际按下的位置走（PipeUI 是整条
   标题带都能拖）。要不要按"按下的 x 偏移"算，等你定。
5. **浮窗落点仍可能偏 100+ 像素**（§11.6 第 1 条，`dp()` 与物理像素混用），这轮没动。
6. 旧的 `setHeadsUp` 系列（LAYERED/TRANSPARENT/TOOLWINDOW 抬头窗）已经没人调用，
   代码还留在 `platform_window.h` / `win32_backend.cpp` / `window.h` / `window.cpp` ——
   要用它改造成"置顶预览窗"的话正好，不用就删。
---

# 13. 第六轮：真窗口 + 拖拽按 PipeUI 逐句重写

本轮只做一件事：把"拖着不走、落地就崩、外框和内容两张皮"这三条收干净。
办法不是继续打补丁，而是把 `DockManager` 的拖拽四段（起手 / 跟手 / 松手 / 取消）
逐句对照 `PipeUI\lib\src\dock\DockManager.cpp` L1362-1738 重写。

## 13.1 demo 主窗换成真窗口

`examples\dock_demo\main.cpp` 建窗后加了一行：

```cpp
win.setFrameless(hasArg(L"--demo-frameless"));   // 默认要系统标题栏 + 边框
```

- 库默认 `frameless_ = true`（`WM_NCCALCSIZE` 吃掉标题栏），所以以前示例看起来"没有壳"。
  现在默认走"真窗口"分支：系统标题栏、最小化/最大化/关闭、DWM 阴影、动画全在。
- `--demo-frameless` 保留旧的无边框形态，方便对照两种壳子下 Dock 的表现。
- 真窗口下客户区原点不再等于窗口原点，`Window::screenOrigin()` 走 `ClientToScreen`，
  所以 `mapToGlobal/mapFromGlobal`、浮层定位、Toast、模态遮罩都跟着正确 —— 截图核对过。

## 13.2 拖拽：与 PipeUI 的逐条对齐表

| PipeUI | 本库旧实现 | 本轮 |
| --- | --- | --- |
| `startDockDrag` 守卫：`Movable` / `isCentralDockArea` / **`_floating.contains(dock)`** | 全放行 | 三条都补上；浮窗里的面板直接 `return false` |
| 起手只记 `_dragOriginArea/_dragOriginIndex`，**不脱窗** | 起手就建跟手窗 | `dragWindow_ = nullptr`，先只记 origin |
| `updateDockDrag`：`isOverSourceTitleBar` 在带上只重排页签，离开才 `detachToFloatingWindow` | 无此判定 | `isOverSourceTitleBar` + 三支 `updateDockDrag` |
| 16ms `_dragPollTimer` → `pollDragCursor`（`QCursor::pos` + 左键状态，前 2 帧不算松手） | 只靠 `mouseMove/mouseRelease` | `Timer dragPollTimer_` + `pollDragCursor`，脱窗即开轮询 |
| `_dragWindowAnchor` 初值 `(80,24)`，`detach` 时 clamp 进标题带 | 抓取点写死 `(28,14)` | `dragAnchor_ = dp(80),dp(24)`，detach 时 clamp |
| `moveDragWindowTo`：`globalPos - anchor`，**拖拽中不夹屏幕** | 有夹屏 | 不夹屏，跟手就是纯减法 |
| `finishDockDrag` 分支：窄条 → 没脱出（落点/窗外）→ 已脱出（重算落点/回原位/留作浮窗） | 三支，无"没脱出"支 | 同样四支，且**以松手位置重算一次落点** |
| `cancelDockDrag`：`stopDragPolling` + 按 origin 放回 | 缺轮询停止、缺页序还原 | 都补上 |

配套的平台层新增两个最小查询（拖出成真窗后鼠标消息可能不再落到主窗，只能主动查）：

```cpp
void platformCursorPos(int* x, int* y);   // GetCursorPos
bool platformLeftButtonDown();            // GetAsyncKeyState(VK_LBUTTON) & 0x8000
```

## 13.3 新增：把浮窗拖回停靠区（PipeUI 的 `commitFloatingDrop`）

PipeUI 里"浮窗 → 主容器"不是靠拖页签，而是**拖整扇浮窗**：浮窗自己 40ms 轮询光标，
松手时 `commitFloatingDrop` 用松手位置重算落点，命中就 `releaseDock` + `applyDockDrop`。
本库补上了同一套，入口是 `DockManager::beginFloatingWindowMove(dock, globalPos)`：

- 复用同一套拖拽状态：`dragWindow_` 指向那扇现成的窗、`dragAnchor_` 按按下点算，
  于是 `updateDockDrag / refreshDragTarget / endDockDrag` 三支全部复用，不另写一份。
- `endDockDrag` 里加了 `dragFromFloat_` 这一支：命中落点时先 `setDockWidgetFloating(dock,false)`
  再 `applyDrop`；没命中就留在松手位置继续当浮窗。
- `DockTitleBar` 的调用点变成三段：
  `beginDockDrag` → 失败则 `beginFloatingWindowMove` → 再失败才 `window()->startDrag()`。

## 13.4 落点预览两处修正（截图对照发现）

1. **中央格不画十字**：`paintDropPreview` 里"落在页签上"那条分支原来只判
   `target.side == Center`，而区域中央那格也是 `Center`（但 `tabIndex == -1`），
   于是走进分支后立刻 `return`，整块区域什么都不显示。加了 `target.tabIndex >= 0` 条件。
2. **命中中央格长出四个巨箭头**：命中后 `box` 会扩成整个占用块（中央格＝整块区域），
   而字形是拿 `box` 的短边当基准算的，于是四个三角各有一百多像素宽。改成字形按
   **格子本身**（`cell`）画，只有底色/描边跟着占用块长（PipeUI 的字形尺寸也只跟 metric 走）。
   顺手把 `drawCenterCross` 的比例从 0.14/0.17 提到 0.20/0.24、`drawStackedPages` 从 0.36 提到 0.46，
   60px 的格子里才看得清。

## 13.5 验证（本轮）

- `build.ps1` 全量干净（同树别的进程在改 `lineedit/ttf_font_engine/core` 时偶发
  `Permission denied`，等几秒重跑即可，**不要** `--clean-first`）。
- 单测：`dock_test / tabwidget_test / splitter_test / scroll_test / json_test / layout_test`
  全部 `fails=0`。其中 `[10] 跨 HWND 拖拽` 按新语义改写：
  浮窗面板的 `beginDockDrag` 必须返回 false（PipeUI 同一处守卫），回主窗走
  `beginFloatingWindowMove`，落点取"容器下沿"（容器边才是整块落点）。
- `dock_bench --fast`：整帧 619.9 µs（record 97.8 + render 522.1），
  float→窗口 10.7 ms、stop→停回 3.4 ms。
- 真实鼠标（125% DPI，真窗口 1458×947，窗口左上 551,216）：
  - `docs\shot.ps1` → `r8-framed.png`：系统标题栏在，客户区内容不错位。
  - `docs\dragshot.ps1 -FromX 95 -FromY 118 -ToX 700 -ToY 400` → `r8-drag.png`：
    项目页签一离开标题带立刻变成真浮窗，**跟着光标走**（这次是真的跟手）。
  - `-ToX 1090 -ToY 520` → `r8-drag-cross.png`：历史区中央格亮起 + 整块区域淡蓝占用块，
    容器四边箭头常驻。
  - `docs\droprepro.ps1 -ToX 300 -ToY 300` → `r8-drop.png`：中央区不接页签（松手留作浮窗），
    `still alive`。
  - `docs\dropsequence.ps1`：连续 3 次拖放，三次 `alive=True`。
  - `docs\floatback.ps1` → `r8-floatback.png`（本轮新脚本）：`--demo-float` 起手，
    把浮窗页签带拖回主容器左下，松手后属性成为最左一栏，`still alive`。

## 13.6 明天请你看的清单（按优先级）

**A. 需要你拍板的**

1. **浮窗窗口风格**：PipeUI 浮窗是 `FramelessWindow` + 自带系统标题栏（停靠/关闭两键，
   还能 Win11 圆角 + 阴影 + 双击最大化）。本库浮窗现在是 `DockFloatWindow`
   （无边框 + 区域自绘标题带，只有图钉/浮动/✕）。要不要照 PipeUI 换成"带系统标题栏的浮窗"？
   换了以后 `r8-framed` 里那种"内容和外框两张皮"的观感会彻底消失，代价是浮窗多一条系统带。
2. **跟手窗透明度**：PipeUI 拖出时整体 0.85 左右，我们是不透明。`Window::setOpacity` 已就绪，
   改一个常量即可；但和"落点预览在主窗里、会被浮窗盖住"这条会打架（现在是"进落点区就收窗"）。
3. **落点预览是否改成置顶分层窗**（PipeUI 做法）：改成置顶窗后浮窗不用收起来，
   窗和箭头可以同时看见。工作量中等，旧 `setHeadsUp` 系列代码还在，可以拿来改。
4. **`clearLayout` 是否保留中央区**、`focusNextDock` 的遍历顺序、`aboutToClose` 这个命名。

**B. 已知没做 / 做了一半**

5. **标题带整体拖动（整组浮出）**：现在只有"拖页签"能浮出；标题带空白处按下去是
   `window()->startDrag()`（搬整扇主窗）。PipeUI 是"拖标题带 = 整组浮出"，这条还没做。
6. **浮窗落点偏 100+ 像素**（`dp()` 与物理像素混用，§11.6 第 1 条）本轮没动 ——
   但真窗口下 `mapToGlobal` 走 `ClientToScreen`，误差比无边框时小了一截，重新量一次再定。
7. **拖拽中 tooltip 会跟出来**：`r8-drop.png` 里光标旁那个"项目"小气泡就是标题带的 tooltip。
   PipeUI 拖拽中不弹 tooltip，建议拖拽期间 `setToolTip("")`。
8. **Esc 取消**：`cancelDockDrag` 已按 PipeUI 重写（停轮询 + 按 origin 放回），
   但键盘 Esc 的接线还没接上，等你确认要不要。
9. **跨窗口拖拽只覆盖"主窗 ↔ 浮窗"**：往第三个不相干窗口上拖不认（PipeUI 也不认，这条可留）。
10. **`nakedui_bench --verify` 里 layers 场景有 9939 px 的 ±1~2 通道差**：退出码 0，
    是图层/平面两条路径的舍入差，不是本轮引入；同树有人在改 `core/*`，你回头一起看。

**C. 顺带记录**

11. `docs\floatback.ps1` 是本轮新加的脚本（枚举本进程顶层窗，取面积最大的当主窗、
    取另一个当浮窗），明天的"浮窗拖回停靠区"回归直接用它。
12. 真窗口下截图会把 DWM 的不可见边框一起拍进来（约 8px），
    那圈里看到的字是背后桌面/其它窗口的内容，不是本程序的绘制问题 —— 别当成 bug 追。
