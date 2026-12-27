add_library(bEnginePlayback STATIC EXCLUDE_FROM_ALL Animation/Timeline.cpp Core/Replay.cpp)
add_library(bEngine::Playback ALIAS bEnginePlayback)
target_include_directories(bEnginePlayback PUBLIC "${CMAKE_CURRENT_SOURCE_DIR}")
target_compile_features(bEnginePlayback PUBLIC cxx_std_23)
bengine_target(bEnginePlayback)

add_library(bEngineNetwork STATIC EXCLUDE_FROM_ALL Network/Channel.cpp)
add_library(bEngine::Network ALIAS bEngineNetwork)
target_include_directories(bEngineNetwork PUBLIC "${CMAKE_CURRENT_SOURCE_DIR}")
target_compile_features(bEngineNetwork PUBLIC cxx_std_23)
if(WIN32)
    target_link_libraries(bEngineNetwork PRIVATE ws2_32 iphlpapi)
endif()
bengine_target(bEngineNetwork)

add_library(bEngineFiles STATIC Core/File.cpp)
add_library(bEngine::Files ALIAS bEngineFiles)
target_include_directories(bEngineFiles PUBLIC "${CMAKE_CURRENT_SOURCE_DIR}")
target_compile_features(bEngineFiles PUBLIC cxx_std_23)
bengine_target(bEngineFiles)

add_library(bEngine STATIC Core/Log.cpp Platform/Window.cpp Platform/Paths.cpp Platform/Gamepad.cpp)
add_library(bEngine::Engine ALIAS bEngine)
target_include_directories(bEngine PUBLIC "${CMAKE_CURRENT_SOURCE_DIR}")
target_link_libraries(bEngine PUBLIC bEngine::Files spdlog::spdlog SDL3::SDL3)
target_compile_features(bEngine PUBLIC cxx_std_23)
bengine_target(bEngine)

# The script interpreter can also be used by a 3D game or a headless tool.
add_library(bEngineVisualNovel STATIC EXCLUDE_FROM_ALL Modules/VisualNovel/Story.cpp Modules/VisualNovel/Reader.cpp)
target_link_libraries(bEngineVisualNovel PUBLIC bEngine::Files)
add_library(bEngine::VisualNovel ALIAS bEngineVisualNovel)
target_include_directories(bEngineVisualNovel PUBLIC "${CMAKE_CURRENT_SOURCE_DIR}")
target_compile_features(bEngineVisualNovel PUBLIC cxx_std_23)
bengine_target(bEngineVisualNovel)

# Item containers carry no rendering or physics dependency.
add_library(bEngineInventory STATIC EXCLUDE_FROM_ALL Modules/Inventory/Inventory.cpp)
add_library(bEngine::Inventory ALIAS bEngineInventory)
target_include_directories(bEngineInventory PUBLIC "${CMAKE_CURRENT_SOURCE_DIR}")
target_compile_features(bEngineInventory PUBLIC cxx_std_23)
bengine_target(bEngineInventory)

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
add_library(bEngineMixer STATIC EXCLUDE_FROM_ALL
    Audio/Clip.cpp Audio/Impact.cpp Audio/Mixer.cpp Audio/MixerRender.cpp Audio/Music.cpp Audio/Reverb.cpp
    Audio/Shot.cpp Audio/Surroundings.cpp Audio/Voice.cpp Audio/Weather.cpp)
add_library(bEngine::Mixer ALIAS bEngineMixer)
target_include_directories(bEngineMixer SYSTEM PRIVATE "${stb_SOURCE_DIR}")
target_link_libraries(bEngineMixer PUBLIC bEngine::Files)
bengine_target(bEngineMixer)
if(BENGINE_3D OR BENGINE_MIXED OR BENGINE_ENTITIES)
    add_library(bEngineScene3D STATIC Scene/Stage.cpp Renderer/Daylight.cpp Assets/ModelCache.cpp)
    add_library(bEngine::Scene3D ALIAS bEngineScene3D)
    target_include_directories(bEngineScene3D SYSTEM PRIVATE "${cgltf_SOURCE_DIR}")
    target_link_libraries(bEngineScene3D PUBLIC bEngine::Files glm::glm-header-only)
    bengine_target(bEngineScene3D)
endif()
if(BENGINE_AUDIO OR BENGINE_2D OR (BENGINE_3D AND BENGINE_WORLD_RUNTIME))
    add_library(bEngineAudio STATIC Audio/AudioPlayer.cpp Audio/AudioDevice.cpp Audio/Output.cpp)
    add_library(bEngine::Audio ALIAS bEngineAudio)
    target_link_libraries(bEngineAudio PUBLIC bEngine::Engine bEngine::Mixer PRIVATE SDL3::SDL3)
    bengine_target(bEngineAudio)
endif()
if(BENGINE_2D)
    add_library(bEngine2D STATIC Renderer/Renderer2D.cpp)
    add_library(bEngine::Renderer2D ALIAS bEngine2D)
    target_include_directories(bEngine2D SYSTEM PRIVATE "${stb_SOURCE_DIR}")
    target_link_libraries(bEngine2D PUBLIC bEngine::Engine bEngine::Audio PRIVATE SDL3::SDL3)
    if(BENGINE_MIXED)
        target_sources(bEngine2D PRIVATE Renderer/Layer3D.cpp)
        if(WIN32 AND MSVC)
            target_sources(bEngine2D PRIVATE RHI/Presentation/Windows/CanvasPass.cpp)
            target_compile_definitions(bEngine2D PRIVATE BE_CANVAS_D3D11)
            target_link_libraries(bEngine2D PRIVATE d3dcompiler)
        endif()
        target_link_libraries(bEngine2D PUBLIC bEngine::Scene3D)
        target_compile_definitions(bEngine2D PUBLIC BENGINE_MIXED=1)
    endif()
    bengine_target(bEngine2D)
    add_library(bEngineVisualNovel2D STATIC EXCLUDE_FROM_ALL
        Modules/VisualNovel/ReaderUI.cpp
        Modules/VisualNovel/ReaderView.cpp
        Modules/VisualNovel/Stage2D.cpp)
    add_library(bEngine::VisualNovel2D ALIAS bEngineVisualNovel2D)
    target_link_libraries(bEngineVisualNovel2D PUBLIC bEngine::VisualNovel bEngine::Renderer2D)
    bengine_target(bEngineVisualNovel2D)
endif()
if(BENGINE_3D OR BENGINE_WORLD_RUNTIME)
    add_subdirectory(Modules/BuildingKit)
endif()
if(BENGINE_3D OR BENGINE_WORLD_RUNTIME)
    add_library(bEngineClimate STATIC Environment/Weather.cpp Environment/Climate.cpp)
    add_library(bEngine::Climate ALIAS bEngineClimate)
    target_include_directories(bEngineClimate PUBLIC "${CMAKE_CURRENT_SOURCE_DIR}")
    target_link_libraries(bEngineClimate PUBLIC glm::glm-header-only)
    bengine_target(bEngineClimate)
    if(BENGINE_3D)
        target_link_libraries(bEngine PUBLIC bEngine::Climate)
    endif()
endif()
add_subdirectory(Runtime)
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
    Renderer/RoomLight.cpp
    Renderer/TemporalHistory.cpp
    RHI/Vulkan/Context.cpp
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
