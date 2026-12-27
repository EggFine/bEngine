# World layout is pure generation logic: no renderer, physics or third-party
# dependency, so every configuration can build it.
add_library(bEngineWorld STATIC EXCLUDE_FROM_ALL World.cpp Macro.cpp Settlement.cpp Links.cpp Route.cpp Junctions.cpp Rivers.cpp Basins.cpp Farmland.cpp Quads.cpp Districts.cpp Shores.cpp Urban.cpp Sizes.cpp Plots.cpp Village.cpp Streetscape.cpp Names.cpp Guide.cpp NameLists.cpp)
add_library(bEngine::World ALIAS bEngineWorld)
# Roads are searched for on a few threads.
find_package(Threads REQUIRED)
target_link_libraries(bEngineWorld PRIVATE Threads::Threads)
target_include_directories(bEngineWorld PUBLIC "${CMAKE_CURRENT_SOURCE_DIR}/../..")
target_compile_features(bEngineWorld PUBLIC cxx_std_23)
bengine_target(bEngineWorld)

# Dumps map layers; Tools/WorldMaps.py turns them into PNG maps with legends.
add_executable(bEngineWorldMap EXCLUDE_FROM_ALL Map.cpp)
target_link_libraries(bEngineWorldMap PRIVATE bEngine::World)
bengine_target(bEngineWorldMap)

# Meshes need glm and the renderer's vertex layout.
if(BENGINE_3D OR BENGINE_WORLD_RUNTIME)
    add_subdirectory(Mesh)
endif()
