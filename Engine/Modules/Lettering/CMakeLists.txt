# Writing in a world, as quads over sheets of glyphs. No renderer.
bengine_library(Lettering EXCLUDE_FROM_ALL Lettering.cpp)
target_include_directories(bEngineLettering SYSTEM PRIVATE "${stb_SOURCE_DIR}")
target_link_libraries(bEngineLettering PUBLIC glm::glm-header-only)
