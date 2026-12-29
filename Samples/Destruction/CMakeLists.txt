add_library(bEngineWallView STATIC WallView.cpp)
target_include_directories(bEngineWallView PUBLIC "${CMAKE_CURRENT_SOURCE_DIR}")
target_link_libraries(bEngineWallView PUBLIC bEngine::Playtest bEngine::Scene3D)
bengine_target(bEngineWallView)

add_executable(bEngineDestruction main.cpp)
target_link_libraries(bEngineDestruction PRIVATE bEngineWallView SDL3::SDL3)
bengine_target(bEngineDestruction)
install(TARGETS bEngineDestruction RUNTIME DESTINATION .)
install(FILES "${PROJECT_SOURCE_DIR}/Docs/Destruction.md" "${PROJECT_SOURCE_DIR}/Docs/Physics.md"
              "${PROJECT_SOURCE_DIR}/Docs/PhysicsRoadmap.md" "${PROJECT_SOURCE_DIR}/Docs/PhysicsTelemetry.md"
              DESTINATION Docs)
