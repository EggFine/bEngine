#pragma once
#include "Modules/BuildingKit/Kit.hpp"
#include "Renderer/RoomLight.hpp"
#include "Runtime/Town.hpp"

namespace be::world {
// Worker-side daylight grid and rain mask in the building's local space.
RoomLight lighting(const building::Building&,const building::kit::Frame&,const play::District*);
}
