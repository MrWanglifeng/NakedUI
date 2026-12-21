cmake_minimum_required(VERSION 3.20)
if(NOT TARGET nakedui)
    project(NakedUIDemo VERSION 0.4.0 LANGUAGES CXX)
endif()

# NakedUI 组件示例：三个独立可执行程序
#   nakedui_demo_common       通用组件（按钮 / 选择 / 输入 / 数值取色 / 容器 / 导航 / 命令 / 数据 / 浮层 / 主题，标签页全览）
#   nakedui_demo_ribbon_dock  Ribbon 功能区 + Dock 停靠工作区
#   nakedui_demo_accordion    手风琴菜单（左侧整高）+ 右侧工作区
#
# 作为 NakedUI 根工程子目录（examples/NakedUIDemo）构建时，直接链接根工程的 nakedui 目标；
# 单独配置本目录时仍兼容旧方式：链接 NakedUI 已构建目录里的 libnakedui.a。

set(CMAKE_CXX_STANDARD 20)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_CXX_EXTENSIONS OFF)
if(NOT CMAKE_BUILD_TYPE AND NOT CMAKE_CONFIGURATION_TYPES)
    set(CMAKE_BUILD_TYPE Release CACHE STRING "Build type" FORCE)
endif()

if(TARGET nakedui)
    set(NAKEDUI_IN_TREE TRUE)
    set(NAKEDUI_INCLUDE_DIR "${CMAKE_SOURCE_DIR}/include")
else()
    set(NAKEDUI_IN_TREE FALSE)
    get_filename_component(_nakedui_default_root "${CMAKE_CURRENT_SOURCE_DIR}/../.." ABSOLUTE)
    set(NAKEDUI_ROOT "${_nakedui_default_root}" CACHE PATH "NakedUI 源码根目录（只读用头文件）")
    set(NAKEDUI_BUILD "${NAKEDUI_ROOT}/build-verify" CACHE PATH "NakedUI 已构建目录（取静态库）")

    set(NAKEDUI_LIB "${NAKEDUI_BUILD}/libnakedui.a")
    set(NKFONT_LIB  "${NAKEDUI_BUILD}/nkfont/libnkfont.a")

    if(NOT EXISTS "${NAKEDUI_LIB}")
        message(FATAL_ERROR "找不到 ${NAKEDUI_LIB}。先在 NakedUI 里构建一次，或用 -DNAKEDUI_BUILD=... 指向其他构建目录。")
    endif()
    if(NOT EXISTS "${NKFONT_LIB}")
        message(FATAL_ERROR "找不到 ${NKFONT_LIB}。请确认 NakedUI 构建目录包含 nkfont 子库。")
    endif()
    set(NAKEDUI_INCLUDE_DIR "${NAKEDUI_ROOT}/include")
endif()

set(NAKEDUI_DEMO_SYSTEM_LIBS
    user32 gdi32 imm32 shell32 d3d11 dxgi dcomp uiautomationcore oleaut32 ole32 windowscodecs uuid mpr dxguid)

function(nakedui_add_demo target suffix builder)
    add_executable(${target} WIN32
        src/app_main.cpp
        src/demo_app.cpp
        src/ui_helpers.cpp
        ${ARGN}
    )
    target_include_directories(${target} PRIVATE "${NAKEDUI_INCLUDE_DIR}" src)
    target_compile_definitions(${target} PRIVATE
        WIN32_LEAN_AND_MEAN NOMINMAX UNICODE _UNICODE
        DEMO_ID=${suffix}
        DEMO_PAGE=demo::${builder}
    )
    if(MSVC)
        target_compile_options(${target} PRIVATE /utf-8 /W4)
        if(NAKEDUI_IN_TREE)
            target_link_libraries(${target} PRIVATE nakedui ${NAKEDUI_DEMO_SYSTEM_LIBS})
        else()
            target_link_libraries(${target} PRIVATE
                "${NAKEDUI_LIB}" "${NKFONT_LIB}" ${NAKEDUI_DEMO_SYSTEM_LIBS})
        endif()
    else()
        target_compile_options(${target} PRIVATE -Wall -Wextra -Wno-unused-parameter)
        if(NAKEDUI_IN_TREE)
            target_link_libraries(${target} PRIVATE nakedui ${NAKEDUI_DEMO_SYSTEM_LIBS})
        else()
            target_link_libraries(${target} PRIVATE
                "${NAKEDUI_LIB}" "${NKFONT_LIB}" ${NAKEDUI_DEMO_SYSTEM_LIBS})
        endif()
        target_link_options(${target} PRIVATE -static)
    endif()
endfunction()

nakedui_add_demo(nakedui_demo_common common makeCommonPage
    src/page_common.cpp
    src/page_buttons.cpp
    src/page_selection.cpp
    src/page_text_inputs.cpp
    src/page_numeric_color.cpp
    src/page_containers.cpp
    src/page_navigation.cpp
    src/page_commands.cpp
    src/page_data.cpp
    src/page_overlays.cpp
    src/page_themes.cpp
)

nakedui_add_demo(nakedui_demo_ribbon_dock ribbon_dock makeRibbonDockPage
    src/page_ribbon_dock.cpp
)

nakedui_add_demo(nakedui_demo_accordion accordion makeAccordionPage
    src/page_accordion.cpp
)
