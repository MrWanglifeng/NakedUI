# 下游工程提供 C++ 页面工厂，Java 只加载这一个共享库。
function(nakedui_add_android_library target)
    set(root "${CMAKE_CURRENT_FUNCTION_LIST_DIR}/..")
    add_library(${target} SHARED
        "${root}/src/platform/android/bridge.cpp"
        "${root}/src/platform/android/editor_jni.cpp"
        "${root}/src/platform/android/touch_jni.cpp"
        ${ARGN})
    target_compile_features(${target} PRIVATE cxx_std_20)
    target_include_directories(${target} PRIVATE "${root}/src")
    target_link_libraries(${target} PRIVATE nakedui)
    target_link_options(${target} PRIVATE "-Wl,-z,max-page-size=16384" "-Wl,--no-undefined")
endfunction()
