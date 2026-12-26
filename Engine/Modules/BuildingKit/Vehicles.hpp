#pragma once

#include "Modules/BuildingKit/Streetworks.hpp"

// Vehicles that stand where someone left them, as single shapes: nobody drives
// them yet. The frame has its origin on the ground in the middle and +Z ahead.
namespace be::building::kit {

enum class VehicleType : uint8_t {
    Sedan,   // Saloon; hatchback.
    Van,     // Seven seats; without windows behind.
    Truck,   // With a closed box; with an open bed.
    Scooter, // Electric; with a courier's box.
    Bus,
    Count
};
inline constexpr int VehicleTypes = int(VehicleType::Count);
int vehicleLooks(VehicleType);

enum class VehicleWear : uint8_t {
    Parked,  // Locked, under a year and a half of dust.
    Fled,    // A door stands open; a scooter lies on its side.
    Wrecked, // Smashed windows and flat tyres.
    Burnt
};

struct VehicleMake {
    VehicleType type = VehicleType::Sedan;
    uint8_t look = 0, paint = 0; // Any number: they wrap round.
    VehicleWear wear = VehicleWear::Parked;
    bool electric = false;
};
// Door indices are front left/right, rear left/right. On a bus only
// the right hand pair exists. Slot 4 is the luggage lid.
struct VehicleDoor {
    float side, front, back, sill, belt, top;
};
inline constexpr int Boot = 4, FullSwing = 8;
struct VehiclePose {
    uint8_t broken{};
    std::array<uint8_t, Boot + 1> swing{};
    bool operator==(const VehiclePose&) const = default;
};
VehicleDoor vehicleDoor(const VehicleMake&, int index); // side == 0 for missing doors
bool vehicleBoot(const VehicleMake&);
VehiclePose parkedPose(const VehicleMake&);
uint32_t vehicleShape(Library&, const VehicleMake&, const VehiclePose&);
uint32_t vehicleShape(Library&, const VehicleMake&);
glm::vec3 vehicleSize(const VehicleMake&); // Across, up and along, in metres.
float vehicleReach(const VehicleMake&);
// Number plates, the front one first, and then what else is written on.
std::vector<Plate> plates(const VehicleMake&);

} // namespace be::building::kit
