cmake_minimum_required(VERSION 3.24)
project(fns18_repro LANGUAGES CXX)

set(CMAKE_CXX_STANDARD 23)
set(CMAKE_CXX_STANDARD_REQUIRED ON)

add_subdirectory("D:/fns18/fenestra" fenestra-build)

add_executable(fns18_repro repro_main.cpp)
target_compile_options(fns18_repro PRIVATE /utf-8)
target_link_libraries(fns18_repro PRIVATE fns_kernel fns_platform)
target_link_options(fns18_repro PRIVATE dwmapi.lib user32.lib gdi32.lib)

add_custom_command(TARGET fns18_repro POST_BUILD
    COMMAND ${CMAKE_COMMAND} -E copy_if_different
        "D:/fns18/fenestra/third_party/webview2/bin/x64/WebView2Loader.dll"
        $<TARGET_FILE_DIR:fns18_repro>)
