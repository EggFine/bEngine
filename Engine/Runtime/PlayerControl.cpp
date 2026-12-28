#include "Runtime/PlayerControl.hpp"
#include <cmath>

namespace be::play {
std::optional<Id> pick(WorldRuntime& world, glm::dvec3 eye, glm::vec3 forward, double reach) {
    const auto from=world.local(eye);
    auto hit=world.physics()->cast(from,from+forward*float(reach),0,physics::SeeObstacles);
    return world.town().select(eye,forward,std::min(reach,reach*hit.fraction+.18));
}

PlayerControl::PlayerControl(WorldRuntime& world,Logic& logic,inventory::Item& hand,float heading)
    :world_(world),logic_(logic),hand_(hand),yaw_(heading) {}

glm::vec3 PlayerControl::forward() const {
    auto c=std::cos(pitch_);
    return {std::sin(yaw_)*c,std::sin(pitch_),-std::cos(yaw_)*c};
}

Controls PlayerControl::idle() const {
    Controls c;
    c.drive.heading=yaw_;
    c.pitch=pitch_;
    return c;
}
Controls PlayerControl::lookAt(glm::dvec3 position) const {
    auto d=position-eye();
    auto c=idle();
    c.drive.heading=float(std::atan2(d.x,-d.z));
    c.pitch=float(std::atan2(d.y,std::hypot(d.x,d.z)));
    return c;
}

std::optional<Id> PlayerControl::target() const { return pick(world_,eye(),forward()); }

std::vector<Seen> PlayerControl::visible() const {
    const auto origin=eye();
    const glm::dvec3 dir=forward(),right{std::cos(yaw_),0,std::sin(yaw_)},up=glm::cross(right,dir);
    const double slope=std::tan(.5*fov);
    std::vector<Seen> seen;
    for (const auto& [key,tile]:world_.town().districts()) for (const auto& f:tile->features) {
        auto d=f.center-origin;
        double z=glm::dot(d,dir);
        if (z<=0 || z>12 || std::abs(glm::dot(d,up))>slope*z || std::abs(glm::dot(d,right))>slope*z*aspect) continue;
        double distance=glm::length(d);
        if (distance>12) continue;
        glm::vec3 aim=d/distance;
        if (pick(world_,origin,aim,12.)!=f.id) continue;
        seen.push_back({f,distance,pick(world_,origin,aim)==f.id});
    }
    std::ranges::sort(seen,[](auto& a,auto& b){
        return a.distance==b.distance?a.feature.id<b.feature.id:a.distance<b.distance;
    });
    return seen;
}

PlayerFrame PlayerControl::step(Controls c) {
    if (!std::isfinite(c.drive.heading) || !std::isfinite(c.pitch) || !(glm::length(c.drive.movement)<=1.415f))
        throw std::invalid_argument("Invalid player controls");
    if (!world_.ready(worldChunk(feet()))) throw std::runtime_error("Player tile is not ready");
    yaw_=c.drive.heading;
    pitch_=std::clamp(c.pitch,-1.55334f,1.55334f);
    world_.update(feet(),Clock::Step,&c.drive);
    PlayerFrame frame;
    if (c.action) {
        frame.picked=target().value_or(0);
        if (!frame.picked) frame.outcome=PlayerFrame::Outcome::NoTarget;
        else if (c.expected && c.expected!=frame.picked) frame.outcome=PlayerFrame::Outcome::WrongTarget;
        else frame.outcome=world_.town().act(frame.picked,*c.action,&hand_,0,99)
            ?PlayerFrame::Outcome::Accepted:PlayerFrame::Outcome::Rejected;
    }
    ++tick_;
    auto events=world_.town().events();
    dispatchInteractions(logic_,events,Clock::Step,[&](auto& signal){frame.signals.push_back(signal);});
    return frame;
}
} // namespace be::play
