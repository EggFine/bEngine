# Procedural buildings are pure generation logic: no renderer, physics or
# third-party dependency, so every configuration can build them.
bengine_library(Building EXCLUDE_FROM_ALL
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
