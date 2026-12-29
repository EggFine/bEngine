# Three-dimensional pieces for the buildings Modules/Building generates.
# Geometry only: no renderer or physics, so a tool can use it too.
bengine_library(BuildingKit EXCLUDE_FROM_ALL
    Kit.cpp
    Builder.cpp
    Shell.cpp
    Fittings.cpp
    Openings.cpp
    Equipment.cpp
    Entrance.cpp
    Stairs.cpp
    Furnishing.cpp
    RoomDetails.cpp
    SoftGoods.cpp
    Storage.cpp
    Streetworks.cpp
    Vehicles.cpp
    Signs.cpp
    WallPosters.cpp
    Ivy.cpp
    Fronts.cpp
    Cabinets.cpp
    Comforts.cpp
    Workplaces.cpp
    Belongings.cpp
    Hangings.cpp
    Worn.cpp
    Assemble.cpp
    Interior.cpp)
target_link_libraries(bEngineBuildingKit PUBLIC bEngine::Building glm::glm-header-only)
