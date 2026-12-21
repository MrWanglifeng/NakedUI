cmake_minimum_required(VERSION 3.20)

project(NakedUI VERSION 0.1.0 LANGUAGES CXX)
include(CTest)
include(GNUInstallDirs)

set(CMAKE_CXX_STANDARD 20)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_CXX_EXTENSIONS OFF)

if(NOT CMAKE_BUILD_TYPE AND NOT CMAKE_CONFIGURATION_TYPES)
    set(CMAKE_BUILD_TYPE Release CACHE STRING "Build type" FORCE)
endif()

# ================================================================ 三层变量：平台 / 编译器 / 指令集
#
# 多端支持的地基。三件事必须解耦，否则每加一个平台就要在几百行源文件列表里翻找：
#   NAKEDUI_PLATFORM  选哪个 src/platform/<name>/ 后端、链哪些系统库、GUI 目标怎么声明
#   NAKEDUI_COMPILER  告警集、字符集选项，以及**有没有按函数打 target 属性的能力**
#                     （后者决定宽指令内核能不能编，见 src/raster/isa_caps.h）
#   NAKEDUI_ISA       编哪些宽指令 TU；内核内部还有一层运行期 CPUID 分发
#
# 已提供 Windows 和 Android 后端。其余平台在配置阶段就明确报错 ——
# 宁可"配置失败"，也不要出现"编过了但每帧都崩"的假绿灯。

set(NAKEDUI_PLATFORM "" CACHE STRING "目标平台：windows | macos | linux | android（空 = 自动探测）")
if(NOT NAKEDUI_PLATFORM)
    if(WIN32)
        set(NAKEDUI_PLATFORM windows)
    elseif(ANDROID)
        set(NAKEDUI_PLATFORM android)
    elseif(APPLE)
        set(NAKEDUI_PLATFORM macos)
    elseif(UNIX)
        set(NAKEDUI_PLATFORM linux)
    else()
        set(NAKEDUI_PLATFORM unknown)
    endif()
endif()

# clang-cl 同时满足 MSVC 与 Clang 两个判断：先摘出来单独归一类，
# 它走 MSVC 的命令行接口、但拥有 Clang 的 target 属性能力 —— 两类差异都在这里体现。
set(NAKEDUI_COMPILER "")
if(MSVC AND NOT CMAKE_CXX_COMPILER_ID MATCHES "Clang")
    set(NAKEDUI_COMPILER msvc)
elseif(MSVC)
    set(NAKEDUI_COMPILER clangcl)
elseif(CMAKE_CXX_COMPILER_ID MATCHES "Clang")
    set(NAKEDUI_COMPILER clang)
elseif(CMAKE_CXX_COMPILER_ID STREQUAL "GNU")
    set(NAKEDUI_COMPILER gcc)
else()
    set(NAKEDUI_COMPILER ${CMAKE_CXX_COMPILER_ID})
endif()

set(NAKEDUI_ISA "")
if(CMAKE_SYSTEM_PROCESSOR MATCHES "^(x86_64|amd64|AMD64|x86|i[3-6]86)$")
    set(NAKEDUI_ISA x86)
elseif(CMAKE_SYSTEM_PROCESSOR MATCHES "^(aarch64|arm64|ARM64)")
    set(NAKEDUI_ISA arm64)
else()
    set(NAKEDUI_ISA ${CMAKE_SYSTEM_PROCESSOR})
endif()

message(STATUS "NakedUI: platform=${NAKEDUI_PLATFORM} compiler=${NAKEDUI_COMPILER} isa=${NAKEDUI_ISA}")

# MSVC 原生编译器没有 __attribute__((target))，宽指令内核整段编不出来。
# 这不是错误：isa_caps.h 会把 NUI_HAS_X86_SIMD 关掉，dispatch 落标量参考，结果仍然逐位正确。
if(NAKEDUI_COMPILER STREQUAL "msvc" AND NAKEDUI_ISA STREQUAL "x86")
    message(STATUS "NakedUI: MSVC 无 target 属性 —— SIMD 内核退化为标量（正确但更慢）。"
                   "要 SIMD 请用 clang-cl 或 MinGW 构建。")
endif()

# ---------------------------------------------------------------- 自研字体解析库 nkfont
# nkfont 是主工程里的独立子模块（不是第三方依赖）：只做 TTF/TTC 解析与轮廓展开，
# 只依赖标准库，不含任何 UI / 平台代码。源码只有这一份——主工程 add_subdirectory 进来
# 只编静态库；要跑它自己的单测就单独配置：cmake -S nkfont -B build-nfont
add_subdirectory(nkfont)

# ---------------------------------------------------------------- 源文件分组
# 分组只为可读性与"哪个平台的文件该不该进来"，不改变任何编译行为。

set(NUI_SOURCES_CORE
    src/anim/anim.cpp
    src/anim/easing.cpp
    src/concurrency/task_graph.cpp
    src/concurrency/task_queue.cpp
    src/concurrency/thread_pool.cpp
    src/core/application.cpp
    src/core/command.cpp
    src/core/shortcut.cpp
    src/core/undo.cpp
    src/core/language.cpp
    src/core/dispatch.cpp
    src/core/dirty.cpp
    src/core/engine.cpp
    src/core/icon.cpp
    src/core/layout.cpp
    src/core/placement.cpp
    src/core/tooltip.cpp
    src/core/touch.cpp
    src/core/touch_gesture.cpp
    src/core/view_state.cpp
    src/core/widget.cpp
    src/core/window.cpp
    src/data/file.cpp
    src/data/json.cpp
    src/data/settings.cpp
    src/data/sort.cpp
    src/data/string.cpp
    src/model/filter_table_model.cpp
    src/model/lazy_tree_model.cpp
    src/model/table_model.cpp
    src/model/tree_model.cpp
    src/model/tree_proxy_model.cpp
    src/theme/style.cpp
    src/theme/theme.cpp
)

set(NUI_SOURCES_RENDER
    src/graphics/canvas.cpp
    src/graphics/curve_path.cpp
    src/graphics/mask8.cpp
    src/graphics/path.cpp
    src/graphics/shapes.cpp
    src/graphics/scene.cpp
    src/graphics/stroke.cpp
    src/raster/aniso.cpp
    src/raster/aniso_simd.cpp
    src/raster/area_coverage.cpp
    src/raster/blend_mode.cpp
    src/raster/blend_mode_simd.cpp
    src/raster/blend_simd.cpp
    src/raster/blur.cpp
    src/raster/blur_simd.cpp
    src/raster/display_list_canvas.cpp
    src/raster/knockout.cpp
    src/raster/rasterizer.cpp
    src/raster/renderer.cpp
    src/raster/resample.cpp
    src/raster/shadow.cpp
    src/raster/simd.cpp
    src/raster/text_tuning.cpp
    third_party/agg23/agg_curves.cpp
    third_party/agg23/agg_vcgen_stroke.cpp
)

set(NUI_SOURCES_IMAGE_TEXT
    src/image/bitmap.cpp
    src/image/bmp.cpp
    src/image/codec_registry.cpp
    src/image/image.cpp
    src/image/inflate.cpp
    src/image/png.cpp
    src/image/svg.cpp
    src/text/font.cpp
    src/text/glyph_atlas.cpp
    src/text/glyphs.cpp
    src/text/ttf_font_engine.cpp
    # 目录扫描型字体目录：Windows 暂时不用（走注册表更快），但代码是平台无关的，
    # 各平台都编进来 —— 免得到 mac/Linux 上才发现编不过，也能在本机单测覆盖。
    src/text/directory_font_catalog.cpp
)

set(NUI_SOURCES_WIDGETS
    src/widgets/breadcrumb.cpp
    src/widgets/button.cpp
    src/widgets/checkbox.cpp
    src/widgets/chiprow.cpp
    src/widgets/color/colorpicker.cpp
    src/widgets/color/colorpicker_editor.cpp
    src/widgets/color/colorpicker_panel.cpp
    src/widgets/combobox.cpp
    src/widgets/commandbutton.cpp
    src/widgets/commandgroup.cpp
    src/widgets/contentpanel.cpp
    src/widgets/dialog.cpp
    src/widgets/docking/dockarea.cpp
    src/widgets/docking/dockautohide.cpp
    src/widgets/docking/dockcontainer.cpp
    src/widgets/docking/dockmanager.cpp
    src/widgets/docking/docktypes.cpp
    src/widgets/docking/dockwidget.cpp
    src/widgets/accordionwindow.cpp
    src/widgets/accordionform.cpp
    src/widgets/expander.cpp
    src/widgets/filterpanel.cpp
    src/widgets/filedialog.cpp
    src/widgets/filedialog/file_dialog_api.cpp
    src/widgets/filedialog/file_browser.cpp
    src/widgets/filedialog/file_navigation.cpp
    src/widgets/filedialog/file_commands.cpp
    src/widgets/filedialog/file_dialog_state.cpp
    src/widgets/filedialog/file_preview.cpp
    src/widgets/fontcombobox.cpp
    src/widgets/groupbox.cpp
    src/widgets/image.cpp
    src/widgets/label.cpp
    src/widgets/menu.cpp
    src/widgets/panel.cpp
    src/widgets/popover.cpp
    src/widgets/popup_window.cpp
    src/widgets/progressbar.cpp
    src/widgets/ribbon/ribbon.cpp
    src/widgets/ribbon/ribbonform.cpp
    src/widgets/scroll/scrollarea.cpp
    src/widgets/scroll/scrollbar.cpp
    src/widgets/scroll/scrollview.cpp
    src/widgets/scroll/virtuallist.cpp
    src/widgets/segmented.cpp
    src/widgets/sidebar.cpp
    src/widgets/slider.cpp
    src/widgets/spinbox.cpp
    src/widgets/doublespinbox.cpp
    src/widgets/calendar.cpp
    src/widgets/dateedit.cpp
    src/widgets/timefield.cpp
    src/widgets/graphicsview.cpp
    src/widgets/chart.cpp
    src/widgets/wizard.cpp
    src/widgets/inputdialog.cpp
    src/widgets/loadingspinner.cpp
    src/widgets/listview.cpp
    src/widgets/propertygrid.cpp
    src/widgets/splitter.cpp
    src/widgets/statusbar.cpp
    src/widgets/switch.cpp
    src/widgets/table/tableview.cpp
    src/widgets/table/table_find.cpp
    src/widgets/table/table_query.cpp
    src/widgets/table/table_columns.cpp
    src/widgets/table/table_merge.cpp
    src/widgets/table/table_clipboard.cpp
    src/widgets/table/table_edit.cpp
    src/widgets/table/table_history.cpp
    src/widgets/tabwidget.cpp
    src/widgets/text/lineedit.cpp
    src/widgets/text/plaintextedit.cpp
    src/widgets/text/plaintextedit_input.cpp
    src/widgets/titlebar.cpp
    src/widgets/titlebarbutton.cpp
    src/widgets/toast.cpp
    src/widgets/notification.cpp
    src/widgets/toolbar.cpp
    src/widgets/tree/treeview.cpp
    src/widgets/tree/treeview_cells.cpp
    src/widgets/tree/treeview_interaction.cpp
    src/widgets/tree/treeview_paint.cpp
    src/widgets/tree/treeview_state.cpp
    src/widgets/visuals.cpp
)

# ---------------------------------------------------------------- 平台后端
# 每个后端必须实现 src/platform/platform.h 里的全部接口。新增平台 = 加一个目录 + 一个分支。
#
# 图像解码的后端是可选的：关掉 NAKEDUI_WITH_WIC 后，JPEG/GIF/TIFF 直接报 Unsupported，
# PNG/BMP 仍由内核自研解码器负责。这样"只想要最小依赖"的宿主能砍掉 ole32/windowscodecs。
option(NAKEDUI_WITH_WIC "Windows: 用系统 WIC 解 JPEG/GIF/TIFF（零第三方依赖）" ON)

set(NUI_SOURCES_PLATFORM "")
set(NUI_HAS_PLATFORM_CODECS OFF)

if(NAKEDUI_PLATFORM STREQUAL "windows")
    list(APPEND NUI_SOURCES_PLATFORM
        src/platform/win32/dcomp_presenter.cpp
        src/platform/win32/screen_target.cpp
        src/platform/win32/win32_backend.cpp
        src/platform/win32/win32_drop_target.cpp
        src/platform/win32/win32_font.cpp
        src/platform/win32/win32_font_catalog.cpp
        src/platform/win32/win32_shell_icon.cpp
        src/platform/win32/win32_file_dialog.cpp
        src/platform/win32/win32_file_locations.cpp
        src/platform/win32/win32_file_clipboard.cpp
        src/platform/win32/win32_uia.cpp
    )
    if(NAKEDUI_WITH_WIC)
        list(APPEND NUI_SOURCES_PLATFORM src/platform/win32/win32_image_codec.cpp)
        set(NUI_HAS_PLATFORM_CODECS ON)
    endif()
elseif(NAKEDUI_PLATFORM STREQUAL "macos")
    message(FATAL_ERROR
        "macOS 后端尚未实现。platform.h 的接口已就位，需要新增 src/platform/macos/ 实现它"
        "（Cocoa 窗口 + CoreText 字体 + ImageIO 图像）。在此之前请在 Windows 上构建。")
elseif(NAKEDUI_PLATFORM STREQUAL "linux")
    message(FATAL_ERROR
        "Linux 后端尚未实现。platform.h 的接口已就位，需要新增 src/platform/linux/ 实现它"
        "（X11/Wayland 窗口 + FreeType 字体 + libjpeg 图像）。在此之前请在 Windows 上构建。")
elseif(NAKEDUI_PLATFORM STREQUAL "android")
    # NDK r27 的兼容工具链设置 CMAKE_SYSTEM_VERSION=1，实际 API 由 ANDROID_PLATFORM 指定。
    string(REGEX REPLACE "^android-" "" nui_android_api "${ANDROID_PLATFORM}")
    if(NOT ANDROID OR NOT nui_android_api MATCHES "^[0-9]+$" OR nui_android_api LESS 26
       OR NOT ANDROID_ABI MATCHES "^(arm64-v8a|x86_64)$")
        message(FATAL_ERROR "Android 后端需要 NDK 工具链、API 26+ 和 arm64-v8a 或 x86_64")
    endif()
    list(APPEND NUI_SOURCES_PLATFORM
        src/platform/android/backend.cpp
        src/platform/android/services.cpp
    )
else()
    message(FATAL_ERROR "未知目标平台：${NAKEDUI_PLATFORM}")
endif()

# ---------------------------------------------------------------- 静态库
add_library(nakedui STATIC
    ${NUI_SOURCES_CORE}
    ${NUI_SOURCES_RENDER}
    ${NUI_SOURCES_IMAGE_TEXT}
    ${NUI_SOURCES_WIDGETS}
    ${NUI_SOURCES_PLATFORM}
)

target_include_directories(nakedui
    PUBLIC  $<BUILD_INTERFACE:${CMAKE_CURRENT_SOURCE_DIR}/include>
            $<INSTALL_INTERFACE:${CMAKE_INSTALL_INCLUDEDIR}>
    PRIVATE ${CMAKE_CURRENT_SOURCE_DIR}/src
)
target_compile_features(nakedui PUBLIC cxx_std_20)
add_library(NakedUI::nakedui ALIAS nakedui)

# 平台系统库与宏：只在这里按平台分支，别散到各个 target 里
if(NAKEDUI_PLATFORM STREQUAL "windows")
    target_compile_definitions(nakedui PUBLIC WIN32_LEAN_AND_MEAN NOMINMAX UNICODE _UNICODE)
    target_link_libraries(nakedui PUBLIC user32 gdi32 imm32 shell32 d3d11 dxgi dcomp)
    target_link_libraries(nakedui PRIVATE uiautomationcore oleaut32 ole32 windowscodecs uuid mpr dxguid)
elseif(NAKEDUI_PLATFORM STREQUAL "android")
    target_link_libraries(nakedui PUBLIC android log jnigraphics)
    set_target_properties(nakedui nkfont PROPERTIES POSITION_INDEPENDENT_CODE ON)
endif()

# 字体解析库由内核侧 TtfFontEngine 使用；头文件目录随 PUBLIC 一起带出去
target_link_libraries(nakedui PRIVATE nkfont)

# 静态库的最终链接还需要 nkfont。两种配置可以安装到同一个可移动前缀。
include(CMakePackageConfigHelpers)
set(nui_config_dir "${CMAKE_INSTALL_LIBDIR}/cmake/NakedUI")
configure_package_config_file(cmake/NakedUIConfig.cmake.in
    "${CMAKE_CURRENT_BINARY_DIR}/NakedUIConfig.cmake" INSTALL_DESTINATION "${nui_config_dir}")
write_basic_package_version_file("${CMAKE_CURRENT_BINARY_DIR}/NakedUIConfigVersion.cmake"
    VERSION ${PROJECT_VERSION} COMPATIBILITY SameMinorVersion)
install(TARGETS nakedui nkfont EXPORT NakedUITargets
    ARCHIVE DESTINATION "${CMAKE_INSTALL_LIBDIR}/$<CONFIG>")
install(DIRECTORY include/nakedui nkfont/include/nfont DESTINATION "${CMAKE_INSTALL_INCLUDEDIR}")
install(EXPORT NakedUITargets NAMESPACE NakedUI:: DESTINATION "${nui_config_dir}")
install(FILES "${CMAKE_CURRENT_BINARY_DIR}/NakedUIConfig.cmake"
              "${CMAKE_CURRENT_BINARY_DIR}/NakedUIConfigVersion.cmake"
        DESTINATION "${nui_config_dir}")

# codec_registry.cpp 里的 detail::registerPlatformImageCodecs() 需要有实现方：
# 有平台后端时由后端提供，没有时由注册表自己给一个空实现（否则链接期缺失）。
if(NUI_HAS_PLATFORM_CODECS)
    target_compile_definitions(nakedui PRIVATE NAKEDUI_WITH_PLATFORM_CODECS=1)
endif()

# ---------------------------------------------------------------- 编译器选项
if(NAKEDUI_COMPILER STREQUAL "msvc" OR NAKEDUI_COMPILER STREQUAL "clangcl")
    # _CRT_SECURE_NO_WARNINGS：库里有 getenv / fopen / _wfopen，MSVC 会按弃用报警。
    # 源码是跨平台写的，不引 *_s 版本；只在 MSVC 侧压掉这组告警。
    target_compile_definitions(nakedui PRIVATE _CRT_SECURE_NO_WARNINGS)
    target_compile_options(nakedui PRIVATE /W4 /utf-8)
else()
    target_compile_options(nakedui PRIVATE -Wall -Wextra -Wno-unused-parameter)
    # 渐变行内核算 t 是浮点，必须逐位复刻标量：AVX-512 目标自带 FMA，
    # 不关掉 fp-contract 就会被收缩成 fma（最低位变、像素差 1）。整数内核不受影响。
    set_source_files_properties(src/raster/blend_simd.cpp
        PROPERTIES COMPILE_OPTIONS "-ffp-contract=off")
endif()

if(NAKEDUI_PLATFORM STREQUAL "android")
    # JNI 符号直接编入应用的共享库，避免静态链接器裁掉只由 Java 调用的入口。
    include(cmake/NakedUIAndroid.cmake)
    return()
endif()

# GUI 目标的声明方式随平台变：Windows 是 WIN32 子系统，macOS 是 bundle，其余无
if(NAKEDUI_PLATFORM STREQUAL "windows")
    set(NUI_GUI_TARGET WIN32)
elseif(NAKEDUI_PLATFORM STREQUAL "macos")
    set(NUI_GUI_TARGET MACOSX_BUNDLE)
else()
    set(NUI_GUI_TARGET "")
endif()

# ---------------------------------------------------------------- 示例
# 示例工程统一收在 examples/NakedUIDemo，与库同工程构建；关闭本开关可只编库、测试与基准。
option(NAKEDUI_BUILD_EXAMPLES "构建 examples 下的 NakedUIDemo 示例程序" ON)
if(NAKEDUI_BUILD_EXAMPLES)
    add_subdirectory(examples/NakedUIDemo)
endif()

# ---------------------------------------------------------------- 内核基准
add_executable(nakedui_bench bench/bench.cpp)
target_include_directories(nakedui_bench PRIVATE ${CMAKE_CURRENT_SOURCE_DIR}/src)
target_link_libraries(nakedui_bench PRIVATE nakedui)

if(WIN32)
    # 百万行交互基准需要真实桌面，显式构建以免拖慢一般构建。
    add_executable(nakedui_table_bench EXCLUDE_FROM_ALL bench/table_query_bench.cpp)
    target_link_libraries(nakedui_table_bench PRIVATE nakedui psapi)
    add_executable(nakedui_font_combo_bench EXCLUDE_FROM_ALL bench/font_combo_bench.cpp)
    target_include_directories(nakedui_font_combo_bench PRIVATE ${CMAKE_CURRENT_SOURCE_DIR}/src)
    target_link_libraries(nakedui_font_combo_bench PRIVATE nakedui)
    add_executable(nakedui_graphics_stress EXCLUDE_FROM_ALL bench/graphics_stress.cpp)
    target_include_directories(nakedui_graphics_stress PRIVATE ${CMAKE_CURRENT_SOURCE_DIR}/src)
    target_link_libraries(nakedui_graphics_stress PRIVATE nakedui)
    if(MSVC)
        target_compile_options(nakedui_table_bench PRIVATE /utf-8)
        target_compile_options(nakedui_font_combo_bench PRIVATE /utf-8)
        target_compile_options(nakedui_graphics_stress PRIVATE /utf-8)
    endif()
endif()

# 内核隔离测速：只看 blend 内核本身，不掺光栅与任务图
add_executable(nakedui_simd_bench bench/simd_bench.cpp)
target_include_directories(nakedui_simd_bench PRIVATE ${CMAKE_CURRENT_SOURCE_DIR}/src)
target_link_libraries(nakedui_simd_bench PRIVATE nakedui)
# 视觉回归基线：固定场景 + 裸像素存盘。--verify 只证明线程确定性，
# 没有参考图就挡不住"单线程也一起变"的光栅回归。
add_executable(nakedui_golden bench/golden.cpp)
target_include_directories(nakedui_golden PRIVATE ${CMAKE_CURRENT_SOURCE_DIR}/src)
target_link_libraries(nakedui_golden PRIVATE nakedui)
# 几何精度报告：把当前 AA 的覆盖误差量化到"灰阶"，供精度取舍拍板（不改库内任何一行）
add_executable(nakedui_aa_report bench/aa_report.cpp)
target_include_directories(nakedui_aa_report PRIVATE ${CMAKE_CURRENT_SOURCE_DIR}/src)
target_link_libraries(nakedui_aa_report PRIVATE nakedui)
if(MSVC)
    foreach(bench IN ITEMS nakedui_bench nakedui_simd_bench nakedui_golden nakedui_aa_report)
        target_compile_options(${bench} PRIVATE /utf-8)
    endforeach()
endif()

# ---------------------------------------------------------------- 单元测试
#
# 一个函数 + 一张清单：新增单测 = 加一行。三条约定写死在函数里，避免各块漂移：
#   1. 产物统一进 build/ut/，方便一把跑完
#   2. 一律链接 nakedui，并额外带 src/（要让单测引用 raster/、text/ 里的内部头）
#   3. 零告警（-Wall -Wextra，未用参数不报）
#
# 平台相关的（字体引擎、UIA、文字旋转、字形渲染）放在 WIN32 分支。
function(nui_test_program name src)
    add_executable(${name} ${src})
    # 一律带 nkfont：字体相关用例要自己构造 TtfFontEngine，用不到的目标准静态链接不会拉进符号
    target_link_libraries(${name} PRIVATE nakedui nkfont ${ARGN})
    target_include_directories(${name} PRIVATE ${CMAKE_CURRENT_SOURCE_DIR}/src)
    set_target_properties(${name} PROPERTIES RUNTIME_OUTPUT_DIRECTORY ${CMAKE_BINARY_DIR}/ut)
    if(NAKEDUI_COMPILER STREQUAL "msvc" OR NAKEDUI_COMPILER STREQUAL "clangcl")
        target_compile_options(${name} PRIVATE /W4 /utf-8)
    else()
        target_compile_options(${name} PRIVATE -Wall -Wextra -Wno-unused-parameter)
    endif()
endfunction()

# 基准和演示沿用原构建目标，但不进入 CTest。
nui_test_program(dock_bench tests/widgets/dock_bench.cpp)
if(NAKEDUI_PLATFORM STREQUAL "windows")
    nui_test_program(text_render_demo tests/raster/text_render_demo.cpp)
    nui_test_program(gdi_nfont_compare tests/text/gdi_nfont_compare.cpp gdi32 user32)
endif()

if(NOT BUILD_TESTING)
    # 同一构建目录从 ON 切换到 OFF 时，覆盖上次生成的 CTestTestfile。
    if(CMAKE_SOURCE_DIR STREQUAL CMAKE_CURRENT_SOURCE_DIR)
        enable_testing()
    endif()
    return()
endif()

configure_file(tests/data/sbix.ttf tests/data/sbix.ttf COPYONLY)
option(NAKEDUI_TEST_ISOLATE_IME "Disable third-party IMEs on the Windows test thread (ASan diagnostics only)" OFF)

function(nui_unit_test name src)
    set(label auto)
    if(ARGC GREATER 2)
        if(NOT ARGV2 MATCHES "^(desktop|deferred)$" OR ARGC GREATER 3)
            message(FATAL_ERROR "Invalid test category for ${name}: ${ARGN}")
        endif()
        set(label "${ARGV2}")
    endif()
    nui_test_program(${name} ${src})
    if(WIN32 AND NAKEDUI_TEST_ISOLATE_IME)
        target_sources(${name} PRIVATE tests/platform/isolated_ime.cpp)
    endif()
    add_test(NAME ${name} COMMAND ${name})
    set_tests_properties(${name} PROPERTIES LABELS "${label}" TIMEOUT 180)
    if(NOT label STREQUAL "auto")
        set_tests_properties(${name} PROPERTIES RUN_SERIAL TRUE)
    endif()
endfunction()

# ---- core：控件树 / 事件 / 布局 / 模型 / 并发 ----
nui_unit_test(layout_test           tests/core/layout_test.cpp)
nui_unit_test(dispatch_test         tests/core/dispatch_test.cpp)
nui_unit_test(android_state_test    tests/core/android_state_test.cpp)
nui_unit_test(android_touch_test    tests/core/android_touch_test.cpp)
nui_unit_test(android_editor_test   tests/core/android_editor_test.cpp)
nui_unit_test(android_pixels_test   tests/core/android_pixels_test.cpp)
if(WIN32)
    nui_unit_test(android_pages_test tests/core/android_pages_test.cpp)
    target_sources(android_pages_test PRIVATE android/sample-pages/src/main/cpp/pages.cpp)
endif()
nui_unit_test(event_test            tests/core/event_test.cpp)
nui_unit_test(command_test          tests/core/command_test.cpp)
nui_unit_test(undo_test             tests/core/undo_test.cpp)
nui_unit_test(language_test         tests/core/language_test.cpp)
nui_unit_test(screen_event_test     tests/core/screen_event_test.cpp)
nui_unit_test(json_test             tests/core/json_test.cpp)
nui_unit_test(task_queue_test       tests/core/task_queue_test.cpp)
nui_unit_test(task_graph_test       tests/core/task_graph_test.cpp)
nui_unit_test(tile_band_test        tests/raster/tile_band_test.cpp)
nui_unit_test(table_model_test      tests/core/table_model_test.cpp)
# 这三项有墙钟耗时或分片加速比断言，避免同一测试进程组争抢 CPU。
set_tests_properties(task_graph_test tile_band_test table_model_test PROPERTIES RUN_SERIAL TRUE)
nui_unit_test(table_snapshot_test   tests/core/table_snapshot_test.cpp)
nui_unit_test(lazy_tree_model_test  tests/model/lazy_tree_model_test.cpp)
nui_unit_test(table_range_test      tests/core/table_range_test.cpp)
nui_unit_test(drop_test             tests/core/drop_test.cpp)

# ---- raster：画布变换 / 裁剪 / 位图 / 亚像素 ----
nui_unit_test(canvas_xform_test     tests/raster/canvas_xform_test.cpp)
nui_unit_test(clip_path_test        tests/raster/clip_path_test.cpp)
nui_unit_test(curve_path_test       tests/raster/curve_path_test.cpp)
nui_unit_test(area_coverage_test    tests/raster/area_coverage_test.cpp)
nui_unit_test(pdf_blend_test        tests/raster/pdf_blend_test.cpp)
nui_unit_test(mask8_test            tests/raster/mask8_test.cpp)
nui_unit_test(nested_mask_test      tests/raster/nested_mask_test.cpp)
nui_unit_test(image_test            tests/raster/image_test.cpp)
nui_unit_test(codec_test            tests/image/codec_test.cpp)
nui_unit_test(resample_test         tests/raster/resample_test.cpp)
nui_unit_test(icon_dpi_test         tests/raster/icon_dpi_test.cpp)
# 测试要能直接调 simd 分发，所以链接内部实现（simd.cpp 已在静态库里）
nui_unit_test(simd_blend_test       tests/raster/simd_blend_test.cpp)
nui_unit_test(bilinear_simd_test    tests/raster/bilinear_simd_test.cpp)
nui_unit_test(blend_mask_test       tests/raster/blend_mask_test.cpp)
nui_unit_test(gradient_simd_test    tests/raster/gradient_simd_test.cpp)
nui_unit_test(group_fold_test       tests/raster/group_fold_test.cpp)
nui_unit_test(group_tile_skip_test  tests/raster/group_tile_skip_test.cpp)
nui_unit_test(ninepatch_test        tests/raster/ninepatch_test.cpp)
nui_unit_test(roundrect_tile_test   tests/raster/roundrect_tile_test.cpp)
nui_unit_test(roundclip_mask_test   tests/raster/roundclip_mask_test.cpp)
nui_unit_test(roundrect_corners_test tests/raster/roundrect_corners_test.cpp)
nui_unit_test(canvas_caps_test       tests/raster/canvas_caps_test.cpp)
nui_unit_test(mask_test             tests/raster/mask_test.cpp)
nui_unit_test(rich_text_test        tests/raster/rich_text_test.cpp)
nui_unit_test(ellipse_tile_test     tests/raster/ellipse_tile_test.cpp)
nui_unit_test(grad_hrow_test        tests/raster/grad_hrow_test.cpp)
nui_unit_test(shadow_test           tests/raster/shadow_test.cpp)
nui_unit_test(blur_test             tests/raster/blur_test.cpp)
nui_unit_test(backdrop_test         tests/raster/backdrop_test.cpp)
nui_unit_test(blend_mode_test       tests/raster/blend_mode_test.cpp)
nui_unit_test(gradient_stroke_test  tests/raster/gradient_stroke_test.cpp)
nui_unit_test(fill_rule_test        tests/raster/fill_rule_test.cpp)
nui_unit_test(gradient_stops_test    tests/raster/gradient_stops_test.cpp)
nui_unit_test(image_id_test          tests/raster/image_id_test.cpp)
nui_unit_test(aniso_test             tests/raster/aniso_test.cpp)
nui_unit_test(glyph_prewarm_test     tests/raster/glyph_prewarm_test.cpp)
nui_unit_test(atlas_generation_test  tests/raster/atlas_generation_test.cpp)
nui_unit_test(rotated_text_test      tests/raster/rotated_text_test.cpp)
nui_unit_test(async_render_test      tests/raster/async_render_test.cpp)
nui_unit_test(masked_blend_test      tests/raster/masked_blend_test.cpp)
nui_unit_test(subpixel_test         tests/raster/subpixel_test.cpp)
nui_unit_test(subpixel_geom_test    tests/raster/subpixel_geom_test.cpp)
nui_unit_test(dash_width_test       tests/raster/dash_width_test.cpp)
nui_unit_test(mipmap_test           tests/raster/mipmap_test.cpp)
nui_unit_test(resample_mt_test      tests/raster/resample_mt_test.cpp)
nui_unit_test(text_tuning_test      tests/raster/text_tuning_test.cpp)
nui_unit_test(text_tile_invariance_test tests/raster/text_tile_invariance_test.cpp)
nui_unit_test(aa_samples_test          tests/raster/aa_samples_test.cpp)

# ---- text：文本布局 / 缓存 / 光标 / 装饰 / 双向 / 竖排 ----
nui_unit_test(text_cache_test       tests/text/text_cache_test.cpp)
nui_unit_test(text_caret_test       tests/text/text_caret_test.cpp)
nui_unit_test(text_decoration_test  tests/text/text_decoration_test.cpp)
nui_unit_test(bidi_text_test        tests/text/bidi_text_test.cpp)
nui_unit_test(vertical_text_test    tests/text/vertical_text_test.cpp)
nui_unit_test(variable_axis_test    tests/text/variable_axis_test.cpp)
nui_unit_test(font_catalog_test     tests/text/font_catalog_test.cpp)

# ---- widgets：控件 ----
nui_unit_test(scroll_test           tests/widgets/scroll_test.cpp)
nui_unit_test(scrollbar_test        tests/widgets/scrollbar_test.cpp)
nui_unit_test(scrollbar_hover_test  tests/widgets/scrollbar_hover_test.cpp)
nui_unit_test(table_view_test       tests/widgets/table_view_test.cpp)
nui_unit_test(table_query_test      tests/widgets/table_query_test.cpp desktop)
nui_unit_test(table_merge_test      tests/widgets/table_merge_test.cpp desktop)
nui_unit_test(widget_visual_test    tests/widgets/widget_visual_test.cpp desktop)
nui_unit_test(table_columns_test    tests/widgets/table_columns_test.cpp)
nui_unit_test(table_paste_test      tests/widgets/table_paste_test.cpp)
nui_unit_test(table_editor_test     tests/widgets/table_editor_test.cpp)
nui_unit_test(treeview_test         tests/widgets/treeview_test.cpp)
nui_unit_test(tabwidget_test        tests/widgets/tabwidget_test.cpp)
nui_unit_test(progressbar_test      tests/widgets/progressbar_test.cpp)
nui_unit_test(switch_test           tests/widgets/switch_test.cpp)
nui_unit_test(spinbox_test          tests/widgets/spinbox_test.cpp)
nui_unit_test(doublespinbox_test    tests/widgets/doublespinbox_test.cpp)
nui_unit_test(widget_motion_test    tests/widgets/widget_motion_test.cpp desktop)
nui_unit_test(calendar_test         tests/widgets/calendar_test.cpp desktop)
nui_unit_test(timefield_test         tests/widgets/timefield_test.cpp)
nui_unit_test(graphics_scene_test   tests/widgets/graphics_scene_test.cpp)
nui_unit_test(chart_test            tests/widgets/chart_test.cpp)
nui_unit_test(wizard_test           tests/widgets/wizard_test.cpp desktop)
nui_unit_test(input_dialog_test     tests/widgets/input_dialog_test.cpp desktop)
nui_unit_test(loading_spinner_test  tests/widgets/loading_spinner_test.cpp desktop)
nui_unit_test(list_view_test        tests/widgets/list_view_test.cpp)
nui_unit_test(property_grid_test    tests/widgets/property_grid_test.cpp)
nui_unit_test(splitter_test         tests/widgets/splitter_test.cpp)
nui_unit_test(dock_test             tests/widgets/dock_test.cpp desktop)
nui_unit_test(toolbar_test          tests/widgets/toolbar_test.cpp)
nui_unit_test(ribbon_test           tests/widgets/ribbon_test.cpp)
nui_unit_test(ribbon_sync_test      tests/widgets/ribbon_sync_test.cpp)
nui_unit_test(lineedit_test         tests/widgets/lineedit_test.cpp)
nui_unit_test(plaintext_edit_test   tests/widgets/plaintext_edit_test.cpp)
nui_unit_test(colorpicker_test      tests/widgets/colorpicker_test.cpp)
nui_unit_test(groupbox_test         tests/widgets/groupbox_test.cpp)
nui_unit_test(combobox_test         tests/widgets/combobox_test.cpp)
nui_unit_test(expander_test         tests/widgets/expander_test.cpp)
nui_unit_test(accordion_window_test tests/widgets/accordion_window_test.cpp)
nui_unit_test(file_dialog_test      tests/widgets/file_dialog_test.cpp)
nui_unit_test(file_picker_test      tests/widgets/file_picker_test.cpp desktop)
target_sources(file_picker_test PRIVATE tests/widgets/file_picker_showcase.cpp)
nui_unit_test(commandgroup_test     tests/widgets/commandgroup_test.cpp)
nui_unit_test(surface_geometry_test tests/widgets/surface_geometry_test.cpp desktop)
nui_unit_test(overlay_reveal_test tests/widgets/overlay_reveal_test.cpp desktop)
nui_unit_test(theme_fade_test tests/widgets/theme_fade_test.cpp desktop)
nui_unit_test(scroll_inertia_test tests/widgets/scroll_inertia_test.cpp desktop)
nui_unit_test(toast_test            tests/widgets/toast_test.cpp desktop)
nui_unit_test(notification_test     tests/widgets/notification_test.cpp desktop)
nui_unit_test(popup_window_test     tests/widgets/popup_window_test.cpp desktop)
set_tests_properties(popup_window_test PROPERTIES ENVIRONMENT "NAKEDUI_POPUP_LIVE=1")
set_tests_properties(notification_test PROPERTIES ENVIRONMENT "NAKEDUI_NOTIFICATION_LIVE=1")
set_tests_properties(toast_test PROPERTIES ENVIRONMENT "NAKEDUI_TOAST_LIVE=1")

# 同一套模板的导航类控件（导览条 / 分页控制 / 面包屑 / 侧栏）
# statusbar_test 已按用户决定删除：唯一一条断言（sizeGrip 右槽按 dp(14) 算）与现行
# StatusBar 布局口径不符，且该控件不参与 PDFWidget，保留只会让"全绿"变成噪音。
foreach(nav_test contentpanel segmented breadcrumb sidebar)
    nui_unit_test(${nav_test}_test tests/widgets/${nav_test}_test.cpp)
endforeach()

# ---- 平台相关（Windows）：字体引擎 / 字形 / UIA / 旋转 / Shell 图标 ----
if(NAKEDUI_PLATFORM STREQUAL "windows")
    nui_unit_test(shell_icon_test       tests/platform/shell_icon_test.cpp)
    nui_unit_test(table_clipboard_test  tests/platform/table_clipboard_test.cpp desktop)
    nui_unit_test(treeview_uia_test     tests/core/treeview_uia_test.cpp deferred)
    nui_unit_test(application_exit_test tests/core/application_exit_test.cpp)
    nui_unit_test(font_engine_test      tests/text/font_engine_test.cpp)
    nui_unit_test(color_glyph_test      tests/text/color_glyph_test.cpp)
    nui_unit_test(font_match_test       tests/text/font_match_test.cpp)
    nui_unit_test(font_fallback_test    tests/text/font_fallback_test.cpp)
    nui_unit_test(font_feature_test     tests/text/font_feature_test.cpp)
    nui_unit_test(font_hint_test        tests/text/font_hint_test.cpp)
    nui_unit_test(text_rotate_test      tests/text/text_rotate_test.cpp)
endif()

# 仅用于检测漏登，文件名不决定是否创建或运行测试。
if(NAKEDUI_PLATFORM STREQUAL "windows")
    file(GLOB_RECURSE test_sources CONFIGURE_DEPENDS "${CMAKE_CURRENT_SOURCE_DIR}/tests/*_test.cpp")
    get_property(registered DIRECTORY PROPERTY TESTS)
    foreach(source IN LISTS test_sources)
        get_filename_component(name "${source}" NAME_WE)
        if(NOT TARGET "${name}" OR NOT name IN_LIST registered)
            message(FATAL_ERROR "Test source is not registered: ${source}")
        endif()
        list(REMOVE_ITEM registered "${name}")
    endforeach()
    if(NOT test_sources OR registered)
        message(FATAL_ERROR "Test inventory is empty or has unmatched entries: ${registered}")
    endif()
endif()
