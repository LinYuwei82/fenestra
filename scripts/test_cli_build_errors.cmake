# 验证 fns build 失败时透出编译器错误上下文，而不是只报 "build failed"。
# 用法: cmake -DCLI=<fns 可执行文件> -DOUT=<临时目录> -P test_cli_build_errors.cmake

file(REMOVE_RECURSE "${OUT}")
file(MAKE_DIRECTORY "${OUT}/src")
file(MAKE_DIRECTORY "${OUT}/frontend")
file(WRITE "${OUT}/frontend/index.html" "<!doctype html><title>build failure</title>\n")
file(WRITE "${OUT}/CMakeLists.txt"
    "cmake_minimum_required(VERSION 3.28)\n"
    "project(build_failure LANGUAGES CXX)\n"
    "add_executable(build_failure src/main.cpp)\n")
file(WRITE "${OUT}/src/main.cpp" "int main() { return missing_compile_symbol; }\n")

execute_process(
    COMMAND "${CLI}" build --dir "${OUT}"
    RESULT_VARIABLE result
    OUTPUT_VARIABLE output
    ERROR_VARIABLE error)
if(result EQUAL 0)
    message(FATAL_ERROR "fns build must fail for a source file with a compile error")
endif()

string(CONCAT combined "${output}" "${error}")
string(TOLOWER "${combined}" lower)
if(NOT lower MATCHES "error")
    message(FATAL_ERROR "fns build swallowed the compiler error: ${combined}")
endif()
if(NOT lower MATCHES "main\\.cpp")
    message(FATAL_ERROR "fns build did not surface the failing source file: ${combined}")
endif()
if(NOT lower MATCHES "command failed")
    message(FATAL_ERROR "fns build did not report the failed command context: ${combined}")
endif()

file(REMOVE_RECURSE "${OUT}")
message(STATUS "CLI build error context verified")
