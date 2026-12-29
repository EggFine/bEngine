find_program(SLANGC slangc HINTS "$ENV{VULKAN_SDK}/Bin" "$ENV{VULKAN_SDK}/bin" REQUIRED)
find_program(SPIRV_VAL spirv-val HINTS "$ENV{VULKAN_SDK}/Bin" "$ENV{VULKAN_SDK}/bin" REQUIRED)

function(bengine_shader source stage entry)
    set(outputName "${source}")
    set(extra)
    if(source MATCHES "^(Velocity|RayVelocity)$")
        string(REPLACE "Velocity" "Model" source "${source}")
        list(APPEND extra -DBENGINE_SURFACE_VELOCITY=1)
    elseif(source STREQUAL "Depth")
        # The depth prepass entry point of the Model shader, depthMain.
        set(source Model)
    elseif(source STREQUAL "Instances")
        # One file of scene culling kernels, each its own output.
        string(REGEX REPLACE "Main$" "" kernel "${entry}")
        set(outputName "Instances.${kernel}")
        list(APPEND extra -capability spvGroupNonUniform -capability spvGroupNonUniformBallot
             -capability spvGroupNonUniformArithmetic)
    endif()
    set(input "${CMAKE_CURRENT_SOURCE_DIR}/${source}.slang")
    set(builtin "${input}")
    if(DEFINED BENGINE_SHADER_${source})
        set(input "${BENGINE_SHADER_${source}}")
        if(NOT EXISTS "${builtin}")
            set(builtin)
        endif()
    endif()
    set(includes)
    if(source MATCHES "^(Model|RayModel|Sun|Mirror|Clouds|CloudMarch|CloudResolve|Rain|RainVelocity)$")
        list(APPEND includes "${CMAKE_CURRENT_SOURCE_DIR}/Material.slang" "${CMAKE_CURRENT_SOURCE_DIR}/Environment.slang"
            "${CMAKE_CURRENT_SOURCE_DIR}/SunVisibility.slang" "${CMAKE_CURRENT_SOURCE_DIR}/RainSurface.slang"
            "${CMAKE_CURRENT_SOURCE_DIR}/Rooms.slang" "${CMAKE_CURRENT_SOURCE_DIR}/RainShelter.slang"
            ${BENGINE_SHADER_Vegetation} ${BENGINE_SHADER_INCLUDES})
    endif()
    if(source STREQUAL "RayModel")
        list(APPEND extra -capability spvRayQueryKHR)
        # The built-in RayModel and RayVelocity wrap the main model shader.
        # A change to its body must invalidate both fragment binaries.
        if(NOT DEFINED BENGINE_SHADER_RayModel)
            list(APPEND includes "${CMAKE_CURRENT_SOURCE_DIR}/Model.slang")
        endif()
    endif()
    set(output "${CMAKE_RUNTIME_OUTPUT_DIRECTORY}/Shaders/${outputName}.${stage}.spv")
    add_custom_command(OUTPUT "${output}"
        COMMAND "${CMAKE_COMMAND}" -E make_directory "${CMAKE_RUNTIME_OUTPUT_DIRECTORY}/Shaders"
        COMMAND "${SLANGC}" "${input}" -I "${CMAKE_CURRENT_SOURCE_DIR}"
                -entry "${entry}" -stage "${stage}" -target spirv -profile spirv_1_5
                -matrix-layout-column-major ${extra} -O2 -o "${output}.tmp"
        COMMAND "${SPIRV_VAL}" --target-env vulkan1.3 "${output}.tmp"
        COMMAND "${CMAKE_COMMAND}" -E rename "${output}.tmp" "${output}"
        DEPENDS "${input}" ${builtin} ${includes} ${ARGN} VERBATIM)
    set(outputs ${outputs} "${output}" PARENT_SCOPE)
endfunction()

bengine_shader(Scene vertex vertexMain)
bengine_shader(Clouds vertex vertexMain)
bengine_shader(Clouds fragment fragmentMain "${CMAKE_CURRENT_SOURCE_DIR}/CloudLayer.slang")
bengine_shader(CloudMarch fragment marchMain "${CMAKE_CURRENT_SOURCE_DIR}/CloudView.slang" "${CMAKE_CURRENT_SOURCE_DIR}/CloudLayer.slang")
bengine_shader(CloudResolve fragment resolveMain "${CMAKE_CURRENT_SOURCE_DIR}/CloudView.slang")
bengine_shader(Rain vertex vertexMain "${CMAKE_CURRENT_SOURCE_DIR}/Material.slang")
bengine_shader(Rain fragment fragmentMain "${CMAKE_CURRENT_SOURCE_DIR}/Material.slang")
bengine_shader(RainVelocity fragment fragmentMain "${CMAKE_CURRENT_SOURCE_DIR}/Rain.slang" "${CMAKE_CURRENT_SOURCE_DIR}/Material.slang")
bengine_shader(Scene fragment fragmentMain)
bengine_shader(Overlay vertex vertexMain)
bengine_shader(Overlay fragment fragmentMain)
bengine_shader(Model vertex vertexMain)
bengine_shader(Model fragment fragmentMain)
bengine_shader(Depth fragment depthMain)
if(BENGINE_SHADER_Mirror)
    bengine_shader(Mirror vertex vertexMain)
    bengine_shader(Mirror fragment fragmentMain)
endif()
bengine_shader(RayModel fragment fragmentMain "${CMAKE_CURRENT_SOURCE_DIR}/Model.slang")
if(BENGINE_SURFACE_VELOCITY)
    bengine_shader(Velocity vertex vertexMain)
    bengine_shader(Velocity fragment fragmentMain)
    bengine_shader(RayVelocity fragment fragmentMain "${CMAKE_CURRENT_SOURCE_DIR}/Model.slang")
endif()
bengine_shader(HiZ compute hizMain)
bengine_shader(Cull compute cullMain)
foreach(kernel classify buckets scatter order reduce finish expand)
    bengine_shader(Instances compute ${kernel}Main)
endforeach()
bengine_shader(Sun vertex vertexMain)
bengine_shader(Sun fragment fragmentMain)
bengine_shader(Post vertex vertexMain)
bengine_shader(Post fragment toneMain)
bengine_shader(Motion fragment motionMain "${CMAKE_CURRENT_SOURCE_DIR}/Post.slang")
bengine_shader(Composite fragment combineMain "${CMAKE_CURRENT_SOURCE_DIR}/Post.slang")
if(BENGINE_STREAMLINE)
    set(fg_args)
    set(fg_dependencies "${CMAKE_CURRENT_SOURCE_DIR}/Post.slang")
    if(DEFINED BENGINE_SHADER_Post)
        # Both graphics APIs must use the exact file selected by the application.
        get_filename_component(grade_path "${BENGINE_SHADER_Post}" ABSOLUTE)
        file(CONFIGURE OUTPUT "${CMAKE_CURRENT_BINARY_DIR}/SelectedPost.slang"
            CONTENT "#include \"@grade_path@\"\n" @ONLY)
        list(APPEND fg_args -DBE_CUSTOM_GRADE=1 -I "${CMAKE_CURRENT_BINARY_DIR}")
        list(APPEND fg_dependencies "${CMAKE_CURRENT_BINARY_DIR}/SelectedPost.slang")
        list(APPEND fg_dependencies "${BENGINE_SHADER_Post}")
    endif()
    foreach(stage IN ITEMS vertex fragment)
        if(stage STREQUAL "vertex")
            set(entry vertexMain)
        else()
            set(entry finishFrame)
        endif()
        set(output "${CMAKE_RUNTIME_OUTPUT_DIRECTORY}/Shaders/Present.${stage}.dxil")
        add_custom_command(OUTPUT "${output}"
            COMMAND "${CMAKE_COMMAND}" -E make_directory "${CMAKE_RUNTIME_OUTPUT_DIRECTORY}/Shaders"
            COMMAND "${SLANGC}" "${CMAKE_CURRENT_SOURCE_DIR}/Present.slang" -I "${CMAKE_CURRENT_SOURCE_DIR}"
                 ${fg_args} -entry "${entry}" -stage "${stage}" -target dxil -profile sm_6_0
                 -matrix-layout-column-major -O2 -o "${output}.tmp"
            COMMAND "${CMAKE_COMMAND}" -E rename "${output}.tmp" "${output}"
            DEPENDS "${CMAKE_CURRENT_SOURCE_DIR}/Present.slang" ${fg_dependencies} VERBATIM)
        list(APPEND outputs "${output}")
    endforeach()
endif()
add_custom_target(bEngineShaders DEPENDS ${outputs})
install(FILES ${outputs} DESTINATION Shaders)
