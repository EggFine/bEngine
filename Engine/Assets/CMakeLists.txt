bengine_library(Assets EXCLUDE_FROM_ALL AssetManager.cpp Pack.cpp)
target_link_libraries(bEngineAssets PUBLIC bEngine::Files PRIVATE Threads::Threads)

if(BENGINE_3D OR BENGINE_WORLD_RUNTIME)
    bengine_library(SceneAssets EXCLUDE_FROM_ALL Gltf.cpp AutoLod.cpp TextureCook.cpp Decoders.cpp)
    target_include_directories(bEngineSceneAssets SYSTEM PRIVATE "${cgltf_SOURCE_DIR}" "${stb_SOURCE_DIR}")
    target_link_libraries(bEngineSceneAssets PUBLIC bEngine::Assets bEngine::Scene3D PRIVATE meshoptimizer)
endif()
