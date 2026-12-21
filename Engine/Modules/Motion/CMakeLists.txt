# Character motion: clips, blending and matching. Pure pose logic on plain
# data: no renderer, physics or third-party dependency.
add_library(bEngineMotion STATIC EXCLUDE_FROM_ALL Motion.cpp Import.cpp Match.cpp Adjust.cpp)
add_library(bEngine::Motion ALIAS bEngineMotion)
target_include_directories(bEngineMotion PUBLIC "${CMAKE_CURRENT_SOURCE_DIR}/../..")
target_compile_features(bEngineMotion PUBLIC cxx_std_23)
bengine_target(bEngineMotion)
