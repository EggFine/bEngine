# World layout is pure generation logic: no renderer, physics or third-party
# dependency, so every configuration can build it.
add_library(bEngineWorld STATIC EXCLUDE_FROM_ALL World.cpp)
add_library(bEngine::World ALIAS bEngineWorld)
target_include_directories(bEngineWorld PUBLIC "${CMAKE_CURRENT_SOURCE_DIR}/../..")
target_compile_features(bEngineWorld PUBLIC cxx_std_23)
bengine_target(bEngineWorld)
