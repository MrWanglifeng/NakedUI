# Ribbon 缺口清单与实施编排（对照 PipeUI v1.9x）

> 基线：NakedUI v1.60（Ribbon 到 v1.58，`src/widgets/ribbon.cpp` 约 5,000 行）。
> 对照对象：`D:\QtProject\PipeUI\lib\include\PipeUI\ribbon\*.hpp`（16 个头）。
> 范围：**除"自定义模式下的就地拖拽（F-03）"外，PipeUI Ribbon 的能力全部补齐**。
> 验收统一：`build.ps1` 零告警 + `nakedui_bench --verify` 0 differ + `ribbon_test` 与相关单测 `fails=0`；新能力至少补一条断言。
>
> 编号规则：`R批次-序号`。勾选框在动工时改 `[x]`，并在 `DEVELOPMENT.md` 记一条版本。

## 一、能力对照总表

### A. 命令模型与数据

| # | 缺口 | PipeUI | NakedUI 现状 | 落地要点 | 批次 |
|---|---|---|---|---|---|
| A1 | 命令元数据不全 | `RibbonCommandSpec`：`category` / `kind` / `QKeySequence shortcut` / `roles` / `QAction` | `RibbonCommand` 只有 id/text/tooltip/shortcut(字符串)/keyTip/icon/enabled/checked | 补 `category`、`roles`、`kind`；shortcut 仍存显示串，另加规范化匹配串 | R2 |
| A2 | 命令与外部动作绑定 | 一个命令 = 一个 `QAction`，enabled/checked 自动同步 | 只有注册表内部状态，宿主需自己 `refreshCommands()` | 无 Qt，等价物是"宿主改注册表 → 发 `commandsChanged`"；补批量 `setEnabled(ids,on)` | R2 |
| A3 | 声明式布局模型 | `RibbonLayout` + JSON 读写 + 页懒建 | 命令式 `addPage/addGroup/addItem` + 文本导出 | 新增 `RibbonLayout` 结构（页/组/项 + 密度 + 标题开关）与 `applyLayout()`；现有命令式 API 保留为语法糖 | R5 |
| A4 | 稳定标识 | `pageId` / `groupId` / `itemKey`（重复项 `#2`） | 全靠页标题 / 组标题 / 项 id | 页 id 本批先落地；组 / 项 key 随布局模型一起做 | R1 / R5 |
| A5 | 用户布局覆盖 | `RibbonLayoutOverride`：顺序 / 隐藏 / 新增 / 尺寸 + `baseVersion` + 迁移 + 「新命令」组 | 无；`importLayout` 整份删页重建 | 默认布局为基线，只存差量；导入改成"就地改"，绝不销毁宿主持有的 `RibbonPage*` | R5 |
| A6 | 覆盖持久化与恢复 | 文件 / JSON / 资源载入、`resetLayout/Page/Group/Item` | 无 | 复用自研 `json.h`，不引第三方 | R5 |
| A7 | 宿主槽位部件 | `setSlotWidget(slotId, widget)`，重建前摘出、不 delete | `addWidget()` 接管所有权 | 槽位表 + 重建时先 `setParent(nullptr)` 再还宿主 | R5 |

### B. RibbonBar 外壳与页签

| # | 缺口 | PipeUI | NakedUI 现状 | 落地要点 | 批次 |
|---|---|---|---|---|---|
| B1 | 变更信号 | density / overflow / showAllText / groupTitles / height / collapsed / keyTips / pageOrder / pageRenamed / pageRestored / pageClosed / layoutOverrideChanged / customizeLayoutEdited | 只有 clicked/toggled/currentChanged/pageCloseRequested/layoutImported 等 | setter 内只发一次；高度用"算出来再比"的 `announceHeight()`，别在 `layoutPages()` 里发 | R1 |
| B2 | 页 id | `pageId` 稳定主键 | 无 | `page1` 递增 + 去重；`pageIndexById`；导出带 `id=`，旧文件无 id 自动补 | R1 |
| B3 | 页操作 | `movePage` / `renamePage` / `closePage` / `hiddenPageIds` / `restorePage` | 只有 insert/remove/setPageTitle | 关闭 = 从页签摘掉但保住页对象（隐藏表），恢复回原位；当前页跟着走 | R1 |
| B4 | 页签拖拽换序 | 拖动阈值 + 插入缝 + `tabMoved` | 无 | 与"就地拖拽自定义"不同，这条要补；按下先记候选，超过系统阈值才拖 | R2 |
| B5 | 页签右键菜单 | 重命名 / 隐藏 / 自定义此页 / 恢复隐藏页 | 无 | 菜单项按页能力置灰；重命名走页内联编辑 | R2 |
| B6 | 页签溢出 | 左右翻页按钮 + 滚动 + 拖拽落点高亮 | 只裁切 | 页签总宽 > 可用宽时出箭头；`tabRect` 要扣掉箭头区 | R3 |
| B7 | 页签外观 | 四档 `TabStyle`（Underline/Tab/Combined/Connected）+ `separateSurface` + `surfaceInset` | 单一形态 | 抽 `tabskin` 几何/取色函数；页签条与内容卡片的留白/圆角联动 | R3 |
| B8 | 页签动效 | 悬停淡入淡出、选中底滑动 | 瞬切 | 复用 `anim.h` tween；只脏参与插值的页签矩形 | R8 |
| B9 | 页签带高 / 控件尺寸 | `setTabRowHeight` / `setTabRowControlSize` | 写死 | 0 = 自动；调大后页签长高、右端三个按钮仍居中对齐 | R4 |
| B10 | 整条高度与折叠 | `ribbonHeight()` / `collapsedChanged` / 折叠动画 | 有 collapsed，无信号、无动画 | 本批只补信号；动画在 R8 | R1 / R8 |
| B11 | 页签行宿主槽位 | `setCornerWidget` / `addTabRowWidget` / `addTabRowTrailingWidget` / `setTabRowSearchWidget` / leading&trailing gap / `refreshTabRowLayout` | 布局写死在 `layoutPages()` | 页签行改成"左槽 + 页签 + 弹性 + QAT + 搜索 + 右槽"；预留宽度下发给页签条 | R4 |
| B12 | QAT 外部化 | 独立 `RibbonQuickAccessBar`（批设置 / 尺寸 / 溢出开关 / 尾部部件 / refresh） | 内建，只有 add/remove/max/checked | 语义搬到可独立摆放的部件；宿主能把它挂标题栏或页签行 | R4 |
| B13 | 命令搜索 | 独立按钮 + `placeholder` + 文本/分类/id/快捷键四路匹配 + NFKC | 内置放大器 + 文本子串 | 匹配面扩到四路并加权；全角折半角；提供 `matchingCommandIds()` 自检 | R2 |
| B14 | 角色 | `setRole` / `role`，按 `roles` 集合建项 | 无 | 换角色只重建受影响页，不动用户覆盖 | R2 |
| B15 | 外观开关 | `RibbonAppearance`（内容圆角 / 左右留白 / 组名下划线）+ `showAllText` + `effects` | 无 | 默认值等于现观感，升级不变样 | R3 |
| B16 | 键盘光标导航 | start/stop/move/activate + 光标目标 + 返回焦点 + 自动横向滚 | 无（只有 ←→ 切页 + Alt） | 每页维护 `cursorIndex_`，方向键按几何邻接；折叠组算一格；焦点环复用现有 focus 绘制 | R2 |
| B17 | KeyTip 收口 | `showKeyTips/hideKeyTips/isKeyTipsVisible/keyTipCount/keyTipForCommand/setKeyTipsEnabled` + Alt 延迟 | 只有 `setKeyTipsVisible`；Alt 立即吞 | 补公开 API；Alt 延迟 150ms，期间有其它键就取消（避免吞 Alt+X）；同页重复标签补数字后缀 | R2 |
| B18 | 自定义模式（不含拖拽） | F-01 虚线外框 + 组把手 + 点组发信号 | 无 | 覆盖层只负责视觉与命中，不进拖拽 | R6 |
| B19 | 自定义对话框 | 左命令树（按 category）+ 右布局树（页→组→项）+ 只读模式 + 草稿应用 | 无 | 全部改动落在草稿 `RibbonLayout`，点应用才生成差量 | R6 |
| B20 | 无障碍 | UIA provider | Win32 已实现 | 页签、组、命令的名称、角色、状态与屏幕矩形，沿用 B16 键盘光标 | R9 |

### C. 页面 / 分组 / 项

| # | 缺口 | PipeUI | NakedUI 现状 | 落地要点 | 批次 |
|---|---|---|---|---|---|
| C1 | 组图标 | 折叠按钮上方、面板标题左侧 | 无 | `setGroupIcon`；图标取注册表里的命令图标 | R7 |
| C2 | 组折叠态高亮 | `setCollapsedGroupActive`（面板打开中） | 只有 hover | 只改底色，不改几何 | R7 |
| C3 | 组流式排版 | `setFlowMode`：复用同一组控件，按宽换行 | 面板另排一套 | 若已满足则只补 API；不满足再改 | R7 |
| C4 | 项类型 | `Label` / `Spacer` | 只有按钮/勾选/分隔/画廊/真控件 | 加两种便宜项；导出/导入同步 | R7 |
| C5 | Auto 尺寸三档 | Large → Small → IconOnly 自动降级 | 固定 Small/Medium/Large | 页宽不够时整组降档；iconOnly 只对 Auto 生效 | R7 |
| C6 | 全文本 | `setShowAllText`：宽 = max(默认, 文本, 图标) | 无 | 下发到页与项；省略号规则同步 | R3 |
| C7 | 项边框 / 选中胶囊 | border 四件 + `usesSelectionPill` | 无（引擎自绘项） | 先补 border；胶囊等 `CommandGroup` 一起 | R7 |
| C8 | 运行时重排 | `moveItem` / `takeItem` / `insertItem` | 无 | 自定义对话框与布局覆盖的前置 | R5 |
| C9 | 下拉菜单动态化 | `menuAboutToShow`（弹前改 enabled/checked） | 静态 `MenuItem` 数组 | 加弹前回调/信号；宿主按当前文档状态改 | R7 |
| C10 | 勾选三态 | `Qt::PartiallyChecked` | bool | 项状态扩到三态；点击仍只走未选↔选中 | R7 |
| C11 | 画廊联动与动效 | 条目绑 action、`showPopup()`、紧凑档、悬停淡化 / 涟漪 / 翻页动画 | 有条目与展开网格，无绑定/动画 | 条目 id 与注册表勾选双向同步；动画后置 | R7 |
| C12 | 组启动器信号带 key | `groupDialogLauncherClicked(pageId, groupId)` | 只有组下标 | 稳定 key 落地后改签名（保留旧重载） | R5 |

### D. 形态与壳

| # | 缺口 | PipeUI | NakedUI 现状 | 落地要点 | 批次 |
|---|---|---|---|---|---|
| D1 | 折叠动画 | 高度 + 页栈淡出 + 箭头翻转同一条进度 | 无 | 先做高度，再叠透明度 | R8 |
| D2 | 切页过渡 | 旧/新页截图 + 圆形展开合成 | 无 | 截图走 `Surface`，结束摘覆盖层 | R8 |
| D3 | 折叠态页签预览 | 300ms hover 弹整页缩略 + 临时浮层 | 无 | 依赖 D1 的折叠态 | R8 |
| D4 | `PipeRibbonForm` | 标题栏 + QAT + 搜索 + Ribbon + workspace，两种摆放 | 无 | 等 `Window` 标题栏宿主槽位（B11）就绪后做 | R8 |
| D5 | 主题/换肤联动 | 换肤后重同步圆角/留白/下划线 | `notifyStyleChanged` 已有 | 外观项显式设过的不覆盖 | R3 |

## 二、批次编排

每批一个版本号，批内按"A 档 → B 档"顺序；每批收口都要过质量基线。

### R1 · 页签与页操作（v1.61）
- [x] B1 变更信号 10 个（density / overflow / groupTitles / collapsed / keyTips / height / pageOrder / pageRenamed / pageClosed / pageRestored）
- [x] B2 页 id：`addPageWithId` / `pageId` / `pageIndexById` / `setPageId`，自动 `pageN` 去重
- [x] B3 页操作：`movePage` / `renamePage` / `closePage` / `hiddenPageIds` / `restorePage`
- [x] 导出格式带 `id=`，导入兼容旧文件（无 id 自动补）
- [x] `ribbon_test` 补"页 id / 换序 / 关闭恢复 / 信号计数"四组断言

### R2 · 键盘与命令面（v1.62）
- [x] B16 键盘光标导航（几何邻接、Enter 激活、Esc 还焦点、折叠组算一格、滚动档自动带进视口）
- [x] B17 KeyTip：全部完成。公开 API、Alt 150ms 延迟（`nui::Timer`，任何其它键取消，`setKeyTipDelay(0)` 可关）、同页重名数字后缀（`视1/视2`）
- [x] B13 命令搜索：四路匹配（标题整串 1000 / 前缀 900 / 包含 800 / 快捷键整串 700 / id 650 / 分类 600 / 快捷键包含 500 / 页名 400）+ 全角折半角 + 去符号快捷键 + 加权稳定排序；`matchingCommandIds(query)` 公开自检
- [x] B4 页签拖拽换序 + `pageOrderChanged`：按下记候选、4dp 阈值、拖动中实时换位、松手不再切页
- [x] B5 页签右键菜单（重命名 / 隐藏 / 恢复 / 自定义此页）：`showPageContextMenu` 内置菜单，`beginPageRename/commitPageRename/cancelPageRename` 就地改名（Enter/Esc/点别处），`pageCustomizeRequested` 抛给宿主
- [x] A1/A2 命令元数据：`RibbonCommand` 补 `category` / `roles` / `kind`（`RibbonCommandKind`），`setCategory/setRoles/setKind`；批量启停 `setEnabledAll(on)` / `setEnabledForCategory(cat,on)` 返回改动条数（`commandsChanged` 信号仍按住手，宿主改完调 `refreshCommands()`）
- [x] B14 角色：`setRole` / `role`，`RibbonCommand.roles` 白名单，搜索与（后续）自定义对话框按角色过滤；已排进功能区的项不因此消失

### R3 · 外观与页签条（v1.63）
- [x] B15 `RibbonAppearance`：`contentRadius` / `contentSideMargin`（-1 跟随样式）、`groupTitleUnderline`（默认关）、`showAllText`（false 时小/中项只画图标，几何不变）、`effects`（仅存值）；`setAppearance` / `setShowAllText` + `appearanceChanged`，默认值 = 现观感
- [x] B7 页签四档：`RibbonTabStyle{Underline,Tab,Combined,Connected}`，默认 Underline 与旧观感逐像素一致；`setTabStyle` + `tabStyleChanged`。（`separateSurface` / `surfaceInset` 已在 R5 补：默认关，开时 `pageRect` 顶部让出 inset）
- [x] B6 页签溢出：`tabsOverflow()`、`tabScrollOffset()`、`scrollTabs(n)`、左右箭头 `tabOverflowLeftRect/RightRect`（点击/滚轮翻页签）、`ensureCurrentTabVisible()` 在切页后把当前页签带进视口
- [x] C6 `showAllText`（R3 随 B15 落地，见上）
- [ ] effects 开关（Ribbon 级，与主题取与）—— 目前只存值（`RibbonAppearance::effects`），未参与绘制，是已知缺口
- [x] D5 换肤重同步：`notifyStyleChanged` 置 `styleDirty_` 并下发给每一页，显式 `setStyle` 过的保留（`hasStyle_`）

### R4 · 宿主槽位与 QAT 外部化（v1.64）
- [x] B11 页签行宿主槽位：`setTabRowLeadingWidget` / `addTabRowWidget` / `removeTabRowWidget` / `setTabRowTrailingWidget` / `setTabRowSearchWidget`（顶掉内置放大镜）/ `setTabRowLeadingGap` / `setTabRowTrailingGap` / `refreshTabRowLayout`；槽位宽算进 `tabLead` / `tabRightReserve`，折叠箭头、翻页箭头的锚点跟着让位
- [x] B9 `setTabRowHeight` / `setTabRowControlSize`（0 = 自动，走 metrics 覆盖，页签行/折叠箭头/搜索/翻页箭头一起跟着变）
- [x] B12 QAT 独立部件：`RibbonQuickAccessBar`（add/remove/clear/setChecked/setMaxVisible/「⋯」溢出 + `clicked`/`overflowClicked`），不依赖 RibbonBar，可挂页签行左槽或标题栏
- [x] 页签行预留宽度下发给页签条：`tabRightReserve()` 已把折叠箭头、翻页箭头一起让位

### R5 · 布局模型与覆盖（v1.65，最大一批）
- [x] A3 `RibbonLayout` + `applyLayout` + 文本读写（`layoutToText/layoutFromText`）；JSON 读写留到 R6 前补（`json.h`）
- [x] A5 默认布局 + 覆盖模型（页顺序 / 隐藏 / 标题 / `baseVersion`）；组/项级差量见 R6.5
- [x] A5 覆盖迁移 + 「新命令」组（`baseVersion < layoutVersion` 或 0 时把注册表新增命令追加进末页）
- [x] A6 JSON 读写（新 `json.h`，零依赖）+ `applyLayoutJson` + `markDefaultLayout` / `resetLayout` / `resetPage`；文件/资源载入由宿主自己做（库里不碰磁盘）；组/项级差量见 R6.5（`resetGroup`/`resetItem` 仍未做）
- [x] **导入改成不销毁页对象**：`applyLayout` 走 `closePage/restorePage/movePage`，宿主手里的 `RibbonPage*` 不悬空
- [x] A4 稳定 `groupId`（自动 `gN`，可 `setGroupId` 去重）/ `itemKey`（重复项 `#2`）
- [x] A7 槽位表（不需要了）：导入改成就地改之后没有"重建"这个动作，R4 的页签行槽位控件全程不被摘除，宿主手里的指针不会失效
- [x] C8 `moveItem`（跨组也保持区间连续）/ `detachItem` 摘下 / `attachItem` 放回
- [x] C12 `Signal<std::string,std::string> groupLauncherKey(pageId, groupId)`；旧的 `dialogLauncherClicked(group)` 保留

### R6 · 自定义（不含拖拽）（v1.66）
- [x] B18 自定义模式视觉层：`setCustomizeMode` / `customizeModeChanged` / `groupCustomizeRequested(pageId, groupId)`；组虚线外框（自绘 dash）+ 左上角六点把手；模式下吞掉命令点击，避免误触
- [x] B19 自定义对话框（第一版）：`openCustomizeDialog(focusPageId)`，正文是自绘的两栏（左=按 category 的命令清单，右=页→组→项结构树），页行可勾选显隐，点「应用」才把草稿并进 `RibbonLayout` 走 `applyLayout`；「取消」丢弃。组/项勾选已在 R6.5 补上（尺寸档留到 R7）
- [ ] 就地拖拽（F-03）**不做**，只在文档里留接口位

### R6.5 · 组/项级差量（v1.66 补）
- [x] R5 遗留 A5：`RibbonLayoutGroup{id,title,visible,items}` + `RibbonLayoutItem{key,visible,size}` 进模型，`exportLayoutModel` / `applyLayout` 全接
- [x] 组级 API：`setGroupVisible` / `groupVisible` / `moveGroup(from,to)`；隐藏组宽 0、`hiddenGroup_` 置位、组矩形清空，后面的组自动补位
- [x] 项级 API：`setItemHidden` / `isItemHidden` / `setItemSize` / `itemSize`（三档在 Large/Medium/Small 的 button/toggle 间换 kind，画廊/分隔条/真控件不吃尺寸）
- [x] 布局对隐藏的响应：`groupWidthPx` 与列构造跳过 `Item::hidden`，宽度与定位循环跳过不可见组
- [x] 序列化：文本行加 `  group id=… title=… visible=… items="key:vis:size|…"`；JSON 的 `groups` 从字符串数组升成对象数组（解析仍兼容旧字符串条目）
- [x] 对话框接草稿：组行/项行都有勾选框，`hiddenGroups_` / `hiddenItems_`（键为 `页|组`、`页|项key`），点「应用」才落盘；尺寸档暂不进对话框（留给 C5 的 Auto 三档一起做）
- [x] `resetGroup` / `resetItem`（单组/单项回默认，R7 已补）

### R7 · 项层细节（v1.67）
- [x] C1 组图标：`setGroupIcon/groupIcon`；折叠组名按钮里画在组名上方（高度不够自动让位）
- [x] C2 折叠组 active 底色：`setCollapsedGroupActive/isCollapsedGroupActive`，用 `btnBgChecked` 铺一层，与 hover 互斥
- [x] C3 组流式排版：按 PipeUI 口径**不做 `setFlowMode`**——组面板（`openGroupPanel` 另排一套 entries）已覆盖同一诉求，且不会打乱页面主布局的列模型
- [x] C4 Label / Spacer：`addLabel/addSpacer`；页内唯一负 id（`nextLightId`）；`itemKey` 用 `label:文本` / `spacer:宽` 并带 `#n` 去重，布局导出/导入/差量复位都认
- [x] C5 Auto 两档：`ItemSize::Auto`；宽时按 Large、放不下切 Small，Small 也放不下就折组（PipeUI 现版已取消"仅图标"档，不做第三档）
- [x] C7 项边框四件：`setItemBorderVisible/Color/Width/Radius`（默认关、radius -1 跟随档位圆角），绘制在项内容之后
- [x] C9 菜单弹前回调：`setItemMenuAboutToShow/hasItemMenuAboutToShow`，`openItemMenu` 传**可变副本**给回调；`RibbonBar::setMenuAboutToShow(id, cb)` 跨页直通，空 `std::function` 清除
- [x] C10 勾选三态：`CheckState{Unchecked,Checked,Partially}`；Partially 只由业务层设、画成框内横杠；点击在未选↔选中之间走（半选点一下=变全选）
- [x] C11 画廊：条目加 `enabled`；`showGalleryPopup`、`setGalleryEntryEnabled/galleryEntryEnabled/galleryEntryChecked`；动画后置（R8）
- [x] 追加：`resetGroup(pageId, groupId)` / `resetItem(itemId)` 按 `markDefaultLayout()` 记下的默认布局做子树复位

R7 质量基线：`build\ut\ribbon_test.exe` 新增 `[27]` 30 条断言，整体 `fails=0`；`nakedui_bench --verify` 仍 `0 / 8294400 px differ`（新绘制全部 opt-in，默认观感不变）。

### R8 · 形态（v1.68）
> 动画部分（D1 折叠动画、D2 切页过渡、D3 折叠态页签预览、B8 页签 hover/选中滑动）
> 已由用户明确判定"暂不做"，从任务列表移出；下面是 R8 剩下的非动画项。

- [x] D4 `PipeRibbonForm`（标题栏 + QAT + 搜索 + Ribbon + workspace 的整壳，两种摆放）—— 见 `include/nakedui/widgets/ribbonform.h`，标题带与页签行已一体化为一条 chrome
- [x] B7 续：`RibbonCustomizeView` 换成宽版两栏（720×430，卡片 760dp）：左列命令清单、右列页→组→项结构树，两列各自滚动并各带滑块；改动只落草稿，`应用` 无差异时置灰；左下角「恢复默认布局」走 `defaultLayoutModel()`（新增访问器）只改草稿
- [x] B7 续·结构树换控件：右列不再自绘，改用新控件 `TreeView`（`include/nakedui/widgets/treeview.h`）——勾选=显示、祖先隐藏时子项置灰；勾选回写草稿只刷新灰显，不重建树（重建会丢当前选中）；视图自己不抢焦点，方向键/空格转给树，回车仍交给对话框的默认按钮

### R9 · 平台面（v1.69+，可后置）
- [x] B20 UIA provider。Win32 的 HWND 片段展现页签、组和命令，使用现有键盘光标跟踪焦点。由 `treeview_uia_test` 验证。
- [ ] 文案外置 + 运行期切换（i18n）

## 三、依赖与风险

- **R1 是后面所有批次的地基**：没有稳定 `pageId`，R5 的覆盖文件和 R2 的页签菜单都只能按下标写，改一次顺序就全错位。
- **R5 的导入必须"就地改"**：现在 `importLayout()` 会 `removePage` + `delete`，宿主手里的 `RibbonPage*` 直接悬空，这是现存最危险的一处。
- **外观默认值必须等于现观感**：`RibbonAppearance` / `showAllText` / `effects` 打开后不能让现有截图基线变化。
- **Alt 延迟**：宿主可能把 `Alt+X` 当命令快捷键，KeyTip 不能在 Alt 按下时立刻吞。
- **"就地拖拽"不做**：R6 只做视觉层与对话框；`moveCustomizeItem` 一类接口留空位，不实现拖拽载荷。

## 四、当前状态

- 2026-12-13：清单建立。R1 完成并经质量基线（零告警 / `--verify` 0 differ / `ribbon_test` fails=0）。
- 2026-12-13：R2 的 B16 完成（键盘光标导航），B17 的公开 API 完成。复核时发现并修掉一个既有缺陷：`RibbonPage::append` 直接 `push_back`，**先建多个组再往里填项**时各组的 `first` 都是 0，后一组的矩形会覆盖前一组的项，末尾项干脆没有矩形；现在按"组内连续区间"插入并同步后移后续组。该缺陷此前没暴露，是因为所有用例都是"建一组填一组"。
- R1 实现口径：`closePage` 不销毁页对象（进隐藏表，`restorePage` 原对象原位放回）；页 id 撞车自动顺延，`setPageId` 拒绝重复；`ribbonHeightChanged` 只在算出的高度真变时发。
- 备注：本轮开始时 `lineedit.cpp` 的换行编辑正在改（`paintWrapped` / `caretX(layout, x)` 未收口），全量构建一度失败；收口后已复跑，整树零告警。
- 2026-12-13：修掉"启动时组内真控件戳出组面板"——宿主布局在启动阶段会先给一个小于 pageHeight 的临时高度，`contentH` 却恒取 metrics 值。现在按组内实际可用高度夹 `contentH`/`contentTop`（太矮时退化成贴组内沿），并在 `syncWidgets()` 里把控件矩形再与组矩形、页面矩形求交做兜底；新增 `[18] 组内真控件几何` 用例覆盖 142/110/90/60/40 五档高度与窄页折叠。`nui::Timer` 已把 Alt 延迟与以后的定时需求统一成对象。
- 2026-12-13：**R2 收口**。B4/B5/B13/B14/B16/B17 与 A1/A2 全部完成。命令面这一层：`RibbonCommand` 补 `category` / `roles` / `kind`，注册表加 `setCategory/setRoles/setKind`、批量 `setEnabledAll/setEnabledForCategory`、`setRole/role` + `visibleForRole`；搜索从"标题子串"升级成四路加权（标题整串 1000 → 前缀 900 → 包含 800 → 快捷键整串 700 → id 650 → 分类 600 → 快捷键包含 500 → 页名 400），全角折半角 + 小写归一（本库无 ICU，不做完整 NFKC），`matchingCommandIds(query)` 给宿主自检；命令面板行顺带修了两个旧错（`id` 错填成项下标、`enabled` 恒 true）。质量基线：零告警、`ribbon_test` fails=0（新增 `[21]` 24 条断言）、`--verify` 0/8294400。
- 备注：角色目前只过滤"命令搜索可见性"，不会把已排进功能区的项抹掉——那需要布局覆盖模型（R5）配合，等 R5 再统一。
- 2026-12-13：**R3 收口（不含 B8 页签动效，动画按约定先不做）**。B6 页签溢出：总宽超可用宽时右端出左右两颗翻页箭头，点击/在页签条上滚轮都能翻，`tabRect` 统一扣掉箭头区再算平移；`ensureCurrentTabVisible()` 挂在 `setCurrentIndex` 后，键盘切页/恢复隐藏页都不会把当前页签滚出视口。B7 四档页签：`RibbonTabStyle` 默认 `Underline`，其余三档只在选中页签上铺底/连线，默认路径的绘制分支与以前逐像素一致（`--verify` 0/8294400）。B9 `setTabRowHeight` / `setTabRowControlSize` 以 metrics 覆盖实现，折叠箭头、搜索按钮、翻页箭头一起跟着变，0 回自动。B15 `RibbonAppearance`：圆角/左右留白可覆盖（-1 跟随样式）、组名下划线可开、`showAllText=false` 时小/中项只画图标（几何不动）、`effects` 先存值；`setAppearance` 同时下发给活动页与隐藏页。质量基线：零告警、`ribbon_test` fails=0（新增 `[22]` 17 条断言）。
- 备注：`B6` 的"拖拽落点高亮"没做——现在拖拽是实时换位（松手即定），落点就是被换过去的那一格，加高亮反而像多了一个选中态；如果以后改成"松手才换位"，再补插入缝高亮。`B7` 的 `separateSurface` / `surfaceInset` 跟着布局覆盖（R5）一起做，否则页签条与内容卡的留白联动没地方落。
- 2026-12-13：**R4 收口**。B11 页签行宿主槽位：左端 leading 槽 + 追加槽（可多个）、右端搜索槽 + trailing 槽，两个 gap 可调；槽位控件由功能区 `addChild` 接管所有权，宽高取 `sizeHint` 并垂直居中于页签带。槽位宽度全部算进 `tabLead()` / `tabRightReserve()`，所以页签、溢出箭头、折叠箭头、内置搜索按钮会自动让位；`setTabRowSearchWidget` 非空时内置放大镜自动隐藏（`commandSearchRect()` 返回空）。`refreshTabRowLayout()` 在 resize、页签行高/控件尺寸变化、增删槽位时都会重排。
- 2026-12-13：B12 QAT 外部化：新增 `RibbonQuickAccessBar`，自己管 id + 图标 + 勾选，`setMaxVisible(n)` 超出部分收进右端「⋯」（发 `overflowClicked`），点击发 `clicked(id)`；不依赖 `RibbonBar`，宿主可以用 `setTabRowLeadingWidget()` 挂进页签行，也可以挂到自己的标题栏。内建 QAT 保留（`setQuickAccessVisible(false)` 可让位），两者数据不共享，宿主自己决定谁当主。
- 质量基线：零告警、`ribbon_test` fails=0（新增 `[23]` 11 条断言）、`--verify` 0/8294400。
- 2026-12-13：**R5 进行到一半**。A3/A4/A5（页级）/C8 落地：
  - `RibbonLayout` / `RibbonLayoutPage`（帧）→ `exportLayoutModel` / `applyLayout` / `layoutToText` / `layoutFromText` + `layoutVersion` / `newCommandsGroupTitle`。
  - `applyLayout` 全部走"就地改"：隐藏页 `closePage`（页对象进隐藏表，不 delete）、顺序 `movePage`、标题 `renamePage`、恢复 `restorePage`；布局里的隐藏是显式意图，不受页签 `closable` 标记限制（用完还原该标记）。
  - 版本迁移：`baseVersion < layoutVersion` 或 `baseVersion == 0` 时，把"注册表里有、页面上没有、角色可见"的命令追加进末页「新命令」组（`Medium`）——这是 PipeUI 的口径，规则可再调。
  - A4 稳定标识：组 `gN` 自增（`setGroupId` 撞车自动 `_2`），项 key 为命令 id，重复项带 `#2`。
  - C8：`moveItem(from,to)`（跨组移动后 `normalizeGroups()` 重排成连续区间）、`detachItem(id)` 返回句柄、`attachItem(handle,group,at)` 放回。这是 R6 对话框的底子。
  - 质量基线：零告警、`ribbon_test` fails=0（新增 `[24]` 24 条断言，含组区间求和不丢项）、`--verify` 0/8294400。
  - 未做：组/项级的顺序与隐藏差量（要等 R6 对话树定形状再落字段）、`resetLayout/Page/Group/Item`、JSON 读写（`json.h`）、A7 槽位表、C12 启动器信号带 key、`separateSurface` / `surfaceInset`。
- 2026-12-13（续）：**R5 收口（页级）**。新增零依赖 `include/nakedui/json.h`（对象/数组/字符串/数字/布尔/null，`\uXXXX` 解 BMP 与代理对，解析失败给"人话 + 偏移"），Ribbon 侧接上 `layoutToJson` / `layoutFromJson` / `applyLayoutJson`；`markDefaultLayout()` + `resetLayout()`（整份回默认，复位不触发版本迁移）+ `resetPage(id)`（单页的标题/可见/位置回默认）；`groupLauncherKey(pageId, groupId)` 在组启动器被点时发，旧下标信号保留；`RibbonAppearance::separateSurface` / `surfaceInset` 补上（默认关，开时 `pageRect` 顶部让出 inset，`--verify` 仍是 0 differ）。A7 判定为"不需要"：就地改之后没有重建，槽位控件不会被动过。
- 质量基线：零告警（`json.h` 的 `-Wmissing-field-initializers` 已清）、`ribbon_test` fails=0（`[24]` 现在 34 条断言）、`--verify` 0/8294400。
- R5 剩余：组/项级的顺序、隐藏、尺寸差量（`RibbonLayoutPage.groupTitles` 现在只做导出与回填标题，`applyLayout` 不重排组）。**建议放到 R6 一起做**：自定义对话框的树形结构决定了这些字段的形状（页→组→项、组是否可拖、项尺寸三档），先落字段大概率返工。R6 的接口已经够用：`moveItem` / `detachItem` / `attachItem` / `groupId` / `itemKey`。
- 2026-12-13：**R6 第一版（不含拖拽）**。B18：`RibbonBar::setCustomizeMode` 把开关下发给所有页（含隐藏页），页里画虚线外框 + 左上角把手，`customizeGroupAt` 命中组后发 `customizeGroupClicked(group)`，功能区再转成 `groupCustomizeRequested(pageId, groupId)`；自定义模式下页吞掉所有点击，命令不会被误触发（测试专门验了"点项不回 `clicked`"，退出后恢复正常）。虚线是自绘的：`Canvas` 没有 dash，用 `on=4dp / off=3dp` 的短线拼四条边。
- B19：`openCustomizeDialog(focusPageId)` 用现成的 `Dialog`（模态浮层）承载一个自绘 `RibbonCustomizeView`：左栏命令清单按 `RibbonCommand::category` 分组（只读），右栏页→组→项结构树，页行带勾选框；勾选只落在草稿（`std::set<std::string> hidden_`），点「应用」才构造 `RibbonLayout` 并 `applyLayout`，「取消」直接扔掉。页签右键的「自定义此页…」已经接到这里，会顺带把那页选中。没有窗口时调用只返回，不崩（有用例兜底）。
- 质量基线：零告警、`ribbon_test` fails=0（`[25]` 12 条断言）、`--verify` 0/8294400。
- R6 剩余：对话框里的组/项勾选与尺寸档位（依赖组/项级差量）、自定义模式下的"组把手拖动"按约定不做。**本轮只改了 `ribbon.h` / `ribbon.cpp` / `tests/ribbon_test.cpp` / `docs/RIBBON_GAP.md`**，没有动其他模块。
- 2026-12-13（续）：**组/项级差量收口（R6.5，R5 的遗留部分）**。模型侧 `RibbonLayoutGroup` 长出 `id/title/visible/items`，`RibbonLayoutItem` 是 `key/visible/size`；页级 API 补齐 `setGroupVisible` / `groupVisible` / `moveGroup` / `setItemHidden` / `isItemHidden` / `setItemSize` / `itemSize`。语义按 PipeUI 口径定：
  - 隐藏组**不占宽**：`ensureLayout` 里宽度与 `compactW` 置 0、`hiddenGroup_` 置位、`groupRects_`/`collapsedRects_` 清空，后面的组直接补位（测试验了第二组 x 从 180 回到 14）。
  - 隐藏项**不出矩形**：`groupWidthPx` 与列构造都跳过 `Item::hidden`，组内剩余项重排没有空洞。
  - 尺寸档只对 button/toggle 生效，在 Large/Medium/Small 之间换 `Kind`；画廊、分隔条、`Kind::Widget` 原样不动。
  - `moveGroup` 先按组把项拆成桶再按新组序拼回去，组区间天然连续，不用再 `normalizeGroups`。
  - `applyLayout` 的组级匹配先按 `groupId`，找不到再按标题兜底（兼容手写的旧布局文件）；组的顺序用 `moveGroup` 就地换，不重建。
  - 序列化：文本每个页行后面跟 `  group …` 子行；JSON 的 `groups` 从 `["标题"]` 升成 `[{id,title,visible,items:[{key,visible,size}]}]`，解析同时认旧字符串条目，老文件不会读崩。
  - 自定义对话框：组行、项行都开了勾选框，草稿是 `hidden_ / hiddenGroups_ / hiddenItems_` 三份 set，键分别是 `页`、`页|组`、`页|项key`；「应用」时把它们投影到 `exportLayoutModel()` 的结果上再 `applyLayout`。尺寸档没进对话框——它跟 C5 的 Auto 三档是同一件事，留到 R7 一起做。
- 质量基线：零告警、`ribbon_test` fails=0（新增 `[26]` 21 条断言：隐藏组补位/隐藏项无空洞/尺寸三档/组换序/文本与 JSON 双往返/套回一致）、`--verify` 0/8294400。**本轮仍只改 `ribbon.h` / `ribbon.cpp` / `tests/ribbon_test.cpp` / `docs/RIBBON_GAP.md`。**
- 备注（踩坑）：`layoutFromText` 里判 `  group` 前缀一开始写成 `line.rfind("group ", 0) == 2`——`rfind(s, 0)` 只匹配位置 0，永远不等于 2，组行全被静默丢掉，表现成"文本往返组数 0"还顺带越界读崩。现在改成 `line.compare(0, 8, "  group ") == 0`。

- 2026-12-13：**R7 收口（项层细节）**。C1/C2/C4/C5/C7/C9/C10/C11 全部落地，C3 判定为"不做 `setFlowMode`"（组面板已经用另排一套 entries 覆盖了窄宽下的流式展开，再造一个同组控件换行会打乱列模型）。
  - C5 只做两档：宽时 large、放不下切 small、small 也放不下就折组——对齐 PipeUI 现版（其注释明确取消了"仅图标"档：只剩图标既难认也不好点）。
  - C4 的轻量项必须有自己的 id：`addLabel/addSpacer` 一开始都用 `id=0`，`setItemHidden(0)` 会一次命中页面上所有标签。现在用 `nextLightId()` 给页内唯一负 id，`itemKey` 合成 `label:文本` / `spacer:宽` 并带 `#n`，布局导出/套回/`resetItem` 都能对上。
  - C10 的点击语义按 Qt 口径：`Partially` 是独立态（内部 `checked=true` 且 `partial=true`），点一下要变**全选**而不是取消，因此判定用 `checked && !partial`。
  - C9 给回调的是 `menu` 的**可变副本**，宿主随便改，页面里的静态数组不被污染；回调清空后菜单直接不弹。
  - C11 只做"条目 enabled + showGalleryPopup + 查询接口"，条目与注册表的自动双向绑定留给宿主显式同步（注册表没有 action 对象可挂，强绑会把 `RibbonCommand` 撑成第二个模型）。
  - 追加 `resetGroup(pageId, groupId)` / `resetItem(itemId)`：按 `markDefaultLayout()` 的快照做子树复位，不重建页对象。
- R7 质量基线：`ribbon_test` fails=0（新增 `[27]` 30 条断言），`--verify` 0 / 8294400 px differ（新绘制全部 opt-in，默认观感逐像素不变）。**本轮仍只改 `ribbon.h` / `ribbon.cpp` / `tests/ribbon_test.cpp` / `docs/RIBBON_GAP.md`。**
- 2026-12-13：**R8 收口（自定义功能区块对话框按 PipeUI 还原）**。`RibbonCustomizeView` 整块重写成 PipeUI `RibbonCustomizeDialog` 的形态：搜索框 + 左命令目录树（勾选 = 命令在功能区上、分类不可勾）+ 右布局结构树（两列，第二列尺寸 `自动/小/中/大`）+ 底部 `上移/下移/移除/恢复选中`、右端 `恢复全部默认`、最右 `应用`；对话框按钮只留 `取消` / `确定`。
  - 左树勾选直接映射 `RibbonLayoutItem/Group/Page::visible`，没有改 `RibbonLayout` 数据结构（PipeUI 的「从 working 删掉」等价于这里的 `visible=false`）。
  - 行内改名（页/组双击）、尺寸列点击弹菜单、搜索折叠过滤、滚动位置与选中保持都已对齐；就地拖拽按用户要求不做。
  - 支撑改动：`TreeView` 拆出 `TreeModel` / `VectorTreeModel` 并支持多列（`setColumnWidth`、`cellClicked`、`nodeDoubleClicked`），`Dialog` 补 `setCardWidth/setCardMaxHeight/setBodyMinHeight/setBodyScrollable/buttonAt` 等。
  - **能力边界（待定）**：`applyLayout` 只处理已存在的页与组，`新建页/新建组` 两个按钮在当前接口下没有真实效果，本轮未做。要做需要给 `RibbonBar` 增加运行期建页/建组接口，属于改 `ribbon.h` 之外的新增能力，需先单独确认。
  - 测试：`[29]` 重写为按新交互断言（两棵树、搜索框、`应用` 置灰/亮起、勾掉命令 → 确定后 `isItemHidden`、重开后勾选状态跟随、Esc 取消不改布局），`fails=0`；`treeview_test` / `dock_test` 均 `fails=0`，`--verify` 0 / 8294400。- 2026-12-13：**收口三块（内建 QAT 统一 / C11 画廊双向同步 / D4 RibbonForm 整壳）**。
  - **QAT 统一**：新增 `RibbonQuickAccessModel`（`Item{id,icon,tooltip,checked}` + `add/remove/clear/move/find/indexOf/contains/setChecked/isChecked/setIcon/setTooltip/items/syncFromRegistry` + `Signal<> changed`）。`RibbonBar` 的内建那排与独立 `RibbonQuickAccessBar` 现在指向同一个模型：`setQuickAccessModel(m)` / `quickAccessModel()` / `builtinQuickAccessModel()`，独立栏 `setModel(nullptr)` 回自己的内置模型。内建 QAT 的几何公式一行未改，`[10]` 旧断言全过。
  - **C11 画廊同步**：`RibbonGalleryEntry::commandId`（非 0 = 绑注册表，`text/icon` 降为兜底值）；`RibbonCommandRegistry` 增加 `Signal<> changed`，所有真改动的 setter 都 emit。`RibbonPage` 内部统一走 `galleryCommand/galleryEntryIsChecked/galleryEntryIsEnabled/galleryEntryIcon/galleryEntryText`，绘制、tooltip、折叠组菜单、弹层、`activateEntry`、getter/setter 全部现读注册表；`RibbonBar` 构造里接 `registry_.changed → refreshCommands()`。新增 `setGalleryCommandId(itemIndex, entryId, commandId)` / `galleryCommandId(...)` 显式绑/解绑。
  - **D4 `RibbonForm`**：`include/nakedui/widgets/ribbonform.h` + `src/widgets/ribbonform.cpp`。自绘标题栏 + 独立 QAT + 搜索 + `RibbonBar` + 正文的组合壳，`ChromePlacement::TitleBar`（QAT 与搜索在标题栏，默认）与 `TabRow`（QAT 左、搜索右，走 `RibbonBar` 的页签行槽位）两种摆放，切换是"只摘不删"。正文 `setWorkspaceWidget` 接管几何，旧控件只摘链不删除；折叠由 `ribbonHeightChanged` 驱动整壳重排；标题带与整壳底板取 `resolveRibbon(theme).tabStripBg`，与 PipeUI 的 `chromeColor` 同口径。
  - **`RibbonBar::openCommandSearch()`** 作为公有入口补上（原来只有私有的 `openCommandPalette()`），标题栏上的搜索按钮直接调它。
  - 测试：`ribbon_test` 新增 `[10b]`（共享 QAT：双向可见、几何顺排、勾选联动、注册表改图标两视图同刷、`move`、回内置不影响共享模型）、`[11b]`（画廊绑表：勾选跟表走、表禁用→画廊禁用、点条目翻的是注册表、事后绑/解绑、同一命令改名后画廊文字跟着变）、`[32]`（整壳：两种摆放的父子关系、折叠后正文跟随、注册表一次性下发后改的是壳里活表、换正文只摘不删），`fails=0`；`treeview_test` / `dock_test` 均 `fails=0`；`--verify` 0 / 8294400 px differ。
  - 语义差异（已知）：PipeUI 的 `RibbonForm` 共享一个 `RibbonCommandRegistry*`；NakedUI 的 `RibbonBar` 内还是值成员，`RibbonForm::setCommandRegistry(reg)` 因此做"一次性镜像"，之后统一用 `commandRegistry()` 拿壳里那份活表（改它即时刷全条）。
- 2026-12-13：**RibbonForm 一体化 + R8 新建页/新建组收口**。
  - `RibbonForm` 不再把标题栏当独立一层：`syncChromeMetrics()` 把标题带高度对齐到页签行高（设备像素按 `scaleFactor` 折回逻辑像素后交给 `TitleBar::setBarHeight`），底色都取 `resolveRibbon(theme).tabStripBg`、标题栏底边线置透明，上边两条在视觉上是一条连续 chrome；跨 DPI 与换主题都会重算。
  - `applyLayout` 由"只调已有页/组"改为"布局即权威"：布局里的页在当前功能区找不到、也恢复不出来时按 `addPageWithId(id,title)` 建页；组找不到（id 与标题都对不上）时按 `RibbonPage::addGroupWithId(id,title)` 建组；项找不到但 key 是命令 id 时按 `addCommand(group,id,size)` 补进该组。轻量项（`label:`/`spacer:`）不凭空造。
  - 新增 `RibbonPage::addGroupWithId(id,title)`：id 为空或与已有组撞车时保留自动 `gN`（撞车改 id 比让布局漂移更危险）。
  - 自定义对话框底部新增 `新建页` / `新建组`：新页给 id `pageN`（全库唯一）与一个空组 `新组`，新组插在选中页末尾；两个按钮建完直接进入行内改名。左树勾选的"布局里没有的新命令"改成优先落到当前选中的组（以前固定落第一页第一个组）。
  - 测试：`[32]` 增加"标题带与页签行同高"；新增 `[33]` 覆盖 `addGroupWithId`（含撞车回退）、布局建页建组建项、新页落在布局给定位置、重复套用零改动、导出能带回新页新组。`ribbon_test` / `treeview_test` / `dock_test` 均 `fails=0`，`--verify` 0 / 8294400。
  - 语义变化（宿主需知）：以前"布局里没提到的组"会被忽略，现在会按布局建出来；只想改一部分布局的宿主应当传完整布局（`exportLayoutModel()` 的结果改一改），不要手写片段。
