#pragma once
#include <glm/glm.hpp>
#include <cstdint>
#include <span>
#include <vector>

namespace be::character {
// The rest mesh belongs to the asset. A zero travel radius pins a particle.
struct ClothMesh {
    struct Point {
        glm::vec3 rest;
        float travel, backstop; // metres from skin, maximum inward travel
        float stiffness; // attachment stiffness / mass, in 1/s²
    };
    struct Link {
        uint32_t a,b;
        float length, compliance;
        bool warp;
    };
    std::vector<Point> points;
    std::vector<Link> links;
    // Row-major, with optional continuous seam around a sleeve or trouser leg.
    void addPanel(std::span<const Point>,unsigned columns,bool wrap);
};

struct ClothTarget {
    glm::vec3 position, outward; // current skinned position and unit normal in world space
    float compression{};         // additional local bunching at a bend
    float mobility=1;            // reduced by a strap or an outer layer
};
struct ClothCapsule {
    glm::vec3 a,b;
    float radius;
};

class Cloth {
    struct Particle {
        glm::vec3 x,velocity,anchor,old,outward;
        float strain,fold;
    };
    std::vector<Particle> particles;
    std::vector<ClothCapsule> colliders;
    std::vector<float> lambdas, lengths;
public:
    // Output xyz is a world-space correction to linear skinning, w is filtered compression.
    void simulate(const ClothMesh&,std::span<const ClothTarget>,std::span<glm::vec4> output,
                  float seconds, std::span<const ClothCapsule> body={},glm::vec3 wind={});
    void reset(){particles.clear();colliders.clear();}
};
} // namespace be::character
