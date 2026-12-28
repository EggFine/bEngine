include(FetchContent)
file(MAKE_DIRECTORY "${PROJECT_SOURCE_DIR}/out/downloads")

# file(DOWNLOAD) skips the network when the cached file matches EXPECTED_HASH.
function(bengine_dependency name archive url sha256)
    set(path "${PROJECT_SOURCE_DIR}/out/downloads/${archive}")
    file(DOWNLOAD "${url}" "${path}"
        EXPECTED_HASH "SHA256=${sha256}" TLS_VERIFY ON
        TIMEOUT 180 INACTIVITY_TIMEOUT 45)
    FetchContent_Declare(${name} URL "${path}" URL_HASH "SHA256=${sha256}"
        SYSTEM EXCLUDE_FROM_ALL)
endfunction()

if(PROJECT_IS_TOP_LEVEL AND BENGINE_MCP)
    set(JSON_Install OFF)
    set(JSON_BuildTests OFF)
    bengine_dependency(nlohmann_json json-3.12.0.tar.gz
        https://codeload.github.com/nlohmann/json/tar.gz/refs/tags/v3.12.0
        4b92eb0c06d10683f7447ce9406cb97cd4b453be18d7279320f7b2f025c10187
    )
    FetchContent_MakeAvailable(nlohmann_json)
    install(FILES "${nlohmann_json_SOURCE_DIR}/LICENSE.MIT" DESTINATION Licenses RENAME nlohmann-json.txt)
endif()

set(SDL_SHARED OFF)
set(SDL_STATIC ON)
set(SDL_TEST_LIBRARY OFF)
set(SDL_INSTALL OFF)
bengine_dependency(SDL3 SDL3-3.4.22.tar.gz
    https://github.com/libsdl-org/SDL/releases/download/release-3.4.22/SDL3-3.4.22.tar.gz
    60311d7eb782ba4db8dcf29c01c25e04071973a464a31dd96016dcdbe3ec9427
)

set(SPDLOG_BUILD_SHARED OFF)
set(SPDLOG_INSTALL OFF)
if(WIN32)
    set(SPDLOG_WCHAR_FILENAMES ON)
endif()
bengine_dependency(spdlog spdlog-1.17.0.tar.gz
    https://codeload.github.com/gabime/spdlog/tar.gz/refs/tags/v1.17.0
    d8862955c6d74e5846b3f580b1605d2428b11d97a410d86e2fb13e857cd3a744
)

bengine_dependency(stb stb-21866938.tar.gz
    https://codeload.github.com/nothings/stb/tar.gz/21866938dc8288aec83f31bb02e655a0d3847cd7
    53acae7521c3456309e5ca44a738819040e2c458b1a8e808d2950abbea5e146c
)
FetchContent_MakeAvailable(SDL3 spdlog stb)
install(FILES "${stb_SOURCE_DIR}/LICENSE" DESTINATION Licenses RENAME stb.txt)
install(FILES "${sdl3_SOURCE_DIR}/LICENSE.txt" DESTINATION Licenses RENAME SDL3.txt)
install(FILES "${spdlog_SOURCE_DIR}/LICENSE" DESTINATION Licenses RENAME spdlog.txt)
install(FILES "${spdlog_SOURCE_DIR}/include/spdlog/fmt/bundled/fmt.license.rst"
        DESTINATION Licenses RENAME fmt.txt)
if(NOT BENGINE_3D AND NOT BENGINE_PHYSICS AND NOT BENGINE_MIXED AND NOT BENGINE_ENTITIES)
    return()
endif()

set(GLM_BUILD_LIBRARY OFF)
set(GLM_BUILD_TESTS OFF)
set(GLM_BUILD_INSTALL OFF)
bengine_dependency(glm glm-1.0.3.tar.gz
    https://codeload.github.com/g-truc/glm/tar.gz/refs/tags/1.0.3
    6775e47231a446fd086d660ecc18bcd076531cfedd912fbd66e576b118607001
)
FetchContent_MakeAvailable(glm)
install(FILES "${glm_SOURCE_DIR}/copying.txt" DESTINATION Licenses RENAME glm.txt)
if(BENGINE_3D OR BENGINE_MIXED OR BENGINE_ENTITIES)
    bengine_dependency(cgltf cgltf-85cd6238.tar.gz
        https://codeload.github.com/jkuhlmann/cgltf/tar.gz/85cd62382dfea638278962690cf515023f33ed00
        793aba47e4bbe7a1a4c5822313e0b187c07cdb0a610d1ff65dcbd0619e90a65b
    )
    FetchContent_MakeAvailable(cgltf)
    install(FILES "${cgltf_SOURCE_DIR}/LICENSE" DESTINATION Licenses RENAME cgltf.txt)
endif()
if(NOT BENGINE_3D AND NOT BENGINE_PHYSICS)
    return()
endif()
# Mesh simplification serves both LOD generation and collision cooking.
set(MESHOPT_INSTALL OFF)
bengine_dependency(meshoptimizer meshoptimizer-1.3.tar.gz
    https://codeload.github.com/zeux/meshoptimizer/tar.gz/refs/tags/v1.3
    ca4f47d451201593904b9e3067fa54b65db94bc34ab5173864950862b748a145
)
FetchContent_MakeAvailable(meshoptimizer)
install(FILES "${meshoptimizer_SOURCE_DIR}/LICENSE.md" DESTINATION Licenses RENAME meshoptimizer.txt)
if(NOT BENGINE_3D)
    return()
endif()
bengine_dependency(vma VulkanMemoryAllocator-3.5.0.tar.gz
    https://codeload.github.com/GPUOpen-LibrariesAndSDKs/VulkanMemoryAllocator/tar.gz/refs/tags/v3.5.0
    c5f3db848fca9cb9726b41f256cc3007773321fa92a86d1e0902e66474e8a9e3
)
FetchContent_MakeAvailable(vma)
install(FILES "${vma_SOURCE_DIR}/LICENSE.txt" DESTINATION Licenses RENAME VMA.txt)
