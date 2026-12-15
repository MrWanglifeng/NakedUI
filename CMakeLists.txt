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
    src/anim/anim.cpp
    src/core/application.cpp
    src/core/dispatch.cpp
    src/core/dirty.cpp
    src/anim/easing.cpp
    src/core/engine.cpp
    src/data/file.cpp
    src/text/glyphs.cpp
    src/core/icon.cpp
    src/data/json.cpp
    src/core/layout.cpp
    src/graphics/path.cpp
    src/graphics/canvas.cpp
    src/core/placement.cpp
    src/concurrency/task_queue.cpp
    src/concurrency/task_graph.cpp
    src/data/string.cpp
    src/theme/style.cpp
    src/model/filter_table_model.cpp
    src/model/table_model.cpp
    src/model/tree_model.cpp
    src/model/tree_proxy_model.cpp
    src/data/sort.cpp
    src/data/settings.cpp
    src/theme/theme.cpp
    src/concurrency/thread_pool.cpp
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
    src/raster/area_coverage.cpp
    src/raster/resample.cpp
    src/raster/aniso.cpp
    src/raster/aniso_simd.cpp
    src/raster/simd.cpp
    src/raster/blend_simd.cpp
    src/graphics/stroke.cpp
    src/graphics/curve_path.cpp
    third_party/agg23/agg_curves.cpp
    third_party/agg23/agg_vcgen_stroke.cpp
    src/raster/knockout.cpp
    src/graphics/mask8.cpp
    src/raster/text_tuning.cpp
    src/raster/renderer.cpp
    src/raster/shadow.cpp
    src/raster/blend_mode.cpp
    src/raster/blend_mode_simd.cpp
    src/raster/blur.cpp
    src/raster/blur_simd.cpp
    src/graphics/shapes.cpp
    src/image/svg.cpp
    src/text/font.cpp
    src/text/glyph_atlas.cpp
    src/text/ttf_font_engine.cpp
    src/widgets/button.cpp
    src/widgets/visuals.cpp
    src/widgets/checkbox.cpp
    src/widgets/combobox.cpp
    src/widgets/dialog.cpp
    src/widgets/docking/dockarea.cpp
    src/widgets/docking/dockautohide.cpp
    src/widgets/docking/dockcontainer.cpp
    src/widgets/docking/dockmanager.cpp
    src/widgets/docking/docktypes.cpp
    src/widgets/docking/dockwidget.cpp
    src/widgets/filterpanel.cpp
    src/widgets/groupbox.cpp
    src/widgets/expander.cpp
    src/widgets/contentpanel.cpp
    src/widgets/segmented.cpp
    src/widgets/sidebar.cpp
    src/widgets/commandbutton.cpp
    src/widgets/commandgroup.cpp
    src/widgets/statusbar.cpp
    src/widgets/breadcrumb.cpp
    src/widgets/image.cpp
    src/widgets/label.cpp
    src/widgets/text/lineedit.cpp
    src/widgets/menu.cpp
    src/widgets/panel.cpp
    src/widgets/text/plaintextedit.cpp
    src/widgets/text/plaintextedit_input.cpp
    src/widgets/popover.cpp
    src/widgets/color/colorpicker.cpp
    src/widgets/color/colorpicker_panel.cpp
    src/widgets/color/colorpicker_editor.cpp
    src/widgets/progressbar.cpp
    src/widgets/scroll/scrollarea.cpp
    src/widgets/scroll/scrollbar.cpp
    src/widgets/scroll/scrollview.cpp
    src/widgets/slider.cpp
    src/widgets/spinbox.cpp
    src/widgets/splitter.cpp
    src/widgets/switch.cpp
    src/widgets/ribbon/ribbon.cpp
    src/widgets/ribbon/ribbonform.cpp
    src/widgets/table/tableview.cpp
    src/widgets/tabwidget.cpp
    src/widgets/titlebar.cpp
    src/widgets/titlebarbutton.cpp
    src/widgets/chiprow.cpp
    src/widgets/toast.cpp
    src/widgets/toolbar.cpp
    src/widgets/tree/treeview.cpp
    src/widgets/tree/treeview_paint.cpp
    src/widgets/tree/treeview_interaction.cpp
    src/widgets/tree/treeview_cells.cpp
    src/widgets/tree/treeview_state.cpp
    src/widgets/scroll/virtuallist.cpp
    # 目录扫描型字体目录：Windows 暂时不用（走注册表更快），但代码是平台无关的，
    # 各平台都编进来 —— 免得到 mac/Linux 上才发现编不过，也能在本机单测覆盖。
    src/text/directory_font_catalog.cpp
)

target_include_directories(nakedui
    PUBLIC  ${CMAKE_CURRENT_SOURCE_DIR}/include
    PRIVATE ${CMAKE_CURRENT_SOURCE_DIR}/src
)

if(WIN32)
    target_sources(nakedui PRIVATE
        src/platform/win32/screen_target.cpp
        src/platform/win32/win32_font.cpp
        src/platform/win32/win32_font_catalog.cpp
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

# ---------------------------------------------------------------- 示例
add_executable(gallery WIN32 examples/gallery/main.cpp)
target_link_libraries(gallery PRIVATE nakedui)
target_link_options(gallery PRIVATE -static)

# 工作台示例（统一 demo）：标题栏 + 功能区 + 侧栏 + 停靠区 + 状态条。
# 原先的 dock_demo / treeview_demo 已合并到这里，单件的演示不再单独出 target。
add_executable(treeview_demo WIN32 examples/treeview_demo/main.cpp)
target_link_libraries(treeview_demo PRIVATE nakedui)
if(MSVC)
    target_compile_options(treeview_demo PRIVATE /utf-8)
elseif(MINGW)
    target_link_options(treeview_demo PRIVATE -static)
endif()

# 命令组示例：专盯 CommandGroup 的三档自动适配 + 组内真 CommandButton 控件
add_executable(commandgroup_demo WIN32 examples/commandgroup_demo/main.cpp)
target_link_libraries(commandgroup_demo PRIVATE nakedui)
if(MSVC)
    target_compile_options(commandgroup_demo PRIVATE /utf-8)
elseif(MINGW)
    target_link_options(commandgroup_demo PRIVATE -static)
endif()

# ---------------------------------------------------------------- 内核基准
add_executable(nakedui_bench bench/bench.cpp)
target_include_directories(nakedui_bench PRIVATE ${CMAKE_CURRENT_SOURCE_DIR}/src)
target_link_libraries(nakedui_bench PRIVATE nakedui)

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

# ---------------------------------------------------------------- 单元测试
#
# 一个函数 + 一张清单：新增单测 = 加一行。三条约定写死在函数里，避免各块漂移：
#   1. 产物统一进 build/ut/，方便一把跑完
#   2. 一律链接 nakedui，并额外带 src/（要让单测引用 raster/、text/ 里的内部头）
#   3. 零告警（-Wall -Wextra，未用参数不报）
#
# 平台相关的（字体引擎、UIA、文字旋转、字形渲染）放在 WIN32 分支。
function(nui_unit_test name src)
    add_executable(${name} ${src})
    # 一律带 nkfont：字体相关用例要自己构造 TtfFontEngine，用不到的目标准静态链接不会拉进符号
    target_link_libraries(${name} PRIVATE nakedui nkfont ${ARGN})
    target_include_directories(${name} PRIVATE ${CMAKE_CURRENT_SOURCE_DIR}/src)
    set_target_properties(${name} PROPERTIES RUNTIME_OUTPUT_DIRECTORY ${CMAKE_BINARY_DIR}/ut)
    if(MSVC)
        target_compile_options(${name} PRIVATE /W4 /utf-8)
    else()
        target_compile_options(${name} PRIVATE -Wall -Wextra -Wno-unused-parameter)
    endif()
endfunction()

# ---- core：控件树 / 事件 / 布局 / 模型 / 并发 ----
nui_unit_test(layout_test           tests/core/layout_test.cpp)
nui_unit_test(dispatch_test         tests/core/dispatch_test.cpp)
nui_unit_test(event_test            tests/core/event_test.cpp)
nui_unit_test(screen_event_test     tests/core/screen_event_test.cpp)
nui_unit_test(json_test             tests/core/json_test.cpp)
nui_unit_test(task_queue_test       tests/core/task_queue_test.cpp)
nui_unit_test(task_graph_test       tests/core/task_graph_test.cpp)
nui_unit_test(tile_band_test        tests/raster/tile_band_test.cpp)
nui_unit_test(table_model_test      tests/core/table_model_test.cpp)
nui_unit_test(table_range_test      tests/core/table_range_test.cpp)

# ---- raster：画布变换 / 裁剪 / 位图 / 亚像素 ----
nui_unit_test(canvas_xform_test     tests/raster/canvas_xform_test.cpp)
nui_unit_test(clip_path_test        tests/raster/clip_path_test.cpp)
nui_unit_test(curve_path_test       tests/raster/curve_path_test.cpp)
nui_unit_test(area_coverage_test    tests/raster/area_coverage_test.cpp)
nui_unit_test(pdf_blend_test        tests/raster/pdf_blend_test.cpp)
nui_unit_test(mask8_test            tests/raster/mask8_test.cpp)
nui_unit_test(nested_mask_test      tests/raster/nested_mask_test.cpp)
nui_unit_test(image_test            tests/raster/image_test.cpp)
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
nui_unit_test(treeview_test         tests/widgets/treeview_test.cpp)
nui_unit_test(tabwidget_test        tests/widgets/tabwidget_test.cpp)
nui_unit_test(progressbar_test      tests/widgets/progressbar_test.cpp)
nui_unit_test(switch_test           tests/widgets/switch_test.cpp)
nui_unit_test(spinbox_test          tests/widgets/spinbox_test.cpp)
nui_unit_test(splitter_test         tests/widgets/splitter_test.cpp)
nui_unit_test(dock_test             tests/widgets/dock_test.cpp)
nui_unit_test(dock_bench            tests/widgets/dock_bench.cpp)
nui_unit_test(toolbar_test          tests/widgets/toolbar_test.cpp)
nui_unit_test(ribbon_test           tests/widgets/ribbon_test.cpp)
nui_unit_test(lineedit_test         tests/widgets/lineedit_test.cpp)
nui_unit_test(plaintext_edit_test   tests/widgets/plaintext_edit_test.cpp)
nui_unit_test(colorpicker_test      tests/widgets/colorpicker_test.cpp)
nui_unit_test(groupbox_test         tests/widgets/groupbox_test.cpp)
nui_unit_test(expander_test         tests/widgets/expander_test.cpp)
nui_unit_test(commandgroup_test      tests/widgets/commandgroup_test.cpp)

# 同一套模板的导航类控件（导览条 / 分页控制 / 面包屑 / 侧栏）
# statusbar_test 已按用户决定删除：唯一一条断言（sizeGrip 右槽按 dp(14) 算）与现行
# StatusBar 布局口径不符，且该控件不参与 PDFWidget，保留只会让"全绿"变成噪音。
foreach(nav_test contentpanel segmented breadcrumb sidebar)
    nui_unit_test(${nav_test}_test tests/widgets/${nav_test}_test.cpp)
endforeach()

# ---- 平台相关（Windows）：字体引擎 / 字形 / UIA / 旋转 ----
if(WIN32)
    nui_unit_test(treeview_uia_test     tests/core/treeview_uia_test.cpp)
    nui_unit_test(font_engine_test      tests/text/font_engine_test.cpp)
    nui_unit_test(color_glyph_test      tests/text/color_glyph_test.cpp)
    nui_unit_test(font_match_test       tests/text/font_match_test.cpp)
    nui_unit_test(font_feature_test     tests/text/font_feature_test.cpp)
    nui_unit_test(font_hint_test        tests/text/font_hint_test.cpp)
    nui_unit_test(text_rotate_test      tests/text/text_rotate_test.cpp)
    nui_unit_test(text_render_demo      tests/raster/text_render_demo.cpp)
    nui_unit_test(gdi_nfont_compare     tests/text/gdi_nfont_compare.cpp gdi32 user32)
endif()

