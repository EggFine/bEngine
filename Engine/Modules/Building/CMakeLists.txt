# Procedural buildings are pure generation logic: no renderer, physics or
# third-party dependency, so every configuration can build them.
add_library(bEngineBuilding STATIC EXCLUDE_FROM_ALL
    Building.cpp
    Walls.cpp
    WalkUp.cpp
    SelfBuilt.cpp
    Deep.cpp
    Tower.cpp
    Frame.cpp
    Office.cpp
    Equip.cpp
    Flats.cpp
    Validate.cpp
    Routes.cpp
    Stairs.cpp
    Attic.cpp
    Text.cpp
    Space.cpp
    Furniture.cpp
    Renovate.cpp
    Components.cpp
    Occupants.cpp
    Orient.cpp
    Grounds.cpp
    Facade.cpp
    Exterior.cpp
    Services.cpp
    Front.cpp
    Wear.cpp
    CheckExterior.cpp
    View.cpp)
add_library(bEngine::Building ALIAS bEngineBuilding)
target_include_directories(bEngineBuilding PUBLIC "${CMAKE_CURRENT_SOURCE_DIR}/../..")
target_compile_features(bEngineBuilding PUBLIC cxx_std_23)
bengine_target(bEngineBuilding)
