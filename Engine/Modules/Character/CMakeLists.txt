# Opt-in component. Stands on Modules/Physics, which brings Jolt.
bengine_library(Character Motor.cpp OrbitCamera.cpp Vault.cpp Cloth.cpp)
target_link_libraries(bEngineCharacter PUBLIC glm::glm-header-only bEngine::Physics PRIVATE Jolt meshoptimizer)
if(NOT MSVC AND NOT CPP_RTTI_ENABLED)
    target_compile_options(bEngineCharacter PRIVATE -fno-rtti)
endif()
