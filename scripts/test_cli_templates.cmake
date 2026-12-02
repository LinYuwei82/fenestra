# 验证 fns init 的内置前端模板与未知模板错误路径。
# 用法: cmake -DCLI=<fns 可执行文件> -DOUT=<临时目录> -P test_cli_templates.cmake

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
    # 开箱即用的示例命令与生成物（所有模板共享）。
    foreach(relative src/commands.h src/commands.cpp generated/bindings.gen.ts
            generated/command_registry.gen.cpp)
        if(NOT EXISTS "${OUT}/${template}/${relative}")
            message(FATAL_ERROR "${template} template missing ${relative}")
        endif()
    endforeach()
    file(READ "${OUT}/${template}/generated/command_registry.gen.cpp" registry)
    if(NOT registry MATCHES "greet")
        message(FATAL_ERROR "${template} generated registry missing greet command")
    endif()
endfunction()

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

file(REMOVE_RECURSE "${OUT}")
message(STATUS "CLI templates verified")
