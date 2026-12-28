# Opt-in component. 2D apps and the asset tools don't need Jolt.
include(FetchContent)
get_filename_component(engineRoot "${CMAKE_CURRENT_SOURCE_DIR}/../../.." ABSOLUTE)
set(joltArchive "${engineRoot}/out/downloads/JoltPhysics-5.7.0.tar.gz")
set(joltHash "9a0a405f2375dc4bd9f72486c56e1cbc7794c6a62e42fc48fadea45dfc93dacc")
file(MAKE_DIRECTORY "${engineRoot}/out/downloads")
file(DOWNLOAD "https://codeload.github.com/jrouwe/JoltPhysics/tar.gz/refs/tags/v5.7.0"
    "${joltArchive}" EXPECTED_HASH "SHA256=${joltHash}" TLS_VERIFY ON TIMEOUT 240)
foreach(flag OVERRIDE_CXX_FLAGS GENERATE_DEBUG_SYMBOLS ENABLE_ALL_WARNINGS INTERPROCEDURAL_OPTIMIZATION
    DEBUG_RENDERER_IN_DEBUG_AND_RELEASE PROFILER_IN_DEBUG_AND_RELEASE ENABLE_INSTALL ENABLE_OBJECT_STREAM
    JPH_USE_VK JPH_USE_DX12 JPH_USE_MTL JPH_USE_CPU_COMPUTE JPH_BUILD_SHARED_LIBS
    USE_AVX USE_AVX2 USE_LZCNT USE_TZCNT USE_F16C USE_FMADD)
    set(${flag} OFF)
endforeach()
FetchContent_Declare(JoltPhysics URL "${joltArchive}" URL_HASH "SHA256=${joltHash}"
    SOURCE_SUBDIR Build SYSTEM EXCLUDE_FROM_ALL)
FetchContent_MakeAvailable(JoltPhysics)
configure_file("${joltphysics_SOURCE_DIR}/LICENSE" "${CMAKE_RUNTIME_OUTPUT_DIRECTORY}/Licenses/Jolt.txt" COPYONLY)
add_library(bEnginePhysics STATIC World.cpp Shapes.cpp Ragdoll.cpp GetUp.cpp Fracture.cpp)
add_library(bEngine::Physics ALIAS bEnginePhysics)
target_include_directories(bEnginePhysics PUBLIC "${CMAKE_CURRENT_SOURCE_DIR}/../..")
target_link_libraries(bEnginePhysics PUBLIC glm::glm-header-only PRIVATE Jolt)
target_compile_features(bEnginePhysics PUBLIC cxx_std_23)
bengine_target(bEnginePhysics)
# Keep the subclasses of Jolt interfaces ABI-compatible with Jolt on ELF.
if(NOT MSVC AND NOT CPP_RTTI_ENABLED)
    target_compile_options(bEnginePhysics PRIVATE -fno-rtti)
endif()
