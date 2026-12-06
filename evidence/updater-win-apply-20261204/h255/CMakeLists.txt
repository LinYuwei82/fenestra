# WP4 H255 真机轮物料：fns_updater 全链 harness + 带版本资源的被测 app（fenestra#17 §8）。
cmake_minimum_required(VERSION 3.28)
project(wp4_kit LANGUAGES CXX)

set(CMAKE_CXX_STANDARD 23)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_CXX_EXTENSIONS OFF)
if(MSVC)
    add_compile_options(/utf-8)
endif()

set(FENESTRA_ENABLE_UPDATER ON CACHE BOOL "" FORCE)
set(FENESTRA_BUILD_TESTS OFF CACHE BOOL "" FORCE)

add_subdirectory(../fenestra ${CMAKE_CURRENT_BINARY_DIR}/fenestra)

add_executable(wp4_harness harness.cpp)
target_link_libraries(wp4_harness PRIVATE fns_updater)

if(MSVC)
    enable_language(RC)

    # 被测 app：同源码、两份版本资源（0.3.1＝在场旧版，0.3.2＝NSIS 包载荷新版）。
    function(wp4_add_app tgt maj min pat)
        set(A_MAJ ${maj})
        set(A_MIN ${min})
        set(A_PAT ${pat})
        set(A_VER "${maj}.${min}.${pat}")
        configure_file(${CMAKE_CURRENT_SOURCE_DIR}/app.rc.in
                       ${CMAKE_CURRENT_BINARY_DIR}/${tgt}.rc @ONLY)
        add_executable(${tgt} ${CMAKE_CURRENT_SOURCE_DIR}/app.cpp
                       ${CMAKE_CURRENT_BINARY_DIR}/${tgt}.rc)
    endfunction()
    wp4_add_app(app_old 0 3 1)
    wp4_add_app(app_new 0 3 2)
endif()
