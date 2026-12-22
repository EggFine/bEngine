# Writing in a world, as quads over sheets of glyphs. No renderer.
add_library(bEngineLettering STATIC EXCLUDE_FROM_ALL Lettering.cpp)
add_library(bEngine::Lettering ALIAS bEngineLettering)
target_include_directories(bEngineLettering PUBLIC "${CMAKE_CURRENT_SOURCE_DIR}/../..")
target_include_directories(bEngineLettering SYSTEM PRIVATE "${stb_SOURCE_DIR}")
target_link_libraries(bEngineLettering PUBLIC glm::glm-header-only)
target_compile_features(bEngineLettering PUBLIC cxx_std_23)
bengine_target(bEngineLettering)
