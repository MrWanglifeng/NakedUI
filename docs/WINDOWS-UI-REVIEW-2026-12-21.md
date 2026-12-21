# NakedUI 桌面控件修复报告

2026-12-21 · Windows x64 · 本地工作区

## 七项反馈的处理结果

| 用户反馈 | 状态 | 实际变化与边界 |
| --- | --- | --- |
| 1. 管线选框偏移 | 已修复 | 水平、竖直粗线按中心线和圆端范围绘制。选框最后绘制，连接点不再被设备色块遮住。斜线沿线高亮。示例的管线接到设备边缘。 |
| 2. GraphicsView 大对象量压测 | 已完成压测，有性能限制 | 1 万和 10 万图元都测了绘制、点选、框选、拖动、批量编辑、撤销重做、缩放和平移。改为先收集层级和 ID 再排序，降低大范围框选成本。10 万图元全部同屏仍然较慢。 |
| 3. PropertyGrid 输入框直角 | 已修复 | 文本、数字、选择、布尔和日期编辑器与单元格直角对齐。只调整属性表内的编辑器，保留独立控件的主题外观。 |
| 4. 展开和收起动画 | TreeView 已修复，其他容器未全部覆盖 | 普通节点的子行逐步展开和收起，后续行同步移动。支持动画中反向切换和命中定位。关闭动效、批量展开、使用独立单元格控件或正在编辑时直接切换。PropertyGrid 分组未增加同类滑动动画。 |
| 5. 日历箭头和翻页反馈 | 已修复 | 年、月共四个按钮改用内置 Chevron 矢量图标，悬停有底色和图标变色，按下加深、松开淡出。跨年、闰日、范围选择和上下限保留原行为。 |
| 6. 悬停淡入淡出 | 已覆盖主要路径，未全库逐项验收 | 覆盖日历按钮与日期格、图元、树行、表格行和单元格、列表、下拉项、数值箭头、分隔条、筛选面板，以及菜单、工具栏、标题栏、面包屑、分段按钮和 Ribbon 的部分热点。自定义皮肤、全部复合控件内部热点未逐一验证。 |
| 7. 字体操作卡顿 | 已优化，仍有长帧 | 按 FontComboBox 字体下拉列表排查。筛选时复用预处理的名称，只为匹配的字体查文件。快速滚动时先显示名称，停稳约 110 毫秒后逐行加载真实字形。未对其他字体入口或其他机器作结论。 |

## 修复效果

下图是用本次 MSVC Release 库将示例管道、编辑中的属性表和处于悬停状态的日历组合渲染的检查图，缩放为 150%。它用于核对具体控件，实际示例仍保留原页面布局。

![管线选框、直角材质下拉框和日历翻月反馈](images/windows-ui-20261221.png)

## 测试方法

压测在本机串行运行。下表使用 P95，表示 95% 的样本耗时不超过该值。前后对比采用相同的场景分布、诊断入口和 Release 优化配置。样本较少时，偶发耗时会影响 P95，不能直接据此承诺帧率。

### GraphicsView

使用固定随机种子生成线、矩形和文本，分布在 11 个图层。1280 × 720 像素视口、150% 缩放。绘制走实际显示列表和软件光栅器，计时不含屏幕呈现。常规视口和全部图元同屏分开测。点选和框选抽样与全遍历核对，拖动时确认源几何不变，释放后核对实际位移和撤销。

| 操作 | 样本数 | 1 万图元修复前 → 修复后 P95（毫秒） | 10 万图元修复前 → 修复后 P95（毫秒） |
| --- | ---: | ---: | ---: |
| 常规视口绘制，分别可见 45 和 472 项 | 30 | 0.182 → 0.140 | 1.156 → 1.101 |
| 点选 | 200 | 0.0008 → 0.0007 | 0.0060 → 0.0075 |
| 框选，最多分别选中 6,421 和 63,416 项 | 30 | 2.674 → 0.828 | 35.813 → 12.828 |
| 批量移动 512 项并重绘 | 30 | 0.902 → 0.849 | 10.020 → 10.889 |
| 撤销并重做一轮 | 30 | 0.058 → 0.067 | 0.042 → 0.042 |
| 缩放、平移并重绘 | 40 | 0.398 → 0.392 | 7.594 → 7.062 |
| 512 项指针拖动预览 | 30 | 新增测试，0.173 | 新增测试，0.846 |
| 所有图元同屏绘制 | 10 | 新增测试，41.547 | 新增测试，455.965 |

10 万场景的框选 P95 降低约 64%。批量提交并刷新略慢，尚未优化写回后的空间索引重建。10 万项同屏的中位耗时也有 376.92 毫秒，不能满足连续流畅操作。全部同屏仅测 10 帧，按最近秩取 P95 时等于最慢的一帧。点选、框选、拖动和批量写回是在各自场景下分别测量的。

原始数据见 `before-graphics_stress-10000.log`、`before-graphics_stress-100000.log`、`final-graphics-10000.log` 和 `final-graphics-100000.log`。

### 字体下拉

在真实 Window 上使用覆盖式弹层，记录打开 20 次、筛选 80 次、滚动 100 次，包含事件处理与窗口更新。停稳后另行读取行绘制指令，逐一比较字体族和显示名称。等待时间未计入滚动样本。

| 操作 | 修复前 P95（毫秒） | 修复后 P95（毫秒） | 修复后最大值（毫秒） |
| --- | ---: | ---: | ---: |
| 打开 | 38.20 | 4.98 | 8.48 |
| 筛选 | 3.21 | 3.36 | 28.21 |
| 滚动 | 22.69 | 1.41 | 34.12 |

本机共 154 个字体族。滚动停止后约 488 毫秒，抽查的 13 行均恢复真实字体。打开和滚动的高耗时样本明显减少。打开中位耗时从 2.06 增至 4.40 毫秒，筛选 P95 未改善，仍存在偶发长帧。原始数据见 `before-font_combo_bench-0.log` 和 `final-font.log`。

## 回归结果与限制

| 验证 | 结果 | 本地证据 |
| --- | --- | --- |
| MSVC Release | 必测 128/128，另测 UIA 1/1，零跳过 | `final-msvc-required/results.xml` 和 `final-msvc-deferred/results.xml` |
| clang-cl Release | 必测 128/128，另测 UIA 1/1，零跳过 | `final-clang-required/results.xml` 和 `final-clang-deferred/results.xml` |
| MSVC AddressSanitizer | 32/32，额外动效测试通过。按现有配置仅对检测线程隔离输入法 | `final-asan-asan/results.xml` 和 `final-asan-extra.log` |
| 管线几何 | 17,563 项检查通过。覆盖 4 档 DPI、3 档缩放、横线、竖线、斜线和设备遮挡 | `fixed-graphics_scene_test.log` |
| 视觉对照 | 深浅主题各 4 档缩放共 48 张。相对上次日历版本，40 张逐文件相同，8 张仅改变日历导航和管线区域 | `before.hash`、`final.hash` 和 `verify-pixels.log` |
| 示例和渲染 | 三个 MSVC Release 示例逐个启动、响应并正常退出。基础像素、场景指纹、实时浮层、百万行表格通过。最终 48 张与新基线一致 | `release-115612/status.log`、`release-115612/widgets.log` |
| SDK | 132 个头文件及 Debug、Release 静态库核对一致。移动安装目录后，两个配置的外部消费示例均编译、运行成功 | `package.log`、`../scope-1221/install-115725/check.log` |

首轮 Ribbon 和工具栏用例要求离开瞬间消失。现在分别检查淡出期间仍有底色、动效结束后清零、选中态仍保留。另修正分裂按钮箭头淡出时错误点亮主体的问题。首轮日志保留在 `ribbon.log`、`clang-required/ctest.log` 和 `msvc-required/ctest.log`。早期 ASan 动画补测命令误用了构建目录，改从 CTest 注册路径运行后通过，最终轮也按实际输出位置重新验证。

## 改动入口

- 图形和示例见 [GraphicsView](../src/widgets/graphicsview.cpp)、[GraphicsScene](../src/graphics/scene.cpp)、[数据视图示例](../examples/NakedUIDemo/src/page_data.cpp)。
- 控件见 [PropertyGrid](../src/widgets/propertygrid.cpp)、[TreeView](../src/widgets/tree/treeview.cpp)、[树行绘制](../src/widgets/tree/treeview_paint.cpp)、[Calendar](../src/widgets/calendar.cpp)、[共用悬停过渡](../include/nakedui/anim/hover.h) 和 [TableView](../src/widgets/table/tableview.cpp)。
- 字体见 [FontComboBox](../src/widgets/fontcombobox.cpp) 和 [Windows 字体匹配](../src/platform/win32/win32_font_catalog.cpp)。
- [图元压测](../bench/graphics_stress.cpp) 和 [字体压测](../bench/font_combo_bench.cpp) 是按需构建的独立目标。新增 [动效回归](../tests/widgets/widget_motion_test.cpp)，扩充图元、属性编辑器、Ribbon 和工具栏测试。

## 复测方式

MSVC Release 示例位于 [NakedUIDemo](../build/桌面%20验收/examples/NakedUIDemo/)。体验管线、日历、属性表和树视图可运行 `nakedui_demo_common.exe`。另外两个程序为 `nakedui_demo_ribbon_dock.exe` 和 `nakedui_demo_accordion.exe`。本次只对三个程序做了启动、响应与退出检查，未逐页面人工验收。控件内部布局有变化，外部 C++ 工程请使用同一批头文件和库重新编译。

在已配置好的 MSVC x64 开发环境、仓库根目录下执行以下 PowerShell 命令。各工具链共用部分测试程序路径，切换编译器时应先重新链接，避免并发覆盖。

```powershell
$rel = 'build/桌面 验收'
cmake --build $rel --parallel 8 --target nakedui_graphics_stress nakedui_font_combo_bench
& "$rel/nakedui_graphics_stress.exe" 10000
& "$rel/nakedui_graphics_stress.exe" 100000
& "$rel/nakedui_font_combo_bench.exe"
```

原始日志、检查图和测试 XML 位于本机 [review-1221](../build/windows-evidence/review-1221/)。没有改动 Office 联调和 MinGW Release 排查的暂缓范围。
