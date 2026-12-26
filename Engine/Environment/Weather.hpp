#pragma once
#include <glm/glm.hpp>
#include <cstdint>
#include <vector>

namespace be {

struct Weather {
    float cover=.42f;       // fractional cloud cover
    float density=.8f;      // extinction scale
    float rain{};           // precipitation before local shelter
    float haze=.003f;       // extinction per metre near sea level
    glm::vec2 wind{5,1};    // metres per second along X,Z
    bool operator==(const Weather&) const = default;
};

struct WeatherKey {
    Weather state;
    float holdSeconds{}, transitionSeconds{};
};

struct WeatherSample {
    Weather state;
    glm::vec2 displacement{};
    float wetness{}; // Overall wetness for consumers without material information.
    // Sealed surfaces, absorbent surfaces, soil and standing water. A legacy
    // sample with no history uses its scalar wetness for all four channels.
    glm::vec4 water{-1.f};
    glm::vec4 surfaceWater() const {return water.x<0?glm::vec4(wetness):water;}
    bool operator==(const WeatherSample&) const = default;
};

// Absolute simulation time keeps wind advection and drying independent of FPS.
// Sampling a save point does not require replaying previous weather updates.
class WeatherCycle {
public:
    explicit WeatherCycle(std::vector<WeatherKey>,float dryingSeconds=75.f);
    double duration() const {return period;}
    WeatherSample sample(double seconds) const;
    static WeatherSample fixed(Weather,double seconds);
private:
    Weather evaluate(double phase,glm::dvec2* integratedWind) const;
    std::vector<WeatherKey> keys;
    double period{};
    float drying{};
    glm::dvec2 drift{};
};

// How finely the camera's own clouds are drawn. Each step up marches more rays
// a frame and closer together. What rests looks alike in all of them within a
// third of a second: the lower ones show it later, and softer while it moves.
enum class CloudQuality : uint8_t {
    Low,    // One ray for sixteen pixels a frame.
    Medium, // One for nine.
    High    // One for four, in shorter steps.
};

struct Environment {
    bool enabled=false;
    bool clouds=true;
    CloudQuality cloudQuality=CloudQuality::Medium;
    float rainVisibility=1.f; // Local shelter only, does not change weather.
    float indirectStrength=1.f;
    WeatherSample weather;
    float cloudBase=720.f,cloudTop=1680.f;
    float cloudScale=1.f;
    glm::vec3 skyTint{1};
    glm::vec3 hazeTint{1};
    bool operator==(const Environment&) const = default;
};
}
