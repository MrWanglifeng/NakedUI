# NakedUIDemo

NakedUI 组件示例，拆成 **三个独立可执行程序**，位于 `examples/NakedUIDemo`，随 NakedUI 根工程一起构建（直接链接 `nakedui` 目标）。

| 程序 | 展示内容 |
|---|---|
| `nakedui_demo_common.exe` | 通用组件总览：用标签页收纳全部基础组件 —— 按钮与图标、选择与分段、文本与下拉、数值与取色、容器与标签页、导航与状态、工具条与命令组、数据视图、浮层与对话框、主题总览 |
| `nakedui_demo_ribbon_dock.exe` | Ribbon 功能区 + Dock 停靠工作区：多页 Ribbon、密度/溢出/折叠切换、画廊、快速访问；Dock 中央工作区 + 图层/项目/属性/输出面板、并组、浮出、自动隐藏、布局保存恢复 |
| `nakedui_demo_accordion.exe` | 手风琴窗体示例：Windows 11 原生 Acrylic 半透明窗体、左侧 `AccordionMenu` 整高布局、右侧工作区、派生表面透明度、折叠窄轨点击弹出属性面板、底部状态栏 |

三个程序共用同一套窗口壳：标题栏右侧有**主题下拉框**（全部 12 套主题）、**光晕总开关**和 FPS 标签。

![通用组件 · 现代深色](docs/01-common.png)

![通用组件 · 浅色主题](docs/02-common-light.png)

![Ribbon + Dock](docs/03-ribbon-dock.png)

![Dock 自动隐藏侧条](docs/04-dock-autohide.png)

![手风琴窗体 · 原生 Acrylic](docs/05-accordion.png)

![手风琴控件 · 派生表面透明度](docs/06-accordion-controls.png)

![手风琴折叠窄轨 · 属性弹出面板](docs/07-accordion-popup.png)

## 构建（Windows + MinGW）

```powershell
$env:PATH = "D:\CppToolchain\mingw64_V16.1.0\bin;D:\CppToolchain\Ninja_V1.13.2;D:\CppToolchain\CMake_V4.5.1\bin;" + $env:PATH

# 在 NakedUI 根工程里统一配置并构建（示例程序随库一起产出）
cmake -S D:\QtProject\NakedUI -B D:\QtProject\NakedUI\build-verify -G Ninja -DCMAKE_BUILD_TYPE=Release
cmake --build D:\QtProject\NakedUI\build-verify

# 也可单独配置本目录（兼容链接 NakedUI 构建目录里的静态库）
cmake -S D:\QtProject\NakedUI\examples\NakedUIDemo -B D:\QtProject\NakedUI\examples\NakedUIDemo\build `
  -G Ninja -DCMAKE_BUILD_TYPE=Release
cmake --build D:\QtProject\NakedUI\examples\NakedUIDemo\build
```

产物位于 `build-verify\examples\NakedUIDemo\nakedui_demo_*.exe`（单独构建时位于本目录 `build\nakedui_demo_*.exe`）。

## 页面组织

- `src/demo_app.*`：公共窗口壳（主题下拉、光晕开关、FPS、Acrylic 窗口配置）
- `src/app_main.cpp`：公共 `WinMain`，通过 `DEMO_ID` / `DEMO_PAGE` 宏指定页面
- `src/pages.h`、`src/ui_helpers.*`：页面 builder 声明与卡片/表单/滚动页辅助
- `src/page_common.cpp`：通用组件总览（复用各类别页面 builder 作为标签页）
- `src/page_buttons/selection/text_inputs/numeric_color/containers/navigation/commands/data/overlays/themes.cpp`：通用组件各类别页面
- `src/page_ribbon_dock.cpp`：Ribbon + Dock 组合示例
- `src/page_accordion.cpp`：手风琴窗体 + 工作区示例

环境变量：`NAKEDUI_DEMO_THEME=0..11` 可指定启动时的主题序号。