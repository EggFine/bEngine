#pragma once

#include <glm/glm.hpp>
#include <cstdint>
#include <span>
#include <vector>

namespace be {

// Highest rain blocker per column in the local frame of a building. Keep
// courtyards open, even when the surrounding rooms share a single draw.
struct RainRoof {
    struct Slab { glm::vec2 low,high; float height; };
    RainRoof() = default;
    explicit RainRoof(std::span<const Slab>);
    bool sheltered(glm::vec3 local) const;
    glm::vec2 low{};
    glm::uvec2 size{};
    float step=.25f;
    std::vector<float> heights;
};

// How much of the sky's light reaches points inside a building, for
// Renderer::addRooms. Shaders look it up by position (Rooms.slang), so walls,
// furniture and people in a room all darken alike, and nothing has to be baked
// into what is drawn. It holds shares of the sky, not colours: the time of day
// and the weather change without working it out again.
//
// Rooms are upright boxes in a frame of the building, in metres with Y up.
// Those of a storey do not overlap. Whatever lies in none of them is outdoors.
struct RoomLight {
    // The light at one point: its mean over all directions a surface may face,
    // 1 being what level ground gets under the open sky, and where it comes
    // from, in the building's frame, no longer than 1. Zero: from everywhere alike.
    static uint32_t pack(float level, glm::vec3 towards);
    // Optional local detail for the light field, also in building space.
    // The sky visible through a vertical opening lies between the sines
    // of two elevation angles (a distant roof and an overhang).
    struct Aperture {
        glm::vec3 middle{};
        glm::vec2 outward{1, 0}; // One of the four wall normals, X and Z.
        float width{}, height{}, transmission{1}, horizon{}, limit{1};
    };
    struct Occluder {
        glm::vec3 low{}, high{};
        float density{1}; // Average coverage of a porous or open object.
    };
    struct Room {
        int storey = 0;
        glm::vec2 low{}, high{};      // Its box along X and Z, up to the middle of its walls.
        glm::vec3 first{}, last{};    // The outermost samples.
        glm::uvec3 count{1};          // Samples along X, Y and Z, at most 255 each.
        std::vector<uint32_t> light;  // Packed, along X first, then Y, then Z.
        std::vector<Aperture> apertures;
        std::vector<Occluder> occluders;
    };

    RoomLight() = default;
    // `floors` holds the height of every storey's floor from the lowest up, and
    // last the top of the highest. The frame stands at `origin`, turned about +Y
    // by an angle given as its cosine and sine. Any thread may make one.
    RoomLight(glm::vec3 origin, glm::vec2 turn, std::span<const float> floors, std::span<const Room> rooms);
    void addRoof(const RainRoof&);
    uint32_t roofOffset{};
    float roofMargin{};

    [[nodiscard]] bool empty() const { return words.empty(); }
    glm::vec3 origin{};
    glm::vec2 turn{1, 0};
    glm::vec3 low{}, high{};     // Of all rooms, in the frame.
    uint32_t storeys{}, across{}; // Storeys, and cells along X of the table that finds a room.
    std::vector<uint32_t> words; // As the shaders read it.
};

} // namespace be
