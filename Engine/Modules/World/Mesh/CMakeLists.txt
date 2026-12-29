# Geometry for the world layout: ground, roads, bridges and water per tile.
# Uses the vertex layout of Scene/Mesh.hpp, but no renderer or physics.
bengine_library(WorldMesh EXCLUDE_FROM_ALL Mesh.cpp Build.cpp Assembler.cpp Clip.cpp Features.cpp Ground.cpp)
target_link_libraries(bEngineWorldMesh PUBLIC bEngine::World glm::glm-header-only)

if(BUILD_TESTING AND PROJECT_IS_TOP_LEVEL)
    add_executable(bEngineWorldMeshTests "${CMAKE_CURRENT_SOURCE_DIR}/../../../../Tests/WorldMesh.cpp")
    target_link_libraries(bEngineWorldMeshTests PRIVATE bEngine::WorldMesh)
    bengine_target(bEngineWorldMeshTests)
    add_test(NAME engine.world_mesh COMMAND bEngineWorldMeshTests)
endif()
