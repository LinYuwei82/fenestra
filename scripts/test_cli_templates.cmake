# 验证 fns init 的内置前端模板与未知模板错误路径。
# 用法: cmake -DCLI=<fns 可执行文件> -DOUT=<临时目录>
#       -DEXPECTED_CLIENT_VERSION=<major.minor.patch> -P test_cli_templates.cmake

file(REMOVE_RECURSE "${OUT}")

function(run_init name template)
    execute_process(
        COMMAND "${CLI}" init "${OUT}/${name}" --template "${template}"
        RESULT_VARIABLE result
        OUTPUT_VARIABLE output
        ERROR_VARIABLE error)
    if(NOT result EQUAL 0)
        message(FATAL_ERROR "fns init ${template} failed (${result}): ${output} ${error}")
    endif()
endfunction()

function(expect_files template)
    foreach(relative ${ARGN})
        if(NOT EXISTS "${OUT}/${template}/frontend/${relative}")
            message(FATAL_ERROR "${template} template missing frontend/${relative}")
        endif()
    endforeach()
    if(NOT EXISTS "${OUT}/${template}/src/main.cpp" OR NOT EXISTS "${OUT}/${template}/CMakeLists.txt")
        message(FATAL_ERROR "${template} template missing project skeleton")
    endif()
    # 所有模板（包括 plain）都必须声明生成绑定所需的客户端包。
    if(NOT EXISTS "${OUT}/${template}/frontend/package.json")
        message(FATAL_ERROR "${template} template missing frontend/package.json")
    endif()
    file(READ "${OUT}/${template}/frontend/package.json" package_json)
    if(NOT package_json MATCHES "\"@fenestra-js/client\": \"\\^${EXPECTED_CLIENT_VERSION}\"")
        message(FATAL_ERROR "${template} has wrong/missing @fenestra-js/client version: ${package_json}")
    endif()
    if(package_json MATCHES "@FNS_CLIENT_VERSION@")
        message(FATAL_ERROR "${template} left an unresolved client version placeholder")
    endif()
    # Windows 新工程必须显式接线 loader 复制与 GUI 子系统；链接 fns_platform
    # 不会自动完成这两件事。这里检查生成项目中的真实 CMake 文本。
    file(READ "${OUT}/${template}/CMakeLists.txt" project_cmake)
    string(FIND "${project_cmake}" "if(WIN32)" windows_block)
    string(FIND "${project_cmake}" "fns_copy_webview2_loader(${template})" loader_call)
    string(FIND "${project_cmake}" "fns_make_gui_app(${template})" gui_call)
    if(windows_block EQUAL -1 OR loader_call EQUAL -1 OR loader_call LESS windows_block)
        message(FATAL_ERROR "${template} missing Windows WebView2 loader copying")
    endif()
    if(gui_call EQUAL -1 OR gui_call LESS windows_block)
        message(FATAL_ERROR "${template} missing Windows GUI subsystem setup")
    endif()
    # 开箱即用的示例命令与生成物（所有模板共享）。
    foreach(relative src/commands.h src/commands.cpp generated/command_registry.gen.cpp
            frontend/src/generated/bindings.gen.ts)
        if(NOT EXISTS "${OUT}/${template}/${relative}")
            message(FATAL_ERROR "${template} template missing ${relative}")
        endif()
    endforeach()
    # TypeScript 绑定必须落在 frontend 内，前端才能按相对路径 import。
    if(EXISTS "${OUT}/${template}/generated/bindings.gen.ts")
        message(FATAL_ERROR "${template} bindings.gen.ts must be generated inside frontend")
    endif()
    file(READ "${OUT}/${template}/generated/command_registry.gen.cpp" registry)
    if(NOT registry MATCHES "greet")
        message(FATAL_ERROR "${template} generated registry missing greet command")
    endif()
    # 项目骨架缩进必须干净，不能出现模板源码里的缩进残留。
    file(READ "${OUT}/${template}/src/main.cpp" main_cpp)
    string(FIND "${main_cpp}" "\nnamespace fns::gen {" namespace_pos)
    if(namespace_pos EQUAL -1)
        message(FATAL_ERROR "${template} src/main.cpp has broken indentation")
    endif()
    string(FIND "${main_cpp}" "\n    fns::kernel::RuntimeConfig config;" config_pos)
    if(config_pos EQUAL -1)
        message(FATAL_ERROR "${template} src/main.cpp has broken body indentation")
    endif()
endfunction()

# 未指定 --template 时必须提示默认值与可选模板，而不是静默使用 plain。
# 断言只用 ASCII 锚点：CMake execute_process 在 GBK 机器（H255 狗粮实测）会按
# 活动代码页转码管道输出，中文字节有损（不可映射字符变 '?'），中文断言不可靠。
execute_process(
    COMMAND "${CLI}" init "${OUT}/default-template"
    RESULT_VARIABLE result
    OUTPUT_VARIABLE output
    ERROR_VARIABLE error)
if(NOT result EQUAL 0)
    message(FATAL_ERROR "fns init without --template failed (${result}): ${output} ${error}")
endif()
string(CONCAT default_output "${output}" "${error}")
if(NOT default_output MATCHES "--template")
    message(FATAL_ERROR "fns init must explain the default template: ${default_output}")
endif()
if(NOT default_output MATCHES "plain")
    message(FATAL_ERROR "fns init must list the available templates: ${default_output}")
endif()
expect_files(default-template index.html fns-ipc.js app.js app.css)

run_init(plain plain)
expect_files(plain index.html fns-ipc.js app.js app.css)

run_init(vue vue)
expect_files(vue index.html package.json vite.config.js src/main.js src/fns-ipc.js src/App.vue)

run_init(react react)
expect_files(react index.html package.json vite.config.js src/main.jsx src/fns-ipc.js src/App.jsx)

run_init(vanilla-ts vanilla-ts)
expect_files(vanilla-ts index.html package.json tsconfig.json vite.config.js src/main.ts src/fns.d.ts src/fns-ipc.js)

run_init(vue-ts vue-ts)
expect_files(vue-ts index.html package.json tsconfig.json vite.config.js src/main.ts src/App.vue)
expect_files(vue-ts src/shims-vue.d.ts src/fns.d.ts src/fns-ipc.js)

run_init(react-ts react-ts)
expect_files(react-ts index.html package.json tsconfig.json vite.config.js src/main.tsx src/App.tsx src/fns.d.ts src/fns-ipc.js)

run_init(svelte svelte)
expect_files(svelte index.html package.json vite.config.js src/main.js src/App.svelte src/fns-ipc.js)

run_init(solid solid)
expect_files(solid index.html package.json vite.config.js src/main.jsx src/App.jsx src/fns-ipc.js)

execute_process(
    COMMAND "${CLI}" init "${OUT}/bad" --template angular
    RESULT_VARIABLE result
    OUTPUT_QUIET
    ERROR_QUIET)
if(result EQUAL 0)
    message(FATAL_ERROR "unknown template must fail")
endif()

# 切换模板：旧模板独有的文件必须清理，不能两套骨架混存。
execute_process(
    COMMAND "${CLI}" init "${OUT}/plain" --template vue
    RESULT_VARIABLE result
    OUTPUT_QUIET
    ERROR_QUIET)
if(NOT result EQUAL 0)
    message(FATAL_ERROR "fns init switch plain -> vue failed (${result})")
endif()
foreach(stale app.js app.css fns-ipc.js)
    if(EXISTS "${OUT}/plain/frontend/${stale}")
        message(FATAL_ERROR "stale plain template file remains: frontend/${stale}")
    endif()
endforeach()
if(NOT EXISTS "${OUT}/plain/frontend/package.json")
    message(FATAL_ERROR "vue template files missing after switching template")
endif()

# `fns init .` 用目录名推导合法 package 名，不能退化成 "-"。
file(MAKE_DIRECTORY "${OUT}/my app")
execute_process(
    COMMAND "${CLI}" init . --template vue
    WORKING_DIRECTORY "${OUT}/my app"
    RESULT_VARIABLE result
    OUTPUT_QUIET
    ERROR_QUIET)
if(NOT result EQUAL 0)
    message(FATAL_ERROR "fns init . (vue) failed (${result})")
endif()
file(READ "${OUT}/my app/frontend/package.json" dot_package)
if(NOT dot_package MATCHES "\"name\": \"my-app\"")
    message(FATAL_ERROR "fns init . derived an illegal package name: ${dot_package}")
endif()

# `fns init .` 用目录名推导项目名，不能退化成 "."。
file(MAKE_DIRECTORY "${OUT}/dot init")
execute_process(
    COMMAND "${CLI}" init . --template plain
    WORKING_DIRECTORY "${OUT}/dot init"
    RESULT_VARIABLE result
    OUTPUT_QUIET
    ERROR_QUIET)
if(NOT result EQUAL 0)
    message(FATAL_ERROR "fns init . failed (${result})")
endif()
file(READ "${OUT}/dot init/CMakeLists.txt" dot_cmake)
if(NOT dot_cmake MATCHES "project\\(dot_init")
    message(FATAL_ERROR "fns init . did not derive a legal project name")
endif()
file(READ "${OUT}/dot init/src/main.cpp" dot_main)
if(NOT dot_main MATCHES "config.window.title = \"dot_init\"")
    message(FATAL_ERROR "fns init . did not derive a legal window title")
endif()

file(REMOVE_RECURSE "${OUT}")
message(STATUS "CLI templates verified")
