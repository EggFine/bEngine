# Geometry for the world layout: ground, roads, bridges and water per tile.
# Uses the vertex layout of Scene/Mesh.hpp, but no renderer or physics.
add_library(bEngineWorldMesh STATIC EXCLUDE_FROM_ALL Mesh.cpp)
add_library(bEngine::WorldMesh ALIAS bEngineWorldMesh)
target_include_directories(bEngineWorldMesh PUBLIC "${CMAKE_CURRENT_SOURCE_DIR}/../../..")
target_link_libraries(bEngineWorldMesh PUBLIC bEngine::World glm::glm-header-only)
target_compile_features(bEngineWorldMesh PUBLIC cxx_std_23)
bengine_target(bEngineWorldMesh)
