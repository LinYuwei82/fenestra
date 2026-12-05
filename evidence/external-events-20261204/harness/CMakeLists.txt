# Phase A 真机验证载体：把 fenestra 工作树作为子目录引入，只构建 ee_harness 目标。
cmake_minimum_required(VERSION 3.24)
project(ee_harness CXX)

set(CMAKE_CXX_STANDARD 23)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
if(NOT FENESTRA_ROOT)
    message(FATAL_ERROR "set -DFENESTRA_ROOT=<fenestra tree>")
endif()
set(BUILD_TESTING OFF CACHE BOOL "" FORCE)
add_subdirectory(${FENESTRA_ROOT} fenestra-build)

add_executable(ee_harness main.cpp)
target_compile_features(ee_harness PRIVATE cxx_std_23)
target_compile_options(ee_harness PRIVATE $<$<CXX_COMPILER_ID:MSVC>:/std:c++latest /utf-8>)
target_link_libraries(ee_harness PRIVATE fns_kernel fns_platform)
if(APPLE)
    set_target_properties(ee_harness PROPERTIES MACOSX_BUNDLE FALSE)
endif()
