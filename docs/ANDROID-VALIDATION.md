# Android 后端验证记录

2026-12-20，Android 分支已合入 Gitee master `efa0206088b7042ae659d19a23b54a24d3248075`。以下结果对应合并后的应用源码 `7b28fe5` 及新增编辑回归 `10d9e59`。两个示例均为本地调试签名。双架构打包、静态检查和 Windows 侧针对性回归通过。**Android 设备运行验收待补**，当前结论不能用于发布签核。接入方法与平台限制见 [Android 接入指南](ANDROID.md)。

## 六阶段结果

| 阶段 | 已取得的证据 | 待设备验证 |
| --- | --- | --- |
| 构建与链接 | 两个 APK 各包含 arm64-v8a 和 x86_64，两应用同一 ABI 的共享库逐字节一致。签名、清单、入口、ELF 机器类型、JNI 导出名称和对齐通过 | 在 API 26 和较新系统上实际加载，分别覆盖 4 KB 与 16 KB 内存页 |
| 显示首屏 | Windows 离屏运行同一份 C++ 示例页面，检查中文、彩色字形、红蓝通道、预乘透明度、行填充、局部更新与尺寸改变 | Android Bitmap 上屏、系统字体、点按、不同密度和旋转后重绘 |
| 独立与嵌入 | 页面双向消息、状态隔离、冲突标识、模型失效、越界、密码排除、滚动恢复和回调抑制测试通过 | Activity 生命周期、焦点、动画、弹层、移除再添加、锁屏和进程回收 |
| 触摸与手势 | C++ 触点测试覆盖延迟点按、滑动取消、并行滑块、双指、目标销毁与嵌套滚动。Windows 事件回归通过 | 系统父容器拦截、嵌套滚动、惯性和多指实操 |
| 编辑与输入法 | C++ 编辑范围、UTF-16、组合串、选区、撤销、只读边界和焦点代次回归通过 | 真正的中文输入法、软键盘、手柄、菜单、剪贴板、跨视图切换 |
| 回归与交付 | Gradle 清理后重建通过，4 个模块 lint 无错误，30 个 Windows 测试程序通过。设备测试 APK 已构建并校验签名和目标包 | ARM64 性能、设备内存、设备测试和下方手工用例 |

### 产物核对

在 Windows x64 使用 JDK 17、Gradle 8.13、AGP 8.11.1、SDK 36、Build Tools 35.0.0、NDK 27.3.13750724、CMake 3.22.1。最低 API 26，目标 API 36。本次 `clean` 清理 Android 模块输出，复用了已安装的工具链和依赖缓存。共 205 项任务，其中执行 196 项，已有 9 项为最新。四个模块 lint 均报告未发现问题。构建提示存在 Gradle 9 不兼容的弃用特性，本次仅验证已锁定的 8.13。

| 本次文件 | 字节 | SHA-256 |
| --- | ---: | --- |
| `standalone-debug.apk` | 16269361 | `87738AAAEC4A91654F82D98680EB5DD317D71F088372C3366F324ED4825E1261` |
| `embedded-debug.apk` | 16269721 | `1B50E56275141386055F94B310845E827F726A24F01C5D4D2C2CBBCC02DE1558` |
| `nakedui-debug.aar` | 34016 | `D3931A16B23154D07682FE6845E1CF29C6175811D3F96E4DB6AFAE868780546F` |
| `embedded-debug-androidTest.apk` | 10874 | `CFD2ED7672D6DB247F9B9C8B0E877F462FD6B26092D89CD082CBEEF9B8B72859` |

哈希用于识别本次文件。其他机器的调试签名或构建环境会影响哈希。AAR 提供 Java 宿主，两个 APK 均打包了 `libnakedui_demo.so`。两种 ABI 各有 3 个 LOAD 段，对齐均为 16384 字节。脚本逐个读取 APK 中的 DEX，26 个 native 方法与 Java 源码及 ELF 导出名称相符，6 个 C++ 调用的 Java 静态回调签名一致。已用 `zipalign -c -P 16 -v 4` 检查未压缩库在 APK 中的对齐。运行覆盖仍须按照 [Android 内存页指南](https://developer.android.com/guide/practices/page-sizes) 在对应系统验证。

## 复现构建与桌面回归

在仓库根目录的 PowerShell 7 中设置 `JAVA_HOME`、`ANDROID_HOME` 后执行下列命令。首次构建需要下载依赖。`clean` 会移除本工程 Android 模块上次生成的构建输出。

```powershell
$targets = @(
    ':standalone:assembleDebug', ':embedded:assembleDebug', ':nakedui:assembleDebug',
    ':embedded:assembleDebugAndroidTest', ':nakedui:lintDebug', ':embedded:lintDebug',
    ':standalone:lintDebug', ':sample-pages:lintDebug'
)
.\android\gradlew.bat -p android --console=plain --max-workers 6 clean @targets
if ($LASTEXITCODE) { throw 'Gradle failed' }
.\android\verify-packages.ps1
```

在已加载 MSVC x64 环境且可找到 CMake 和 Ninja 的开发者终端运行下列命令。测试程序中以 `android_` 开头的 5 项使用 Windows 上的共享 C++ 代码，不进入 Android 系统。

```powershell
$tests = @(
    'dispatch_test','event_test','scroll_test','lineedit_test','plaintext_edit_test',
    'popup_window_test','canvas_xform_test','surface_geometry_test','android_state_test',
    'android_touch_test','android_editor_test','android_pixels_test','android_pages_test',
    'file_dialog_test','font_catalog_test','icon_dpi_test','tabwidget_test','switch_test',
    'font_engine_test','color_glyph_test','font_fallback_test','font_match_test',
    'table_model_test','table_range_test','table_view_test','treeview_test',
    'splitter_test','toolbar_test','accordion_window_test','commandgroup_test'
)
cmake -S . -B build -G Ninja -DCMAKE_BUILD_TYPE=Release
if ($LASTEXITCODE) { throw 'CMake configure failed' }
cmake --build build --target @tests -j 6
if ($LASTEXITCODE) { throw 'Windows build failed' }
foreach ($test in $tests) {
    & ".\build\ut\$test.exe"
    if ($LASTEXITCODE) { throw "$test failed with $LASTEXITCODE" }
}
```

可在单独的可写目录运行 `android_pages_test.exe --snapshots` 生成四张半尺寸 Windows 离屏图。目检发现中文后面的表情图层选错字体，修复了回退字体槽丢失，并根据 [OpenType COLR 规范](https://learn.microsoft.com/en-us/typography/opentype/spec/colr) 读取仿射变换的两个平移量。原版引擎与原测试在同机复现墨迹高度 28 像素的失败。保留原断言，增加字体槽检查后高度为 40 像素，13 条断言全部通过。

### 合入主线后的回归

主线 `efa0206` 已为普通窗体设置透明的胶囊默认色，并为 Acrylic 窗体增加胶囊底色及悬停效果。该分支直接保留主线分隔条实现。旧测试会把胶囊外圈和内圈计入握把点，已改为分别检查三颗点的尺寸、位置和颜色，以及同色边框、底色和拉线。在旧版 `55de2f0` 上单独替换测试也能通过，受控减少一颗点时可以检出错误。

输入框同时保留主线的图标和清空按钮，以及 Android 的 UTF-16 编辑接口。新增的 `android_editor_test` 用例检查图标占位后的光标和触点位置、触摸取消、组合输入中清空、焦点保持和撤销。命令组和表格的回归程序也已通过。

使用 MinGW-w64 GCC 16.1 编译 `55de2f0` 时，默认 Windows 头文件未声明 `WS_EX_NOREDIRECTIONBITMAP`。仅给该编译单元指定 `WINVER=0x0602` 后，上游测试得以运行并复现上述计数问题。修复后使用默认 MinGW 配置单独编译 `win32_backend.cpp` 通过。本轮 30 项回归使用 MSVC x64 Release 执行。桌面 Acrylic 的缩放、系统动画和悬停效果尚未人工复核。

### 同面积绘制开销

`android_pages_test` 先绘制并验证页面，再对每种布局做 8 次全量重绘，记录本轮 Windows CPU 平均耗时。双视图取两次绘制的耗时之和。两组页面内容不同，只用于核对实际工作量。像素占用按输入和输出各每像素 4 字节计算，未计字体、控件、Java 堆及系统合成开销。

| 布局 | 构造绘制列表和光栅化 | BGRA 转换 | 两份像素缓冲合计 |
| --- | ---: | ---: | ---: |
| 单视图 1080 × 1920 | 1012 µs | 1292 µs | 16,588,800 字节 |
| 双视图各 1080 × 960 | 1246 µs | 1301 µs | 16,588,800 字节 |

## 设备验证与阻塞原因

本机未连接 ARM64 手机或平板。官方 x86_64 API 26 与 API 36 模拟器在软件模式下都未完成系统启动，ADB 一直显示离线。Emulator 37.3.10 停在 QEMU 启动阶段，另试 35.4.9 时模拟器进程退出，异常码 `0xC0000005`。在应用安装前即已失败。固件虚拟化已打开，Windows 查询 `HypervisorPlatform` 返回 `0x800f080c`，无法启用 [WHPX 加速](https://developer.android.com/studio/run/emulator-acceleration)。没有改变 Windows 功能，无需因此重启。

| 设备 | 当前状态 | 需要记录 |
| --- | --- | --- |
| ARM64 手机或平板 | 未连接，待补测 | 系统、输入法、触控、生命周期、实际帧耗时及内存 |
| x86_64 API 26 | 模拟器启动受阻 | 最低版本运行、键盘和窗口边距 |
| x86_64 API 36 | 模拟器启动受阻 | 新系统返回手势、系统栏、重建和输入法 |
| 4 KB、16 KB 页环境 | 均未获得系统运行结果 | 分别记录 `getconf PAGE_SIZE` 为 4096、16384 的安装启动结果 |

### 安装和自动检查

用已授权、解锁、竖屏的测试设备。将 SDK 的 `platform-tools` 加入当前终端路径。先从 `adb devices -l` 选择状态为 `device` 的目标。以下操作安装或更新三个调试包，自动检查会操作嵌入示例的界面和输入内容。

```powershell
adb devices -l
$serial = Read-Host '输入测试设备序列号'
adb -s $serial shell getprop ro.build.version.sdk
adb -s $serial shell getprop ro.product.cpu.abi
adb -s $serial shell getconf PAGE_SIZE
adb -s $serial shell settings get secure default_input_method
foreach ($apk in @(
    'android/standalone/build/outputs/apk/debug/standalone-debug.apk',
    'android/embedded/build/outputs/apk/debug/embedded-debug.apk',
    'android/embedded/build/outputs/apk/androidTest/debug/embedded-debug-androidTest.apk'
)) {
    adb -s $serial install -r $apk
    if ($LASTEXITCODE) { throw "Install failed for $apk" }
}
adb -s $serial shell am start -W -n org.nakedui.standalone/.MainActivity
adb -s $serial shell am start -W -n org.nakedui.embedded/.MainActivity
adb -s $serial shell am instrument -w org.nakedui.embedded.test/org.nakedui.embedded.BackendChecks
```

检查两次启动结果并分别观察首屏。[BackendChecks](../android/embedded/src/androidTest/java/org/nakedui/embedded/BackendChecks.java) 预期输出 `PASS Android drawing` 开头的消息以及 `INSTRUMENTATION_CODE: -1`。失败时保留异常堆栈和应用日志。它检查首帧、应用颜色后的重绘、组合输入与表情删除、旧连接失效、视图重挂及最后一个视图移除后重新创建。它不会驱动真实拼音候选窗。

`palette` 与 `controls` 的统计数组依次为帧数、累计绘制纳秒、累计转换纳秒和 C++ 像素缓存字节。比较时在同一设备上固定总绘制面积、内容和操作次数，用 `renderStatistics()` 前后差值除以新增帧数，另外记录两次 `adb -s $serial shell dumpsys meminfo <应用包名>` 的 PSS 和堆占用。自动检查仅给出两个视图的首帧统计，持续性能另测。

### 设备手工验收表

- [ ] 两个应用分别冷启动。检查中文和表情、红蓝顺序、半透明边缘、不同密度下的命中位置。横竖屏切换、调整高度后无残影或黑屏。
- [ ] 原生输入框填写 `#AA11EE` 并应用，两视图同步。拖动滑块有回传，修改各自的局部文本互不覆盖。依次移除、添加取色器，检查另一个视图仍能操作，动画没有加速。
- [ ] 从列表项、按钮和输入框起滑，确认没有误选或误点。纵向滑过滑块不改值，横向调值。快速滑到边界，检查内外层交接、惯性减速和再次按下制动。在支持嵌套滚动的原生父容器中另测预消费、余量及拦截取消。
- [ ] 双指缩放旋转画布，分别拖动两个目标，中途抬一指，另一指保持跟随。中途移除视图后没有残留按下状态。检查点按、双击和长按。
- [ ] 单行、多行分别用拼音组词、选词和英文输入。对中英文与表情混排行长按选词，拖动两端手柄跨行选择并触发边缘滚动，剪切、粘贴、替换后撤销。检查只读前后缀、数字和密码键盘，光标不被键盘遮挡。
- [ ] 在两个自绘输入框与系统输入框之间轮换焦点。候选串、手柄、菜单只跟随当前编辑器。返回操作依次检查输入法、活动弹层与宿主。
- [ ] 设置两份同名控件的不同内容和滚动位置，检查锁屏、后台、重挂、旋转与系统回收进程后从最近任务恢复。轻量字段按视图隔离，密码、旧候选和失效文档不恢复。主动结束任务不作为进程回收测试。
