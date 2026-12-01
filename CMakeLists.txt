cmake_minimum_required(VERSION 3.28)
project(fenestra LANGUAGES CXX)

set(CMAKE_CXX_STANDARD 23)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_CXX_EXTENSIONS OFF)

if(MSVC)
    # 源码为 UTF-8；否则 GBK 代码页会把中文注释误解析，破坏词法。
    add_compile_options(/utf-8)
endif()

# ---------- IPC 帧编解码 ----------
add_library(fns_ipc STATIC
    src/ipc/frame_codec.cpp
)
target_include_directories(fns_ipc PUBLIC include)

# ---------- 命令生成器 ----------
add_library(fns_cmdgen STATIC
    tools/cmdgen/src/lexer.cpp
    tools/cmdgen/src/parser.cpp
    tools/cmdgen/src/type_map.cpp
    tools/cmdgen/src/visitor.cpp
    tools/cmdgen/src/emitter.cpp
)
target_include_directories(fns_cmdgen PUBLIC tools/cmdgen/include)

add_executable(fns-gen tools/cmdgen/src/main.cpp)
target_link_libraries(fns-gen PRIVATE fns_cmdgen)

# ---------- 测试 ----------
add_executable(frame_codec_test tests/frame_codec_test.cpp)
target_link_libraries(frame_codec_test PRIVATE fns_ipc)

add_executable(cmdgen_test tests/cmdgen_test.cpp)
target_link_libraries(cmdgen_test PRIVATE fns_cmdgen)

enable_testing()
add_test(NAME frame_codec COMMAND frame_codec_test)
add_test(NAME cmdgen COMMAND cmdgen_test)
