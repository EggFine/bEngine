#pragma once
#include "Runtime/Town.hpp"
#include "Modules/BuildingKit/Kit.hpp"
#include "Modules/World/Mesh/Mesh.hpp"

namespace be::play {
void streets(District&,const world::mesh::TileMesh&);
std::vector<building::kit::Instance> populate(District&,const Changes&,building::kit::Library&,
                                              building::Building&,const building::kit::Frame&,
                                              const world::mesh::TileMesh&);
}
