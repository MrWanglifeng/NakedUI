# Android 接入指南

Android 8.0（API 26）起支持 `arm64-v8a`、`x86_64`。独立应用与嵌入使用同一个 `NakedUIView`。本轮已完成两个示例的构建和桌面回归，设备验收范围见 [验证记录](ANDROID-VALIDATION.md)。

## 构建两个示例

使用 JDK 17、SDK Platform 36、Build Tools 35.0.0、Platform Tools、NDK r27d（27.3.13750724）、CMake 3.22.1。配置 `JAVA_HOME` 和 `ANDROID_HOME`。Android 工程位于 `android/`，可在 Android Studio 中直接打开。仓库附带 Gradle Wrapper 8.13 并固定分发包校验值，构建插件为 AGP 8.11.1。首次构建需要能访问 Gradle、Google Maven 和 Maven Central。

从仓库根目录运行 PowerShell 7 命令。仅在需要验证完整重建时加入 `clean`，它会清理 Android 工程的构建输出。

```powershell
.\android\gradlew.bat -p android :standalone:assembleDebug :embedded:assembleDebug :nakedui:assembleDebug
.\android\verify-packages.ps1
```

| 用途 | 仓库内相对路径 |
| --- | --- |
| 独立示例 | `android/standalone/build/outputs/apk/debug/standalone-debug.apk` |
| 原生嵌入示例 | `android/embedded/build/outputs/apk/debug/embedded-debug.apk` |
| Java 宿主库 | `android/nakedui/build/outputs/aar/nakedui-debug.aar` |
| 示例共用原生库及页面 | [sample-pages](../android/sample-pages/) |
| 系统输入、选择手柄、滚动与生命周期 | [Java 源码](../android/nakedui/src/main/java/org/nakedui/) |
| C++ 平台服务、绘制与 JNI | [Android 后端](../src/platform/android/) |

两个 APK 都是调试签名，各自带两种 ABI。Java AAR 提供宿主与桥接接口，最终应用还需要把页面与 NakedUI 内核链接为同一个 JNI 库。两个示例的打包方式可以直接参考 [sample-pages/build.gradle](../android/sample-pages/build.gradle) 和 [sample-pages/CMakeLists.txt](../android/sample-pages/CMakeLists.txt)。

## 用 C++ 写页面

将 NakedUI 源码放在消费工程的 `third_party/NakedUI`。在 `settings.gradle` 引入库，示例使用 Groovy DSL。

```groovy
include ':nakedui'
project(':nakedui').projectDir = file('third_party/NakedUI/android/nakedui')
```

在应用或承载页面的 Android 库模块中声明 `implementation project(':nakedui')`。若模块要对外暴露 `NakedUIView`，改用 `api`。使用与 `sample-pages` 一致的 `ndkVersion`、`abiFilters` 和 `externalNativeBuild` 参数，将 `targets` 改为 `my_ui`。下面假定 `CMakeLists.txt` 放在 `app/`，`page.cpp` 与它同级。

```cmake
cmake_minimum_required(VERSION 3.22.1)
project(MyApp LANGUAGES CXX)
add_subdirectory(../third_party/NakedUI nakedui-core)
nakedui_add_android_library(my_ui page.cpp)
```

`nakedui_add_android_library` 直接将 JNI 入口编入共享库，链接 `nakedui` 和 `nkfont`。示例选用 `c++_static`，每个进程只加载一份 NakedUI 运行时。不要分别在多个库中重复编入同一套 JNI 入口。以下页面展示收发消息和稳定控件标识。

```cpp
#include <nakedui/android/page.h>
#include <nakedui/core/layout.h>
#include <nakedui/core/window.h>
#include <nakedui/widgets/button.h>
#include <nakedui/widgets/lineedit.h>

namespace nui::android {
class Form final : public Page {
    LineEdit* edit = nullptr;
public:
    void build(Window& w, const std::string&, Publish publish) override {
        w.setLayout(std::make_unique<Layout>(Layout::Vertical, Margins(w.dp(12)), w.dp(8)));
        edit = new LineEdit(&w);
        edit->setStateId("name");
        edit->setPlaceholder("请输入姓名");
        auto* send = new Button("发送", &w);
        send->clicked.connect([this, publish] { publish(edit->text()); });
        w.layout()->addWidget(edit);
        w.layout()->addWidget(send);
        w.layout()->addStretch(1);
    }
    void receive(const std::string& value) override { edit->setText(value); }
};
std::unique_ptr<Page> createPage(const std::string& page, const std::string& view) {
    if (page == "form" && (view == "main" || view == "second"))
        return std::make_unique<Form>();
    return {};
}
}
```

控件由父控件持有，`Window` 和 `Page` 由各自的视图会话管理。工厂遇到未知组合返回空指针，宿主在创建时报告错误。所有控件操作在 Android 主线程执行。后台工作通过内核任务队列回到 UI 线程，并使用控件的 `guard()` 管理生命周期。不要在 Android 主线程调用 `Application::exec()` 或同步模态等待。

## 独立应用与原生嵌入

独立应用在清单中登记 Activity，使用无标题栏主题和 `android:windowSoftInputMode="adjustResize"`。`NakedUIActivity` 默认使用视图标识 `main`，处理系统栏、输入法边距和返回操作。

```java
public final class MainActivity extends org.nakedui.NakedUIActivity {
    @Override protected String nativeLibrary() { return "my_ui"; }
    @Override protected String pageId() { return "form"; }
}
```

嵌入时可从 Java 或 Kotlin 在主线程创建视图。下面的 Kotlin 示例假定项目已在 `res/values/ids.xml` 中声明 `form_first` 和 `form_second` 两个 ID，布局变量 `parent` 是竖向 LinearLayout，`nativeEdit` 是普通 Android EditText。

```kotlin
NakedUIView.loadLibrary("my_ui")
val first = NakedUIView(this, "form", "main").apply { id = R.id.form_first }
val second = NakedUIView(this, "form", "second").apply { id = R.id.form_second }
first.setOnMessageListener { second.send(it) }
second.setOnMessageListener { nativeEdit.setText(it) }
parent.addView(first, LinearLayout.LayoutParams(-1, 0, 1f))
parent.addView(nativeEdit)
parent.addView(second, LinearLayout.LayoutParams(-1, 0, 1f))
```

也可在调用 `setContentView` 前加载库，在 XML 使用 `org.nakedui.NakedUIView` 并指定 `android:id`、`app:nuiPageId` 和 `app:nuiViewId`。多视图嵌入的宿主负责系统栏与 IME 避让，可复用 `NakedUIActivity.applyInsets(root)`。已经应用系统边距的宿主应避免重复添加。返回操作优先让系统输入法处理，之后调用活动视图的 `handleBack()`，未处理时交还 Activity。参考 [嵌入示例](../android/embedded/src/main/java/org/nakedui/embedded/MainActivity.java)。

- `send` 将消息发往当前页面，首次绘制前的消息排队到建树和恢复之后处理。`publish` 异步返回所属视图，已关闭视图的返回消息被丢弃。示例只接受完整的 `#RRGGBB`，程序性更新不向发送方回传。
- 临时移出父布局仅取消输入和绘制目标，允许把同一实例加回来。永久移除时调用 `removeView(view)` 和 `view.close()`。`close()` 可重复调用。由 Activity 创建的实例在 Activity 销毁时自动关闭，其他 Context 由调用方负责关闭。
- 同一应用共用 Application、字体、主线程队列与 Choreographer 回调。每个视图独有 Window、输入代次、触点、滚动目标、像素缓存和绘制统计。最后一个视图关闭后可再创建。

## 状态、触摸与编辑

Android 层的 `android:id` 必须唯一并能跨重建复用。C++ 层以页面、视图、控件的稳定标识组合恢复。控件用 `setStateId` 显式加入快照，空标识与重复标识跳过并诊断。不同视图可以使用相同的局部控件标识。

| 类型 | 保存与校验 |
| --- | --- |
| LineEdit | 普通可写文本最多 4096 个 UTF-8 字节和选区。只读前后缀变化时放弃旧值。密码及其他遮蔽模式跳过 |
| PlainTextEdit | 可写文本最多 16384 个 UTF-8 字节，选区及横纵滚动。更长文档由应用保存 |
| CheckBox、Switch、Slider | 布尔值或有效范围内的数值 |
| TabWidget、VirtualList | 仍然有效的当前索引。列表数据变化时由应用判断旧索引是否仍具相同含义 |
| ScrollView、ScrollArea、VirtualList | 布局完成后恢复滚动，按现有内容范围限制 |

界面快照总预算为每视图 64 KiB，业务模型为 16 KiB。业务层通过 `saveModel()` 返回文档标识或少量字段，由 `build` 先加载模型并建树。若文档已删除或版本无法识别，构建默认界面并让 `acceptsSavedWidgets()` 返回 `false`。快照不含输入法候选、撤销历史或绘制缓冲。只有 Android 交回实例状态时才恢复，主动结束后的持久化由应用实现。敏感业务字段不要放入模型或普通文本快照。

触摸先按 Android 系统阈值区分点按和滚动。滑块横向拖动调值，纵向交给滚动容器。普通控件点按沿用鼠标分发，取色面板和滑块可按触点独立拖动。`TouchTarget` 提供原始 `touchPointEvent` 和手势 `touchGestureEvent`，坐标为窗口客户区物理像素。双指变换以两指配对时为起点，旋转单位为弧度。滚动先经过 Android 父级预消费，再由内层至外层的 C++ 容器消费，余量交还 Android 父级。惯性使用 OverScroller，在共享帧回调内推进。

`LineEdit::setKeyboard` 允许选择 `Text`、`Number` 或 `Decimal`。键盘类型是系统输入提示，业务仍要校验数值。`EditorBridge` 以 UTF-16 与输入法通信，C++ 编辑器保留 UTF-8 字节索引。使用控件本身的排版计算光标和选区，输入法提交按范围修改，支持撤销。长按使用系统分词，浮动菜单支持复制、剪切、粘贴、全选和撤销。不同输入法的候选与中文词边界需要实机验证。

## 平台能力和限制

| 功能 | Android 行为 |
| --- | --- |
| 软件渲染 | 每个视图保留预乘 BGRA 和可复用 ARGB_8888 Bitmap，按实际行跨度转换，表面重建全量刷新。`renderStatistics()` 返回累计帧数、渲染纳秒、转换阶段纳秒和 C++ 像素缓存容量字节 |
| 字体与图像 | 默认 Roboto，使用系统字体目录与 Noto 系列回退。将字体和图片放入应用 `src/main/assets`，通过 `registerAssetFont("fonts/demo.ttf")`、`loadAssetBitmap("images/demo.png")` 读取。使用位图时包含 `nakedui/graphics/image.h`。内置 PNG、BMP，系统字体缺字时由应用补充资产 |
| 窗口与浮层 | 宿主决定 View 位置和大小，弹层使用 Overlay。桌面顶层弹窗、系统拖窗、最大化、置顶、DWM Acrylic、桌面背景采样不适用 |
| 表格查找与替换 | `TableView` 的 Ctrl+F 工具窗使用独立桌面窗口，当前 Android 宿主无法显示它。请保留默认的 `setFindReplaceEnabled(false)`，需要时用页面内控件调用 `findNext` 和 `replaceAll` |
| 文件 | 可用应用私有文件目录、磁盘空间和普通重命名。系统选择器返回空结果并记录提示，请由宿主用 Android 文档选择器接入。回收站、网络位置、文件剪贴板和系统文件夹转移返回失败或空结果 |
| 剪贴板与图标 | 系统文本剪贴板。系统 Shell 图标接口返回空图像，控件可使用通用图标。未接入桌面文件拖放和全屏吸色 |
| 系统服务 | Activity 管理退出和前后台，主线程投递与定时器由 Handler 驱动。阻塞消息循环、同步模态等待不支持。屏幕信息按宿主显示环境提供，不包含桌面窗口枚举 |
| 无障碍 | 目前接入 View 级点击通知，尚未提供逐个自绘子控件的 Android 虚拟无障碍节点。示例没有申请网络、外部存储或录屏权限 |

构建和运行依据包括 [AGP 8.11 兼容表](https://developer.android.com/build/releases/agp-8-11-0-release-notes)、[16 KB 内存页说明](https://developer.android.com/guide/practices/page-sizes)、[InputConnection](https://developer.android.com/reference/android/view/inputmethod/InputConnection) 和 [实例状态保存](https://developer.android.com/topic/libraries/architecture/saving-states)。
