# 目录优化方案（随规模增长）

> 结论：`src/` 的分层其实已经对了（core / raster / text / image / widgets / platform），
> **真正会烂的是 `include/nakedui/` 的平铺和 `src/core/`、`src/widgets/` 的混装**。
> 方案分四阶段（原估 ~4 天），**已全部执行完毕**，每阶段都独立可停。

---

## 零、实施状态（2026-12-14）

四个阶段全部落地，壳已删除。最终验收：NakedUI `-t clean` 全清重编 240 目标 0 错 0 告警；
52 套单测全绿；`nakedui_bench --verify = 0 / 8294400 px differ`；
OnePDF 以 clang-cl 全清重编 79 目标 0 错 0 告警，`OnePdfDemo.exe docs/sample.pdf` 正常出图。

- **阶段 1**：根杂物（`caret`/`debug*`/`*bgra`/`w0.png`/`render_font_demo.png`/`*.log`）
  移进 `docs/artifacts/` 并加入 `.gitignore`；`src/image/svg.cpp` → `src/image/`；
  `src/text/directory_font_catalog.*` → `src/text/`；`src/platform/win32/*` → `src/platform/win32/`
  （`backend/`、`svg/` 两个目录消失）；`tests/` 拆成 `core|raster|text|widgets` 四个子目录。
- **阶段 2**：`core/` 由 29 个文件降到 10 个，拆出 `anim/ theme/ data/ model/ concurrency/ graphics/`；
  `glyphs.cpp` 归 `text/`；`shapes.cpp`、`stroke.cpp` 从 `raster/` 归 `graphics/`；
  `widgets/` 分出 `docking/ ribbon/ tree/ table/ scroll/ text/ color/`，根下剩 29 个零散控件。
- **阶段 3**：`include/nakedui/` 49 个平铺头按 `core|anim|theme|data|model|graphics|concurrency`
  分组，根层留 49 个两行转发壳（deprecated since 0.6，计划 0.8 删）；`nakedui.h` 重写成
  按层分组的完整聚合头（顺带补齐原先漏掉的 `clock.h`、`font.h`、`glyphs.h`、`stroke.h`、
  `transform.h`、`treeview.h`、`scrollbar.h` 等）。
- **阶段 4（同日完成，壳已删）**：`src/`、`tests/`、`bench/`、`examples/` 与 OnePDF 的
  `src/`、`tools/` 全部 include 改到分组路径（363 处 / 154 个文件），根层 49 个转发壳
  一次性删除，`include/nakedui/` 根下只剩 `nakedui.h`。顺带修掉 `widgets/*.h` 里指向
  根层壳的 `../xxx.h` 相对引用（4 个文件）。
- 另外把 `CMakeLists.txt` 的单测段从"53 个四行模板"重构成一个函数 + 一张清单
  （729 行 → 252 行）：新增单测只需加一行 `nui_unit_test(name tests/<group>/name.cpp)`，
  平台相关的集中在 `if(WIN32)` 块里，模板不会再各块漂移。

踩坑记录：批量搬头时 `include/nakedui/core/widget.h` 被编辑器占用，`git mv` 失败后壳覆盖了
工作区版本，`Widget` 上当时正在改的 `sendEvent/event/installEventFilter/hasEventFilter/
screenChangeEvent/dpiChangeEvent` 与 `Trackable` 基类公告一次丢失，已按 `src/core/widget.cpp`
的定义逐条补回（含 `filters_` 成员与 `Widget : public Trackable`）。改动量大的批量搬文件
建议先 `git stash` 或让编辑器关掉目标文件。

---


## 一、现在的问题（按严重度）

| # | 位置 | 现状 | 会怎样 |
|---|---|---|---|
| 1 | `include/nakedui/` | 根下 **49 个头平铺**（`window.h`、`canvas.h`、`json.h`、`tree_model.h` 全在一层），另有 `widgets/` 43 个 | 公共头是**对外契约**，涨到 100 个时无法检索；新人看不出模块边界；头依赖关系不可控 |
| 2 | `src/core/` | **29 个文件混装**：应用/窗口/控件树、布局、样式主题、动画、3 个模型、json/settings/file/sort、task_queue、thread_pool | 改一处会牵动全部；编译单元粒度过粗；"core" 变成垃圾桶 |
| 3 | `src/widgets/` | **53 个文件平铺**：dock 6 个、treeview 5 个、colorpicker 4 个、scroll 4 个、ribbon 3 个、plaintextedit 2 个 | 找文件靠记名字；成组的东西散落 |
| 4 | 仓库根 | `caret`、`debug`、`debug.zoom.bgra`、`gdi`、`gdi.zoom.bgra`、`w0.png`、`render_font_demo.png` 混在源码根 | 误提交、仓库脏 |
| 5 | `src/backend/` | 只有 `directory_font_catalog.*` | 名字太泛，实为"字体目录扫描"，应归 `text/` |
| 6 | `src/svg/` | 只有 `svg.cpp` | 单文件占一个目录，应归 `image/` 或新建 `graphics/` |
| 7 | `tests/` | 53 个 cpp 平铺 | 单测找不到归属 |
| 8 | `nkfont/`、`build-nfont/` | 前者是子模块，后者是构建产物目录 | 产物应进 `build/` 或 `.gitignore` |

---

## 二、目标结构

### 2.1 `src/`（内部实现，随便改，只影响 CMake）

```
src/
├─ core/                 内核：应用与窗口、控件树、事件、布局、脏区
│  ├─ application.cpp  window.cpp  widget.cpp  event?(头)  dispatch.cpp  dirty.cpp
│  ├─ layout.cpp  placement.cpp  guard?(头)  engine.cpp  tooltip.cpp  visual*.cpp
├─ anim/                 anim.cpp  easing.cpp            ← 从 core 拆出
├─ theme/                style.cpp  theme.cpp             ← 从 core 拆出
├─ data/                 json.cpp  settings.cpp  file.cpp  string.cpp  sort.cpp
├─ model/                table_model  tree_model  tree_proxy_model
│                        vector_table_model  vector_tree_model  filter_table_model
├─ concurrency/          task_queue.cpp  thread_pool.cpp  ← 从 core 拆出，signal.h 标注见下
├─ graphics/             path.cpp（现 core）  shapes.cpp  stroke.cpp（现 raster）
├─ raster/               rasterizer  renderer  display_list_canvas  text_tuning
├─ text/                 font.cpp  glyphs.cpp  glyph_atlas.cpp  ttf_font_engine.cpp
│                        directory_font_catalog.cpp        ← 从 backend 并入
├─ image/                bitmap.cpp  image.cpp  png.cpp  bmp.cpp  inflate.cpp  svg.cpp
├─ platform/
│  ├─ platform.h  platform_window.h
│  └─ win32/             win32_backend.cpp  win32_uia.cpp  …
├─ widgets/              零散控件（button、panel、label、slider…）
│  ├─ docking/           dockarea  dockautohide  dockcontainer  dockmanager  dockwidget  docktypes  dockpaint.h
│  ├─ ribbon/            ribbon.cpp  ribbonform.cpp
│  ├─ tree/              treeview.cpp  treeview_paint/cells/interaction/state.cpp
│  ├─ table/             tableview.cpp
│  ├─ scroll/            scrollarea  scrollbar  scrollview  virtuallist
│  ├─ text/              plaintextedit.cpp  plaintextedit_input.cpp  lineedit.cpp
│  └─ color/             colorpicker.cpp  colorpicker_panel.cpp  colorpicker_editor.cpp  color_internal.h
└─ (无散文件)
```

### 2.2 `include/nakedui/`（对外契约，要克制）

与 `src/` 同构，**只放使用者真正 include 的东西**：

```
include/nakedui/
├─ nakedui.h             聚合头（一键全引）
├─ core/                 color.h  color_hsv.h  color_util.h              ← 最底层，谁都能用
│                        application.h  window.h  widget.h  event.h  dispatch.h  dirty.h
│                        signal.h  layout.h  placement.h  guard.h  timer.h  clock.h  engine.h
│                        visual.h  visual_paint.h  tooltip.h
├─ anim/                 anim.h  easing.h
├─ theme/                theme.h  style.h
├─ data/                 json.h  settings.h  file.h  string.h  sort.h  file_watcher.h
├─ model/                table_model.h  tree_model.h  tree_proxy_model.h
│                        vector_table_model.h  vector_tree_model.h  filter_table_model.h
├─ graphics/             canvas.h  brush.h  geometry.h  path.h  stroke.h  transform.h
│                        surface.h  display_list.h  image.h  font.h  glyphs.h  icon.h  svg.h
├─ concurrency/          task_queue.h
└─ widgets/              44 个头，维持单层（src 侧已按 docking/ribbon/tree/table/scroll/text/color 分组，
                          但公共头暂不细分：控件名唯一、单层不会撞名，细分只增跳转成本）
```

### 2.3 对外契约怎么过渡（已执行）

公共头路径是**契约**，直接搬会打断所有使用者。当时定的方案是"一次性迁移 + 保留转发壳"：
新路径 `<nakedui/core/window.h>` 生效，旧 `<nakedui/window.h>` 变成两行壳
（`#pragma once` + `#include`），文件头注明 "deprecated since 0.6，计划 0.8 删除"。

实际落地：中间确实先落了 49 个壳，好处是 OnePDF 零改动、每阶段可停；同一天把
`src/`、`tests/`、`bench/`、`examples/`、OnePDF 的 include 全迁到新路径后，壳一次性删掉，
现在只有一套路径。能一次删干净的前提是外部使用者只有 OnePDF 一个 —— 以后若再有第二个
使用者，回到"先加壳、后删壳"两步走。

---

## 三、四阶段与工作量（全部已执行）

| 阶段 | 内容 | 风险 | 工作量 | 状态 |
|---|---|---|---|---|
| 1 | 仓库根清理（`caret`/`debug*`/`*.bgra`/`w0.png`/`render_font_demo.png` 进 `docs/artifacts/` 或忽略）；`svg/`、`backend/` 并入；`tests/` 按 `core|raster|text|widgets` 分目录 | 极低（不动代码） | 0.5 天 | ✅ |
| 2 | `src/` 细分 + `src/widgets/` 分子目录（只改 CMake 与库内 include，公共头不动） | 低：编译验证 + 单测全绿 | 1.5 天 | ✅ |
| 3 | `include/nakedui/` 分组 + 49 个转发壳 + `nakedui.h` 重写 | 中：动公共契约，靠壳兜底 | 1.5 天 | ✅ |
| 4 | 全使用者迁到新路径（库内 + tests + bench + examples + OnePDF，363 处）→ 删壳 | 中：漏一处就断，靠全量编译兜底 | 0.5 天 | ✅ |

**验收**（每阶段结束都跑一遍）：`ninja -C build` 0 错 0 告警；`build/ut/*.exe` 除既有红外全绿；
`nakedui_bench --verify` = `0 / 8294400 px differ`；`examples/gallery`、`examples/treeview_demo`
能起；OnePDF 的 `OnePdfDemo.exe` 能起（库改动的最终裁判）。

---

## 四、不做的事（避免过度设计）

- **不拆 CMake 成多目标**（`nakedui-core`/`nakedui-widgets` 之类）：现在单目标编译一次全库只要十几秒，
  拆了反而要处理循环依赖（控件依赖 core、core 又依赖图形）。等真出现"只要图形不要控件"的使用者再拆。
- **不引入命名空间细分**（`nui::detail` 已有，够用）。
- **不把 `include` 与 `src` 做成完全镜像**：`src/raster` 的内部头（`rasterizer.h` 等）**不**对外，
  留在源树里，别搬进 `include`。
- **不动 `nkfont/`**：它是独立子模块，有自己的版本节奏。
