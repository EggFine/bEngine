# Static engine modules share the same include root, standard and warnings.
# Pass EXCLUDE_FROM_ALL for modules built only by their consumers.
function(bengine_library name)
    set(target bEngine${name})
    add_library(${target} STATIC ${ARGN})
    add_library(bEngine::${name} ALIAS ${target})
    target_include_directories(${target} PUBLIC "${CMAKE_CURRENT_FUNCTION_LIST_DIR}")
    target_compile_features(${target} PUBLIC cxx_std_23)
    bengine_target(${target})
endfunction()

find_package(Threads REQUIRED)
bengine_library(Routes EXCLUDE_FROM_ALL Navigation/Graph.cpp)
bengine_library(Playback EXCLUDE_FROM_ALL Animation/Timeline.cpp Core/Replay.cpp)

bengine_library(Network EXCLUDE_FROM_ALL Network/Channel.cpp)
if(WIN32)
    target_link_libraries(bEngineNetwork PRIVATE ws2_32 iphlpapi)
endif()

bengine_library(Files Core/File.cpp)

add_library(bEngine STATIC Core/Log.cpp Platform/Window.cpp Platform/Paths.cpp Platform/Gamepad.cpp)
add_library(bEngine::Engine ALIAS bEngine)
target_include_directories(bEngine PUBLIC "${CMAKE_CURRENT_SOURCE_DIR}")
target_link_libraries(bEngine PUBLIC bEngine::Files spdlog::spdlog SDL3::SDL3)
target_compile_features(bEngine PUBLIC cxx_std_23)
bengine_target(bEngine)

# The script interpreter can also be used by a 3D game or a headless tool.
bengine_library(VisualNovel EXCLUDE_FROM_ALL Modules/VisualNovel/Story.cpp Modules/VisualNovel/Reader.cpp)
target_link_libraries(bEngineVisualNovel PUBLIC bEngine::Files)

# Item containers carry no rendering or physics dependency.
bengine_library(Inventory EXCLUDE_FROM_ALL Modules/Inventory/Inventory.cpp)

# Generated content: each module lists its own sources.
add_subdirectory(Modules/Building)
add_subdirectory(Modules/World)
add_subdirectory(Modules/Ledger)
add_subdirectory(Modules/Motion)

if(BENGINE_PHYSICS)
    add_subdirectory(Modules/Physics)
endif()
if(BENGINE_CHARACTER)
    add_subdirectory(Modules/Character)
endif()

# The mixer needs no device, so a test can listen to it.
bengine_library(Mixer EXCLUDE_FROM_ALL
    Audio/Clip.cpp Audio/Impact.cpp Audio/Mixer.cpp Audio/MixerRender.cpp Audio/Music.cpp Audio/Reverb.cpp
    Audio/Shot.cpp Audio/Surroundings.cpp Audio/Voice.cpp Audio/Weather.cpp)
target_include_directories(bEngineMixer SYSTEM PRIVATE "${stb_SOURCE_DIR}")
target_link_libraries(bEngineMixer PUBLIC bEngine::Files)
if(BENGINE_3D OR BENGINE_MIXED OR BENGINE_ENTITIES)
    bengine_library(Scene3D Scene/Stage.cpp Scene/Transit.cpp Renderer/Daylight.cpp Renderer/Layer3D.cpp Assets/ModelCache.cpp)
    target_include_directories(bEngineScene3D SYSTEM PRIVATE "${cgltf_SOURCE_DIR}")
    target_link_libraries(bEngineScene3D PUBLIC bEngine::Files glm::glm-header-only)
endif()
if(BENGINE_AUDIO OR BENGINE_2D OR (BENGINE_3D AND BENGINE_WORLD_RUNTIME))
    bengine_library(Audio Audio/AudioPlayer.cpp Audio/AudioDevice.cpp Audio/Output.cpp)
    target_link_libraries(bEngineAudio PUBLIC bEngine::Engine bEngine::Mixer PRIVATE SDL3::SDL3)
endif()
if(BENGINE_2D)
    add_library(bEngine2D STATIC Renderer/Renderer2D.cpp)
    add_library(bEngine::Renderer2D ALIAS bEngine2D)
    target_include_directories(bEngine2D SYSTEM PRIVATE "${stb_SOURCE_DIR}")
    target_link_libraries(bEngine2D PUBLIC bEngine::Engine bEngine::Audio PRIVATE SDL3::SDL3)
    if(BENGINE_MIXED)
        if(WIN32 AND MSVC)
            target_sources(bEngine2D PRIVATE RHI/Presentation/Windows/CanvasPass.cpp)
            target_compile_definitions(bEngine2D PRIVATE BE_CANVAS_D3D11)
            target_link_libraries(bEngine2D PRIVATE d3dcompiler)
        endif()
        target_link_libraries(bEngine2D PUBLIC bEngine::Scene3D)
        target_compile_definitions(bEngine2D PUBLIC BENGINE_MIXED=1)
    endif()
    bengine_target(bEngine2D)
    bengine_library(VisualNovel2D EXCLUDE_FROM_ALL
        Modules/VisualNovel/ReaderUI.cpp
        Modules/VisualNovel/ReaderView.cpp
        Modules/VisualNovel/Stage2D.cpp)
    target_link_libraries(bEngineVisualNovel2D PUBLIC bEngine::VisualNovel bEngine::Renderer2D)
endif()
if(BENGINE_3D OR BENGINE_WORLD_RUNTIME)
    add_subdirectory(Modules/BuildingKit)
    bengine_library(Climate Environment/Weather.cpp Environment/Climate.cpp Renderer/RoomLight.cpp)
    target_link_libraries(bEngineClimate PUBLIC glm::glm-header-only)
    if(BENGINE_3D)
        target_link_libraries(bEngine PUBLIC bEngine::Climate)
    endif()
endif()
add_subdirectory(Assets)
add_subdirectory(Scene)
if(BENGINE_WORLD_RUNTIME)
    add_subdirectory(Runtime)
endif()
if(NOT BENGINE_3D)
    return()
endif()
add_subdirectory(Modules/Lettering)
target_sources(bEngine PRIVATE
    Environment/CloudField.cpp
    Environment/Irradiance.cpp
    Renderer/FreeCamera.cpp
    Renderer/Perspective.cpp
    Renderer/LodSelection.cpp
    Scene/Merge.cpp
    Renderer/TemporalHistory.cpp
    RHI/Vulkan/Context.cpp
    RHI/Vulkan/PipelineCache.cpp
    RHI/Vulkan/Compositor.cpp
    RHI/Vulkan/RayScene.cpp
    RHI/Presentation/PresentationSession.cpp
    RHI/Vulkan/Memory.cpp
    RHI/Vulkan/Materials.cpp
    RHI/Vulkan/RollingShadow.cpp
    RHI/Vulkan/Textures.cpp
    RHI/Vulkan/Pictures.cpp
    RHI/Vulkan/Occlusion.cpp
    RHI/Vulkan/Parts.cpp
    RHI/Vulkan/Rooms.cpp
    RHI/Vulkan/Culling.cpp
    RHI/Vulkan/Atmosphere.cpp
    RHI/Vulkan/Pipeline.cpp
    RHI/Vulkan/VulkanRenderer.cpp
    RHI/Vulkan/Swapchain.cpp
    RHI/Vulkan/Vma.cpp
)
target_include_directories(bEngine SYSTEM PRIVATE "${cgltf_SOURCE_DIR}" "${stb_SOURCE_DIR}")
target_link_libraries(bEngine PUBLIC bEngine::Scene3D bEngine::SceneAssets
    PRIVATE Vulkan::Vulkan GPUOpen::VulkanMemoryAllocator meshoptimizer)
target_compile_definitions(bEngine PRIVATE VMA_VULKAN_VERSION=1003000)
target_compile_definitions(bEngine PRIVATE
    $<$<BOOL:${BENGINE_FLOAT_UI}>:BENGINE_FLOAT_UI=1>
    $<$<BOOL:${BENGINE_SURFACE_VELOCITY}>:BENGINE_SURFACE_VELOCITY=1>)
if(BENGINE_SHADER_Mirror)
    target_compile_definitions(bEngine PRIVATE BENGINE_PLANAR=1)
endif()
if(MSVC)
    target_compile_options(bEngine PRIVATE /bigobj)
endif()
include("${PROJECT_SOURCE_DIR}/cmake/Streamline.cmake")
