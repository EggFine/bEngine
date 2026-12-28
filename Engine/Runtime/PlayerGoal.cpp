#include "Runtime/PlayerGoal.hpp"
#include <cmath>

namespace be::play {
namespace {
glm::dvec3 flat(glm::dvec3 d) { d.y=0; return d; }

struct Navigator {
    PlayerControl& player;
    Town& town;
    unsigned budget;
    const std::function<PlayerFrame(Controls)>& advance;
    GoalReport report;

    bool fail(std::string reason) {
        report.failure=std::move(reason);
        return false;
    }

    bool send(Controls c) {
        if (report.ticks==budget) return fail("tick_budget");
        ++report.ticks;
        auto result=advance(c);
        using enum PlayerFrame::Outcome;
        if (result.outcome==NoTarget) return fail("out_of_reach");
        if (result.outcome==WrongTarget) return fail("occluded");
        if (result.outcome==Rejected) return fail("action_rejected");
        return true;
    }

    bool walk(glm::dvec3 to,double tolerance) {
        auto best=glm::length(flat(to-player.feet()));
        unsigned stalled=0;
        for (;;) {
            auto distance=glm::length(flat(to-player.feet()));
            if (distance<=tolerance) break;
            if (distance<best-.025) { best=distance;stalled=0; }
            if (++stalled>18) return fail("movement_blocked");
            auto c=player.lookAt(to);
            c.pitch=-.12f;
            c.drive.movement.y=float(std::clamp((distance-tolerance)*4.,.24,1.));
            if (!send(c)) return false;
        }
        for (int i=0;i<6 && glm::length(player.motion().velocity)>.05f;++i)
            if (!send(player.idle())) return false;
        return true;
    }

    bool use(const Feature& f,Action action) {
        auto c=player.lookAt(f.center);
        c.expected=f.id;
        c.action=action;
        return send(c);
    }

    // Approach on the normal so the capsule clears both jambs. An open front
    // door obstructs the vestibule. Leave other pre-opened doors alone.
    bool cross(Feature f,std::optional<glm::dvec3> exit={}) {
        const auto t=f.turn;
        glm::dvec3 axis=f.half.x>=f.half.z?glm::dvec3(t.y,0,t.x):glm::dvec3(t.x,0,-t.y);
        auto direction=exit?*exit-f.center:f.center-player.feet();
        if (glm::dot(axis,direction)<0) axis=-axis;
        // A new request can start partway through an already-open doorway.
        if (!(exit && f.state.open) && !walk(f.center-axis*(f.exterior?1.5:.73),.11)) return false;
        bool opened=!f.state.open && !f.state.broken;
        if (opened && !use(f,Action::Open)) return false;
        if (!walk(f.center+axis*.83,f.exterior?.1:.2)) return false;
        if (glm::dot(player.feet()-f.center,axis)<.45) return fail("threshold_not_crossed");
        if ((opened || (f.exterior && !f.state.broken)) && !use(f,Action::Close)) return false;
        auto face=player.lookAt(player.eye()+axis);
        face.pitch=-.25f;
        return send(face);
    }

    // Past the threshold the nearest graph node is already the room. If
    // still standing in its entry, finish crossing before turning sideways.
    std::optional<Feature> entrance(const Step& first,const Feature& target) const {
        if (first.area!=Area::Room) return {};
        for (const auto& [key,d]:town.districts()) for (const auto& f:d->features) {
            if (!f.exterior || f.kind!=Kind::Door || f.building!=target.building ||
                !f.state.open || f.state.broken || f.node>=d->nodes.size() ||
                glm::length(flat(f.center-player.feet()))>1.) continue;
            for (auto i:d->nodes[f.node].links)
                if (d->nodes.at(i).position==first.position) return f;
        }
        return {};
    }

    bool locate(Objective goal) {
        if (!report.target && goal==Objective::Collect) {
            // The map supplies locations only. A closed, empty or unreachable
            // cabinet must still be discovered and tested through the controls.
            double best=24;
            for (auto& [key,d]:town.districts()) for (auto& f:d->features) {
                if (f.kind!=Kind::Storage) continue;
                double distance=glm::length(f.center-player.eye());
                if (distance<best) { best=distance;report.target=f.id; }
            }
        } else if (!report.target) {
            for (auto& seen:player.visible()) {
                if (goal==Objective::Enter && seen.feature.kind!=Kind::Door) continue;
                report.target=seen.feature.id;
                break;
            }
        }
        const auto* feature=town.find(report.target);
        if (!feature) return fail("no_destination");
        // Streaming can replace the district after any tick. Only keep copies.
        auto target=*feature;
        if (goal==Objective::Enter) {
            if (target.kind!=Kind::Door) return fail("expected_door");
            return cross(target);
        }
        if (goal==Objective::Collect && target.kind!=Kind::Storage) return fail("expected_storage");
        if (goal==Objective::Collect && player.target()!=target.id) {
            auto path=town.route(player.feet(),target.center,true);
            if (!path) return fail("no_route");
            if (auto door=entrance(path.steps.front(),target))
                if (!cross(*door,path.steps.front().position)) return false;
            for (size_t i=0;i<path.steps.size();++i) {
                const auto& point=path.steps[i];
                if (point.gate) {
                    auto door=town.find(point.gate);
                    if (!door) return fail("missing_gate");
                    std::optional<glm::dvec3> exit;
                    if (!i && path.steps.size()>1) exit=path.steps[1].position;
                    if (!cross(*door,exit)) return false;
                } else if (point.area==Area::Stair || point.area==Area::Entry ||
                           (point.area==Area::Street && i && glm::distance(player.feet(),point.position)>3.)) {
                    if (!walk(point.position,point.area==Area::Stair?.15:.28)) return false;
                }
            }
        }
        if (player.target()!=target.id) {
            if (!walk(target.center,1.45) || !send(player.lookAt(target.center))) return false;
        }
        if (player.target()!=target.id) return fail("target_not_in_sight");
        if (goal==Objective::Approach) return true;
        if (!target.state.open && !use(target,Action::Open)) return false;
        return use(target,Action::Take);
    }
};
} // namespace

GoalReport pursue(PlayerControl& player,Town& town,Objective objective,Id target,unsigned budget,
                  const std::function<PlayerFrame(Controls)>& advance) {
    Navigator controller{player,town,budget,advance,{target,0,{}}};
    controller.locate(objective);
    return controller.report;
}
} // namespace be::play
