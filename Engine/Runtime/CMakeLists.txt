bengine_library(WorldRuntime EXCLUDE_FROM_ALL
    WorldBuild.cpp WorldPlan.cpp WorldObjects.cpp WorldWalls.cpp WorldRuntime.cpp
    Town.cpp District.cpp Lighting.cpp)
target_link_libraries(bEngineWorldRuntime PUBLIC bEngine::EntityPhysics bEngine::WorldMesh
    bEngine::BuildingKit bEngine::Ledger bEngine::Character bEngine::Inventory bEngine::Climate PRIVATE Threads::Threads)

bengine_library(Gameplay EXCLUDE_FROM_ALL Prefab.cpp Actors.cpp Animation.cpp)
target_link_libraries(bEngineGameplay PUBLIC bEngine::WorldRuntime bEngine::Motion)

if(BENGINE_3D)
    bengine_library(WorldRenderer EXCLUDE_FROM_ALL WorldRenderer.cpp PrefabView.cpp)
    target_link_libraries(bEngineWorldRenderer PUBLIC bEngine::Gameplay bEngine::Engine)
endif()

bengine_library(Logic EXCLUDE_FROM_ALL Logic.cpp)
target_link_libraries(bEngineLogic PUBLIC bEngine::Files PRIVATE SDL3::SDL3)

bengine_library(Session EXCLUDE_FROM_ALL Session.cpp Simulation.cpp)
target_link_libraries(bEngineSession PUBLIC bEngine::Gameplay bEngine::Network bEngine::Climate)

bengine_library(Playtest EXCLUDE_FROM_ALL Playtest.cpp PlayerControl.cpp PlayerGoal.cpp WallTrial.cpp)
target_link_libraries(bEnginePlaytest PUBLIC bEngine::Session bEngine::Logic)
