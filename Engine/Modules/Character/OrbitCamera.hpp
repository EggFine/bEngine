#pragma once
#include "Modules/Character/Motor.hpp"
#include <array>
#include <optional>
namespace be::character {
struct OrbitCamera {
    // Where the view is held, in metres behind and beside an adult. By default at one
    // distance everywhere, pulled in for as long as something is in the way. With
    // `close`, rooms and passages have a distance of their own, short enough to turn
    // round in, and what pulls the view in further keeps it there until there has been
    // space for a while. So it does not go in and out with every wall it passes.
    struct Framing {
        float distance=3.04f,shoulder=.54f,height=1.52f; // The height above the feet, standing.
        float crouched=.75f; // Nearer by this much when crouched.
        float lift=0;        // Higher by this much where a wall holds the view near, to keep the head in the picture.
        float close=0,closeShoulder=.28f; // Indoors and between walls. Zero: as in the open.
        float snug=0;   // In passages under two metres wide. Zero: as `close`.
        float wait=.8f; // Seconds there must have been space before the view moves back.
        float lag=0;    // Seconds the view is behind the character. Aiming takes it away.
        float rush=0;   // Metres further back at a sprint, in the open.
        float fight=0;  // Metres further back indoors while `embattled`, to see what comes from the side.
        float guard=0,guardShoulder=0; // Higher and further aside while `armed`, so that the body leaves the middle of the picture free.
    } framing;
    // What a level knows about the space the character is in. It takes the place of
    // measuring, as a passage and the rooms off it can then share one distance.
    // `raise` lifts the view above the shoulders. `open` is out of doors, where the other
    // numbers do not count: who comes out gets the whole distance back at once, and only
    // an alley between walls still brings the view closer.
    struct Hint {float distance=1.1f,shoulder=.28f,raise=0;bool open=false;};
    std::optional<Hint> hint;
    bool embattled=false; // Keeps the kind of space it began in, unless that gets narrower.
    glm::vec3 eye{};
    float yaw{}, pitch=-.10f, shoulder=1, boom=2.5f;
    float stature=1.f; // Shoulder aim and camera distance relative to the adult rig.
    float aim{};       // 0 to 1. Aiming eases the camera in closer over the shoulder.
    float armed{};     // 0 to 1. Something to shoot with in the hands, aimed or not.
    void swap(){side=-side;dodging=false;}
    void update(const Motor&,glm::vec2 radians,float dt,bool cut=false);
    glm::vec3 forward() const;
    enum class Space {Open,Room,Passage};
    Space space() const {return within;}
private:
    void steady(const Motor&,glm::vec3 center,float dt,bool snap);
    float side=1,height{},closeness{},guarded{},lifted{};
    bool ready=false;
    // For `close`.
    Space within=Space::Open;
    std::array<float,8> walls{};      // Free way round the head, every eighth of a turn.
    float ceiling{};
    unsigned turnOf{};                // Which of them is measured next.
    bool indoors=false;               // The last hint was of a room.
    float leaving{};                  // Seconds left to go back out of doors without waiting for space.
    float opening{},narrowing{},widening{}; // Seconds the space has looked like another kind.
    glm::vec3 enclosed{},tight{};     // Where it last looked like the kind it is.
    float want=3,free{},asked=3;      // Where the boom rests, for how long there has been space for more, and what was asked for.
    float spare{};                    // The most there has been space for all of that time.
    glm::vec3 blocked{};              // Where it was last pulled in.
    float veiled{};                   // Seconds that bars or a post have been in the way.
    bool dodging=false;               // Over the other shoulder, as this one is in a wall.
    float cramped{},roomy{};
    float lastYaw{},spin{},lateral{},speed{};
    glm::vec2 trail{},trailSpeed{};
    float raised{},wary{};
    float share=1;                    // Of the offset to the side that there is room for.
};
}
