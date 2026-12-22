# Opt-in component. Stands on Modules/Physics, which brings Jolt.
add_library(bEngineCharacter STATIC Motor.cpp OrbitCamera.cpp Vault.cpp Cloth.cpp)
add_library(bEngine::Character ALIAS bEngineCharacter)
target_include_directories(bEngineCharacter PUBLIC "${CMAKE_CURRENT_SOURCE_DIR}/../..")
target_link_libraries(bEngineCharacter PUBLIC glm::glm-header-only bEngine::Physics PRIVATE Jolt meshoptimizer)
target_compile_features(bEngineCharacter PUBLIC cxx_std_23)
bengine_target(bEngineCharacter)
