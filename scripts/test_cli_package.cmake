# 验证 fns package WP-C 判据面（#10 WP-C，docs/catchup-release-chain.md §6）：
# zip 直出、[release].targets 兜底、参数与前置拒绝、Q1 标灰、CPack 转发（正向仅 linux＋有 dpkg；
# 无配置/无工具＝带修复字段的红）。AppImage 正向＝真机轮（CI runner 无 linuxdeploy）。
# 用法: cmake -DCLI=<fns 可执行文件> -DOUT=<临时目录> -P test_cli_package.cmake
# 另：CPack DEB 正向用例需消费侧 CMakeLists 含 install()+include(CPack)——本脚本自带最小夹具。

file(REMOVE_RECURSE "${OUT}")
file(MAKE_DIRECTORY "${OUT}")

if(WIN32)
    set(EXE_SUFFIX ".exe")
else()
    set(EXE_SUFFIX "")
endif()

function(pack_run)
    cmake_parse_arguments(PR "EXPECT_ZERO" "NAME;EXPECT_CODE;OUT" "ARGS;ENVIRONMENT" ${ARGN})
    # execute_process 的 ENVIRONMENT＝CMake 4.4 新增（runner 3.28 不认）；同 test_cli_release
    # 手法：临时 set(ENV{})（子进程继承），跑完 unset 还原。
    foreach(kv IN LISTS PR_ENVIRONMENT)
        string(FIND "${kv}" "=" eq_pos)
        math(EXPR val_at "${eq_pos} + 1")
        string(SUBSTRING "${kv}" 0 ${eq_pos} env_k)
        string(SUBSTRING "${kv}" ${val_at} -1 env_v)
        set(ENV{${env_k}} "${env_v}")
    endforeach()
    # 捕获口径＝OUTPUT_FILE ＋ file(READ)：Windows 上 execute_process 的 OUTPUT_VARIABLE 会按
    # 系统 ANSI 码页转码（GBK 真机判例＝产品 UTF-8 中文标记恒不命中，0% 通过率与产品无关），
    # 经文件中转免转码＝码页无关。CI 判例见 test_cli_release 同名注释。
    file(WRITE "${OUT}/.cap-out" "")
    file(WRITE "${OUT}/.cap-err" "")
    execute_process(
        COMMAND "${CLI}" package ${PR_ARGS} --dir "${OUT}/${PR_NAME}"
        RESULT_VARIABLE result
        OUTPUT_FILE "${OUT}/.cap-out"
        ERROR_FILE "${OUT}/.cap-err")
    foreach(kv IN LISTS PR_ENVIRONMENT)
        string(FIND "${kv}" "=" eq_pos)
        string(SUBSTRING "${kv}" 0 ${eq_pos} env_k)
        unset(ENV{${env_k}})
    endforeach()
    file(READ "${OUT}/.cap-out" output)
    file(READ "${OUT}/.cap-err" error)
    set(all "${output}${error}")
    string(REPLACE "\n" " | " all "${all}")
    if(PR_EXPECT_ZERO)
        if(NOT result EQUAL 0)
            message(FATAL_ERROR "[${PR_NAME}] exit ${result} != 0: ${all}")
        endif()
    else()
        if(result EQUAL 0)
            message(FATAL_ERROR "[${PR_NAME}] expected failure but exit 0: ${all}")
        endif()
    endif()
    if(DEFINED PR_EXPECT_CODE AND NOT all MATCHES "${PR_EXPECT_CODE}")
        message(FATAL_ERROR "[${PR_NAME}] output lacks marker /${PR_EXPECT_CODE}/: ${all}")
    endif()
    set(${PR_OUT} "${all}" PARENT_SCOPE)
endfunction()

# 最小伪产物项目：fake exe＋[app] name/version。exe 落位＝fns package 的查找口径
# （Windows 多配置生成器＝build/Release/，单配置＝build/）；CI 判例＝只写 build/ 时
# win runner 报「可执行产物不存在」＝夹具路径错，非产品。
function(make_app dir_name app_name version)
    if(WIN32)
        set(app_dir "${OUT}/${dir_name}/build/Release")
    else()
        set(app_dir "${OUT}/${dir_name}/build")
    endif()
    file(MAKE_DIRECTORY "${app_dir}")
    file(WRITE "${OUT}/${dir_name}/Fenestra.toml"
        "[app]\nname = \"${app_name}\"\nversion = \"${version}\"\n")
    file(WRITE "${app_dir}/${app_name}${EXE_SUFFIX}" "fake-binary\n")
    file(CHMOD "${app_dir}/${app_name}${EXE_SUFFIX}"
        PERMISSIONS OWNER_READ OWNER_WRITE OWNER_EXECUTE GROUP_READ GROUP_EXECUTE
        WORLD_READ WORLD_EXECUTE)
endfunction()

# 1) zip 直出：命名＝<name>-<version>-<platform>-<arch>.zip，内含 exe 条目。
make_app(zproj zapp 1.2.3)
pack_run(NAME zproj EXPECT_ZERO ARGS --targets zip OUT z_out)
file(GLOB zips "${OUT}/zproj/dist/zapp-1.2.3-*.zip")
list(LENGTH zips nzip)
if(NOT nzip EQUAL 1)
    message(FATAL_ERROR "expect exactly one zip in dist, got ${nzip}: ${zips}")
endif()
execute_process(
    COMMAND "${CMAKE_COMMAND}" -E tar tf "${zips}"
    RESULT_VARIABLE tres OUTPUT_VARIABLE tlist)
if(NOT tres EQUAL 0 OR NOT tlist MATCHES "zapp")
    message(FATAL_ERROR "zip lacks exe entry: ${tlist}")
endif()

# 2) --targets 缺省时回读 [release].targets（同源解析链）。
file(WRITE "${OUT}/zproj/Fenestra.toml"
    "[app]\nname = \"zapp\"\nversion = \"1.2.3\"\n[release]\ntargets = [\"zip\"]\nchannel = \"stable\"\nsecret_key_ref = \"env:NOPE_PKG\"\npublic_key = \"0000000000000000000000000000000000000000000000000000000000000000\"\n")
pack_run(NAME zproj EXPECT_ZERO OUT rc_out)

# 3) 无 --targets 且缺 [release]＝红＋修复提示。
make_app(no_release norel 0.1.0)
file(WRITE "${OUT}/no_release/Fenestra.toml" "[app]\nname = \"norel\"\nversion = \"0.1.0\"\n")
pack_run(NAME no_release EXPECT_CODE "--targets" OUT nr_out)

# 4) 未知产物名＝exit 2 拒绝。
pack_run(NAME zproj EXPECT_CODE "未知产物" ARGS --targets msix OUT bn_out)

# 5) 先构建门禁：exe 缺失＝红且给修复字段。
file(MAKE_DIRECTORY "${OUT}/noexe/build")
file(WRITE "${OUT}/noexe/Fenestra.toml" "[app]\nname = \"ghost\"\n")
pack_run(NAME noexe EXPECT_CODE "fns build" ARGS --targets zip OUT ne_out)

# 6) Q1 跨平台标灰：dmg 在非 mac＝标灰跳过且 exit 0（不误报红）；mac＝正向产物＋hdiutil 校验。
if(NOT APPLE)
    pack_run(NAME zproj EXPECT_ZERO EXPECT_CODE "标灰跳过"
        ARGS --targets dmg OUT q1_out)
else()
    pack_run(NAME zproj EXPECT_ZERO ARGS --targets dmg OUT dmg_out)
    file(GLOB dmgs "${OUT}/zproj/dist/zapp-1.2.3.dmg")
    list(LENGTH dmgs ndmg)
    if(NOT ndmg EQUAL 1)
        message(FATAL_ERROR "expect one dmg in dist, got ${ndmg}: ${dmg_out}")
    endif()
    execute_process(COMMAND hdiutil verify "${dmgs}"
        RESULT_VARIABLE dver OUTPUT_QUIET ERROR_VARIABLE dver_err)
    if(NOT dver EQUAL 0)
        message(FATAL_ERROR "hdiutil verify failed: ${dver_err}")
    endif()
endif()

# 7) CPack 转发负例（本机构建但无 CPack 配置的项目）：红＋修复字段。
#    正例仅 linux（CI 有 dpkg；mac/win runner 无 NSIS/WIX 预装时红＝环境缺失非产品，留真机轮）。
file(WRITE "${OUT}/zproj/Fenestra.toml"
    "[app]\nname = \"zapp\"\nversion = \"1.2.3\"\n")
if(UNIX AND NOT APPLE)
    pack_run(NAME zproj EXPECT_CODE "CPack" ARGS --targets deb OUT cp_out)
    # 正向：带 CPack 配置的最小真项目。
    file(MAKE_DIRECTORY "${OUT}/cproj/src")
    file(WRITE "${OUT}/cproj/src/main.cpp" "int main() { return 0; }\n")
    file(WRITE "${OUT}/cproj/CMakeLists.txt"
        "cmake_minimum_required(VERSION 3.28)\n"
        "project(cproj VERSION 0.9.9 LANGUAGES CXX)\n"
        "add_executable(cproj src/main.cpp)\n"
        "install(TARGETS cproj RUNTIME DESTINATION bin)\n"
        "set(CPACK_GENERATOR \"DEB\")\n"
        "set(CPACK_DEBIAN_FILE_NAME DEB-DEFAULT)\n"
        "set(CPACK_PACKAGE_CONTACT \"fns-test@example.com\")\n"
        "set(CPACK_DEBIAN_PACKAGE_MAINTAINER \"fns-test <fns-test@example.com>\")\n"
        "include(CPack)\n")
    execute_process(COMMAND "${CMAKE_COMMAND}" -S "${OUT}/cproj" -B "${OUT}/cproj/build"
        RESULT_VARIABLE cres)
    if(NOT cres EQUAL 0)
        message(FATAL_ERROR "fixture cproj configure failed")
    endif()
    execute_process(COMMAND "${CMAKE_COMMAND}" --build "${OUT}/cproj/build")
    pack_run(NAME cproj EXPECT_ZERO ARGS --targets deb OUT cp2_out)
    file(GLOB debs "${OUT}/cproj/dist/*.deb")
    list(LENGTH debs ndeb)
    if(NOT ndeb GREATER 0)
        message(FATAL_ERROR "cpack forward produced no .deb in dist: ${cp2_out}")
    endif()
    # AppImage 负例：CI/本机无 linuxdeploy＝红且给修复字段（正向＝真机轮）。
    find_program(FNS_LINUXDEPLOY NAMES linuxdeploy)
    if(NOT FNS_LINUXDEPLOY)
        pack_run(NAME zproj EXPECT_CODE "linuxdeploy"
            ARGS --targets appimage OUT ai_out)
    endif()
endif()

message(STATUS "test_cli_package: all cases passed")
