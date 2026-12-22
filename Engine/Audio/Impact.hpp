#pragma once

#include "Audio/Clip.hpp"

#include <cstdint>
#include <string_view>

namespace be::audio {

// What a thing is made of, as far as hearing goes. One of these per material
// is enough: every pair of materials then has a sound.
struct Material {
    std::string_view name;
    float density = 1000;   // Kilograms per cubic metre.
    float stiffness = 1;    // Young's modulus in GPa. Stiffer is higher, and brighter when struck.
    float loss = .02f;      // Share of the vibration lost per radian. Steel .002, wood .02, rubber .3.
    float thickness = .02f; // Metres, where a piece does not say.
    float grit = 0;         // 0 polished to 1 covered in sand: small cracks under a load.
    float gritTone = 4000;  // Hz around which those lie.
    float loose = 0;        // 0 solid to 1 made of separate parts, such as gravel or leaves.
    float settle = .05f;    // Seconds for loose parts to come to rest.
    float fluid = 0;        // 0 to 1: splashes and bubbles instead of ringing.
};

namespace materials {
inline constexpr Material Concrete{"concrete", 2300, 28, .03f, .15f, .35f, 4600};
inline constexpr Material Asphalt{"asphalt", 2300, 6, .12f, .08f, .55f, 3600};
inline constexpr Material Tile{"tile", 2300, 60, .009f, .01f, .06f, 6500};
inline constexpr Material Terrazzo{"terrazzo", 2400, 45, .015f, .09f, .10f, 5600};
inline constexpr Material Brick{"brick", 1800, 14, .025f, .11f, .4f, 3800};
inline constexpr Material Wood{"wood", 620, 10, .035f, .022f, .08f, 3000};
inline constexpr Material Bamboo{"bamboo", 700, 17, .018f, .008f, .05f, 3800};
inline constexpr Material Steel{"steel", 7800, 200, .0022f, .002f, .02f, 7000};
inline constexpr Material SheetIron{"sheet iron", 7800, 200, .009f, .0007f, .06f, 6000};
inline constexpr Material Aluminium{"aluminium", 2700, 70, .004f, .0015f, .02f, 7000};
inline constexpr Material Glass{"glass", 2500, 70, .003f, .005f, .01f, 9000};
inline constexpr Material Ceramic{"ceramic", 2400, 65, .0045f, .005f, .02f, 8000};
inline constexpr Material Plastic{"plastic", 1000, 1.8f, .06f, .003f, .03f, 4500};
inline constexpr Material Rubber{"rubber", 1150, .02f, .35f, .015f, .02f, 1800};
inline constexpr Material Flesh{"flesh", 1050, .0008f, .9f, .1f, 0, 900};
inline constexpr Material Bone{"bone", 1900, 15, .05f, .006f, .3f, 2600};
inline constexpr Material Cloth{"cloth", 300, .001f, .9f, .004f, .1f, 2600, .3f, .09f};
inline constexpr Material Earth{"earth", 1500, .06f, .5f, .3f, .3f, 1500, .35f, .06f};
inline constexpr Material Gravel{"gravel", 1700, 3, .2f, .2f, .9f, 2900, .9f, .11f};
inline constexpr Material Grass{"grass", 900, .02f, .7f, .2f, .3f, 4200, .75f, .10f};
inline constexpr Material Leaves{"dry leaves", 200, .5f, .3f, .001f, .5f, 5200, 1, .13f};
inline constexpr Material Mud{"mud", 1700, .002f, .9f, .2f, .05f, 1200, .2f, .08f, .45f};
inline constexpr Material Water{"water", 1000, .001f, .9f, .1f, 0, 2500, 0, .16f, 1};
} // namespace materials

enum class Form : uint8_t {
    Lump,  // As long as it is wide: a stone, a bottle, a heel.
    Plate, // A board, a pane, a floor.
    Bar,   // A rod or a pipe, free at both ends.
};

struct Piece {
    const Material* material = &materials::Concrete;
    Form form = Form::Plate;
    float size = 1;      // Metres, the longest side.
    float thickness = 0; // Metres. Zero takes the material's own.
    float held = 0;      // 0 rings freely, 1 pressed against something that damps it.
    uint32_t body = 1;   // Which one it is. The same pipe keeps its own notes from blow to blow.
};

struct Impact {
    Piece striker, struck;
    float mass = 1;  // Kilograms behind the blow.
    float speed = 1; // Metres per second.
    float slide = 0; // Metres per second along the surface.
    float wet = 0;   // 0 dry to 1 under a film of water.
    uint32_t seed = 1; // Where and how exactly it lands.
};

// Decibels at one metre, comparable between impacts, without computing any
// sound. A simulation without a sound device hears with this.
float loudness(const Impact&);
// One mono clip at 48 kHz with its peak near full scale, quiet or loud: the
// game decides how `loudness` becomes a gain.
Clip render(const Impact&);

struct Footstep {
    const Material* ground = &materials::Concrete;
    const Material* sole = &materials::Rubber;
    float weight = 65;  // Kilograms.
    float force = .45f; // 0 creeping to 1 landing from a height.
    float wet = 0;      // 0 dry to 1 under a film of water.
    float depth = 0;    // Metres of standing water: .008 splashes, .08 covers the shoe.
    float hollow = 0;   // 0 solid ground, 1 boards over a cavity.
    float scuff = 0;    // 0 lifted cleanly to 1 dragged.
    uint32_t seed = 1;
};
float loudness(const Footstep&);
Clip render(const Footstep&);

// Something swung through the air that meets nothing. What is heard is the wake
// behind it: thin is high, and twice as fast is eighteen decibels louder.
struct Swing {
    float speed = 12;   // Metres per second where it is fastest.
    float length = .3f; // Metres of it that go about that fast.
    float width = .02f; // Metres across the way it goes.
    float time = .25f;  // Seconds from the first move to the end.
    uint32_t seed = 1;
};
float loudness(const Swing&);
Clip render(const Swing&);

} // namespace be::audio
