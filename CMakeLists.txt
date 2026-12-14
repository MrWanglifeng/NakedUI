cmake_minimum_required(VERSION 3.20)

project(NakedUI VERSION 0.1.0 LANGUAGES CXX)

set(CMAKE_CXX_STANDARD 20)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_CXX_EXTENSIONS OFF)

if(NOT CMAKE_BUILD_TYPE AND NOT CMAKE_CONFIGURATION_TYPES)
    set(CMAKE_BUILD_TYPE Release CACHE STRING "Build type" FORCE)
endif()

# ---------------------------------------------------------------- 自研字体解析库 nkfont
# nkfont 是主工程里的独立子模块（不是第三方依赖）：只做 TTF/TTC 解析与轮廓展开，
# 只依赖标准库，不含任何 UI / 平台代码。源码只有这一份——主工程 add_subdirectory 进来
# 只编静态库；要跑它自己的单测就单独配置：cmake -S nkfont -B build-nfont
add_subdirectory(nkfont)

# ---------------------------------------------------------------- 静态库
add_library(nakedui STATIC
    src/core/anim.cpp
    src/core/application.cpp
    src/core/dispatch.cpp
    src/core/dirty.cpp
    src/core/easing.cpp
    src/core/engine.cpp
    src/core/file.cpp
    src/core/glyphs.cpp
    src/core/icon.cpp
    src/core/json.cpp
    src/core/layout.cpp
    src/core/path.cpp
    src/core/placement.cpp
    src/core/task_queue.cpp
    src/core/string.cpp
    src/core/style.cpp
    src/core/filter_table_model.cpp
    src/core/table_model.cpp
    src/core/tree_model.cpp
    src/core/tree_proxy_model.cpp
    src/core/sort.cpp
    src/core/settings.cpp
    src/core/theme.cpp
    src/core/thread_pool.cpp
    src/core/tooltip.cpp
    src/core/widget.cpp
    src/core/window.cpp
    src/image/bitmap.cpp
    src/image/bmp.cpp
    src/image/image.cpp
    src/image/inflate.cpp
    src/image/png.cpp
    src/raster/display_list_canvas.cpp
    src/raster/rasterizer.cpp
    src/raster/stroke.cpp
    src/raster/text_tuning.cpp
    src/raster/renderer.cpp
    src/raster/shapes.cpp
    src/svg/svg.cpp
    src/text/font.cpp
    src/text/glyph_atlas.cpp
    src/text/ttf_font_engine.cpp
    src/widgets/button.cpp
    src/widgets/visuals.cpp
    src/widgets/checkbox.cpp
    src/widgets/combobox.cpp
    src/widgets/dialog.cpp
    src/widgets/dockarea.cpp
    src/widgets/dockautohide.cpp
    src/widgets/dockcontainer.cpp
    src/widgets/dockmanager.cpp
    src/widgets/docktypes.cpp
    src/widgets/dockwidget.cpp
    src/widgets/filterpanel.cpp
    src/widgets/groupbox.cpp
    src/widgets/expander.cpp
    src/widgets/contentpanel.cpp
    src/widgets/segmented.cpp
    src/widgets/sidebar.cpp
    src/widgets/statusbar.cpp
    src/widgets/breadcrumb.cpp
    src/widgets/image.cpp
    src/widgets/label.cpp
    src/widgets/lineedit.cpp
    src/widgets/menu.cpp
    src/widgets/panel.cpp
    src/widgets/plaintextedit.cpp
    src/widgets/plaintextedit_input.cpp
    src/widgets/popover.cpp
    src/widgets/colorpicker.cpp
    src/widgets/colorpicker_panel.cpp
    src/widgets/colorpicker_editor.cpp
    src/widgets/progressbar.cpp
    src/widgets/scrollarea.cpp
    src/widgets/scrollbar.cpp
    src/widgets/scrollview.cpp
    src/widgets/slider.cpp
    src/widgets/spinbox.cpp
    src/widgets/splitter.cpp
    src/widgets/switch.cpp
    src/widgets/ribbon.cpp
    src/widgets/ribbonform.cpp
    src/widgets/tableview.cpp
    src/widgets/tabwidget.cpp
    src/widgets/titlebar.cpp
    src/widgets/toast.cpp
    src/widgets/toolbar.cpp
    src/widgets/treeview.cpp
    src/widgets/treeview_paint.cpp
    src/widgets/treeview_interaction.cpp
    src/widgets/treeview_cells.cpp
    src/widgets/treeview_state.cpp
    src/widgets/virtuallist.cpp
    # 目录扫描型字体目录：Windows 暂时不用（走注册表更快），但代码是平台无关的，
    # 各平台都编进来 —— 免得到 mac/Linux 上才发现编不过，也能在本机单测覆盖。
    src/backend/directory_font_catalog.cpp
)

target_include_directories(nakedui
    PUBLIC  ${CMAKE_CURRENT_SOURCE_DIR}/include
    PRIVATE ${CMAKE_CURRENT_SOURCE_DIR}/src
)

if(WIN32)
    target_sources(nakedui PRIVATE
        src/backend/win32/screen_target.cpp
        src/backend/win32/win32_font.cpp
        src/backend/win32/win32_font_catalog.cpp
        src/platform/win32/win32_backend.cpp
        src/platform/win32/win32_uia.cpp
    )
    target_compile_definitions(nakedui PUBLIC WIN32_LEAN_AND_MEAN NOMINMAX UNICODE _UNICODE)
    target_link_libraries(nakedui PUBLIC user32 gdi32 imm32 shell32)
    target_link_libraries(nakedui PRIVATE uiautomationcore oleaut32)
endif()

# 字体解析库由内核侧 TtfFontEngine 使用；头文件目录随 PUBLIC 一起带出去
target_link_libraries(nakedui PRIVATE nkfont)

if(MSVC)
    target_compile_options(nakedui PRIVATE /W4 /utf-8)
else()
    target_compile_options(nakedui PRIVATE -Wall -Wextra -Wno-unused-parameter)
endif()

# ---------------------------------------------------------------- 示例
add_executable(gallery WIN32 examples/gallery/main.cpp)
target_link_libraries(gallery PRIVATE nakedui)
target_link_options(gallery PRIVATE -static)

# Dock 停靠系统演示：拖页签换位 / 浮窗 / 自动隐藏 / 对话框 / Toast
add_executable(dock_demo WIN32 examples/dock_demo/main.cpp)
target_link_libraries(dock_demo PRIVATE nakedui)
target_link_options(dock_demo PRIVATE -static)

add_executable(treeview_demo WIN32 examples/treeview_demo/main.cpp)
target_link_libraries(treeview_demo PRIVATE nakedui)
if(MSVC)
    target_compile_options(treeview_demo PRIVATE /utf-8)
elseif(MINGW)
    target_link_options(treeview_demo PRIVATE -static)
endif()

# ---------------------------------------------------------------- 内核基准
add_executable(nakedui_bench bench/bench.cpp)
target_include_directories(nakedui_bench PRIVATE ${CMAKE_CURRENT_SOURCE_DIR}/src)
target_link_libraries(nakedui_bench PRIVATE nakedui)

# ---------------------------------------------------------------- 单元测试
# 产物统一进 build\ut\（与既有的 undo_test.exe 同目录），方便一把跑完。
add_executable(layout_test tests/layout_test.cpp)
target_link_libraries(layout_test PRIVATE nakedui)
set_target_properties(layout_test PROPERTIES RUNTIME_OUTPUT_DIRECTORY ${CMAKE_BINARY_DIR}/ut)
if(MSVC)
    target_compile_options(layout_test PRIVATE /W4 /utf-8)
else()
    target_compile_options(layout_test PRIVATE -Wall -Wextra -Wno-unused-parameter)
endif()

add_executable(table_model_test tests/table_model_test.cpp)
target_link_libraries(table_model_test PRIVATE nakedui)
set_target_properties(table_model_test PROPERTIES RUNTIME_OUTPUT_DIRECTORY ${CMAKE_BINARY_DIR}/ut)
if(MSVC)
    target_compile_options(table_model_test PRIVATE /W4 /utf-8)
else()
    target_compile_options(table_model_test PRIVATE -Wall -Wextra -Wno-unused-parameter)
endif()

add_executable(scroll_test tests/scroll_test.cpp)
target_link_libraries(scroll_test PRIVATE nakedui)
set_target_properties(scroll_test PROPERTIES RUNTIME_OUTPUT_DIRECTORY ${CMAKE_BINARY_DIR}/ut)
if(MSVC)
    target_compile_options(scroll_test PRIVATE /W4 /utf-8)
else()
    target_compile_options(scroll_test PRIVATE -Wall -Wextra -Wno-unused-parameter)
endif()

add_executable(table_view_test tests/table_view_test.cpp)
target_link_libraries(table_view_test PRIVATE nakedui)
# 测试要录 DisplayList 数指令，和 bench 一样需要内核的 src/ 头
target_include_directories(table_view_test PRIVATE ${CMAKE_CURRENT_SOURCE_DIR}/src)
set_target_properties(table_view_test PROPERTIES RUNTIME_OUTPUT_DIRECTORY ${CMAKE_BINARY_DIR}/ut)
if(MSVC)
    target_compile_options(table_view_test PRIVATE /W4 /utf-8)
else()
    target_compile_options(table_view_test PRIVATE -Wall -Wextra -Wno-unused-parameter)
endif()

add_executable(treeview_test tests/treeview_test.cpp)
target_link_libraries(treeview_test PRIVATE nakedui)
# 录 DisplayList 数指令，和 table_view_test 一样要看内核 src/ 的头
target_include_directories(treeview_test PRIVATE ${CMAKE_CURRENT_SOURCE_DIR}/src)
set_target_properties(treeview_test PROPERTIES RUNTIME_OUTPUT_DIRECTORY ${CMAKE_BINARY_DIR}/ut)
if(MSVC)
    target_compile_options(treeview_test PRIVATE /W4 /utf-8)
else()
    target_compile_options(treeview_test PRIVATE -Wall -Wextra -Wno-unused-parameter)
endif()

if(WIN32)
    add_executable(treeview_uia_test tests/treeview_uia_test.cpp)
    target_link_libraries(treeview_uia_test PRIVATE nakedui ole32 oleaut32)
    set_target_properties(treeview_uia_test PROPERTIES RUNTIME_OUTPUT_DIRECTORY ${CMAKE_BINARY_DIR}/ut)
endif()

add_executable(tabwidget_test tests/tabwidget_test.cpp)
target_link_libraries(tabwidget_test PRIVATE nakedui)
set_target_properties(tabwidget_test PROPERTIES RUNTIME_OUTPUT_DIRECTORY ${CMAKE_BINARY_DIR}/ut)
if(MSVC)
    target_compile_options(tabwidget_test PRIVATE /W4 /utf-8)
else()
    target_compile_options(tabwidget_test PRIVATE -Wall -Wextra -Wno-unused-parameter)
endif()

add_executable(progressbar_test tests/progressbar_test.cpp)
target_link_libraries(progressbar_test PRIVATE nakedui)
set_target_properties(progressbar_test PROPERTIES RUNTIME_OUTPUT_DIRECTORY ${CMAKE_BINARY_DIR}/ut)
if(MSVC)
    target_compile_options(progressbar_test PRIVATE /W4 /utf-8)
else()
    target_compile_options(progressbar_test PRIVATE -Wall -Wextra -Wno-unused-parameter)
endif()

add_executable(switch_test tests/switch_test.cpp)
target_link_libraries(switch_test PRIVATE nakedui)
set_target_properties(switch_test PROPERTIES RUNTIME_OUTPUT_DIRECTORY ${CMAKE_BINARY_DIR}/ut)
if(MSVC)
    target_compile_options(switch_test PRIVATE /W4 /utf-8)
else()
    target_compile_options(switch_test PRIVATE -Wall -Wextra -Wno-unused-parameter)
endif()

add_executable(spinbox_test tests/spinbox_test.cpp)
target_link_libraries(spinbox_test PRIVATE nakedui)
set_target_properties(spinbox_test PROPERTIES RUNTIME_OUTPUT_DIRECTORY ${CMAKE_BINARY_DIR}/ut)
if(MSVC)
    target_compile_options(spinbox_test PRIVATE /W4 /utf-8)
else()
    target_compile_options(spinbox_test PRIVATE -Wall -Wextra -Wno-unused-parameter)
endif()

add_executable(splitter_test tests/splitter_test.cpp)
target_link_libraries(splitter_test PRIVATE nakedui)
# 录 DisplayList 数指令，和 table_view_test 一样要看内核 src/ 的头
target_include_directories(splitter_test PRIVATE ${CMAKE_CURRENT_SOURCE_DIR}/src)
set_target_properties(splitter_test PROPERTIES RUNTIME_OUTPUT_DIRECTORY ${CMAKE_BINARY_DIR}/ut)
if(MSVC)
    target_compile_options(splitter_test PRIVATE /W4 /utf-8)
else()
    target_compile_options(splitter_test PRIVATE -Wall -Wextra -Wno-unused-parameter)
endif()

add_executable(json_test tests/json_test.cpp)
target_link_libraries(json_test PRIVATE nakedui)
target_include_directories(json_test PRIVATE ${CMAKE_CURRENT_SOURCE_DIR}/src)
set_target_properties(json_test PROPERTIES RUNTIME_OUTPUT_DIRECTORY ${CMAKE_BINARY_DIR}/ut)
if(MSVC)
    target_compile_options(json_test PRIVATE /W4 /utf-8)
else()
    target_compile_options(json_test PRIVATE -Wall -Wextra -Wno-unused-parameter)
endif()

add_executable(dock_test tests/dock_test.cpp)
target_link_libraries(dock_test PRIVATE nakedui)
set_target_properties(dock_test PROPERTIES RUNTIME_OUTPUT_DIRECTORY ${CMAKE_BINARY_DIR}/ut)
if(MSVC)
    target_compile_options(dock_test PRIVATE /W4 /utf-8)
else()
    target_compile_options(dock_test PRIVATE -Wall -Wextra -Wno-unused-parameter)
endif()

# Dock 性能压测（控制台）：建树 / 落点 / 页签 / 快照 / 自动隐藏 / 浮窗 / 整窗绘制
add_executable(dock_bench tests/dock_bench.cpp)
target_include_directories(dock_bench PRIVATE ${CMAKE_CURRENT_SOURCE_DIR}/src)
target_link_libraries(dock_bench PRIVATE nakedui)
set_target_properties(dock_bench PROPERTIES RUNTIME_OUTPUT_DIRECTORY ${CMAKE_BINARY_DIR}/ut)
if(MSVC)
    target_compile_options(dock_bench PRIVATE /W4 /utf-8)
else()
    target_compile_options(dock_bench PRIVATE -Wall -Wextra -Wno-unused-parameter)
endif()

add_executable(toolbar_test tests/toolbar_test.cpp)
target_link_libraries(toolbar_test PRIVATE nakedui)
# 数绘制指令 + 直接调 ensureLayout 的几何断言，都要看内核 src/ 的头
target_include_directories(toolbar_test PRIVATE ${CMAKE_CURRENT_SOURCE_DIR}/src)
set_target_properties(toolbar_test PROPERTIES RUNTIME_OUTPUT_DIRECTORY ${CMAKE_BINARY_DIR}/ut)
if(MSVC)
    target_compile_options(toolbar_test PRIVATE /W4 /utf-8)
else()
    target_compile_options(toolbar_test PRIVATE -Wall -Wextra -Wno-unused-parameter)
endif()

add_executable(subpixel_test tests/subpixel_test.cpp)
target_link_libraries(subpixel_test PRIVATE nakedui)
target_include_directories(subpixel_test PRIVATE ${CMAKE_CURRENT_SOURCE_DIR}/src)
set_target_properties(subpixel_test PROPERTIES RUNTIME_OUTPUT_DIRECTORY ${CMAKE_BINARY_DIR}/ut)
if(MSVC)
    target_compile_options(subpixel_test PRIVATE /W4 /utf-8)
else()
    target_compile_options(subpixel_test PRIVATE -Wall -Wextra -Wno-unused-parameter)
endif()

add_executable(text_tuning_test tests/text_tuning_test.cpp)
target_link_libraries(text_tuning_test PRIVATE nakedui)
target_include_directories(text_tuning_test PRIVATE ${CMAKE_CURRENT_SOURCE_DIR}/src)
set_target_properties(text_tuning_test PROPERTIES RUNTIME_OUTPUT_DIRECTORY ${CMAKE_BINARY_DIR}/ut)
if(MSVC)
    target_compile_options(text_tuning_test PRIVATE /W4 /utf-8)
else()
    target_compile_options(text_tuning_test PRIVATE -Wall -Wextra -Wno-unused-parameter)
endif()

add_executable(vertical_text_test tests/vertical_text_test.cpp)
target_link_libraries(vertical_text_test PRIVATE nakedui)
target_include_directories(vertical_text_test PRIVATE ${CMAKE_CURRENT_SOURCE_DIR}/src)
set_target_properties(vertical_text_test PROPERTIES RUNTIME_OUTPUT_DIRECTORY ${CMAKE_BINARY_DIR}/ut)
if(MSVC)
    target_compile_options(vertical_text_test PRIVATE /W4 /utf-8)
else()
    target_compile_options(vertical_text_test PRIVATE -Wall -Wextra -Wno-unused-parameter)
endif()

add_executable(text_cache_test tests/text_cache_test.cpp)
target_link_libraries(text_cache_test PRIVATE nakedui)
target_include_directories(text_cache_test PRIVATE ${CMAKE_CURRENT_SOURCE_DIR}/src)
set_target_properties(text_cache_test PROPERTIES RUNTIME_OUTPUT_DIRECTORY ${CMAKE_BINARY_DIR}/ut)
if(MSVC)
    target_compile_options(text_cache_test PRIVATE /W4 /utf-8)
else()
    target_compile_options(text_cache_test PRIVATE -Wall -Wextra -Wno-unused-parameter)
endif()

add_executable(text_decoration_test tests/text_decoration_test.cpp)
target_link_libraries(text_decoration_test PRIVATE nakedui)
target_include_directories(text_decoration_test PRIVATE ${CMAKE_CURRENT_SOURCE_DIR}/src)
set_target_properties(text_decoration_test PROPERTIES RUNTIME_OUTPUT_DIRECTORY ${CMAKE_BINARY_DIR}/ut)
if(MSVC)
    target_compile_options(text_decoration_test PRIVATE /W4 /utf-8)
else()
    target_compile_options(text_decoration_test PRIVATE -Wall -Wextra -Wno-unused-parameter)
endif()

add_executable(variable_axis_test tests/variable_axis_test.cpp)
target_link_libraries(variable_axis_test PRIVATE nakedui nkfont)
target_include_directories(variable_axis_test PRIVATE ${CMAKE_CURRENT_SOURCE_DIR}/src)
set_target_properties(variable_axis_test PROPERTIES RUNTIME_OUTPUT_DIRECTORY ${CMAKE_BINARY_DIR}/ut)
if(MSVC)
    target_compile_options(variable_axis_test PRIVATE /W4 /utf-8)
else()
    target_compile_options(variable_axis_test PRIVATE -Wall -Wextra -Wno-unused-parameter)
endif()

add_executable(text_caret_test tests/text_caret_test.cpp)
target_link_libraries(text_caret_test PRIVATE nakedui)
target_include_directories(text_caret_test PRIVATE ${CMAKE_CURRENT_SOURCE_DIR}/src)
set_target_properties(text_caret_test PROPERTIES RUNTIME_OUTPUT_DIRECTORY ${CMAKE_BINARY_DIR}/ut)
if(MSVC)
    target_compile_options(text_caret_test PRIVATE /W4 /utf-8)
else()
    target_compile_options(text_caret_test PRIVATE -Wall -Wextra -Wno-unused-parameter)
endif()

add_executable(bidi_text_test tests/bidi_text_test.cpp)
target_link_libraries(bidi_text_test PRIVATE nakedui)
target_include_directories(bidi_text_test PRIVATE ${CMAKE_CURRENT_SOURCE_DIR}/src)
set_target_properties(bidi_text_test PROPERTIES RUNTIME_OUTPUT_DIRECTORY ${CMAKE_BINARY_DIR}/ut)
if(MSVC)
    target_compile_options(bidi_text_test PRIVATE /W4 /utf-8)
else()
    target_compile_options(bidi_text_test PRIVATE -Wall -Wextra -Wno-unused-parameter)
endif()

add_executable(ribbon_test tests/ribbon_test.cpp)
target_link_libraries(ribbon_test PRIVATE nakedui)
target_include_directories(ribbon_test PRIVATE ${CMAKE_CURRENT_SOURCE_DIR}/src)
set_target_properties(ribbon_test PROPERTIES RUNTIME_OUTPUT_DIRECTORY ${CMAKE_BINARY_DIR}/ut)
if(MSVC)
    target_compile_options(ribbon_test PRIVATE /W4 /utf-8)
else()
    target_compile_options(ribbon_test PRIVATE -Wall -Wextra -Wno-unused-parameter)
endif()

# ---------------------------------------------------------------- 事件体系验收
# Event 基类 / 类型标签 / eventFilter 先于虚函数 / 换屏与 DPI 通知
add_executable(event_test tests/event_test.cpp)
target_link_libraries(event_test PRIVATE nakedui)
set_target_properties(event_test PROPERTIES RUNTIME_OUTPUT_DIRECTORY ${CMAKE_BINARY_DIR}/ut)
if(MSVC)
    target_compile_options(event_test PRIVATE /W4 /utf-8)
else()
    target_compile_options(event_test PRIVATE -Wall -Wextra -Wno-unused-parameter)
endif()

# ---------------------------------------------------------------- 每线程任务队列验收
# UI → worker 的反方向投递：post / postUnique / postSync / attach / stop / Signal 定向排队
add_executable(task_queue_test tests/task_queue_test.cpp)
target_link_libraries(task_queue_test PRIVATE nakedui)
set_target_properties(task_queue_test PROPERTIES RUNTIME_OUTPUT_DIRECTORY ${CMAKE_BINARY_DIR}/ut)
if(MSVC)
    target_compile_options(task_queue_test PRIVATE /W4 /utf-8)
else()
    target_compile_options(task_queue_test PRIVATE -Wall -Wextra -Wno-unused-parameter)
endif()

# ---------------------------------------------------------------- 基础设施验收
# 跨线程投递 / 连接类型 / 生命周期守卫 / 配置 / 文件工具（不建窗口，手动泵队列）
add_executable(dispatch_test tests/dispatch_test.cpp)
target_link_libraries(dispatch_test PRIVATE nakedui)
set_target_properties(dispatch_test PROPERTIES RUNTIME_OUTPUT_DIRECTORY ${CMAKE_BINARY_DIR}/ut)
if(MSVC)
    target_compile_options(dispatch_test PRIVATE /W4 /utf-8)
else()
    target_compile_options(dispatch_test PRIVATE -Wall -Wextra -Wno-unused-parameter)
endif()

# ---------------------------------------------------------------- 变换与描边验收
# Canvas 变换栈（含旋转，逐像素）+ 虚线/线帽/拐角/样式作用域
add_executable(canvas_xform_test tests/canvas_xform_test.cpp)
target_link_libraries(canvas_xform_test PRIVATE nakedui)
target_include_directories(canvas_xform_test PRIVATE ${CMAKE_CURRENT_SOURCE_DIR}/src)
set_target_properties(canvas_xform_test PROPERTIES RUNTIME_OUTPUT_DIRECTORY ${CMAKE_BINARY_DIR}/ut)
if(MSVC)
    target_compile_options(canvas_xform_test PRIVATE /W4 /utf-8)
else()
    target_compile_options(canvas_xform_test PRIVATE -Wall -Wextra -Wno-unused-parameter)
endif()

# ---------------------------------------------------------------- 滚动条验收
# ScrollBar：范围/夹紧、滑块比例、翻页步长、拖动映射、命中带
add_executable(scrollbar_test tests/scrollbar_test.cpp)
target_link_libraries(scrollbar_test PRIVATE nakedui)
set_target_properties(scrollbar_test PROPERTIES RUNTIME_OUTPUT_DIRECTORY ${CMAKE_BINARY_DIR}/ut)
if(MSVC)
    target_compile_options(scrollbar_test PRIVATE /W4 /utf-8)
else()
    target_compile_options(scrollbar_test PRIVATE -Wall -Wextra -Wno-unused-parameter)
endif()

# ---------------------------------------------------------------- 位图验收
# 值语义 Bitmap：构造 / 采样核 / 旋转映射 / PNG 往返 / BMP 解码
add_executable(image_test tests/image_test.cpp)
target_link_libraries(image_test PRIVATE nakedui)
set_target_properties(image_test PROPERTIES RUNTIME_OUTPUT_DIRECTORY ${CMAKE_BINARY_DIR}/ut)
if(MSVC)
    target_compile_options(image_test PRIVATE /W4 /utf-8)
else()
    target_compile_options(image_test PRIVATE -Wall -Wextra -Wno-unused-parameter)
endif()

# ---------------------------------------------------------------- 字体引擎一致性验收
# 只在 Windows 上有意义：对比 GDI 引擎与自研 TTF 引擎的度量、advance、轮廓包围盒。
if(WIN32)
    add_executable(font_engine_test tests/font_engine_test.cpp)
    target_link_libraries(font_engine_test PRIVATE nakedui nkfont)
    target_include_directories(font_engine_test PRIVATE ${CMAKE_CURRENT_SOURCE_DIR}/src)
    set_target_properties(font_engine_test PROPERTIES RUNTIME_OUTPUT_DIRECTORY ${CMAKE_BINARY_DIR}/ut)
    if(MSVC)
        target_compile_options(font_engine_test PRIVATE /W4 /utf-8)
    else()
        target_compile_options(font_engine_test PRIVATE -Wall -Wextra -Wno-unused-parameter)
    endif()
endif()

# ---------------------------------------------------------------- 彩色/位图字形像素级验收
if(WIN32)
    add_executable(color_glyph_test tests/color_glyph_test.cpp)
    target_link_libraries(color_glyph_test PRIVATE nakedui nkfont)
    target_include_directories(color_glyph_test PRIVATE ${CMAKE_CURRENT_SOURCE_DIR}/src)
    set_target_properties(color_glyph_test PROPERTIES RUNTIME_OUTPUT_DIRECTORY ${CMAKE_BINARY_DIR}/ut)
    if(MSVC)
        target_compile_options(color_glyph_test PRIVATE /W4 /utf-8)
    else()
        target_compile_options(color_glyph_test PRIVATE -Wall -Wextra -Wno-unused-parameter)
    endif()
endif()

# ---------------------------------------------------------------- 族名评分与回退验收（#47）
if(WIN32)
    add_executable(font_match_test tests/font_match_test.cpp)
    target_link_libraries(font_match_test PRIVATE nakedui nkfont)
    target_include_directories(font_match_test PRIVATE ${CMAKE_CURRENT_SOURCE_DIR}/src)
    set_target_properties(font_match_test PROPERTIES RUNTIME_OUTPUT_DIRECTORY ${CMAKE_BINARY_DIR}/ut)
    if(MSVC)
        target_compile_options(font_match_test PRIVATE /W4 /utf-8)
    else()
        target_compile_options(font_match_test PRIVATE -Wall -Wextra -Wno-unused-parameter)
    endif()
endif()

# ---------------------------------------------------------------- script/language/features 上抛验收（#52）
if(WIN32)
    add_executable(font_feature_test tests/font_feature_test.cpp)
    target_link_libraries(font_feature_test PRIVATE nakedui nkfont)
    target_include_directories(font_feature_test PRIVATE ${CMAKE_CURRENT_SOURCE_DIR}/src)
    set_target_properties(font_feature_test PROPERTIES RUNTIME_OUTPUT_DIRECTORY ${CMAKE_BINARY_DIR}/ut)
    if(MSVC)
        target_compile_options(font_feature_test PRIVATE /W4 /utf-8)
    else()
        target_compile_options(font_feature_test PRIVATE -Wall -Wextra -Wno-unused-parameter)
    endif()
endif()

# ---------------------------------------------------------------- 小字 hinting 验收（2A + 2B）
if(WIN32)
    add_executable(font_hint_test tests/font_hint_test.cpp)
    target_link_libraries(font_hint_test PRIVATE nakedui nkfont)
    target_include_directories(font_hint_test PRIVATE ${CMAKE_CURRENT_SOURCE_DIR}/src)
    set_target_properties(font_hint_test PROPERTIES RUNTIME_OUTPUT_DIRECTORY ${CMAKE_BINARY_DIR}/ut)
    if(MSVC)
        target_compile_options(font_hint_test PRIVATE /W4 /utf-8)
    else()
        target_compile_options(font_hint_test PRIVATE -Wall -Wextra -Wno-unused-parameter)
    endif()
endif()

# ---------------------------------------------------------------- GDI vs nfont 同字号对照（人工看图）
if(WIN32)
    add_executable(gdi_nfont_compare tests/gdi_nfont_compare.cpp)
    target_link_libraries(gdi_nfont_compare PRIVATE nakedui nkfont gdi32 user32)
    target_include_directories(gdi_nfont_compare PRIVATE ${CMAKE_CURRENT_SOURCE_DIR}/src)
    set_target_properties(gdi_nfont_compare PROPERTIES RUNTIME_OUTPUT_DIRECTORY ${CMAKE_BINARY_DIR}/ut)
    if(MSVC)
        target_compile_options(gdi_nfont_compare PRIVATE /W4 /utf-8)
    else()
        target_compile_options(gdi_nfont_compare PRIVATE -Wall -Wextra -Wno-unused-parameter)
    endif()
endif()

# ---------------------------------------------------------------- 任意角度文本（斜排）验收
if(WIN32)
    add_executable(text_rotate_test tests/text_rotate_test.cpp)
    target_link_libraries(text_rotate_test PRIVATE nakedui nkfont)
    target_include_directories(text_rotate_test PRIVATE ${CMAKE_CURRENT_SOURCE_DIR}/src)
    set_target_properties(text_rotate_test PROPERTIES RUNTIME_OUTPUT_DIRECTORY ${CMAKE_BINARY_DIR}/ut)
    if(MSVC)
        target_compile_options(text_rotate_test PRIVATE /W4 /utf-8)
    else()
        target_compile_options(text_rotate_test PRIVATE -Wall -Wextra -Wno-unused-parameter)
    endif()
endif()

# ---------------------------------------------------------------- 字体目录扫描验收
add_executable(font_catalog_test tests/font_catalog_test.cpp)
target_link_libraries(font_catalog_test PRIVATE nakedui nkfont)
target_include_directories(font_catalog_test PRIVATE ${CMAKE_CURRENT_SOURCE_DIR}/src)
set_target_properties(font_catalog_test PROPERTIES RUNTIME_OUTPUT_DIRECTORY ${CMAKE_BINARY_DIR}/ut)
if(MSVC)
    target_compile_options(font_catalog_test PRIVATE /W4 /utf-8)
else()
    target_compile_options(font_catalog_test PRIVATE -Wall -Wextra -Wno-unused-parameter)
endif()

# ---------------------------------------------------------------- LineEdit 接入排版内核验收
add_executable(lineedit_test tests/lineedit_test.cpp)
target_link_libraries(lineedit_test PRIVATE nakedui nkfont)
target_include_directories(lineedit_test PRIVATE ${CMAKE_CURRENT_SOURCE_DIR}/src)
set_target_properties(lineedit_test PROPERTIES RUNTIME_OUTPUT_DIRECTORY ${CMAKE_BINARY_DIR}/ut)
if(MSVC)
    target_compile_options(lineedit_test PRIVATE /W4 /utf-8)
else()
    target_compile_options(lineedit_test PRIVATE -Wall -Wextra -Wno-unused-parameter)
endif()

# ---------------------------------------------------------------- PlainTextEdit 验收
add_executable(plaintext_edit_test tests/plaintext_edit_test.cpp)
target_link_libraries(plaintext_edit_test PRIVATE nakedui nkfont)
target_include_directories(plaintext_edit_test PRIVATE ${CMAKE_CURRENT_SOURCE_DIR}/src)
set_target_properties(plaintext_edit_test PROPERTIES RUNTIME_OUTPUT_DIRECTORY ${CMAKE_BINARY_DIR}/ut)
if(MSVC)
    target_compile_options(plaintext_edit_test PRIVATE /W4 /utf-8)
else()
    target_compile_options(plaintext_edit_test PRIVATE -Wall -Wextra -Wno-unused-parameter)
endif()

# ---------------------------------------------------------------- 取色系验收
add_executable(colorpicker_test tests/colorpicker_test.cpp)
target_link_libraries(colorpicker_test PRIVATE nakedui nkfont)
target_include_directories(colorpicker_test PRIVATE ${CMAKE_CURRENT_SOURCE_DIR}/src)
set_target_properties(colorpicker_test PROPERTIES RUNTIME_OUTPUT_DIRECTORY ${CMAKE_BINARY_DIR}/ut)
if(MSVC)
    target_compile_options(colorpicker_test PRIVATE /W4 /utf-8)
else()
    target_compile_options(colorpicker_test PRIVATE -Wall -Wextra -Wno-unused-parameter)
endif()

# ---------------------------------------------------------------- 分组框验收
add_executable(groupbox_test tests/groupbox_test.cpp)
target_link_libraries(groupbox_test PRIVATE nakedui nkfont)
target_include_directories(groupbox_test PRIVATE ${CMAKE_CURRENT_SOURCE_DIR}/src)
set_target_properties(groupbox_test PROPERTIES RUNTIME_OUTPUT_DIRECTORY ${CMAKE_BINARY_DIR}/ut)
if(MSVC)
    target_compile_options(groupbox_test PRIVATE /W4 /utf-8)
else()
    target_compile_options(groupbox_test PRIVATE -Wall -Wextra -Wno-unused-parameter)
endif()

# ---------------------------------------------------------------- 折叠件验收
add_executable(expander_test tests/expander_test.cpp)
target_link_libraries(expander_test PRIVATE nakedui nkfont)
target_include_directories(expander_test PRIVATE ${CMAKE_CURRENT_SOURCE_DIR}/src)
set_target_properties(expander_test PROPERTIES RUNTIME_OUTPUT_DIRECTORY ${CMAKE_BINARY_DIR}/ut)
if(MSVC)
    target_compile_options(expander_test PRIVATE /W4 /utf-8)
else()
    target_compile_options(expander_test PRIVATE -Wall -Wextra -Wno-unused-parameter)
endif()

# ---------------------------------------------------------------- 容器与导航件验收
foreach(nav_test contentpanel segmented statusbar breadcrumb sidebar)
    add_executable(${nav_test}_test tests/${nav_test}_test.cpp)
    target_link_libraries(${nav_test}_test PRIVATE nakedui nkfont)
    target_include_directories(${nav_test}_test PRIVATE ${CMAKE_CURRENT_SOURCE_DIR}/src)
    set_target_properties(${nav_test}_test PROPERTIES RUNTIME_OUTPUT_DIRECTORY ${CMAKE_BINARY_DIR}/ut)
    if(MSVC)
        target_compile_options(${nav_test}_test PRIVATE /W4 /utf-8)
    else()
        target_compile_options(${nav_test}_test PRIVATE -Wall -Wextra -Wno-unused-parameter)
    endif()
endforeach()

# ---------------------------------------------------------------- 文本渲染样例（人眼验收）
if(WIN32)
    add_executable(text_render_demo tests/text_render_demo.cpp)
    target_link_libraries(text_render_demo PRIVATE nakedui nkfont)
    target_include_directories(text_render_demo PRIVATE ${CMAKE_CURRENT_SOURCE_DIR}/src)
    set_target_properties(text_render_demo PROPERTIES RUNTIME_OUTPUT_DIRECTORY ${CMAKE_BINARY_DIR}/ut)
    if(MSVC)
        target_compile_options(text_render_demo PRIVATE /W4 /utf-8)
    else()
        target_compile_options(text_render_demo PRIVATE -Wall -Wextra -Wno-unused-parameter)
    endif()
endif()

# ---------------------------------------------------------------- 运行时静态化
# 默认 MinGW 会把 libgcc_s_seh-1.dll / libstdc++-6.dll 留成动态依赖，
# 拷到没装 MinGW 的机器上会直接起不来。-static 把它们打进 exe，
# 产物只剩 kernel32/user32/gdi32/imm32/msvcrt 这些系统 DLL，单文件可分发。
if(MINGW)
    target_link_options(gallery PRIVATE -static)
    target_link_options(nakedui_bench PRIVATE -static)
    target_link_options(layout_test PRIVATE -static)
    target_link_options(table_model_test PRIVATE -static)
    target_link_options(scroll_test PRIVATE -static)
    target_link_options(table_view_test PRIVATE -static)
    target_link_options(tabwidget_test PRIVATE -static)
    target_link_options(progressbar_test PRIVATE -static)
    target_link_options(switch_test PRIVATE -static)
    target_link_options(spinbox_test PRIVATE -static)
    target_link_options(splitter_test PRIVATE -static)
    target_link_options(toolbar_test PRIVATE -static)
    target_link_options(ribbon_test PRIVATE -static)
    target_link_options(text_tuning_test PRIVATE -static)
    target_link_options(subpixel_test PRIVATE -static)
    target_link_options(lineedit_test PRIVATE -static)
    target_link_options(plaintext_edit_test PRIVATE -static)
    target_link_options(colorpicker_test PRIVATE -static)
    target_link_options(groupbox_test PRIVATE -static)
    target_link_options(expander_test PRIVATE -static)
    target_link_options(contentpanel_test PRIVATE -static)
    target_link_options(segmented_test PRIVATE -static)
    target_link_options(statusbar_test PRIVATE -static)
    target_link_options(breadcrumb_test PRIVATE -static)
endif()

