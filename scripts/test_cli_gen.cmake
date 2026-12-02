# 验证 fns gen bindings 生成与 --check 漂移检测。
# 用法: cmake -DCLI=<fns> -DINPUT=<commands.h> -DOUT=<临时目录> -P test_cli_gen.cmake

file(REMOVE_RECURSE "${OUT}")

execute_process(
    COMMAND "${CLI}" gen bindings "${INPUT}" "${OUT}"
    RESULT_VARIABLE result
    OUTPUT_VARIABLE output
    ERROR_VARIABLE error)
if(NOT result EQUAL 0)
    message(FATAL_ERROR "fns gen bindings failed (${result}): ${output} ${error}")
endif()

foreach(name command_registry.gen.cpp bindings.gen.ts)
    if(NOT EXISTS "${OUT}/${name}")
        message(FATAL_ERROR "fns gen bindings did not produce ${name}")
    endif()
endforeach()

execute_process(
    COMMAND "${CLI}" gen bindings "${INPUT}" "${OUT}" --check
    RESULT_VARIABLE result
    OUTPUT_VARIABLE output
    ERROR_VARIABLE error)
if(NOT result EQUAL 0)
    message(FATAL_ERROR "fns gen bindings --check reported drift: ${output} ${error}")
endif()

# --ts-out：注册表留在 outdir，TypeScript 绑定生成到前端目录。
execute_process(
    COMMAND "${CLI}" gen bindings "${INPUT}" "${OUT}/cpp" --ts-out "${OUT}/frontend/src/generated"
    RESULT_VARIABLE result
    OUTPUT_VARIABLE output
    ERROR_VARIABLE error)
if(NOT result EQUAL 0)
    message(FATAL_ERROR "fns gen bindings --ts-out failed (${result}): ${output} ${error}")
endif()
if(NOT EXISTS "${OUT}/cpp/command_registry.gen.cpp")
    message(FATAL_ERROR "--ts-out must still generate command_registry.gen.cpp in outdir")
endif()
if(NOT EXISTS "${OUT}/frontend/src/generated/bindings.gen.ts")
    message(FATAL_ERROR "--ts-out did not generate bindings.gen.ts in the frontend directory")
endif()
if(EXISTS "${OUT}/cpp/bindings.gen.ts")
    message(FATAL_ERROR "--ts-out must not also generate bindings.gen.ts in outdir")
endif()
execute_process(
    COMMAND "${CLI}" gen bindings "${INPUT}" "${OUT}/cpp" --ts-out "${OUT}/frontend/src/generated"
            --check
    RESULT_VARIABLE result
    OUTPUT_VARIABLE output
    ERROR_VARIABLE error)
if(NOT result EQUAL 0)
    message(FATAL_ERROR "fns gen bindings --ts-out --check reported drift: ${output} ${error}")
endif()

file(REMOVE_RECURSE "${OUT}")
message(STATUS "CLI bindings generation verified")
