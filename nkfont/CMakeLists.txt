# ---------------------------------------------------------------- nkfont（自研 TTF 字体子模块）
# 职责：只做 TTF/TTC 解析与轮廓展开，只依赖标准库，不含任何 UI / 平台代码。
#
# 两种用法，源码只有这一份：
#   1) 主工程 add_subdirectory(nkfont)：只产出静态库 nkfont，默认不编测试与工具；
#   2) 单独构建：cmake -S nkfont -B build-nfont，默认把自测与工具一起编出来。
cmake_minimum_required(VERSION 3.20)

if(CMAKE_SOURCE_DIR STREQUAL CMAKE_CURRENT_SOURCE_DIR)
    project(nkfont VERSION 0.1.0 LANGUAGES CXX)
    include(GNUInstallDirs)
    set(CMAKE_CXX_STANDARD 17)
    set(CMAKE_CXX_STANDARD_REQUIRED ON)
    set(CMAKE_CXX_EXTENSIONS OFF)
    if(NOT CMAKE_BUILD_TYPE AND NOT CMAKE_CONFIGURATION_TYPES)
        set(CMAKE_BUILD_TYPE Release CACHE STRING "Build type" FORCE)
    endif()
    set(NKFONT_TESTS_DEFAULT ON)
else()
    set(NKFONT_TESTS_DEFAULT OFF)
endif()

option(NKFONT_BUILD_TESTS "构建 nkfont 自测程序与调试工具" ${NKFONT_TESTS_DEFAULT})

add_library(nkfont STATIC
    src/sfnt.cpp
    src/cmap.cpp
    src/glyf.cpp
    src/outline.cpp
    src/face.cpp
    src/cff.cpp
    src/gpos.cpp
    src/gsub_data.cpp
    src/gdef_data.cpp
    src/shape.cpp
    src/bidi.cpp
    src/linebreak.cpp
    src/position.cpp
    src/instance.cpp
    src/var.cpp
    src/cache.cpp
    src/fallback.cpp
    src/color.cpp
    src/colrv1.cpp
    src/bitmap.cpp
    src/bitmap_decode.cpp
    src/subset.cpp
    src/subset_cff.cpp
    src/mapped_file.cpp
    src/embolden.cpp
    src/hint.cpp
)

target_include_directories(nkfont
    PUBLIC  $<BUILD_INTERFACE:${CMAKE_CURRENT_SOURCE_DIR}/include>
            $<INSTALL_INTERFACE:${CMAKE_INSTALL_INCLUDEDIR}>
    PRIVATE ${CMAKE_CURRENT_SOURCE_DIR}/src
)

if(MSVC)
    # 见主工程同名说明：源码用 getenv / fopen / _wfopen（跨平台写法），MSVC 侧压掉弃用告警
    target_compile_definitions(nkfont PRIVATE _CRT_SECURE_NO_WARNINGS)
    target_compile_options(nkfont PRIVATE /W4 /utf-8)
else()
    target_compile_options(nkfont PRIVATE -Wall -Wextra -Wpedantic)
endif()

if(NOT NKFONT_BUILD_TESTS)
    return()
endif()

# ---------------------------------------------------------------- 工具（调试用，不进主库构建）
add_executable(nfont_probe tools/nfont_probe.cpp)
target_link_libraries(nfont_probe PRIVATE nkfont)

add_executable(nfont_sweep tools/nfont_sweep.cpp)
target_link_libraries(nfont_sweep PRIVATE nkfont)

add_executable(nfont_varcheck tools/nfont_varcheck.cpp)
target_link_libraries(nfont_varcheck PRIVATE nkfont)

add_executable(nfont_shape tools/nfont_shape.cpp)
target_link_libraries(nfont_shape PRIVATE nkfont shell32)

add_executable(nfont_subset tools/nfont_subset.cpp)
target_link_libraries(nfont_subset PRIVATE nkfont)

add_executable(nfont_instance tools/nfont_instance.cpp)
target_link_libraries(nfont_instance PRIVATE nkfont)

add_executable(nfont_color tools/nfont_color.cpp)
target_link_libraries(nfont_color PRIVATE nkfont)

if(WIN32)
    # 与 GDI 逐字形对照（独立实现交叉验证，只在 Windows 上有）
    add_executable(nfont_gdi_compare tools/nfont_gdi_compare.cpp)
    target_link_libraries(nfont_gdi_compare PRIVATE nkfont gdi32 user32)
    target_compile_definitions(nfont_gdi_compare PRIVATE WIN32_LEAN_AND_MEAN NOMINMAX UNICODE _UNICODE)
endif()

# ---------------------------------------------------------------- 单测
add_executable(nfont_gsub2 tests/nfont_gsub2.cpp)
target_link_libraries(nfont_gsub2 PRIVATE nkfont)
target_include_directories(nfont_gsub2 PRIVATE ${CMAKE_CURRENT_SOURCE_DIR}/src)

add_executable(nfont_vertical tests/nfont_vertical.cpp)
target_link_libraries(nfont_vertical PRIVATE nkfont)

add_executable(nfont_bidi tests/nfont_bidi.cpp)
target_link_libraries(nfont_bidi PRIVATE nkfont)

add_executable(nfont_arabic tests/nfont_arabic.cpp)
target_link_libraries(nfont_arabic PRIVATE nkfont)

add_executable(nfont_family tests/nfont_family.cpp)
target_link_libraries(nfont_family PRIVATE nkfont)

add_executable(nfont_post tests/nfont_post.cpp)
target_link_libraries(nfont_post PRIVATE nkfont)

add_executable(nfont_mvar tests/nfont_mvar.cpp)
target_link_libraries(nfont_mvar PRIVATE nkfont)

add_executable(nfont_test tests/nfont_test.cpp)
target_link_libraries(nfont_test PRIVATE nkfont)

add_executable(nfont_hint tests/nfont_hint.cpp)
target_link_libraries(nfont_hint PRIVATE nkfont)

# 畸形字体健壮性：默认不参与 all（要 ASAN 时才显式构建）
add_executable(nfont_robust EXCLUDE_FROM_ALL tests/nfont_robust.cpp)
target_link_libraries(nfont_robust PRIVATE nkfont)

enable_testing()
add_test(NAME nfont_test COMMAND nfont_test)

# 运行时静态化：拷到没装 MinGW 的机器上也能跑
if(MINGW)
    foreach(t nfont_probe nfont_sweep nfont_test nfont_varcheck nfont_subset nfont_arabic)
        target_link_options(${t} PRIVATE -static)
    endforeach()
    if(TARGET nfont_gdi_compare)
        target_link_options(nfont_gdi_compare PRIVATE -static)
    endif()
endif()
