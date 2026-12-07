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

# ---------- 可复现构建 ----------
# 固定调试信息中的绝对路径与时间戳来源，减少不同机器/目录造成的产物差异。
# 打包时间戳由 CI 的 SOURCE_DATE_EPOCH 统一控制；未设置时沿用工具链默认值。
option(FENESTRA_REPRODUCIBLE "Enable reproducible build flags" ON)
if(FENESTRA_REPRODUCIBLE)
    if(MSVC)
        # /Brepro 用内容哈希替代时间戳，分别作用于编译与链接阶段。
        add_compile_options(/Brepro)
        add_link_options(/Brepro)
    else()
        # 把仓库根映射为 "."，避免调试信息泄漏构建目录。
        add_compile_options(
            "-ffile-prefix-map=${CMAKE_SOURCE_DIR}=."
            "-fdebug-prefix-map=${CMAKE_SOURCE_DIR}=."
            "-fmacro-prefix-map=${CMAKE_SOURCE_DIR}=.")
        if(UNIX AND NOT APPLE)
            # GNU ld / lld 使用内容哈希构建 ID；macOS 的 ld 不支持该选项。
            add_link_options("-Wl,--build-id=sha1")
        endif()
    endif()
endif()
if(DEFINED ENV{SOURCE_DATE_EPOCH})
    message(STATUS "SOURCE_DATE_EPOCH=$ENV{SOURCE_DATE_EPOCH} (reproducible timestamps)")
endif()

# ---------- IPC 帧编解码 ----------
add_library(fns_ipc STATIC
    src/ipc/frame_codec.cpp
    src/ipc/base64.cpp
)
target_include_directories(fns_ipc PUBLIC include)
fns_apply_warnings(fns_ipc)

# ---------- Ed25519 验签 ----------
# 插件签名与可选更新模块共用仓库内置的公有领域 TweetNaCl，无外部密码学依赖。
# randombytes 只需在链接阶段解析符号：验签路径不会生成随机数。
# 本目标不依赖 updater/：中立化后更新模块只是消费者之一。
enable_language(C)
add_library(fns_crypto STATIC
    crypto/third_party/tweetnacl/tweetnacl.c
    crypto/src/sha512.cpp
    crypto/src/tweetnacl_randombytes.cpp
    crypto/src/signature_tweetnacl.cpp
)
target_include_directories(fns_crypto PUBLIC crypto/include)

# ---------- 命令生成器 ----------
add_library(fns_cmdgen STATIC
    tools/cmdgen/src/lexer.cpp
    tools/cmdgen/src/parser.cpp
    tools/cmdgen/src/type_map.cpp
    tools/cmdgen/src/validator.cpp
    tools/cmdgen/src/visitor.cpp
    tools/cmdgen/src/emitter.cpp
    tools/cmdgen/src/generator.cpp
)
target_include_directories(fns_cmdgen PUBLIC tools/cmdgen/include)
fns_apply_warnings(fns_cmdgen)

add_executable(fns-gen tools/cmdgen/src/main.cpp)
target_link_libraries(fns-gen PRIVATE fns_cmdgen)
fns_apply_warnings(fns-gen)

# 工程 CLI：init / embed / build / dev。
add_executable(fns_cli
    tools/cli/src/main.cpp
    tools/cli/src/embed.cpp
    tools/cli/src/templates.cpp
    tools/cli/src/templates_common.cpp
    tools/cli/src/templates_extra.cpp
    tools/cli/src/templates_project.cpp
    tools/cli/src/dev_server.cpp
    tools/cli/src/package_resources.cpp
    tools/cli/src/package_cmd.cpp
    tools/cli/src/release_config.cpp
    tools/cli/src/release_secret.cpp
    tools/cli/src/release_remote.cpp
    tools/cli/src/release_pipeline.cpp
    tools/cli/src/release_stages.cpp
    # WP-11：清单可信那一格独立成 TU（sign(manifest)＋verify，含 keyless 裸清单通道）。
    tools/cli/src/release_trust.cpp
    tools/cli/src/release.cpp
    tools/cli/src/cli_common.cpp
    tools/cli/src/proc.cpp)
target_link_libraries(fns_cli PRIVATE fns_cmdgen fns_icon)
# init 模板直接引用 include/fns/frontend/ipc_client.h 的 kIpcClientJs。
target_include_directories(fns_cli PRIVATE include)
if(WIN32)
    # 开发服务器就绪探测使用 Winsock。
    target_link_libraries(fns_cli PRIVATE ws2_32)
endif()
set_target_properties(fns_cli PROPERTIES OUTPUT_NAME fns)
fns_apply_warnings(fns_cli)

# 图标生成：stb 单头库负责源图解码与 PNG 编码。
add_library(fns_icon STATIC
    tools/cli/src/icon.cpp
    third_party/stb/stb_impl.cpp)
target_include_directories(fns_icon PUBLIC tools/cli/include)
target_include_directories(fns_icon PRIVATE third_party/stb)
if(MSVC)
    set_source_files_properties(third_party/stb/stb_impl.cpp PROPERTIES COMPILE_OPTIONS "/w")
else()
    set_source_files_properties(third_party/stb/stb_impl.cpp PROPERTIES COMPILE_OPTIONS "-w")
endif()

# ---------- 测试构建开关 ----------
# 作为子项目（add_subdirectory）被消费时默认关闭：框架 77 项 add_test 会注册进
# 宿主的 ctest（宿主裸跑 ctest 因这些用例未构建而判 Not Run 红），测试与 smoke
# 目标也会拖慢宿主默认构建。宿主确需构建/运行框架测试时显式
# -DFENESTRA_BUILD_TESTS=ON。
if(CMAKE_PROJECT_NAME STREQUAL PROJECT_NAME)
    option(FENESTRA_BUILD_TESTS "Build and register Fenestra tests and smoke targets" ON)
else()
    option(FENESTRA_BUILD_TESTS "Build and register Fenestra tests and smoke targets" OFF)
endif()

# ---------- 测试 ----------
if(FENESTRA_BUILD_TESTS)
add_executable(frame_codec_test tests/frame_codec_test.cpp)
target_link_libraries(frame_codec_test PRIVATE fns_ipc)
fns_apply_warnings(frame_codec_test)

add_executable(cmdgen_test tests/cmdgen_test.cpp)
target_link_libraries(cmdgen_test PRIVATE fns_cmdgen)
fns_apply_warnings(cmdgen_test)

# phase 2 出码口径用例独立成文件（500 行闸门），见 tests/cmdgen_phase2_test.cpp。
add_executable(cmdgen_phase2_test tests/cmdgen_phase2_test.cpp)
target_link_libraries(cmdgen_phase2_test PRIVATE fns_cmdgen)
fns_apply_warnings(cmdgen_phase2_test)

# #12 WP-A：seed 语料回放（不带 sanitizer，任意编译器），三平台常开回归门禁。
# Content-Range 解析直接编入夹具（不链 fns_http）：语料面要覆盖被测函数本身，
# 又不把平台传输实现（WinHTTP/NSURLSession/libcurl）牵进 fuzz 目标。
add_executable(fns_frame_fuzz_replay
    tests/fuzz/fuzz_harness.cpp
    tests/fuzz/fuzz_replay_main.cpp
    src/http/http_range.cpp)
target_include_directories(fns_frame_fuzz_replay PRIVATE include)
target_link_libraries(fns_frame_fuzz_replay PRIVATE fns_ipc fns_cmdgen)
fns_apply_warnings(fns_frame_fuzz_replay)

enable_testing()
add_test(NAME frame_codec COMMAND frame_codec_test)
add_test(NAME cmdgen COMMAND cmdgen_test)
add_test(NAME cmdgen_phase2 COMMAND cmdgen_phase2_test)
add_test(NAME fuzz_seed_replay
    COMMAND fns_frame_fuzz_replay ${CMAKE_CURRENT_SOURCE_DIR}/tests/fuzz/seeds)

# Content-Range／响应头解析（#12 续传判定面）：纯函数，恒编译。
add_executable(http_range_test tests/http_range_test.cpp)
target_link_libraries(http_range_test PRIVATE fns_http)
fns_apply_warnings(http_range_test)
add_test(NAME http_range COMMAND http_range_test)
endif()

# ---------- Fuzz（#12 WP-A，默认关闭，仅 Clang） ----------
# libFuzzer 目标须在专用构建目录开启：sanitizer 标志会打到本目录的
# fns_ipc/fns_cmdgen 目标文件，与不带 sanitizer 链接的常规目标互斥。
option(FENESTRA_ENABLE_FUZZING "Build libFuzzer fuzz targets (requires Clang)" OFF)
if(FENESTRA_ENABLE_FUZZING)
    if(NOT CMAKE_CXX_COMPILER_ID MATCHES "Clang")
        message(FATAL_ERROR
            "FENESTRA_ENABLE_FUZZING 需要 Clang（libFuzzer），当前编译器: ${CMAKE_CXX_COMPILER_ID}")
    endif()
    target_compile_options(fns_ipc PRIVATE -fsanitize=fuzzer-no-link,address)
    target_compile_options(fns_cmdgen PRIVATE -fsanitize=fuzzer-no-link,address)
    add_executable(fns_frame_fuzz
        tests/fuzz/fuzz_harness.cpp
        tests/fuzz/fuzz_libfuzzer_main.cpp
        src/http/http_range.cpp)
    target_include_directories(fns_frame_fuzz PRIVATE include)
    target_link_libraries(fns_frame_fuzz PRIVATE fns_ipc fns_cmdgen)
    target_compile_options(fns_frame_fuzz PRIVATE -fsanitize=fuzzer,address)
    target_link_options(fns_frame_fuzz PRIVATE -fsanitize=fuzzer,address)
    fns_apply_warnings(fns_frame_fuzz)
endif()

# ---------- 性能基准（默认关闭，CI 与本地性能核对时开启） ----------
option(FENESTRA_ENABLE_BENCH "Build performance benchmarks" OFF)
if(FENESTRA_ENABLE_BENCH)
    add_executable(fns_bench bench/fns_bench.cpp)
    target_link_libraries(fns_bench PRIVATE fns_kernel fns_platform_null)
    if(WIN32)
        target_link_libraries(fns_bench PRIVATE psapi)
    endif()
    fns_apply_warnings(fns_bench)
endif()

# ---------- kernel 公共 HTTP 传输层（#9 WP2：updater 三平台实现抽取搬家） ----------
# 选型逻辑随迁：Windows WinHTTP／macOS NSURLSession／Linux libcurl（缺失时
# UnsupportedPlatform 占位）。fns_kernel 与更新模块共用同一实现。
if(WIN32)
    set(FNS_HTTP_TRANSPORT src/platform/http/http_winhttp.cpp)
    set(FNS_HTTP_PLATFORM_LIB winhttp)
elseif(APPLE)
    enable_language(OBJCXX)
    set(FNS_HTTP_TRANSPORT src/platform/http/http_apple.mm)
    set(FNS_HTTP_PLATFORM_LIB "-framework Foundation")
    # MRC 下 __block 对象捕获不 retain：completion 写、Worker 线程读会
    # use-after-free。该文件统一 ARC，与 cocoa_platform.mm 对齐。
    set_source_files_properties(src/platform/http/http_apple.mm
        PROPERTIES COMPILE_FLAGS "-fobjc-arc")
else()
    find_package(PkgConfig QUIET)
    if(PkgConfig_FOUND)
        pkg_check_modules(CURL QUIET IMPORTED_TARGET libcurl)
    endif()
    if(CURL_FOUND)
        set(FNS_HTTP_TRANSPORT src/platform/http/http_curl.cpp)
        set(FNS_HTTP_PLATFORM_LIB PkgConfig::CURL)
        message(STATUS "HTTP transport: libcurl")
    else()
        set(FNS_HTTP_TRANSPORT src/platform/http/http_none.cpp)
        message(STATUS "HTTP transport: stub (libcurl not found)")
    endif()
endif()

add_library(fns_http STATIC
    ${FNS_HTTP_TRANSPORT}
    src/http/http_range.cpp
)
target_include_directories(fns_http PUBLIC include)
target_link_libraries(fns_http PUBLIC ${FNS_HTTP_PLATFORM_LIB})
fns_apply_warnings(fns_http)

# ---------- 备用档：v1 自动更新模块（默认关闭，不影响默认构建） ----------
# v2 重建期间，原名 FENESTRA_ENABLE_UPDATER／fns_updater／fns::updater 留给新模块
# （docs/updater-v2-rebuild-plan.md WP-1/WP-2）；本档仅作备用回归，命名一律带 _back。
option(FENESTRA_ENABLE_UPDATER_BACK "Build the archived v1 auto-update module" OFF)
if(FENESTRA_ENABLE_UPDATER_BACK)
    add_library(fns_updater_back STATIC
        updater-back/src/version.cpp
        updater-back/src/channel.cpp
        updater-back/src/json.cpp
        updater-back/src/base64.cpp
        updater-back/src/sha256.cpp
        updater-back/src/manifest.cpp
        updater-back/src/keyring.cpp
        updater-back/src/state.cpp
        updater-back/src/updater.cpp
        updater-back/src/apply.cpp
        updater-back/src/apply_win.cpp
        updater-back/src/apply_verify.cpp
        updater-back/src/pe_detect.cpp
        # #9 WP2：系统 HTTP 实现并入 fns::kernel，此处仅留 HttpClient 适配层。
        updater-back/src/http_system.cpp
    )
    target_include_directories(fns_updater_back PUBLIC updater-back/include)
    target_link_libraries(fns_updater_back PUBLIC fns_crypto fns_http)

    # Ed25519 验签使用仓库内置的公有领域 TweetNaCl，无外部密码学依赖。
    if(WIN32)
        target_link_libraries(fns_updater_back PUBLIC version)
    endif()

    if(FENESTRA_BUILD_TESTS)
    add_executable(updater_back_test
        updater-back/tests/updater_test.cpp
        updater-back/tests/updater_test_support.cpp
        updater-back/tests/updater_test_codec.cpp
        updater-back/tests/updater_test_check.cpp
        updater-back/tests/updater_test_download.cpp
        updater-back/tests/updater_test_profile.cpp
        updater-back/tests/updater_test_state.cpp
    )
    target_include_directories(updater_back_test PRIVATE updater-back/src updater-back/tests)
    target_link_libraries(updater_back_test PRIVATE fns_updater_back)
    add_test(NAME updater_back COMMAND updater_back_test)

    # 安装层：AppImage 原地替换与 .app bundle 交换。
    add_executable(apply_back_test updater-back/tests/apply_test.cpp)
    target_include_directories(apply_back_test PRIVATE updater-back/src)
    target_link_libraries(apply_back_test PRIVATE fns_updater_back)
    fns_apply_warnings(apply_back_test)
    add_test(NAME apply_back COMMAND apply_back_test)

    # #17：PE 字节判定跨平台单测（合成 fixture，不依赖 Windows API）。
    add_executable(pe_detect_back_test updater-back/tests/pe_detect_test.cpp)
    target_include_directories(pe_detect_back_test PRIVATE updater-back/src)
    target_link_libraries(pe_detect_back_test PRIVATE fns_updater_back)
    fns_apply_warnings(pe_detect_back_test)
    add_test(NAME pe_detect_back COMMAND pe_detect_back_test)

    # #17 WP2：NSIS 装后校验契约矩阵（注入 runner/version_probe，三平台可跑）。
    add_executable(nsis_verify_back_test updater-back/tests/nsis_verify_test.cpp)
    target_include_directories(nsis_verify_back_test PRIVATE updater-back/src)
    target_link_libraries(nsis_verify_back_test PRIVATE fns_updater_back)
    fns_apply_warnings(nsis_verify_back_test)
    add_test(NAME nsis_verify_back COMMAND nsis_verify_back_test)

    # §13.1 Windows relaunch 真实现（三进程：CreateProcessW+ExitProcess、argv
    # 往返、单实例让位竞态）。POSIX 语义在 apply_back_test 的 fork+execv 用例内覆盖。
    if(WIN32)
        add_executable(relaunch_win_back_test updater-back/tests/relaunch_win_test.cpp)
        target_link_libraries(relaunch_win_back_test PRIVATE fns_updater_back fns_kernel)
        fns_apply_warnings(relaunch_win_back_test)
        add_test(NAME relaunch_win_back COMMAND relaunch_win_back_test)
    endif()

    # 网络层工厂冒烟：不依赖外网，仅校验实现存在与错误映射。
    add_executable(http_back_test updater-back/tests/http_test.cpp)
    target_link_libraries(http_back_test PRIVATE fns_updater_back)
    fns_apply_warnings(http_back_test)
    add_test(NAME http_back COMMAND http_back_test)

    # 回归：完整响应体在 Worker 线程读取（本地回环服务，不依赖外网）。
    add_executable(http_body_back_test
        updater-back/tests/http_body_test.cpp
        tests/support/local_http_server.cpp)
    target_include_directories(http_body_back_test PRIVATE updater-back/tests tests/support)
    target_link_libraries(http_body_back_test PRIVATE fns_updater_back)
    if(WIN32)
        # 本地 HTTP 服务使用 Winsock。
        target_link_libraries(http_body_back_test PRIVATE ws2_32)
    endif()
    fns_apply_warnings(http_body_back_test)
    add_test(NAME http_body_back COMMAND http_body_back_test)
    set_tests_properties(http_body_back PROPERTIES TIMEOUT 60)

    # get_stream 流式契约回归（issue #13）：非 200 零交付 / 块间取消 / 截断报错 / chunked。
    add_executable(http_stream_back_test
        updater-back/tests/http_stream_test.cpp
        tests/support/local_http_server.cpp)
    target_include_directories(http_stream_back_test PRIVATE updater-back/tests tests/support)
    target_link_libraries(http_stream_back_test PRIVATE fns_updater_back)
    if(WIN32)
        target_link_libraries(http_stream_back_test PRIVATE ws2_32)
    endif()
    fns_apply_warnings(http_stream_back_test)
    add_test(NAME http_stream_back COMMAND http_stream_back_test)
    set_tests_properties(http_stream_back PROPERTIES TIMEOUT 60)

    add_executable(sign_back_test updater-back/tests/sign_test.cpp)
    target_link_libraries(sign_back_test PRIVATE fns_crypto)
    add_test(NAME sign_back COMMAND sign_back_test)

    # 发布渠道：解析、清单 channel 字段与订阅过滤。
    add_executable(channel_back_test updater-back/tests/channel_test.cpp)
    target_include_directories(channel_back_test PRIVATE updater-back/src)
    target_link_libraries(channel_back_test PRIVATE fns_updater_back)
    add_test(NAME channel_back COMMAND channel_back_test)

    # 多密钥 keyring：按用途/key_id 选钥与独立验签。
    add_executable(keyring_back_test updater-back/tests/keyring_test.cpp)
    target_include_directories(keyring_back_test PRIVATE updater-back/src)
    target_link_libraries(keyring_back_test PRIVATE fns_updater_back)
    fns_apply_warnings(keyring_back_test)
    add_test(NAME keyring_back COMMAND keyring_back_test)
    endif()

endif()

# ---------- v2 自动更新模块（默认关闭，不影响默认构建） ----------
# 参照 electron-updater 形态重建，信任根与 v1 一致（验签先于解析＋release_seq 防重放）。
# 与备用档 FENESTRA_ENABLE_UPDATER_BACK 可同时 ON：两者命名空间/目标名/ctest 名全不重名，
# 缓冲期内互为回退路（回退姿势＝开备用档门，见 docs/updater-v2-rebuild-plan.md WP-8）。
option(FENESTRA_ENABLE_UPDATER "Build the v2 auto-update module" OFF)
if(FENESTRA_ENABLE_UPDATER)
    add_library(fns_updater STATIC
        updater/src/version.cpp
        updater/src/channel.cpp
        updater/src/http.cpp
        updater/src/http_system.cpp
        # WP-3 信任根：内部最小 JSON／base64 ＋ 信封／keyring／游标／编排。
        updater/src/json.cpp
        updater/src/base64.cpp
        updater/src/manifest.cpp
        updater/src/keyring.cpp
        updater/src/state.cpp
        updater/src/updater.cpp
        # WP-4 取数与下载：清单来源抽象＋流式下载（断点续传／SHA-512 边下边算）。
        updater/src/feed.cpp
        updater/src/download.cpp
        # WP-5 落地与调度：四策略安装层＋relaunch＋事件流＋待装标记＋UpdaterService。
        updater/src/apply.cpp
        updater/src/apply_verify.cpp
        updater/src/apply_win.cpp
        updater/src/pe_probe.cpp
        # WP-9 降维兼容：包体的操作系统签名核验（Simple 档的作者性证据）。
        updater/src/pkg_sign.cpp
        updater/src/events.cpp
        updater/src/install.cpp
        updater/src/service.cpp
        # WP-10 降维兼容第二阶：吃 electron 的 latest.yml（轻量 YAML 读取进清单来源层）。
        updater/src/electron_feed.cpp
        # WP-12 异步取包面：线程＋停止令牌封装既有同步下载器，取包真源不变。
        updater/src/async.cpp
    )
    target_include_directories(fns_updater PUBLIC updater/include)
    target_link_libraries(fns_updater PUBLIC fns_crypto fns_http)
    # 装后校验的默认版本回读用 GetFileVersionInfo*/VerQueryValue＝version.lib（与备用档同规格；
    # mac／Linux 不编译该分支，故本机绿不代表 Windows 能链上）。
    if(WIN32)
        target_link_libraries(fns_updater PUBLIC version wintrust)
    elseif(APPLE)
        # Simple 档的包体签名核验走 Security.framework 的 SecStaticCode 面（CoreFoundation 提供 CF 类型）。
        target_link_libraries(fns_updater PUBLIC "-framework Security" "-framework CoreFoundation")
    endif()
    fns_apply_warnings(fns_updater)

    if(FENESTRA_BUILD_TESTS)
    # 错误码表：穷举性由 to_string 无 default ＋ -Wswitch 保证，本用例保证文案不塌陷。
    add_executable(error_test updater/tests/error_test.cpp)
    target_include_directories(error_test PRIVATE updater/src)
    target_link_libraries(error_test PRIVATE fns_updater)
    fns_apply_warnings(error_test)
    add_test(NAME error COMMAND error_test)

    add_executable(version_test updater/tests/version_test.cpp)
    target_include_directories(version_test PRIVATE updater/src)
    target_link_libraries(version_test PRIVATE fns_updater)
    fns_apply_warnings(version_test)
    add_test(NAME version COMMAND version_test)

    add_executable(channel_test updater/tests/channel_test.cpp)
    target_include_directories(channel_test PRIVATE updater/src)
    target_link_libraries(channel_test PRIVATE fns_updater)
    fns_apply_warnings(channel_test)
    add_test(NAME channel COMMAND channel_test)

    # Q1／Q2 的默认档是裁决，不是随手写的初值。（kernel 侧已有 `config` 用例，故本项命名
    # updater_options，避免与平台配置测试重名。）
    add_executable(options_test updater/tests/options_test.cpp)
    target_include_directories(options_test PRIVATE updater/src)
    target_link_libraries(options_test PRIVATE fns_updater)
    fns_apply_warnings(options_test)
    add_test(NAME updater_options COMMAND options_test)

    # get_stream 默认退回实现的交付/取消契约（Fake 只实现 get）。
    add_executable(http_iface_test updater/tests/http_iface_test.cpp)
    target_include_directories(http_iface_test PRIVATE updater/src)
    target_link_libraries(http_iface_test PRIVATE fns_updater)
    fns_apply_warnings(http_iface_test)
    add_test(NAME http_iface COMMAND http_iface_test)

    # WP-3 信任根：解析严格性（JSON／base64／清单形态）＋选钥矩阵＋游标谱系隔离。
    add_executable(manifest_test updater/tests/manifest_test.cpp)
    target_include_directories(manifest_test PRIVATE updater/src)
    target_link_libraries(manifest_test PRIVATE fns_updater)
    fns_apply_warnings(manifest_test)
    add_test(NAME manifest COMMAND manifest_test)

    add_executable(keyring_test updater/tests/keyring_test.cpp)
    target_include_directories(keyring_test PRIVATE updater/src)
    target_link_libraries(keyring_test PRIVATE fns_updater)
    fns_apply_warnings(keyring_test)
    add_test(NAME keyring COMMAND keyring_test)

    # kernel 侧已占用 state／state_test，本项按「发布游标存储」命名。
    add_executable(release_state_test updater/tests/release_state_test.cpp)
    target_include_directories(release_state_test PRIVATE updater/src)
    target_link_libraries(release_state_test PRIVATE fns_updater)
    fns_apply_warnings(release_state_test)
    add_test(NAME release_state COMMAND release_state_test)

    # 信任根验收（裁决 C）：验签先于解析——profile 调用计数为 0 作反向锚。
    add_executable(trust_test updater/tests/trust_test.cpp)
    target_include_directories(trust_test PRIVATE updater/src)
    target_link_libraries(trust_test PRIVATE fns_updater)
    fns_apply_warnings(trust_test)
    add_test(NAME trust COMMAND trust_test)

    # WP-4 下载层：续传四类回退（裁决 B）与校验/命名面分两个 TU，共用桩在 download_test_support.h。
    add_executable(download_test updater/tests/download_test.cpp)
    target_include_directories(download_test PRIVATE updater/src)
    target_link_libraries(download_test PRIVATE fns_updater)
    fns_apply_warnings(download_test)
    add_test(NAME download COMMAND download_test)

    add_executable(download_verify_test updater/tests/download_verify_test.cpp)
    target_include_directories(download_verify_test PRIVATE updater/src)
    target_link_libraries(download_verify_test PRIVATE fns_updater)
    fns_apply_warnings(download_verify_test)
    add_test(NAME download_verify COMMAND download_verify_test)

    # WP-4 清单来源：注入源与 HTTP 源同受信任根约束（不绕验签、不绕 schema、失败不双取）。
    add_executable(feed_test updater/tests/feed_test.cpp)
    target_include_directories(feed_test PRIVATE updater/src)
    target_link_libraries(feed_test PRIVATE fns_updater)
    fns_apply_warnings(feed_test)
    add_test(NAME feed COMMAND feed_test)

    # WP-5 落地层：PE 字节判定与 NSIS 装后校验契约（M-A～M-E）都是三平台可跑的纯逻辑面，
    # 真进程执行路径（CreateProcessW／ditto）另由 windows 档与真机覆盖。
    add_executable(pe_probe_test updater/tests/pe_probe_test.cpp)
    target_include_directories(pe_probe_test PRIVATE updater/src)
    target_link_libraries(pe_probe_test PRIVATE fns_updater)
    fns_apply_warnings(pe_probe_test)
    add_test(NAME pe_probe COMMAND pe_probe_test)

    add_executable(nsis_verify_test updater/tests/nsis_verify_test.cpp)
    target_include_directories(nsis_verify_test PRIVATE updater/src)
    target_link_libraries(nsis_verify_test PRIVATE fns_updater)
    fns_apply_warnings(nsis_verify_test)
    add_test(NAME nsis_verify COMMAND nsis_verify_test)

    add_executable(apply_test updater/tests/apply_test.cpp)
    target_include_directories(apply_test PRIVATE updater/src)
    target_link_libraries(apply_test PRIVATE fns_updater)
    fns_apply_warnings(apply_test)
    add_test(NAME apply COMMAND apply_test)

    add_executable(events_test updater/tests/events_test.cpp)
    target_include_directories(events_test PRIVATE updater/src)
    target_link_libraries(events_test PRIVATE fns_updater)
    fns_apply_warnings(events_test)
    add_test(NAME events COMMAND events_test)

    add_executable(install_test updater/tests/install_test.cpp)
    target_include_directories(install_test PRIVATE updater/src)
    target_link_libraries(install_test PRIVATE fns_updater)
    fns_apply_warnings(install_test)
    add_test(NAME install COMMAND install_test)

    add_executable(service_test updater/tests/service_test.cpp)
    target_include_directories(service_test PRIVATE updater/src)
    target_link_libraries(service_test PRIVATE fns_updater)
    fns_apply_warnings(service_test)
    add_test(NAME service COMMAND service_test)

    add_executable(service_policy_test updater/tests/service_policy_test.cpp)
    target_include_directories(service_policy_test PRIVATE updater/src)
    target_link_libraries(service_policy_test PRIVATE fns_updater)
    fns_apply_warnings(service_policy_test)
    add_test(NAME service_policy COMMAND service_policy_test)

    # WP-9 降维兼容轮：两档信任根的判定面／包体操作系统签名面／中止事件回执面。
    add_executable(security_level_test updater/tests/security_level_test.cpp)
    target_include_directories(security_level_test PRIVATE updater/src)
    target_link_libraries(security_level_test PRIVATE fns_updater)
    fns_apply_warnings(security_level_test)
    add_test(NAME security_level COMMAND security_level_test)

    add_executable(pkg_sign_test updater/tests/pkg_sign_test.cpp)
    target_include_directories(pkg_sign_test PRIVATE updater/src)
    target_link_libraries(pkg_sign_test PRIVATE fns_updater)
    fns_apply_warnings(pkg_sign_test)
    add_test(NAME pkg_sign COMMAND pkg_sign_test)

    add_executable(cancel_event_test updater/tests/cancel_event_test.cpp)
    target_include_directories(cancel_event_test PRIVATE updater/src)
    target_link_libraries(cancel_event_test PRIVATE fns_updater)
    fns_apply_warnings(cancel_event_test)
    add_test(NAME cancel_event COMMAND cancel_event_test)

    # WP-10：electron latest.yml 读取面（结构严格性＋相对地址＋序号派生）与接入后的整条信任根。
    add_executable(electron_feed_test updater/tests/electron_feed_test.cpp)
    target_include_directories(electron_feed_test PRIVATE updater/src)
    target_link_libraries(electron_feed_test PRIVATE fns_updater)
    fns_apply_warnings(electron_feed_test)
    add_test(NAME electron_feed COMMAND electron_feed_test)

    add_executable(electron_chain_test updater/tests/electron_chain_test.cpp)
    target_include_directories(electron_chain_test PRIVATE updater/src)
    target_link_libraries(electron_chain_test PRIVATE fns_updater)
    fns_apply_warnings(electron_chain_test)
    add_test(NAME electron_chain COMMAND electron_chain_test)

    # WP-12：异步取包面——取消只出 update-cancelled、异步结果与同参同步逐格同值、生命周期不悬挂。
    add_executable(async_download_test updater/tests/async_download_test.cpp)
    target_include_directories(async_download_test PRIVATE updater/src)
    target_link_libraries(async_download_test PRIVATE fns_updater)
    fns_apply_warnings(async_download_test)
    add_test(NAME async_download COMMAND async_download_test)
    endif()

endif()

# ---------- 发布清单签名工具（独立门，默认关闭） ----------
# 早于清单切 v2 就位：fns-sign 不能压在更新模块门里，否则会出现
# 「新清单已发、签名工具还在旧门内」的窗口。
option(FENESTRA_ENABLE_SIGN "Build the fns-sign release manifest signer" OFF)
if(FENESTRA_ENABLE_SIGN)
    if(NOT TARGET fns_updater)
        message(FATAL_ERROR
            "FENESTRA_ENABLE_SIGN 需要 v2 更新模块：请同时设 -DFENESTRA_ENABLE_UPDATER=ON"
            "（fns-sign 复用 v2 的 base64／信封解码／清单身份判定，与客户端严格同源）")
    endif()
    add_executable(fns-sign tools/sign/src/main.cpp)
    target_include_directories(fns-sign PRIVATE updater/src)
    target_link_libraries(fns-sign PRIVATE fns_updater)
    fns_apply_warnings(fns-sign)
endif()

# WP-6 发布链↔客户端契约（仅在有 fns-sign ＋ python3 ＋ 开测试时注册）：真脚本产清单、
# 真工具签信封、真 v2 客户端读通＋四类必拒形态。放这儿是因为要引用 $<TARGET_FILE:fns-sign>。
find_program(FNS_PYTHON3 NAMES python3 python)
if(FENESTRA_ENABLE_UPDATER AND FENESTRA_BUILD_TESTS AND NOT FNS_PYTHON3)
    # 用例「没注册」和「跑了但通过」在 ctest 汇总里长得一样，故缺失必须显形，不能静默降级。
    message(WARNING
        "未找到 python3／python：发布链契约用例 release_chain_v2 不会注册（CI 面必须出现该用例）")
endif()
if(FENESTRA_ENABLE_UPDATER AND FENESTRA_BUILD_TESTS AND TARGET fns-sign AND FNS_PYTHON3)
    add_executable(release_chain_v2_probe updater/tests/release_chain_v2_probe.cpp)
    target_include_directories(release_chain_v2_probe PRIVATE updater/src)
    target_link_libraries(release_chain_v2_probe PRIVATE fns_updater)
    fns_apply_warnings(release_chain_v2_probe)
    add_test(NAME release_chain_v2
        COMMAND ${CMAKE_COMMAND}
            -DPYTHON3=${FNS_PYTHON3}
            -DSIGNER=$<TARGET_FILE:fns-sign>
            -DPROBE=$<TARGET_FILE:release_chain_v2_probe>
            -DROOT=${CMAKE_CURRENT_SOURCE_DIR}
            -DOUT=${CMAKE_CURRENT_BINARY_DIR}/release-chain-v2-work
            -P ${CMAKE_CURRENT_SOURCE_DIR}/scripts/test_release_chain_v2.cmake)
endif()

# ---------- 内核组合根（Runtime / App） ----------
# 单实例转发通道按平台条件编译：Windows 命名管道 / POSIX UNIX 域套接字。
if(WIN32)
    set(FNS_SINGLE_INSTANCE_CHANNEL src/kernel/single_instance_win32.cpp)
    # 插件宿主进程：匿名管道 + CreateProcessW。
    set(FNS_PLUGIN_HOST_TRANSPORT src/kernel/plugin_host_transport_win32.cpp)
    # shell 命令执行半段（#9）：CreateProcessW + MSVCRT 引号。
    set(FNS_SHELL_EXEC src/kernel/shell_commands_exec_win32.cpp)
else()
    set(FNS_SINGLE_INSTANCE_CHANNEL src/kernel/single_instance_posix.cpp)
    # 插件宿主进程：socketpair + posix_spawn。
    set(FNS_PLUGIN_HOST_TRANSPORT src/kernel/plugin_host_transport_posix.cpp)
    # shell 命令执行半段（#9）：fork/exec 数组参数＋双 fork 脱管。
    set(FNS_SHELL_EXEC src/kernel/shell_commands_exec_posix.cpp)
endif()

add_library(fns_kernel STATIC
    src/kernel/app.cpp
    src/kernel/runtime.cpp
    src/kernel/runtime_webview.cpp
    src/kernel/runtime_capabilities.cpp
    src/kernel/runtime_menu.cpp
    src/kernel/runtime_window.cpp
    src/kernel/runtime_about.cpp
    src/kernel/runtime_hotkey.cpp
    src/kernel/runtime_autostart.cpp
    src/kernel/runtime_window_state.cpp
    src/kernel/runtime_commands.cpp
    src/kernel/runtime_shell.cpp
    src/kernel/runtime_http.cpp
    src/kernel/window_state.cpp
    src/kernel/window_frameless.cpp
    src/kernel/runtime_frameless.cpp
    src/kernel/runtime_accessibility.cpp
    src/kernel/accessibility.cpp
    src/kernel/hotkey.cpp
    src/kernel/instance_runtime.cpp
    src/kernel/external_event.cpp
    src/kernel/asset.cpp
    src/kernel/asset_bundle.cpp
    src/kernel/about.cpp
    src/kernel/about_page.cpp
    src/kernel/command.cpp
    src/kernel/command_executor.cpp
    src/kernel/command_runtime.cpp
    src/kernel/config.cpp
    src/kernel/config_lexical.cpp
    src/kernel/config_binding.cpp
    src/kernel/clipboard.cpp
    src/kernel/crash.cpp
    src/kernel/csp.cpp
    src/kernel/url_policy.cpp
    src/kernel/database.cpp
    src/kernel/dialog.cpp
    src/kernel/diagnostic.cpp
    src/kernel/runtime_dialog.cpp
    src/kernel/dev_metrics_panel.cpp
    src/kernel/dev_reload.cpp
    src/kernel/i18n.cpp
    src/kernel/ipc_bridge.cpp
    src/kernel/log.cpp
    src/kernel/log_file.cpp
    src/kernel/metrics.cpp
    src/kernel/plugin.cpp
    src/kernel/plugin_install.cpp
    src/kernel/plugin_manifest.cpp
    src/kernel/plugin_protocol.cpp
    src/kernel/plugin_signature.cpp
    src/kernel/plugin_host_io.cpp
    src/kernel/plugin_host.cpp
    src/kernel/plugin_host_path.cpp
    ${FNS_PLUGIN_HOST_TRANSPORT}
    src/kernel/single_instance.cpp
    ${FNS_SINGLE_INSTANCE_CHANNEL}
    src/kernel/state.cpp
    src/kernel/system.cpp
    src/kernel/event.cpp
    src/kernel/file_association.cpp
    src/kernel/fs_commands.cpp
    src/kernel/fs_commands_io.cpp
    src/kernel/fs_commands_guard.cpp
    src/kernel/fs_scope.cpp
    src/kernel/shell_commands.cpp
    ${FNS_SHELL_EXEC}
    src/kernel/http_commands.cpp
    src/kernel/http_commands_url.cpp
    src/kernel/menu.cpp
    src/kernel/notification.cpp
    src/kernel/protocol_registration.cpp
    src/kernel/secret_store.cpp
    src/kernel/tray.cpp
    src/kernel/security.cpp
)
target_include_directories(fns_kernel PUBLIC include)
# 插件加载依赖 dlopen（Linux 需显式链接 dl；macOS 由系统提供）。
# 插件签名校验复用 fns_crypto 的 Ed25519 实现。
target_link_libraries(fns_kernel PUBLIC fns_ipc fns_http PRIVATE fns_crypto ${CMAKE_DL_LIBS})
if(WIN32)
    # 主题读取通过注册表 API（advapi32）；崩溃时生成 minidump（dbghelp）。
    target_link_libraries(fns_kernel PUBLIC advapi32 dbghelp)
elseif(APPLE)
    # 显示器枚举需要 AppKit（work area＝visibleFrame、物理像素换算），实现
    # 拆到 ObjC++ TU（system_monitors_macos.mm），在下方 cocoa 段并入本工程。
    target_link_libraries(fns_kernel PUBLIC "-framework CoreGraphics")
elseif(UNIX)
    # 显示器枚举走 XRandR；缺 x11/xrandr 开发库时回退空列表（FNS_NO_X11）。
    find_package(PkgConfig QUIET)
    if(PkgConfig_FOUND)
        pkg_check_modules(FNS_X11MON QUIET IMPORTED_TARGET x11 xrandr)
    endif()
    if(FNS_X11MON_FOUND)
        target_link_libraries(fns_kernel PRIVATE PkgConfig::FNS_X11MON)
    else()
        target_compile_definitions(fns_kernel PRIVATE FNS_NO_X11=1)
    endif()
endif()

# ---------- 插件独立进程宿主 ----------
# 独立可执行程序：进程内 dlopen 插件，通过标准输入输出与主进程交换协议帧。
add_executable(fns_plugin_host src/host/plugin_host_main.cpp src/host/plugin_host_server.cpp
    src/host/plugin_host_slot.cpp)
target_include_directories(fns_plugin_host PRIVATE src)
target_link_libraries(fns_plugin_host PRIVATE fns_kernel)
if(WIN32)
    # 宿主用 CommandLineToArgvW 解析宽字符命令行，保证 UTF-8 路径正确。
    target_link_libraries(fns_plugin_host PRIVATE shell32)
endif()
fns_apply_warnings(fns_plugin_host)

# 可选 zstd 资源压缩：找到系统 zstd 时启用。fns embed/build 默认 --compress=zstd，
# 缺少 zstd 时默认路径会报错（不再静默退化）；仅本地调试可显式 --compress=none。
option(FENESTRA_ENABLE_ZSTD "Compress embedded assets with zstd when available" ON)
set(FNS_ZSTD_FOUND FALSE)
if(FENESTRA_ENABLE_ZSTD)
    find_path(FNS_ZSTD_INCLUDE_DIR zstd.h)
    # zstd_static：zstd 官方 cmake --install 在 Windows 上的静态库名。
    find_library(FNS_ZSTD_LIBRARY NAMES zstd zstd_static)
    if(FNS_ZSTD_INCLUDE_DIR AND FNS_ZSTD_LIBRARY)
        set(FNS_ZSTD_FOUND TRUE)
        add_library(fns_zstd INTERFACE)
        target_include_directories(fns_zstd INTERFACE ${FNS_ZSTD_INCLUDE_DIR})
        target_link_libraries(fns_zstd INTERFACE ${FNS_ZSTD_LIBRARY})
        target_compile_definitions(fns_zstd INTERFACE FENESTRA_HAS_ZSTD=1)
        target_link_libraries(fns_kernel PRIVATE fns_zstd)
        # 生成的 assets.gen.cpp 由应用目标编译，也需要该宏才能通过 #error 检查；
        # 用 PUBLIC 把“本构建启用了 zstd”传播给 fns_kernel 的消费者。
        target_compile_definitions(fns_kernel PUBLIC FENESTRA_HAS_ZSTD=1)
        target_link_libraries(fns_cli PRIVATE fns_zstd)
        message(STATUS "zstd asset compression enabled")
    else()
        message(STATUS "zstd not found; fns embed/build default --compress=zstd will fail (use --compress=none for local-only builds)")
    endif()
endif()

# 可选 SQLite 持久化：仅在显式开启且找到 SQLite3 时启用，否则接口优雅降级。
option(FENESTRA_ENABLE_SQLITE "Enable optional SQLite persistence backend" OFF)
if(FENESTRA_ENABLE_SQLITE)
    find_package(SQLite3 QUIET)
    if(SQLite3_FOUND)
        target_compile_definitions(fns_kernel PRIVATE FENESTRA_HAS_SQLITE=1)
        target_link_libraries(fns_kernel PRIVATE SQLite::SQLite3)
        message(STATUS "SQLite persistence backend enabled")
    else()
        message(WARNING "FENESTRA_ENABLE_SQLITE: SQLite3 not found; backend disabled")
    endif()
endif()
fns_apply_warnings(fns_kernel)

# ---------- 生成物 demo：命令注册表接线 ----------
# 生成文件通过 #include "demo_commands.h" 取到声明，故需 examples 作为包含目录。
add_library(fns_generated_demo STATIC
    generated/demo/command_registry.gen.cpp
    examples/demo_commands.cpp
)
target_include_directories(fns_generated_demo PRIVATE include examples)
target_link_libraries(fns_generated_demo PUBLIC fns_kernel)
fns_apply_warnings(fns_generated_demo)

# ---------- 平台层：按当前平台条件编译 ----------
# 真实后端（Win32 + WebView2）与占位后端（Cocoa/X11）保持同一接口，
# 但只编译当前平台所需的那一份，避免跨平台无关依赖泄漏。
add_library(fns_platform_null STATIC src/platform/null/null_platform.cpp)
target_link_libraries(fns_platform_null PUBLIC fns_kernel)
fns_apply_warnings(fns_platform_null)

if(WIN32)
    set(FNS_WEBVIEW2_DIR ${CMAKE_CURRENT_SOURCE_DIR}/third_party/webview2)
    # 客户端（add_subdirectory 本仓库的应用）在调用 fns_copy_webview2_loader
    # 时处于自己的作用域，普通 set 变量不可见——必须 CACHE INTERNAL 全局化
    # （mdpad H255 狗粮实测：调用时展开成空路径导致 POST_BUILD 复制失败）。
    set(FNS_WEBVIEW2_DIR ${CMAKE_CURRENT_SOURCE_DIR}/third_party/webview2 CACHE INTERNAL "")

    add_library(fns_platform_win32 STATIC
        src/platform/windows/win32_platform.cpp
        src/platform/windows/win32_webview.cpp
        src/platform/windows/win32_webview_drop.cpp
        src/platform/windows/win32_webview_pdf.cpp
        src/platform/windows/win32_webview_eval.cpp
        src/platform/windows/win32_webview_edit.cpp
        src/platform/windows/win32_system.cpp
        src/platform/windows/win32_system_clipboard.cpp
        src/platform/windows/win32_dialog.cpp
        src/platform/windows/win32_hotkey.cpp
        src/platform/windows/win32_autostart.cpp
        src/platform/windows/win32_frameless.cpp
        src/platform/windows/win32_accessibility.cpp
        src/platform/windows/webview2_asset.cpp)
    # 第三方头整体按 SYSTEM 处理，抑制其内部告警，同时不放松本工程 /W4 /WX。
    target_include_directories(fns_platform_win32 SYSTEM PRIVATE
        ${CMAKE_CURRENT_SOURCE_DIR}/third_party/webview2/include)
    target_link_libraries(fns_platform_win32 PUBLIC fns_kernel
        ${FNS_WEBVIEW2_DIR}/lib/x64/WebView2Loader.dll.lib ole32 oleaut32)
    fns_apply_warnings(fns_platform_win32)

    # WebView2Loader.dll 为运行时依赖：构建后复制到可执行文件同目录。
    function(fns_copy_webview2_loader target)
        add_custom_command(TARGET ${target} POST_BUILD
            COMMAND ${CMAKE_COMMAND} -E copy_if_different
                ${FNS_WEBVIEW2_DIR}/bin/x64/WebView2Loader.dll
                $<TARGET_FILE_DIR:${target}>
            COMMENT "Copying WebView2Loader.dll next to ${target}")
    endfunction()

    # Windows GUI 应用三件套（与 fns_copy_webview2_loader 同为客户端必调）：
    # 不设置则子系统是 console——每次启动带一个黑控制台窗口（mdpad H255
    # 狗粮实测）。入口仍是标准 main，用 mainCRTStartup 桥接。
    function(fns_make_gui_app target)
        set_target_properties(${target} PROPERTIES WIN32_EXECUTABLE ON)
        target_link_options(${target} PRIVATE /ENTRY:mainCRTStartup)
    endfunction()

    add_library(fns_platform ALIAS fns_platform_win32)
elseif(APPLE)
    enable_language(OBJCXX)
    # mac 显示器枚举（work area＝visibleFrame、物理像素换算）需要 AppKit，
    # ObjC++ TU 并入 fns_kernel（system.cpp 的 __APPLE__ 分支只留声明）。
    target_sources(fns_kernel PRIVATE src/kernel/system_monitors_macos.mm)
    set_source_files_properties(src/kernel/system_monitors_macos.mm
        PROPERTIES COMPILE_FLAGS "-fobjc-arc")
    target_link_libraries(fns_kernel PUBLIC "-framework AppKit")
    add_library(fns_platform_cocoa STATIC
        src/platform/macos/cocoa_platform.mm
        src/platform/macos/cocoa_window.mm
        src/platform/macos/cocoa_webview.mm
        src/platform/macos/cocoa_webview_drop.mm
        src/platform/macos/cocoa_webview_pdf.mm
        src/platform/macos/cocoa_webview_eval.mm
        src/platform/macos/cocoa_webview_edit.mm
        src/platform/macos/cocoa_system.mm
        src/platform/macos/cocoa_deeplink.mm
        src/platform/macos/cocoa_dialog.mm
        src/platform/macos/cocoa_hotkey.mm
        src/platform/macos/cocoa_autostart.mm
        src/platform/macos/cocoa_frameless_style.mm)
    set_source_files_properties(
        src/platform/macos/cocoa_platform.mm
        src/platform/macos/cocoa_window.mm
        src/platform/macos/cocoa_webview.mm
        src/platform/macos/cocoa_webview_drop.mm
        src/platform/macos/cocoa_webview_pdf.mm
        src/platform/macos/cocoa_webview_eval.mm
        src/platform/macos/cocoa_webview_edit.mm
        # SMAppService 返回对象图，统一 ARC（与 cocoa_platform.mm 对齐）。
        src/platform/macos/cocoa_autostart.mm
        src/platform/macos/cocoa_frameless_style.mm
        PROPERTIES COMPILE_FLAGS "-fobjc-arc")
    target_link_libraries(fns_platform_cocoa PUBLIC fns_kernel
        "-framework Cocoa" "-framework WebKit" "-framework Security" "-framework CoreServices"
        "-framework ApplicationServices" "-framework UniformTypeIdentifiers"
        "-framework ServiceManagement")
    fns_apply_warnings(fns_platform_cocoa)

    add_library(fns_platform ALIAS fns_platform_cocoa)
else()
    # Linux：webkit2gtk-4.1 可用时编译真实后端，否则退回占位实现保持可构建。
    find_package(PkgConfig QUIET)
    if(PkgConfig_FOUND)
        pkg_check_modules(WEBKITGTK QUIET IMPORTED_TARGET webkit2gtk-4.1)
        # 可选：libsecret 提供系统钥匙串；缺失时该能力降级为不支持。
        pkg_check_modules(LIBSECRET QUIET IMPORTED_TARGET libsecret-1)
    endif()

    # WebKitGTK 2.44 起单个公共头迁到 webkit/，但 pkg-config 模块名与 umbrella 路径
    # 不一定同步变化（2.54 仍提供 webkit2/webkit2.h）。这里在配置阶段探测真实头路径
    # 与可选 API，写入配置头；源码据此使用 #ifdef，不再散落版本判断或 __has_include。
    set(FNS_WEBKIT_UMBRELLA_HEADER "")
    if(WEBKITGTK_FOUND)
        include(CheckIncludeFileCXX)
        include(CheckCXXSourceCompiles)

        # 头文件搜索路径完全来自 pkg-config --cflags（WEBKITGTK_INCLUDE_DIRS）。
        set(CMAKE_REQUIRED_INCLUDES ${WEBKITGTK_INCLUDE_DIRS})
        set(CMAKE_REQUIRED_QUIET TRUE)
        check_include_file_cxx("webkit/webkit.h" FNS_HAVE_WEBKIT_HEADER_WEBKIT)
        check_include_file_cxx("webkit2/webkit2.h" FNS_HAVE_WEBKIT_HEADER_WEBKIT2)

        if(FNS_HAVE_WEBKIT_HEADER_WEBKIT)
            set(FNS_WEBKIT_UMBRELLA_HEADER "webkit/webkit.h")
        elseif(FNS_HAVE_WEBKIT_HEADER_WEBKIT2)
            set(FNS_WEBKIT_UMBRELLA_HEADER "webkit2/webkit2.h")
        else()
            message(STATUS "X11 backend: WebKitGTK headers not found; using stub")
        endif()

        # 可选 API 以 umbrella 是否仍暴露对应类型为准；失败只关闭该能力，不中断配置。
        if(FNS_WEBKIT_UMBRELLA_HEADER)
            check_cxx_source_compiles("
#include <${FNS_WEBKIT_UMBRELLA_HEADER}>
int main() {
    WebKitConsoleMessage* message = nullptr;
    (void)message;
    return 0;
}" FNS_HAVE_WEBKIT_CONSOLE_MESSAGE)
            check_cxx_source_compiles("
#include <${FNS_WEBKIT_UMBRELLA_HEADER}>
int main() {
    WebKitWebProcessTerminationReason* reason = nullptr;
    (void)reason;
    return 0;
}" FNS_HAVE_WEBKIT_WEB_PROCESS_TERMINATED)
            check_cxx_source_compiles("
#include <${FNS_WEBKIT_UMBRELLA_HEADER}>
int main() {
    WebKitWebView* view = nullptr;
    webkit_web_view_call_async_javascript_function(view, \"return 1;\", -1, nullptr,
                                                   nullptr, nullptr, nullptr, nullptr);
    return 0;
}" FNS_HAVE_WEBKIT_ASYNC_JS)
        endif()

        unset(CMAKE_REQUIRED_INCLUDES)
        unset(CMAKE_REQUIRED_QUIET)
    endif()

    if(WEBKITGTK_FOUND AND FNS_WEBKIT_UMBRELLA_HEADER)
        file(MAKE_DIRECTORY ${CMAKE_BINARY_DIR}/generated)
        configure_file(
            src/platform/linux/fns_webkit_config.h.in
            ${CMAKE_BINARY_DIR}/generated/fns_webkit_config.h
            @ONLY)

        add_library(fns_platform_x11 STATIC
            src/platform/linux/x11_platform_gtk.cpp
            src/platform/linux/x11_session.cpp
            src/platform/linux/x11_webview.cpp
            src/platform/linux/x11_webview_drop.cpp
            src/platform/linux/x11_webview_pdf.cpp
            src/platform/linux/x11_webview_eval.cpp
            src/platform/linux/x11_webview_edit.cpp
            src/platform/linux/x11_system_gtk.cpp
            src/platform/linux/x11_dialog_gtk.cpp
            src/platform/linux/x11_hotkey_gtk.cpp
            src/platform/linux/x11_autostart_gtk.cpp
            src/platform/linux/x11_accessibility_gtk.cpp)
        target_include_directories(fns_platform_x11 PRIVATE
            ${CMAKE_BINARY_DIR}/generated
            ${WEBKITGTK_INCLUDE_DIRS})
        target_link_libraries(fns_platform_x11 PUBLIC fns_kernel PkgConfig::WEBKITGTK)
        target_compile_definitions(fns_platform_x11 PUBLIC FNS_X11_REAL=1)
        if(LIBSECRET_FOUND)
            target_link_libraries(fns_platform_x11 PUBLIC PkgConfig::LIBSECRET)
            target_compile_definitions(fns_platform_x11 PUBLIC FNS_HAVE_LIBSECRET=1)
            message(STATUS "X11 backend: libsecret keychain enabled")
        else()
            message(STATUS "X11 backend: libsecret not found (keychain disabled)")
        endif()
        # WebKitGTK 仍有部分已弃用但可用的消息接口，局部关闭弃用告警以保持 -Werror。
        target_compile_options(fns_platform_x11 PRIVATE -Wno-deprecated-declarations)
        message(STATUS "X11 backend: WebKitGTK enabled (${FNS_WEBKIT_UMBRELLA_HEADER})")
    else()
        add_library(fns_platform_x11 STATIC src/platform/linux/x11_platform.cpp)
        target_link_libraries(fns_platform_x11 PUBLIC fns_kernel)
        message(STATUS "X11 backend: stub (webkit2gtk-4.1 not found)")
    endif()
    fns_apply_warnings(fns_platform_x11)

    add_library(fns_platform ALIAS fns_platform_x11)
endif()

# ---------- 测试（受 FENESTRA_BUILD_TESTS 门控） ----------
if(FENESTRA_BUILD_TESTS)
# 头文件自包含检查，以及当前平台后端的行为检查。
add_executable(kernel_headers_test tests/kernel_headers_test.cpp)
target_link_libraries(kernel_headers_test PRIVATE fns_kernel)
fns_apply_warnings(kernel_headers_test)
add_test(NAME kernel_headers COMMAND kernel_headers_test)

add_executable(platform_stub_test tests/platform_stub_test.cpp)
target_link_libraries(platform_stub_test PRIVATE fns_platform_null fns_platform)
fns_apply_warnings(platform_stub_test)
add_test(NAME platform_stub COMMAND platform_stub_test)

# 组合根生命周期检查：null 平台下走通 initialize / run / quit。
add_executable(runtime_test tests/runtime_test.cpp)
target_link_libraries(runtime_test PRIVATE fns_kernel fns_platform_null)
fns_apply_warnings(runtime_test)
add_test(NAME runtime COMMAND runtime_test)
# 关闭/退出拦截场景独立成文件（500 行闸门），见 tests/runtime_close_test.cpp。
add_executable(runtime_close_test tests/runtime_close_test.cpp)
target_link_libraries(runtime_close_test PRIVATE fns_kernel fns_platform_null)
fns_apply_warnings(runtime_close_test)
add_test(NAME runtime_close COMMAND runtime_close_test)

# 命令运行时 Value：64 位带引号口径与 string 解码回归护栏（issue #4 phase 2）。
add_executable(command_runtime_test tests/command_runtime_test.cpp)
target_link_libraries(command_runtime_test PRIVATE fns_kernel)
fns_apply_warnings(command_runtime_test)
add_test(NAME command_runtime COMMAND command_runtime_test)

# IPC 最小通路：命令注册表 + WebView 消息桥的单元测试。
add_executable(ipc_test tests/ipc_test.cpp)
target_link_libraries(ipc_test PRIVATE fns_kernel)
fns_apply_warnings(ipc_test)
add_test(NAME ipc COMMAND ipc_test)

# 异步 IPC：线程池、同名串行、取消与超时状态机。
add_executable(async_ipc_test tests/async_ipc_test.cpp)
target_link_libraries(async_ipc_test PRIVATE fns_kernel)
fns_apply_warnings(async_ipc_test)
add_test(NAME async_ipc COMMAND async_ipc_test)

# 异步 IPC 契约：默认异步、sync_ok 快路径与完整错误码映射。
add_executable(async_ipc_contract_test tests/async_ipc_contract_test.cpp)
target_link_libraries(async_ipc_contract_test PRIVATE fns_kernel)
fns_apply_warnings(async_ipc_contract_test)
add_test(NAME async_ipc_contract COMMAND async_ipc_contract_test)

# 里程碑 5：事件总线与能力策略，以及 IPC 权限判定与事件回传。
add_executable(events_security_test tests/events_security_test.cpp)
target_link_libraries(events_security_test PRIVATE fns_kernel)
# CSP 采集脚本是平台层共享头，测试直接编译验证归一化逻辑。
target_include_directories(events_security_test PRIVATE src/platform)
fns_apply_warnings(events_security_test)
add_test(NAME events_security COMMAND events_security_test)

# 里程碑 6：app:// 资源协议解析、目录/内存资源提供者与越界拒绝。
add_executable(asset_test tests/asset_test.cpp)
target_link_libraries(asset_test PRIVATE fns_kernel)
fns_apply_warnings(asset_test)
add_test(NAME asset COMMAND asset_test)

# 内置文件系统命令集：路径白名单、读写上限与 capability 命名。
add_executable(fs_commands_test tests/fs_commands_test.cpp)
target_link_libraries(fs_commands_test PRIVATE fns_kernel)
fns_apply_warnings(fs_commands_test)
add_test(NAME fs_commands COMMAND fs_commands_test)

# #19 写侧守卫契约（基线下发、if_exists、expect_*、冲突可辨识、legacy 逐字节锚）
# 独立成文件（500 行闸门），见 tests/fs_write_guard_test.cpp。
add_executable(fs_write_guard_test tests/fs_write_guard_test.cpp)
target_link_libraries(fs_write_guard_test PRIVATE fns_kernel)
fns_apply_warnings(fs_write_guard_test)
add_test(NAME fs_write_guard COMMAND fs_write_guard_test)

# 关于页：数据 JSON、默认页渲染、品牌注入与页面整体替换。
add_executable(about_test tests/about_test.cpp)
target_link_libraries(about_test PRIVATE fns_kernel)
fns_apply_warnings(about_test)
add_test(NAME about COMMAND about_test)

# #18② Main 命令 UI 线程收口契约：marshaling、装配期直调、并发 about.open 复用。
add_executable(main_thread_dispatch_test tests/main_thread_dispatch_test.cpp)
target_link_libraries(main_thread_dispatch_test PRIVATE fns_kernel fns_platform_null)
fns_apply_warnings(main_thread_dispatch_test)
add_test(NAME main_thread_dispatch COMMAND main_thread_dispatch_test)

# 全局快捷键（#8 WP1）：纯解析器表驱动 + 内核契约/线程收口（FakePlatform）。
add_executable(hotkey_combo_test tests/hotkey_combo_test.cpp)
target_link_libraries(hotkey_combo_test PRIVATE fns_kernel)
fns_apply_warnings(hotkey_combo_test)
add_test(NAME hotkey_combo COMMAND hotkey_combo_test)

add_executable(hotkey_test tests/hotkey_test.cpp)
target_link_libraries(hotkey_test PRIVATE fns_kernel fns_platform_null)
fns_apply_warnings(hotkey_test)
add_test(NAME hotkey COMMAND hotkey_test)

# 开机自启（#8 WP2）：FakePlatform 记录式契约（幂等/回读真状态/命令面），
# 不触碰真实注册表/登录项/家目录配置。
add_executable(autostart_test tests/autostart_test.cpp)
target_link_libraries(autostart_test PRIVATE fns_kernel fns_platform_null)
fns_apply_warnings(autostart_test)
add_test(NAME autostart COMMAND autostart_test)

# 窗口状态持久化（WP3）：FakePlatform 矩形回读契约（restore 时序/损坏 JSON
# 整体回落/内置命令面），tmp 文件自建自删。
add_executable(window_state_test tests/window_state_test.cpp)
target_link_libraries(window_state_test PRIVATE fns_kernel fns_platform_null)
fns_apply_warnings(window_state_test)
add_test(NAME window_state COMMAND window_state_test)

# WP3 纯函数段（clamp 表驱动＋serialize/parse）拆为独立用例，控制单文件行数。
add_executable(window_state_serialize_test tests/window_state_serialize_test.cpp)
target_link_libraries(window_state_serialize_test PRIVATE fns_kernel fns_platform_null)
fns_apply_warnings(window_state_serialize_test)
add_test(NAME window_state_serialize COMMAND window_state_serialize_test)

add_executable(window_frameless_test tests/window_frameless_test.cpp)
target_link_libraries(window_frameless_test PRIVATE fns_kernel fns_platform_null)
fns_apply_warnings(window_frameless_test)
add_test(NAME window_frameless COMMAND window_frameless_test)

# shell 命令集（#9 WP1）：命令面＋守卫（shell_commands_test）与真进程用例
# （shell_exec_test：echo 捕获／注入回环／超时杀无孤儿／kill 注册表三态）分
# 两文件守 500 行门，桩＝测试可执行文件自身（--fns-shell-stub）。
add_executable(shell_commands_test tests/shell_commands_test.cpp)
target_link_libraries(shell_commands_test PRIVATE fns_kernel)
fns_apply_warnings(shell_commands_test)
add_test(NAME shell_commands COMMAND shell_commands_test)

add_executable(shell_exec_test tests/shell_exec_test.cpp)
target_link_libraries(shell_exec_test PRIVATE fns_kernel)
fns_apply_warnings(shell_exec_test)
add_test(NAME shell_exec COMMAND shell_exec_test)

# http 命令集（#9 WP2）：Fake 传输守卫＋环回真传输重定向环（复用共用测试
# 桩 LocalHttpServer，location 字段为本 issue 新增）。
add_executable(http_commands_test
    tests/http_commands_test.cpp
    tests/support/local_http_server.cpp)
target_include_directories(http_commands_test PRIVATE tests/support)
target_link_libraries(http_commands_test PRIVATE fns_kernel)
if(WIN32)
    target_link_libraries(http_commands_test PRIVATE ws2_32)
endif()
fns_apply_warnings(http_commands_test)
add_test(NAME http_commands COMMAND http_commands_test)

# 内嵌资源清单：原样/zstd 条目、损坏数据与非法清单。
add_executable(asset_bundle_test tests/asset_bundle_test.cpp)
target_link_libraries(asset_bundle_test PRIVATE fns_kernel)
if(FNS_ZSTD_FOUND)
    target_link_libraries(asset_bundle_test PRIVATE fns_zstd)
endif()
fns_apply_warnings(asset_bundle_test)
add_test(NAME asset_bundle COMMAND asset_bundle_test)

# 开发态热更新：目录指纹变化检测与轮询回调。
add_executable(dev_reload_test tests/dev_reload_test.cpp)
target_link_libraries(dev_reload_test PRIVATE fns_kernel)
fns_apply_warnings(dev_reload_test)
add_test(NAME dev_reload COMMAND dev_reload_test)

# 安全加固：CSP meta 注入、app:// 本地源校验与资源包装。
add_executable(csp_test tests/csp_test.cpp)
target_link_libraries(csp_test PRIVATE fns_kernel)
fns_apply_warnings(csp_test)
add_test(NAME csp COMMAND csp_test)

# 导航拦截：外链交给系统浏览器，回环与应用内地址留在应用内。
add_executable(navigation_test tests/navigation_test.cpp)
target_link_libraries(navigation_test PRIVATE fns_kernel)
fns_apply_warnings(navigation_test)
add_test(NAME navigation COMMAND navigation_test)

# 系统集成：单实例守卫。
add_executable(single_instance_test tests/single_instance_test.cpp)
target_link_libraries(single_instance_test PRIVATE fns_kernel)
fns_apply_warnings(single_instance_test)
add_test(NAME single_instance COMMAND single_instance_test)

# 回归（狗粮 #16）：instance.forwarded / deep_link.opened 必须回传前端事件帧。
add_executable(event_forwarding_test tests/event_forwarding_test.cpp)
target_link_libraries(event_forwarding_test PRIVATE fns_kernel)
fns_apply_warnings(event_forwarding_test)
add_test(NAME event_forwarding COMMAND event_forwarding_test)

# 可观测性：结构化日志与进程级指标。
add_executable(observability_test tests/observability_test.cpp)
target_link_libraries(observability_test PRIVATE fns_kernel)
fns_apply_warnings(observability_test)
add_test(NAME observability COMMAND observability_test)

# 滚动文件日志：JSON Lines 输出、按大小轮转与历史保留。
add_executable(log_file_test tests/log_file_test.cpp)
target_link_libraries(log_file_test PRIVATE fns_kernel)
fns_apply_warnings(log_file_test)
add_test(NAME log_file COMMAND log_file_test)

# 崩溃处理：报告格式与处理器安装/恢复。
add_executable(crash_test tests/crash_test.cpp)
target_link_libraries(crash_test PRIVATE fns_kernel)
fns_apply_warnings(crash_test)
add_test(NAME crash COMMAND crash_test)

# SHA-512：更新器下载校验与签名链共用的算法根（fns_crypto 恒编译，故本用例不受更新器开关影响）。
add_executable(sha512_test tests/sha512_test.cpp)
target_link_libraries(sha512_test PRIVATE fns_crypto)
fns_apply_warnings(sha512_test)
add_test(NAME sha512 COMMAND sha512_test)

# 配置：Fenestra.toml 子集解析。
add_executable(config_test tests/config_test.cpp)
target_link_libraries(config_test PRIVATE fns_kernel)
fns_apply_warnings(config_test)
add_test(NAME config COMMAND config_test)

# WebView2 用户数据目录解析：默认隔离目录、覆盖值与 app-id 合法化。
# 纯路径逻辑，三平台都可编译；头文件位于 Windows 平台目录，需显式加 include 路径。
add_executable(webview_user_data_test tests/webview_user_data_test.cpp)
target_link_libraries(webview_user_data_test PRIVATE fns_kernel)
target_include_directories(webview_user_data_test PRIVATE src/platform/windows)
fns_apply_warnings(webview_user_data_test)
add_test(NAME webview_user_data COMMAND webview_user_data_test)

# 状态持久化：JSON 键值存储的原子保存与重新加载。
add_executable(state_test tests/state_test.cpp)
target_link_libraries(state_test PRIVATE fns_kernel)
fns_apply_warnings(state_test)
add_test(NAME state COMMAND state_test)

# 可选 SQLite 后端：启用时验证内存库读写，未启用时验证优雅降级。
add_executable(database_test tests/database_test.cpp)
target_link_libraries(database_test PRIVATE fns_kernel)
fns_apply_warnings(database_test)
add_test(NAME database COMMAND database_test)

# 脚手架 npm 版本范围跟随内核版本；从 version.h 取期望值，避免测试另写一份版本号。
file(STRINGS ${CMAKE_CURRENT_SOURCE_DIR}/include/fns/kernel/version.h
    FNS_VERSION_LINE REGEX "kVersionString =")
string(REGEX MATCH "[0-9]+\\.[0-9]+\\.[0-9]+" FNS_CLIENT_VERSION "${FNS_VERSION_LINE}")

# CLI 脚手架：全部内置模板文件齐全、客户端依赖与 Windows 接线正确，未知模板必须失败。
add_test(NAME cli_templates
    COMMAND ${CMAKE_COMMAND}
        -DCLI=$<TARGET_FILE:fns_cli>
        -DOUT=${CMAKE_CURRENT_BINARY_DIR}/cli-templates
        -DEXPECTED_CLIENT_VERSION=${FNS_CLIENT_VERSION}
        -P ${CMAKE_CURRENT_SOURCE_DIR}/scripts/test_cli_templates.cmake)

# CLI 命令生成：bindings 与注册表生成、--check 漂移比对。
add_test(NAME cli_gen
    COMMAND ${CMAKE_COMMAND}
        -DCLI=$<TARGET_FILE:fns_cli>
        -DINPUT=${CMAKE_CURRENT_SOURCE_DIR}/examples/demo_commands.h
        -DOUT=${CMAKE_CURRENT_BINARY_DIR}/cli-gen
        -P ${CMAKE_CURRENT_SOURCE_DIR}/scripts/test_cli_gen.cmake)

# CLI 构建失败：编译器错误上下文必须透出，不能只报 build failed。
add_test(NAME cli_build_errors
    COMMAND ${CMAKE_COMMAND}
        -DCLI=$<TARGET_FILE:fns_cli>
        -DOUT=${CMAKE_CURRENT_BINARY_DIR}/cli-build-errors
        -P ${CMAKE_CURRENT_SOURCE_DIR}/scripts/test_cli_build_errors.cmake)

# CLI [package] resources：构建期落盘＋可执行位＋逃逸拒绝（#9 WP3）。
add_test(NAME cli_package_resources
    COMMAND ${CMAKE_COMMAND}
        -DCLI=$<TARGET_FILE:fns_cli>
        -DOUT=${CMAKE_CURRENT_BINARY_DIR}/pkgres_probe
        -P ${CMAKE_CURRENT_SOURCE_DIR}/scripts/test_cli_package_resources.cmake)

# CLI [release] 解析＋dry-run＋参数纪律（#10 WP-B；远端探测走真机轮，单测不触网）。
# ROOT＝旧入口弃用提示节的脚本定位（#10 WP-F）。
add_test(NAME cli_release
    COMMAND ${CMAKE_COMMAND}
        -DCLI=$<TARGET_FILE:fns_cli>
        -DROOT=${CMAKE_CURRENT_SOURCE_DIR}
        -DOUT=${CMAKE_CURRENT_BINARY_DIR}/release_probe
        -P ${CMAKE_CURRENT_SOURCE_DIR}/scripts/test_cli_release.cmake)

# CLI fns release 执行链（#10 WP-D）：gh/git 桩零真实远端写＋真 fns-sign/清单脚本，
# 覆盖交互门安全侧、state.json 续传、digest 判等/半发布冲突、未签禁传、私钥不留残件。
# 桩脚本双形态＝POSIX sh（非 Win）／.cmd(CRLF)＋PowerShell（Win，runner 有 pwsh）＝Windows 面同判据。
if(TARGET fns-sign)
    add_test(NAME cli_release_exec
        COMMAND ${CMAKE_COMMAND}
            -DCLI=$<TARGET_FILE:fns_cli>
            -DSIGNER=$<TARGET_FILE:fns-sign>
            -DROOT=${CMAKE_CURRENT_SOURCE_DIR}
            -DOUT=${CMAKE_CURRENT_BINARY_DIR}/release_exec_probe
            -P ${CMAKE_CURRENT_SOURCE_DIR}/scripts/test_cli_release_exec.cmake)
endif()

# CLI fns package：zip 直出／Q1 标灰／前置拒绝／CPack 开关转发（#10 WP-C）。
add_test(NAME cli_package
    COMMAND ${CMAKE_COMMAND}
        -DCLI=$<TARGET_FILE:fns_cli>
        -DOUT=${CMAKE_CURRENT_BINARY_DIR}/package_probe
        -P ${CMAKE_CURRENT_SOURCE_DIR}/scripts/test_cli_package.cmake)

# 图标生成：一张源图产出多尺寸 ico/icns/png。
add_executable(icon_test tests/icon_test.cpp)
target_link_libraries(icon_test PRIVATE fns_icon)
fns_apply_warnings(icon_test)
add_test(NAME icon
    COMMAND icon_test ${CMAKE_CURRENT_SOURCE_DIR}/assets/fenestra.png
            ${CMAKE_CURRENT_BINARY_DIR}/icon-out)

# 国际化：语言回退链与文件加载。
add_executable(i18n_test tests/i18n_test.cpp)
target_link_libraries(i18n_test PRIVATE fns_kernel)
fns_apply_warnings(i18n_test)
add_test(NAME i18n COMMAND i18n_test)

# 系统集成：平台信息、深链接与主题/语言变化轮询。
add_executable(system_test tests/system_test.cpp)
target_link_libraries(system_test PRIVATE fns_kernel)
fns_apply_warnings(system_test)
add_test(NAME system COMMAND system_test)

# 无障碍：可访问名称/角色、系统偏好注入、焦点管理与原生控件名称。
add_executable(accessibility_test tests/accessibility_test.cpp)
target_link_libraries(accessibility_test PRIVATE fns_kernel fns_platform_null)
fns_apply_warnings(accessibility_test)
add_test(NAME accessibility COMMAND accessibility_test)

# 扩展机制：动态库插件加载与命令注册（样例插件只依赖公开头文件）。
add_library(plugin_sample SHARED tests/plugin_sample.cpp)
target_include_directories(plugin_sample PRIVATE include)
fns_apply_warnings(plugin_sample)

# 非法样例：注册空 capability，验证宿主拒绝。
add_library(plugin_bad_capability SHARED tests/plugin_bad_capability.cpp)
target_include_directories(plugin_bad_capability PRIVATE include)
fns_apply_warnings(plugin_bad_capability)

add_executable(plugin_test tests/plugin_test.cpp)
target_link_libraries(plugin_test PRIVATE fns_kernel)
fns_apply_warnings(plugin_test)
add_test(NAME plugin
    COMMAND plugin_test $<TARGET_FILE:plugin_sample> $<TARGET_FILE:plugin_bad_capability>)

# 插件清单：语义化版本、键值校验与宿主兼容性判断。
add_executable(plugin_manifest_test tests/plugin_manifest_test.cpp)
target_link_libraries(plugin_manifest_test PRIVATE fns_kernel)
fns_apply_warnings(plugin_manifest_test)
add_test(NAME plugin_manifest COMMAND plugin_manifest_test)

# 磁盘级安装：验签、清单校验、原子替换与回滚。
add_executable(plugin_install_test tests/plugin_install_test.cpp)
target_link_libraries(plugin_install_test PRIVATE fns_kernel fns_crypto)
fns_apply_warnings(plugin_install_test)
add_test(NAME plugin_install COMMAND plugin_install_test)

# 插件签名：Ed25519 验签与策略分支（可独立运行）。
add_executable(plugin_signature_test tests/plugin_signature_test.cpp)
target_link_libraries(plugin_signature_test PRIVATE fns_kernel fns_crypto)
fns_apply_warnings(plugin_signature_test)
add_test(NAME plugin_signature COMMAND plugin_signature_test)

# 独立进程宿主：崩溃样例在宿主内 abort，验证主进程不受影响。
add_library(plugin_crash SHARED tests/plugin_crash.cpp)
target_include_directories(plugin_crash PRIVATE include)
fns_apply_warnings(plugin_crash)

add_executable(plugin_host_test tests/plugin_host_test.cpp)
target_link_libraries(plugin_host_test PRIVATE fns_kernel fns_crypto)
fns_apply_warnings(plugin_host_test)
add_dependencies(plugin_host_test fns_plugin_host plugin_sample plugin_crash
    plugin_bad_capability)
add_test(NAME plugin_host
    COMMAND plugin_host_test $<TARGET_FILE:fns_plugin_host> $<TARGET_FILE:plugin_sample>
            $<TARGET_FILE:plugin_crash> $<TARGET_FILE:plugin_bad_capability>)

# 阶段二：超时、崩溃后重建与连续崩溃降级。
add_library(plugin_crash_once SHARED tests/plugin_crash_once.cpp)
target_include_directories(plugin_crash_once PRIVATE include)
fns_apply_warnings(plugin_crash_once)

add_executable(plugin_host_restart_test tests/plugin_host_restart_test.cpp)
target_link_libraries(plugin_host_restart_test PRIVATE fns_kernel)
fns_apply_warnings(plugin_host_restart_test)
add_dependencies(plugin_host_restart_test fns_plugin_host plugin_sample plugin_crash
    plugin_crash_once)
add_test(NAME plugin_host_restart
    COMMAND plugin_host_restart_test $<TARGET_FILE:fns_plugin_host>
            $<TARGET_FILE:plugin_crash_once> $<TARGET_FILE:plugin_crash>
            $<TARGET_FILE:plugin_sample>)

# 阶段四：插件清单、原地热重载、代理命令替换与失败回滚。
add_library(plugin_reload SHARED tests/plugin_reload.cpp)
target_include_directories(plugin_reload PRIVATE include)
fns_apply_warnings(plugin_reload)

add_executable(plugin_host_reload_test tests/plugin_host_reload_test.cpp)
target_link_libraries(plugin_host_reload_test PRIVATE fns_kernel fns_crypto)
fns_apply_warnings(plugin_host_reload_test)
add_dependencies(plugin_host_reload_test fns_plugin_host plugin_sample plugin_reload
    plugin_bad_capability)
add_test(NAME plugin_host_reload
    COMMAND plugin_host_reload_test $<TARGET_FILE:fns_plugin_host> $<TARGET_FILE:plugin_sample>
            $<TARGET_FILE:plugin_reload> $<TARGET_FILE:plugin_bad_capability>)

# 里程碑 4：生成物 register_commands 注册的 demo 命令可直接经注册表调用。
# 系统集成：托盘、菜单栏、系统通知与文件关联（dry-run 计划）。
add_executable(system_ui_test tests/system_ui_test.cpp)
target_link_libraries(system_ui_test PRIVATE fns_kernel fns_platform_null)
fns_apply_warnings(system_ui_test)
add_test(NAME system_ui COMMAND system_ui_test)

# 文件对话框：选项校验、Runtime 转发与 null 平台的"不支持"回退。
add_executable(dialog_test tests/dialog_test.cpp)
target_link_libraries(dialog_test PRIVATE fns_kernel fns_platform_null)
fns_apply_warnings(dialog_test)
add_test(NAME dialog COMMAND dialog_test)

# 五项框架能力：求值回传、HTML/图片剪贴板、拖放路径、PDF 落盘、标准编辑菜单。
add_executable(clipboard_rich_test tests/clipboard_rich_test.cpp)
target_link_libraries(clipboard_rich_test PRIVATE fns_kernel fns_platform_null)
fns_apply_warnings(clipboard_rich_test)
add_test(NAME clipboard_rich COMMAND clipboard_rich_test)

add_executable(webview_eval_test tests/webview_eval_test.cpp)
target_link_libraries(webview_eval_test PRIVATE fns_kernel fns_platform_null)
fns_apply_warnings(webview_eval_test)
add_test(NAME webview_eval COMMAND webview_eval_test)

add_executable(file_drop_test tests/file_drop_test.cpp)
target_link_libraries(file_drop_test PRIVATE fns_kernel fns_platform_null)
fns_apply_warnings(file_drop_test)
add_test(NAME file_drop COMMAND file_drop_test)

add_executable(pdf_export_test tests/pdf_export_test.cpp)
target_link_libraries(pdf_export_test PRIVATE fns_kernel fns_platform_null)
fns_apply_warnings(pdf_export_test)
add_test(NAME pdf_export COMMAND pdf_export_test)

add_executable(standard_edit_menu_test tests/standard_edit_menu_test.cpp)
target_link_libraries(standard_edit_menu_test PRIVATE fns_kernel fns_platform_null)
fns_apply_warnings(standard_edit_menu_test)
add_test(NAME standard_edit_menu COMMAND standard_edit_menu_test)

# 框架级退出拦截：找脏窗口 / 激活 / 确认 / force 重入；含空菜单装主菜单回归。
add_executable(quit_guard_test tests/quit_guard_test.cpp)
target_link_libraries(quit_guard_test PRIVATE fns_kernel fns_platform_null)
fns_apply_warnings(quit_guard_test)
add_test(NAME quit_guard COMMAND quit_guard_test)

if(UNIX AND NOT APPLE AND TARGET fns_platform_x11 AND WEBKITGTK_FOUND AND FNS_WEBKIT_UMBRELLA_HEADER)
    add_executable(linux_session_removed_test tests/linux_session_removed_test.cpp)
    target_include_directories(linux_session_removed_test PRIVATE ${CMAKE_CURRENT_SOURCE_DIR})
    target_link_libraries(linux_session_removed_test PRIVATE fns_platform_x11)
    fns_apply_warnings(linux_session_removed_test)
    add_test(NAME linux_session_removed COMMAND linux_session_removed_test)

    # GTK 槽位失效回归（对齐 cocoa windowWillClose / win32 WM_DESTROY）：
    # 真实销毁恰回调一次、悬置期间不回调、析构静默。无 X 显示返回 77 跳过。
    add_executable(gtk_window_lifetime_test tests/gtk_window_lifetime_test.cpp)
    target_include_directories(gtk_window_lifetime_test PRIVATE
        ${CMAKE_CURRENT_SOURCE_DIR} ${CMAKE_CURRENT_SOURCE_DIR}/src/platform/linux
        ${CMAKE_BINARY_DIR}/generated ${WEBKITGTK_INCLUDE_DIRS})
    target_link_libraries(gtk_window_lifetime_test PRIVATE fns_platform_x11)
    fns_apply_warnings(gtk_window_lifetime_test)
    add_test(NAME gtk_window_lifetime COMMAND gtk_window_lifetime_test)
    set_tests_properties(gtk_window_lifetime PROPERTIES SKIP_RETURN_CODE 77 TIMEOUT 60)

    # 平台级末窗判据（狗粮 #21，x11gtk 半）：idle 驱动真实销毁序；
    # 无 X 显示返回 77 跳过（真机档 Debian13 实跑）。
    add_executable(gtk_platform_lifetime_test tests/gtk_platform_lifetime_test.cpp)
    target_include_directories(gtk_platform_lifetime_test PRIVATE
        ${CMAKE_CURRENT_SOURCE_DIR} ${CMAKE_CURRENT_SOURCE_DIR}/src/platform/linux
        ${CMAKE_BINARY_DIR}/generated ${WEBKITGTK_INCLUDE_DIRS})
    target_link_libraries(gtk_platform_lifetime_test PRIVATE fns_kernel fns_platform_x11)
    fns_apply_warnings(gtk_platform_lifetime_test)
    add_test(NAME gtk_platform_lifetime COMMAND gtk_platform_lifetime_test)
    set_tests_properties(gtk_platform_lifetime PROPERTIES SKIP_RETURN_CODE 77 TIMEOUT 60)
endif()

if(APPLE)
    # macOS 真机坑回归：空菜单仍装主菜单（Cmd+Q）+ 进程级拦截状态跨 delegate。
    add_executable(cocoa_quit_guard_test tests/cocoa_quit_guard_test.mm)
    target_include_directories(cocoa_quit_guard_test PRIVATE src/platform/macos)
    target_link_libraries(cocoa_quit_guard_test PRIVATE fns_kernel fns_platform_cocoa)
    fns_apply_warnings(cocoa_quit_guard_test)
    add_test(NAME cocoa_quit_guard COMMAND cocoa_quit_guard_test)

    # 窗口所有权：关于窗关闭后 terminate，Runtime 在 exit 阶段再次析构不得崩。
    add_executable(cocoa_window_lifetime_test tests/cocoa_window_lifetime_test.mm)
    target_compile_options(cocoa_window_lifetime_test PRIVATE -fobjc-arc)
    target_link_libraries(cocoa_window_lifetime_test PRIVATE fns_kernel fns_platform_cocoa)
    fns_apply_warnings(cocoa_window_lifetime_test)
    add_test(NAME cocoa_window_lifetime COMMAND cocoa_window_lifetime_test)

    # quit 线程限定 mac 固化档（狗粮 #22）：run 已起时非主线程 quit 必须退出
    # NSApp 循环且不销毁窗（装配期 quit 另见设计稿 12-05 实测段，修法待裁）。
    add_executable(cocoa_quit_threading_test tests/cocoa_quit_threading_test.mm)
    target_compile_options(cocoa_quit_threading_test PRIVATE -fobjc-arc)
    target_link_libraries(cocoa_quit_threading_test PRIVATE fns_kernel fns_platform_cocoa)
    fns_apply_warnings(cocoa_quit_threading_test)
    add_test(NAME cocoa_quit_threading COMMAND cocoa_quit_threading_test)
    set_tests_properties(cocoa_quit_threading PROPERTIES TIMEOUT 60)

    # 全局快捷键真触试（#8 WP1）：CGEventTap + HID 自注入；无辅助功能权限
    # 返回 77 跳过（真机授予后为验收档）。
    add_executable(hotkey_cocoa_tap_test tests/hotkey_cocoa_tap_test.mm)
    target_link_libraries(hotkey_cocoa_tap_test PRIVATE fns_kernel fns_platform_cocoa)
    fns_apply_warnings(hotkey_cocoa_tap_test)
    add_test(NAME hotkey_cocoa_tap COMMAND hotkey_cocoa_tap_test)
    set_tests_properties(hotkey_cocoa_tap PROPERTIES SKIP_RETURN_CODE 77 TIMEOUT 60)
endif()

if(WIN32)
    # 用合成 IDataObject（CF_HDROP）驱动真实 Drop 路径，避免依赖人工拖拽。
    add_executable(win32_file_drop_test tests/win32_file_drop_test.cpp)
    target_include_directories(win32_file_drop_test PRIVATE src)
    target_link_libraries(win32_file_drop_test PRIVATE fns_kernel ole32 shell32)
    fns_apply_warnings(win32_file_drop_test)
    add_test(NAME win32_file_drop COMMAND win32_file_drop_test)

    # 关闭拦截：真实 WM_CLOSE 消息驱动悬置/放行语义；纯消息机制，
    # 无交互桌面（会话 0）可跑，不带 gui 标签。
    add_executable(win32_close_guard_test tests/win32_close_guard_test.cpp)
    target_include_directories(win32_close_guard_test PRIVATE src)
    target_link_libraries(win32_close_guard_test PRIVATE fns_kernel fns_platform)
    fns_apply_warnings(win32_close_guard_test)
    add_test(NAME win32_close_guard COMMAND win32_close_guard_test)

    # 窗口生命周期（狗粮 #21）：关闭副窗不杀主循环，末窗销毁才 run 返回；
    # exit_on_last_window_closed=false 时销毁全部窗仍存活、显式 quit 收口。
    add_executable(win32_window_lifetime_test tests/win32_window_lifetime_test.cpp)
    target_link_libraries(win32_window_lifetime_test PRIVATE fns_kernel fns_platform)
    fns_apply_warnings(win32_window_lifetime_test)
    add_test(NAME win32_window_lifetime COMMAND win32_window_lifetime_test)
    set_tests_properties(win32_window_lifetime PROPERTIES TIMEOUT 60)

    # quit 线程限定（狗粮 #22）：非 UI 线程 quit 必须退出主循环（旧缺陷＝永挂，
    # 超时判红）；装配期置旗 run 直返；quit 不销毁窗。
    add_executable(win32_quit_threading_test tests/win32_quit_threading_test.cpp)
    target_link_libraries(win32_quit_threading_test PRIVATE fns_kernel fns_platform)
    fns_apply_warnings(win32_quit_threading_test)
    add_test(NAME win32_quit_threading COMMAND win32_quit_threading_test)
    set_tests_properties(win32_quit_threading PROPERTIES TIMEOUT 60)

    add_executable(win32_file_drop_integration_test
        tests/win32_file_drop_integration_test.cpp)
    target_link_libraries(win32_file_drop_integration_test PRIVATE fns_kernel fns_platform)
    fns_apply_warnings(win32_file_drop_integration_test)
endif()

add_executable(file_association_test tests/file_association_test.cpp)
target_link_libraries(file_association_test PRIVATE fns_kernel)
fns_apply_warnings(file_association_test)
add_test(NAME file_association COMMAND file_association_test)

# 深链接协议注册：校验、三平台计划与 dry-run（不修改系统状态）。
add_executable(protocol_registration_test tests/protocol_registration_test.cpp)
target_link_libraries(protocol_registration_test PRIVATE fns_kernel)
fns_apply_warnings(protocol_registration_test)
add_test(NAME protocol_registration COMMAND protocol_registration_test)

add_executable(secret_store_test tests/secret_store_test.cpp)
target_link_libraries(secret_store_test PRIVATE fns_kernel fns_platform_null)
fns_apply_warnings(secret_store_test)
add_test(NAME secret_store COMMAND secret_store_test)

add_executable(dev_metrics_panel_test tests/dev_metrics_panel_test.cpp)
target_link_libraries(dev_metrics_panel_test PRIVATE fns_kernel fns_platform_null)
fns_apply_warnings(dev_metrics_panel_test)
add_test(NAME dev_metrics_panel COMMAND dev_metrics_panel_test)

add_executable(generated_registry_test tests/generated_registry_test.cpp)
target_link_libraries(generated_registry_test PRIVATE fns_kernel fns_generated_demo)
fns_apply_warnings(generated_registry_test)
add_test(NAME generated_registry COMMAND generated_registry_test)

# 资源回收回归：IPC 请求表、同名串行队列，以及 Windows 窗口/菜单栏句柄生命周期。
add_executable(resource_leak_test tests/resource_leak_test.cpp)
target_link_libraries(resource_leak_test PRIVATE fns_kernel fns_platform)
fns_apply_warnings(resource_leak_test)
add_test(NAME resource_leak COMMAND resource_leak_test)

# ---------- 端到端测试：真实 WebView / IPC / app:// ----------
# 三平台构建，CTest 以 e2e_* 名称纳入 CI；Linux 无显示时用 xvfb-run 包裹。
# Windows 无交互桌面（SSH/服务会话）时 WebView2 必然创建控制器失败，由 e2e_guard 统一跳过。
add_executable(webview_smoke examples/webview_smoke/main.cpp)
target_link_libraries(webview_smoke PRIVATE fns_kernel fns_platform)
fns_apply_warnings(webview_smoke)

add_executable(ipc_smoke examples/ipc_smoke/main.cpp)
target_link_libraries(ipc_smoke PRIVATE fns_kernel fns_platform)
fns_apply_warnings(ipc_smoke)

add_executable(generated_smoke examples/generated_smoke/main.cpp)
target_link_libraries(generated_smoke PRIVATE fns_kernel fns_generated_demo fns_platform)
fns_apply_warnings(generated_smoke)

add_executable(asset_smoke examples/asset_smoke/main.cpp)
target_link_libraries(asset_smoke PRIVATE fns_kernel fns_platform)
fns_apply_warnings(asset_smoke)

add_executable(session_end_smoke examples/session_end_smoke/main.cpp)
target_link_libraries(session_end_smoke PRIVATE fns_kernel fns_platform)
fns_apply_warnings(session_end_smoke)

add_executable(multi_window_smoke examples/multi_window_smoke/main.cpp)
target_link_libraries(multi_window_smoke PRIVATE fns_kernel fns_platform)
fns_apply_warnings(multi_window_smoke)

add_executable(directory_smoke examples/directory_smoke/main.cpp)
target_link_libraries(directory_smoke PRIVATE fns_kernel fns_platform)
fns_apply_warnings(directory_smoke)

# 并发回归启动器：纯进程编排，不链接框架库。
add_executable(directory_smoke_concurrent examples/directory_smoke/concurrent_main.cpp)
fns_apply_warnings(directory_smoke_concurrent)

add_executable(not_found_smoke examples/not_found_smoke/main.cpp)
target_link_libraries(not_found_smoke PRIVATE fns_kernel fns_platform)
fns_apply_warnings(not_found_smoke)

add_executable(async_ipc_smoke examples/async_ipc_smoke/main.cpp)
target_link_libraries(async_ipc_smoke PRIVATE fns_kernel fns_platform)
fns_apply_warnings(async_ipc_smoke)

# #8 真机验收驱动程序（hotkey/autostart/state/frameless/focus/instance/instance-page
# 七模式；common.h＋modes_*.cpp 结构性分文件保持 500 行闸门内）。
# 刻意不注册 ctest：真机档由剧本注入＋探针对拍，证据落 docs/evidence/。
add_executable(system_showcase
               examples/system_showcase/main.cpp
               examples/system_showcase/modes_system.cpp
               examples/system_showcase/modes_window.cpp
               examples/system_showcase/modes_forward.cpp)
target_link_libraries(system_showcase PRIVATE fns_kernel fns_platform)
fns_apply_warnings(system_showcase)

if(FENESTRA_ENABLE_UPDATER_BACK)
    add_executable(update_smoke examples/update_smoke/main.cpp)
    target_link_libraries(update_smoke PRIVATE fns_kernel fns_platform fns_updater_back)
    fns_apply_warnings(update_smoke)
endif()

if(WIN32)
    foreach(target webview_smoke ipc_smoke generated_smoke asset_smoke session_end_smoke
                   multi_window_smoke directory_smoke not_found_smoke async_ipc_smoke
                   system_showcase)
        fns_copy_webview2_loader(${target})
    endforeach()
    if(FENESTRA_ENABLE_UPDATER_BACK)
        fns_copy_webview2_loader(update_smoke)
    endif()
endif()

# Linux 无 DISPLAY 时用 Xvfb 提供虚拟显示；未安装时直接运行（本地桌面环境）。
find_program(FNS_XVFB_RUN NAMES xvfb-run)
set(FNS_E2E_LAUNCHER "")
if(UNIX AND NOT APPLE AND FNS_XVFB_RUN)
    set(FNS_E2E_LAUNCHER ${FNS_XVFB_RUN} -a)
endif()

# Windows：检测不到交互桌面时返回 77 并输出原因，CTest 记为 Skipped，
# 避免 SSH 验证被一批必然失败的 GUI 测试淹没。
if(WIN32)
    add_executable(e2e_guard tools/e2e_guard/main.cpp)
    target_link_libraries(e2e_guard PRIVATE wtsapi32)
    fns_apply_warnings(e2e_guard)
    set(FNS_E2E_LAUNCHER $<TARGET_FILE:e2e_guard>)
    # 计划任务环境的 PATH 可能不含 WindowsPowerShell，这里固定绝对路径。
    find_program(FNS_POWERSHELL_EXE NAMES powershell.exe
        HINTS "C:/Windows/System32/WindowsPowerShell/v1.0")
    if(NOT FNS_POWERSHELL_EXE)
        # CI 的 Configure 阶段 PATH 同样可能不含该目录（已实测触发），
        # 兜底固定绝对路径：guard 用 _wspawnvp 转发，裸名依赖子进程
        # PATH 解析，errno=2 不可靠。
        set(FNS_POWERSHELL_EXE "C:/Windows/System32/WindowsPowerShell/v1.0/powershell.exe")
    endif()
endif()

# 需要真实 WebView2 与可交互桌面，同样经 e2e_guard 包裹：SSH/服务等无桌面
# 会话里直接返回 77，CTest 记为 Skipped，不会白等到超时。
if(WIN32)
    add_test(NAME win32_file_drop_integration
             COMMAND ${FNS_E2E_LAUNCHER} $<TARGET_FILE:win32_file_drop_integration_test>)
    set_tests_properties(win32_file_drop_integration PROPERTIES
        SKIP_RETURN_CODE 77 TIMEOUT 60 RUN_SERIAL TRUE LABELS gui)
endif()

function(fns_add_e2e_test name target)
    add_test(NAME e2e_${name} COMMAND ${FNS_E2E_LAUNCHER} $<TARGET_FILE:${target}>)
    # 端到端测试固定严格 CSP，防止开发态宽松策略泄漏到生产路径。
    set(e2e_environment "FNS_STRICT_CSP=1")
    if(UNIX AND NOT APPLE)
        # 无 GPU 的 CI 环境关闭 WebKitGTK 合成与 dmabuf 渲染。
        list(APPEND e2e_environment
            "WEBKIT_DISABLE_COMPOSITING_MODE=1"
            "WEBKIT_DISABLE_DMABUF_RENDERER=1")
    endif()
    set_tests_properties(e2e_${name} PROPERTIES
        TIMEOUT 120 ENVIRONMENT "${e2e_environment}" LABELS "e2e;gui")
    if(WIN32)
        # e2e_guard 以 77 表示无桌面跳过。
        set_property(TEST e2e_${name} PROPERTY SKIP_RETURN_CODE 77)
    endif()
endfunction()

fns_add_e2e_test(webview webview_smoke)
fns_add_e2e_test(ipc ipc_smoke)
fns_add_e2e_test(generated generated_smoke)
fns_add_e2e_test(asset asset_smoke)
fns_add_e2e_test(multi_window multi_window_smoke)
fns_add_e2e_test(directory directory_smoke)

# directory_smoke 并发回归（狗粮复盘：多实例互删固定临时目录）。只进 e2e
# 组不进 gui；Windows 沿用 e2e_guard 的无桌面跳过（77）约定。
if(FNS_E2E_LAUNCHER)
    add_test(NAME e2e_directory_concurrent
             COMMAND directory_smoke_concurrent ${FNS_E2E_LAUNCHER}
                     $<TARGET_FILE:directory_smoke>)
else()
    add_test(NAME e2e_directory_concurrent
             COMMAND directory_smoke_concurrent $<TARGET_FILE:directory_smoke>)
endif()
set_tests_properties(e2e_directory_concurrent PROPERTIES TIMEOUT 180 LABELS "e2e")
if(WIN32)
    set_property(TEST e2e_directory_concurrent PROPERTY SKIP_RETURN_CODE 77)
endif()

fns_add_e2e_test(not_found not_found_smoke)
fns_add_e2e_test(async_ipc async_ipc_smoke)
if(FENESTRA_ENABLE_UPDATER_BACK)
    fns_add_e2e_test(update_back update_smoke)
endif()

# ---- #11 WP-B showcase：剪贴板历史（docs/catchup-showcase.md） ----
# 简单工具型示教应用：命令＋事件推送＋窗口状态持久化＋历史落盘。
# 三平台构建；--e2e 页面内剧本自驱（结构定序，零固定 sleep）。
# 需要传参，不走 fns_add_e2e_test，手工登记（属性与该函数逐字同形）。
add_executable(showcase_clipboard
               examples/showcase_clipboard/main.cpp
               examples/showcase_clipboard/commands.cpp)
target_link_libraries(showcase_clipboard PRIVATE fns_kernel fns_platform)
fns_apply_warnings(showcase_clipboard)
if(WIN32)
    fns_copy_webview2_loader(showcase_clipboard)
endif()

set(sc_e2e_env "FNS_STRICT_CSP=1")
if(UNIX AND NOT APPLE)
    list(APPEND sc_e2e_env "WEBKIT_DISABLE_COMPOSITING_MODE=1" "WEBKIT_DISABLE_DMABUF_RENDERER=1")
endif()
add_test(NAME e2e_showcase_clipboard
         COMMAND ${FNS_E2E_LAUNCHER} $<TARGET_FILE:showcase_clipboard> --e2e
                 --state ${CMAKE_CURRENT_BINARY_DIR}/showcase-clipboard-e2e)
set_tests_properties(e2e_showcase_clipboard PROPERTIES
    TIMEOUT 90 ENVIRONMENT "${sc_e2e_env}" LABELS "e2e;gui")
if(WIN32)
    set_property(TEST e2e_showcase_clipboard PROPERTY SKIP_RETURN_CODE 77)
endif()

# ---- #11 WP-C showcase：mini 编辑器（docs/catchup-showcase.md） ----
# 文档型示教应用：file.opened（含启动期 pending 队列补齐）＋内置 fs roots＋
# 对话框同形逐文件临时放行＋编辑置脏/同步保存＋quit_guard 接线（headless）。
# 同 WP-B：需要传参（含启动文档位置参数，Linux/Windows 面驱动冷启动队列），
# 不走 fns_add_e2e_test，手工登记（属性与该函数逐字同形）。
add_executable(showcase_editor
               examples/showcase_editor/main.cpp
               examples/showcase_editor/commands.cpp)
target_link_libraries(showcase_editor PRIVATE fns_kernel fns_platform)
fns_apply_warnings(showcase_editor)
if(WIN32)
    fns_copy_webview2_loader(showcase_editor)
endif()

set(se_e2e_env "FNS_STRICT_CSP=1")
if(UNIX AND NOT APPLE)
    list(APPEND se_e2e_env "WEBKIT_DISABLE_COMPOSITING_MODE=1" "WEBKIT_DISABLE_DMABUF_RENDERER=1")
endif()
add_test(NAME e2e_showcase_editor
         COMMAND ${FNS_E2E_LAUNCHER} $<TARGET_FILE:showcase_editor> --e2e
                 --state ${CMAKE_CURRENT_BINARY_DIR}/showcase-editor-e2e
                 ${CMAKE_CURRENT_BINARY_DIR}/showcase-editor-e2e/doc/startup.md)
set_tests_properties(e2e_showcase_editor PROPERTIES
    TIMEOUT 90 ENVIRONMENT "${se_e2e_env}" LABELS "e2e;gui")
if(WIN32)
    set_property(TEST e2e_showcase_editor PROPERTY SKIP_RETURN_CODE 77)
endif()

# 里程碑 1 人工验收样例与系统集成样例依赖 Windows 桌面能力，保持仅 Windows 构建。
if(WIN32)
    add_executable(hello_window examples/hello_window/main.cpp)
    target_link_libraries(hello_window PRIVATE fns_kernel fns_platform)
    fns_apply_warnings(hello_window)
    fns_copy_webview2_loader(hello_window)

    add_executable(system_smoke examples/system_smoke/main.cpp)
    target_link_libraries(system_smoke PRIVATE fns_kernel fns_platform)
    fns_apply_warnings(system_smoke)
    fns_copy_webview2_loader(system_smoke)

    # 资源泄漏探针：句柄/GDI/USER/内存曲线，供本地核对与回归排查。
    # cmds 模式（#9 WP4）复用共用环回 HTTP 服务桩（Winsock）。
    add_executable(leak_probe
        examples/leak_probe/main.cpp
        tests/support/local_http_server.cpp)
    target_include_directories(leak_probe PRIVATE tests/support)
    target_link_libraries(leak_probe PRIVATE fns_kernel fns_platform psapi ws2_32)
    fns_apply_warnings(leak_probe)
    fns_copy_webview2_loader(leak_probe)

    # 真机验收：独立进程内的单实例转发、崩溃恢复、UIA 无障碍与异步 IPC。
    add_executable(fenestra_acceptance
        examples/acceptance/main.cpp
        examples/acceptance/support.cpp
        examples/acceptance/uia_probe_win32.cpp)
    target_link_libraries(fenestra_acceptance PRIVATE fns_kernel fns_platform uiautomationcore)
    # UIAutomation 的 MIDL 头在 /permissive- 下会重复定义接口，这里只保留 /W4 /WX。
    target_compile_options(fenestra_acceptance PRIVATE /W4 /WX)
    fns_copy_webview2_loader(fenestra_acceptance)

    option(FENESTRA_ENABLE_ACCEPTANCE_TESTS
        "Run the Windows real-process acceptance harness in CTest" ON)
    if(FENESTRA_ENABLE_ACCEPTANCE_TESTS)
        add_test(NAME e2e_acceptance_windows
            COMMAND ${FNS_E2E_LAUNCHER} ${FNS_POWERSHELL_EXE}
                -NoProfile -ExecutionPolicy Bypass -File
                ${CMAKE_CURRENT_SOURCE_DIR}/scripts/acceptance_windows.ps1
                -Exe $<TARGET_FILE:fenestra_acceptance>
                -OutDir ${CMAKE_CURRENT_BINARY_DIR}/acceptance-out)
        set_tests_properties(e2e_acceptance_windows PROPERTIES
            TIMEOUT 240 LABELS "e2e;gui" SKIP_RETURN_CODE 77)
    endif()

    # 回归：反复重建 WebView 后句柄与私有字节不得持续增长（含浏览器进程复用）。
    add_test(NAME e2e_webview_leak
        COMMAND ${FNS_E2E_LAUNCHER} $<TARGET_FILE:leak_probe> recreate 16)
    set_tests_properties(e2e_webview_leak PROPERTIES
        TIMEOUT 240 ENVIRONMENT "FNS_STRICT_CSP=1" LABELS "e2e;gui" SKIP_RETURN_CODE 77)

    # 回归（#9 WP4）：shell.execute/spawn/kill＋http.fetch 混合循环后，子进程数、
    # 内核句柄与私有字节回稳态（纯进程面，不建窗口）。
    add_test(NAME e2e_cmd_plane_leak
        COMMAND ${FNS_E2E_LAUNCHER} $<TARGET_FILE:leak_probe> cmds 20)
    set_tests_properties(e2e_cmd_plane_leak PROPERTIES
        TIMEOUT 240 LABELS "e2e" SKIP_RETURN_CODE 77)
endif()
endif()

# ---------- 长跑探针（#12 长跑半边，默认关闭） ----------
# 本段为 soak 车道新增的唯一连续块（跨车道冲突点，hunk 已交回主会话）。
# 默认 OFF：主流水线既不编译也不注册这些用例——新增门一律不得拦截主流水线。
# 判定与阈值真源＝examples/soak_probe/verdict.cpp（门限口径对齐 examples/leak_probe
# 与 scripts/bench_history.py）；归档面＝scripts/soak_history.py。
# 实跑纪律：本机 ≥2h 档必须独占机器窗口，与任何 ctest／perf／体积读数串行，
# 且使用独立 build 目录（build-soak），故此处用例全部 RUN_SERIAL。
option(FENESTRA_ENABLE_SOAK
    "Build the soak_probe long-run harness (needs an exclusive machine window for the >=2h run)" OFF)
if(FENESTRA_ENABLE_SOAK)
    add_executable(soak_probe
        examples/soak_probe/main.cpp
        examples/soak_probe/cli.cpp
        examples/soak_probe/round.cpp
        examples/soak_probe/planes.cpp
        examples/soak_probe/fixtures.cpp
        examples/soak_probe/sample.cpp
        examples/soak_probe/verdict.cpp
        examples/soak_probe/mutation.cpp)
    if(APPLE)
        # 宿主档把进程降为 accessory，长跑期间不抢前台焦点。
        target_sources(soak_probe PRIVATE examples/soak_probe/appkit_host.mm)
    endif()
    target_include_directories(soak_probe PRIVATE examples/soak_probe)
    # 观测只走 include/fns/** 公开 API：链当前平台真实后端＋null 后端（--platform null
    # 档，无显示依赖）；kernel 由两者 PUBLIC 传递引入，不重复列（否则 ld 报重复库）。
    target_link_libraries(soak_probe PRIVATE fns_platform fns_platform_null)
    if(WIN32)
        target_link_libraries(soak_probe PRIVATE psapi)
        fns_copy_webview2_loader(soak_probe)
    endif()
    # 僵尸通道的变异锚需要显式开闸：与产品 spawn_detached 的双 fork 回收相反，
    # 只在本探针里造残留（未开时 mutate_supported 报「不可判定」而非假绿）。
    target_compile_definitions(soak_probe PRIVATE FNS_SOAK_DEBUG_ZOMBIE)
    fns_apply_warnings(soak_probe)

    if(FENESTRA_BUILD_TESTS)
        set(fns_soak_env "FNS_STRICT_CSP=1")
        if(UNIX AND NOT APPLE)
            list(APPEND fns_soak_env
                "WEBKIT_DISABLE_COMPOSITING_MODE=1"
                "WEBKIT_DISABLE_DMABUF_RENDERER=1")
        endif()

        # 短档（无显示依赖）：验曲线通道可读、判定可落地、拆除面回落。
        # 20 轮×1s，暖机 4 → 判定样本 16 ≥ min-samples 12。
        add_test(NAME soak_gate_null
            COMMAND soak_probe --platform null --duration 20 --interval 1
                    --label gate-null --churn-windows 2)
        set_tests_properties(soak_gate_null PROPERTIES
            TIMEOUT 600 RUN_SERIAL TRUE ENVIRONMENT "${fns_soak_env}" LABELS "soak;e2e")

        # 短档（宿主后端）：真窗口建销＋WebView 拆除面只在宿主档可判定。
        # Windows 无桌面会话经 e2e_guard 退 77＝Skipped，跳过绝不记作通过。
        add_test(NAME soak_gate_host
            COMMAND ${FNS_E2E_LAUNCHER} soak_probe --platform host --duration 90 --interval 5
                    --label gate-host --churn-windows 1)
        set_tests_properties(soak_gate_host PROPERTIES
            TIMEOUT 600 RUN_SERIAL TRUE ENVIRONMENT "${fns_soak_env}" LABELS "soak;e2e;gui")
        if(WIN32)
            set_property(TEST soak_gate_host PROPERTY SKIP_RETURN_CODE 77)
        endif()

        # 变异锚（判据「阈值判定逻辑有变异锚：人为制造单调增长时必红」）：
        # 锚未抓住时探针退 5，用例红。门限沿用默认值，证明出厂判定本身能抓。
        add_test(NAME soak_anchor_rss
            COMMAND soak_probe --platform null --duration 20 --interval 1
                    --anchor rss --label anchor-rss)
        add_test(NAME soak_anchor_slot
            COMMAND soak_probe --platform null --duration 20 --interval 1
                    --anchor slot --label anchor-slot)
        # POSIX 无 Win32 句柄表：该锚在 posix 侧退化为线程通道（同形状可判定面），
        # 探针内部已按平台注明，故两平台都注册。
        add_test(NAME soak_anchor_handle
            COMMAND soak_probe --platform null --duration 20 --interval 1
                    --anchor handle --label anchor-handle)
        set_tests_properties(soak_anchor_rss soak_anchor_slot soak_anchor_handle PROPERTIES
            TIMEOUT 600 RUN_SERIAL TRUE LABELS "soak")

        if(NOT WIN32)
            # fd 与 zombie 两个面 Win32 本就没有取值面（NA），注册了只会得到「不可判定」。
            add_test(NAME soak_anchor_fd
                COMMAND soak_probe --platform null --duration 20 --interval 1
                        --anchor fd --label anchor-fd)
            add_test(NAME soak_anchor_zombie
                COMMAND soak_probe --platform null --duration 20 --interval 1
                        --anchor zombie --label anchor-zombie)
            set_tests_properties(soak_anchor_fd soak_anchor_zombie PROPERTIES
                TIMEOUT 600 RUN_SERIAL TRUE LABELS "soak")
        endif()
    endif()
endif()

# ---------- 安装与打包 ----------
# 默认生成安装规则；CPack 产物按平台选择可用生成器：
# Windows -> ZIP（可选 WIX/MSI），macOS -> TGZ + DragNDrop(DMG)，Linux -> TGZ（可选 DEB）。
option(FENESTRA_ENABLE_INSTALL "Generate install and packaging rules" ON)
option(FENESTRA_ENABLE_MSI "Also build a WiX MSI package on Windows" OFF)
option(FENESTRA_ENABLE_DEB "Also build a DEB package on Linux" OFF)
option(FENESTRA_ENABLE_APPIMAGE "Add an 'appimage' target using linuxdeploy" OFF)

# AppImage 依赖外部 linuxdeploy 工具链；配置期找到才生成目标。
if(UNIX AND NOT APPLE AND FENESTRA_ENABLE_APPIMAGE)
    find_program(FNS_LINUXDEPLOY NAMES linuxdeploy HINTS ENV LINUXDEPLOY_DIR)
    if(NOT FNS_LINUXDEPLOY)
        message(WARNING "FENESTRA_ENABLE_APPIMAGE: linuxdeploy not found; target disabled")
    else()
        # APPIMAGE_EXTRACT_AND_RUN 让 linuxdeploy 自身无需 FUSE 即可运行，
        # 便于容器/无 libfuse2 的发行版直接打包。
        add_custom_target(appimage
            COMMAND ${CMAKE_COMMAND} -E env
                LINUXDEPLOY=${FNS_LINUXDEPLOY}
                APPIMAGE_EXTRACT_AND_RUN=1
                bash ${CMAKE_CURRENT_SOURCE_DIR}/scripts/package_appimage.sh
                --binary $<TARGET_FILE:fns_cli>
                --name Fenestra
                --icon ${CMAKE_CURRENT_SOURCE_DIR}/assets/fenestra.png
                --terminal
                --output ${CMAKE_BINARY_DIR}
            DEPENDS fns_cli ${CMAKE_CURRENT_SOURCE_DIR}/assets/fenestra.png
            COMMENT "Packaging AppImage via linuxdeploy")
    endif()
endif()

if(FENESTRA_ENABLE_INSTALL)
    include(GNUInstallDirs)

    install(TARGETS fns_cli RUNTIME DESTINATION ${CMAKE_INSTALL_BINDIR})
    # 插件宿主与主程序同一 bin 目录，便于按可执行文件相对路径查找。
    install(TARGETS fns_plugin_host RUNTIME DESTINATION ${CMAKE_INSTALL_BINDIR})
    if(TARGET fns-sign)
        install(TARGETS fns-sign RUNTIME DESTINATION ${CMAKE_INSTALL_BINDIR})
    endif()
    install(DIRECTORY include/ DESTINATION ${CMAKE_INSTALL_INCLUDEDIR})
    install(FILES LICENSE DESTINATION ${CMAKE_INSTALL_DOCDIR})
    if(WIN32)
        # WebView2Loader.dll 是运行时依赖，必须与可执行文件同目录安装。
        install(FILES ${FNS_WEBVIEW2_DIR}/bin/x64/WebView2Loader.dll
            DESTINATION ${CMAKE_INSTALL_BINDIR})
    endif()

    set(CPACK_PACKAGE_NAME "Fenestra")
    set(CPACK_PACKAGE_VENDOR "Fenestra")
    # 包内版本＝发布链注入项（release.yml 的 meta.outputs.version），缺省保持历史行为＝
    # 未注入时本地产物逐字节不变（#33：此前硬写导致包内顶层目录名恒 Fenestra-0.1.0-*）。
    set(FENESTRA_RELEASE_VERSION "0.1.0" CACHE STRING "Version stamped into CPack artifacts")
    set(CPACK_PACKAGE_VERSION "${FENESTRA_RELEASE_VERSION}")
    set(CPACK_PACKAGE_DESCRIPTION_SUMMARY "C++23 desktop application framework")
    set(CPACK_RESOURCE_FILE_LICENSE "${CMAKE_CURRENT_SOURCE_DIR}/LICENSE")
    set(CPACK_PACKAGE_INSTALL_DIRECTORY "Fenestra")

    if(WIN32)
        set(CPACK_GENERATOR "ZIP")
        if(FENESTRA_ENABLE_MSI)
            list(APPEND CPACK_GENERATOR "WIX")
            set(CPACK_WIX_UPGRADE_GUID "8B0C3C11-4C37-4E2E-9B3A-2E0C6D5B1A47")
        endif()
    elseif(APPLE)
        set(CPACK_GENERATOR "TGZ;DragNDrop")
        set(CPACK_DMG_VOLUME_NAME "Fenestra")
    else()
        set(CPACK_GENERATOR "TGZ")
        if(FENESTRA_ENABLE_DEB)
            # 可选 Debian 包：依赖 dpkg/CPackDeb，默认关闭以免影响常规打包。
            list(APPEND CPACK_GENERATOR "DEB")
            set(CPACK_DEBIAN_PACKAGE_MAINTAINER "Fenestra <dev@fenestra.local>")
            set(CPACK_DEBIAN_PACKAGE_SECTION "utils")
            set(CPACK_DEBIAN_FILE_NAME DEB-DEFAULT)
            set(CPACK_DEBIAN_PACKAGE_SHLIBDEPS ON)
        endif()
    endif()

    include(CPack)
endif()

