cmake_minimum_required(VERSION 3.24)
project(fns22_wp LANGUAGES CXX)

set(CMAKE_CXX_STANDARD 23)
set(CMAKE_CXX_STANDARD_REQUIRED ON)

# 绿＝D:/fns23（含 5385ddd 修复）；红锚＝-DWP22_SRC=D:/fns22old（win32_platform.cpp 回退 7e4f213）。
set(WP22_SRC "D:/fns23" CACHE PATH "fenestra source tree")
set(FENESTRA_BUILD_TESTS OFF CACHE BOOL "" FORCE)

add_subdirectory("${WP22_SRC}" fenestra-build)

add_executable(wp22_main wp22_main.cpp)
target_compile_options(wp22_main PRIVATE /utf-8)
target_link_libraries(wp22_main PRIVATE fns_kernel fns_platform)
target_link_options(wp22_main PRIVATE user32.lib gdi32.lib)

add_custom_command(TARGET wp22_main POST_BUILD
    COMMAND ${CMAKE_COMMAND} -E copy_if_different
        "${WP22_SRC}/third_party/webview2/bin/x64/WebView2Loader.dll"
        $<TARGET_FILE_DIR:wp22_main>)
