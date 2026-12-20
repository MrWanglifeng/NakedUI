cmake_minimum_required(VERSION 3.22.1)
project(nakedui_sample LANGUAGES CXX)
add_subdirectory(../.. nakedui-core)
nakedui_add_android_library(nakedui_demo src/main/cpp/pages.cpp)
