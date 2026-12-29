# These four shaders previously survived validation, then crashed the
# driver's loop unroller. Keep the optimized products out of the runtime.
set(temp "${CMAKE_CURRENT_BINARY_DIR}/portability-check.spv")
foreach(shader IN ITEMS Clouds.fragment CloudMarch.fragment CloudResolve.fragment Instances.classify.compute)
    message(STATUS "Optimizing ${shader}")
    execute_process(COMMAND "${OPT}" --target-env=vulkan1.3 -O
        "${SHADERS}/${shader}.spv" -o "${temp}" COMMAND_ERROR_IS_FATAL ANY)
    execute_process(COMMAND "${VAL}" --target-env vulkan1.3 "${temp}" COMMAND_ERROR_IS_FATAL ANY)
    file(REMOVE "${temp}")
endforeach()
