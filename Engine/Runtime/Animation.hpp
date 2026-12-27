#pragma once
#include "Modules/Motion/Motion.hpp"
#include "Scene/Entities.hpp"
#include <map>

namespace be::play {
struct Marker { float at{}; std::string name; };
struct Playback {
    motion::Frame frame;
    motion::Root delta; // In the previous root frame, including completed loops.
    std::vector<std::string> events;
};
// Keep the packed library alive for the lifetime of the controller.
class Animator {
    const motion::Library& library_;
    std::map<int,std::vector<Marker>> markers_;
    motion::Pose from_, pose_;
    int clip_=-1;
    float time_{}, fade_{}, elapsed_{};
public:
    explicit Animator(const motion::Library& library):library_(library){}
    void markers(int clip,std::vector<Marker>);
    void play(int clip,float fadeSeconds=.16f,bool restart=false);
    Playback advance(float dt);
    int clip() const { return clip_; }
    bool finished() const;
};
void reach(const motion::Skeleton&,motion::Pose&,int tip,motion::Vec3 target,motion::Vec3 pole,float weight=1);
void applyPose(scene::Registry&,std::span<const scene::Entity>,const motion::Skeleton&,const motion::Pose&);
} // namespace be::play
