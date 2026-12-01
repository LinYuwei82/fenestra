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

# ---------- 可选自动更新模块（默认关闭，不影响默认构建） ----------
option(FENESTRA_ENABLE_UPDATER "Build optional auto-update module" OFF)
if(FENESTRA_ENABLE_UPDATER)
    # TweetNaCl 以 C 源码 vendored，需启用 C 语言规则编译。
    enable_language(C)

    # 网络层按平台条件编译：Windows 用系统 WinHTTP，其他平台只有占位实现。
    if(WIN32)
        set(FNS_UPDATER_HTTP_SOURCE updater/src/http_winhttp.cpp)
    else()
        set(FNS_UPDATER_HTTP_SOURCE updater/src/http_none.cpp)
    endif()

    add_library(fns_updater STATIC
        updater/src/version.cpp
        updater/src/json.cpp
        updater/src/base64.cpp
        updater/src/sha256.cpp
        updater/src/manifest.cpp
        updater/src/state.cpp
        updater/src/signature_tweetnacl.cpp
        updater/src/tweetnacl_randombytes.cpp
        updater/third_party/tweetnacl/tweetnacl.c
        updater/src/updater.cpp
        ${FNS_UPDATER_HTTP_SOURCE}
    )
    target_include_directories(fns_updater PUBLIC updater/include)

    # Ed25519 验签使用仓库内置的公有领域 TweetNaCl，无外部密码学依赖。
    if(WIN32)
        target_link_libraries(fns_updater PUBLIC winhttp)
    endif()

    add_executable(updater_test updater/tests/updater_test.cpp)
    target_include_directories(updater_test PRIVATE updater/src)
    target_link_libraries(updater_test PRIVATE fns_updater)
    add_test(NAME updater COMMAND updater_test)
endif()

