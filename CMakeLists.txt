cmake_minimum_required(VERSION 3.28)
project(fenestra LANGUAGES CXX)

set(CMAKE_CXX_STANDARD 23)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_CXX_EXTENSIONS OFF)

if(MSVC)
    # 源码为 UTF-8；否则 GBK 代码页会把中文注释误解析，破坏词法。
    add_compile_options(/utf-8)
endif()

# 质量闸门：第一方目标从骨架阶段起启用 warnings-as-errors。
function(fns_apply_warnings target)
    if(MSVC)
        target_compile_options(${target} PRIVATE /W4 /WX /permissive-)
    else()
        target_compile_options(${target} PRIVATE -Wall -Wextra -Werror)
    endif()
endfunction()

# ---------- IPC 帧编解码 ----------
add_library(fns_ipc STATIC
    src/ipc/frame_codec.cpp
)
target_include_directories(fns_ipc PUBLIC include)
fns_apply_warnings(fns_ipc)

# ---------- 命令生成器 ----------
add_library(fns_cmdgen STATIC
    tools/cmdgen/src/lexer.cpp
    tools/cmdgen/src/parser.cpp
    tools/cmdgen/src/type_map.cpp
    tools/cmdgen/src/visitor.cpp
    tools/cmdgen/src/emitter.cpp
)
target_include_directories(fns_cmdgen PUBLIC tools/cmdgen/include)
fns_apply_warnings(fns_cmdgen)

add_executable(fns-gen tools/cmdgen/src/main.cpp)
target_link_libraries(fns-gen PRIVATE fns_cmdgen)
fns_apply_warnings(fns-gen)

# ---------- 测试 ----------
add_executable(frame_codec_test tests/frame_codec_test.cpp)
target_link_libraries(frame_codec_test PRIVATE fns_ipc)
fns_apply_warnings(frame_codec_test)

add_executable(cmdgen_test tests/cmdgen_test.cpp)
target_link_libraries(cmdgen_test PRIVATE fns_cmdgen)
fns_apply_warnings(cmdgen_test)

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

# ---------- 内核组合根（Runtime / App） ----------
add_library(fns_kernel STATIC
    src/kernel/app.cpp
    src/kernel/runtime.cpp
)
target_include_directories(fns_kernel PUBLIC include)
target_link_libraries(fns_kernel PUBLIC fns_ipc)
fns_apply_warnings(fns_kernel)

# ---------- 平台层占位（三平台配平） ----------
# 三个后端当前均为占位实现，统一参与编译以验证接口一致；
# 接入真实窗口/WebView 后按平台条件编译。
add_library(fns_platform_null STATIC src/platform/null/null_platform.cpp)
target_link_libraries(fns_platform_null PUBLIC fns_kernel)
fns_apply_warnings(fns_platform_null)

add_library(fns_platform_win32 STATIC src/platform/windows/win32_platform.cpp)
add_library(fns_platform_cocoa STATIC src/platform/macos/cocoa_platform.cpp)
add_library(fns_platform_x11 STATIC src/platform/linux/x11_platform.cpp)
foreach(platform_target fns_platform_win32 fns_platform_cocoa fns_platform_x11)
    target_link_libraries(${platform_target} PUBLIC fns_kernel)
    fns_apply_warnings(${platform_target})
endforeach()

if(WIN32)
    add_library(fns_platform ALIAS fns_platform_win32)
elseif(APPLE)
    add_library(fns_platform ALIAS fns_platform_cocoa)
else()
    add_library(fns_platform ALIAS fns_platform_x11)
endif()

# 头文件自包含检查，以及三平台占位后端的行为检查。
add_executable(kernel_headers_test tests/kernel_headers_test.cpp)
target_link_libraries(kernel_headers_test PRIVATE fns_kernel)
fns_apply_warnings(kernel_headers_test)
add_test(NAME kernel_headers COMMAND kernel_headers_test)

add_executable(platform_stub_test tests/platform_stub_test.cpp)
target_link_libraries(platform_stub_test PRIVATE fns_platform_null fns_platform_win32 fns_platform_cocoa
                                                 fns_platform_x11)
fns_apply_warnings(platform_stub_test)
add_test(NAME platform_stub COMMAND platform_stub_test)

# 组合根生命周期检查：null 平台下走通 initialize / run / quit。
add_executable(runtime_test tests/runtime_test.cpp)
target_link_libraries(runtime_test PRIVATE fns_kernel fns_platform_null)
fns_apply_warnings(runtime_test)
add_test(NAME runtime COMMAND runtime_test)

# 里程碑 1 人工验收样例：真实 Win32 窗口，仅 Windows 构建。
if(WIN32)
    add_executable(hello_window examples/hello_window/main.cpp)
    target_link_libraries(hello_window PRIVATE fns_kernel fns_platform)
    fns_apply_warnings(hello_window)
endif()

