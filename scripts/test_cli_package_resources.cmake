# 验证 fns build 的 [package] resources 落盘（#9 WP3）：[[package.resources]]
# 声明的构建产物拷进产物目录（$APPDIR 锚点）、POSIX 可执行位、可运行回环。
# 用法: cmake -DCLI=<fns 可执行文件> -DOUT=<临时项目目录> -P test_cli_package_resources.cmake

file(REMOVE_RECURSE "${OUT}")
file(MAKE_DIRECTORY "${OUT}/src")
file(MAKE_DIRECTORY "${OUT}/frontend")
file(WRITE "${OUT}/frontend/index.html" "<!doctype html><title>pkgres</title>\n")
file(WRITE "${OUT}/src/main.cpp" "int main() { return 0; }\n")
file(WRITE "${OUT}/src/echo.cpp"
    "#include <cstdio>\n"
    "int main(int argc, char** argv) {\n"
    "    std::printf(\"ping\");\n"
    "    for (int i = 1; i < argc; ++i) std::printf(\" %s\", argv[i]);\n"
    "    std::printf(\"\\n\");\n"
    "    return 0;\n"
    "}\n")
file(WRITE "${OUT}/CMakeLists.txt"
    "cmake_minimum_required(VERSION 3.28)\n"
    "project(pkgres_probe LANGUAGES CXX)\n"
    "add_executable(pkgres_probe src/main.cpp)\n"
    "add_executable(echo_sidecar src/echo.cpp)\n")

if(WIN32)
    set(SIDEAR_SRC "build/Release/echo_sidecar")
    set(EXE_SUFFIX ".exe")
else()
    set(SIDEAR_SRC "build/echo_sidecar")
    set(EXE_SUFFIX "")
endif()
file(WRITE "${OUT}/Fenestra.toml"
    "[package]\n"
    "name = \"pkgres_probe\"\n"
    "[[package.resources]]\n"
    "src = \"${SIDEAR_SRC}\"\n"
    "dest = \"bin/echo-cli\"\n")

execute_process(
    COMMAND "${CLI}" build --dir "${OUT}" --compress=none
    RESULT_VARIABLE result
    OUTPUT_VARIABLE output
    ERROR_VARIABLE error)
if(NOT result EQUAL 0)
    message(FATAL_ERROR "fns build with [package] resources must succeed: ${output}${error}")
endif()

if(WIN32)
    set(APP_DIR "${OUT}/build/Release")
else()
    set(APP_DIR "${OUT}/build")
endif()
set(COPIED "${APP_DIR}/bin/echo-cli${EXE_SUFFIX}")
if(NOT EXISTS "${COPIED}")
    message(FATAL_ERROR "package resource not copied to ${COPIED}")
endif()

if(NOT WIN32)
    # 可执行位（sidecar 语义核心）＋运行回环。
    execute_process(COMMAND sh -c "test -x '${COPIED}'" RESULT_VARIABLE xresult)
    if(NOT xresult EQUAL 0)
        message(FATAL_ERROR "copied sidecar lacks the executable bit: ${COPIED}")
    endif()
endif()
execute_process(
    COMMAND "${COPIED}" wp3
    RESULT_VARIABLE run_result
    OUTPUT_VARIABLE run_output)
if(NOT run_result EQUAL 0 OR NOT run_output MATCHES "ping wp3")
    message(FATAL_ERROR "copied sidecar did not run correctly: rc=${run_result} out=${run_output}")
endif()

# 非法声明必须终止构建（dest 逃逸＝fail-closed）。
file(WRITE "${OUT}/Fenestra.toml"
    "[package]\n"
    "name = \"pkgres_probe\"\n"
    "[[package.resources]]\n"
    "src = \"src/echo.cpp\"\n"
    "dest = \"../escape-cli\"\n")
execute_process(
    COMMAND "${CLI}" build --dir "${OUT}" --compress=none
    RESULT_VARIABLE bad_result
    OUTPUT_VARIABLE bad_output
    ERROR_VARIABLE bad_error)
if(bad_result EQUAL 0)
    message(FATAL_ERROR "fns build must reject escaping package resource dest")
endif()
if(NOT "${bad_output}${bad_error}" MATCHES "dest")
    message(FATAL_ERROR "rejection must name the offending field: ${bad_output}${bad_error}")
endif()

# 引号值＋行尾内联注释＝api.md §8 样例同词法形态（kernel e065073 判据同步）：
# 须按闭引号剥注释；旧「引号开头＝原样返回」会把 src/dest 连引号和注释一起当路径。
# 先删上轮落盘产物，让本块的存在性断言对旧实现必红（防 round-1 残留假绿）。
file(REMOVE "${COPIED}")
file(WRITE "${OUT}/Fenestra.toml"
    "[package]\n"
    "name = \"pkgres_probe\"\n"
    "[[package.resources]]\n"
    "src = \"${SIDEAR_SRC}\"   # quoted value, inline comment\n"
    "dest = \"bin/echo-cli\"   # same lexical shape as kernel rule\n")
execute_process(
    COMMAND "${CLI}" build --dir "${OUT}" --compress=none
    RESULT_VARIABLE qc_result
    OUTPUT_VARIABLE qc_output
    ERROR_VARIABLE qc_error)
if(NOT qc_result EQUAL 0)
    message(FATAL_ERROR "quoted+comment resource form must build: ${qc_output}${qc_error}")
endif()
if(NOT EXISTS "${COPIED}")
    message(FATAL_ERROR "quoted+comment dest must land at ${COPIED}")
endif()

# 非 ASCII dest 段（Win200 真机判例：narrow 串隐式构造 fs::path 走 ANSI 代码页，
# 中文→涓枃 双重编码落盘）：Win 下须经宽字符路径同名落盘；POSIX 下 UTF-8 字节即原生路径。
file(WRITE "${OUT}/Fenestra.toml"
    "[package]\n"
    "name = \"pkgres_probe\"\n"
    "[[package.resources]]\n"
    "src = \"${SIDEAR_SRC}\"\n"
    "dest = \"bin/side 中文/echo-cli\"\n")
execute_process(
    COMMAND "${CLI}" build --dir "${OUT}" --compress=none
    RESULT_VARIABLE utf_result
    OUTPUT_VARIABLE utf_output
    ERROR_VARIABLE utf_error)
if(NOT utf_result EQUAL 0)
    message(FATAL_ERROR "non-ASCII package resource dest must build: ${utf_output}${utf_error}")
endif()
set(UTF_COPIED "${APP_DIR}/bin/side 中文/echo-cli${EXE_SUFFIX}")
if(NOT EXISTS "${UTF_COPIED}")
    message(FATAL_ERROR "non-ASCII dest must land verbatim (Windows ANSI narrow-path regression): ${UTF_COPIED}")
endif()

file(REMOVE_RECURSE "${OUT}")
message(STATUS "CLI package resources verified")
