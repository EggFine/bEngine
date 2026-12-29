if(NOT TARGET bEngineScene3D)
    return()
endif()

bengine_library(Entities EXCLUDE_FROM_ALL Entities.cpp)
target_link_libraries(bEngineEntities PUBLIC bEngine::Assets bEngine::Scene3D)

bengine_library(EntityAudio EXCLUDE_FROM_ALL EntityAudio.cpp)
target_link_libraries(bEngineEntityAudio PUBLIC bEngine::Entities bEngine::Mixer)

if(BENGINE_PHYSICS)
    bengine_library(EntityPhysics EXCLUDE_FROM_ALL EntityPhysics.cpp)
    target_link_libraries(bEngineEntityPhysics PUBLIC bEngine::Entities bEngine::Physics)
endif()
