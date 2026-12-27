#pragma once
#include "Audio/Impact.hpp"
#include "Audio/Output.hpp"
#include "Runtime/Actors.hpp"
#include "Runtime/Logic.hpp"
#include <SDL3/SDL.h>

namespace {
using namespace be;
struct Interaction {
    play::Grip grip;
    play::Crowd crowd;
    play::Profiler profiler;
    audio::Mixer mixer;
    std::unique_ptr<audio::Output> sound;
    bool debug{};
    std::string prompt;

    void update(WorldRuntime& w,glm::dvec3 camera,glm::vec3 forward,double dt,SDL_Keycode key,
                inventory::Item& hand,std::optional<play::Agent>& npc,play::Logic& logic) {
        using namespace play;
        auto& t=w.town();
        const auto eye=w.local(camera);
        const auto hit=w.physics()->cast(eye,eye+forward*3.f,0,physics::SeeObstacles);
        auto id=t.select(camera,forward,std::min(3.,3.*hit.fraction+.18));
        prompt.clear();
        if (key==SDLK_Q) {
            if (grip.holding()) grip.drop();
            else grip.grab(w,camera,forward);
        }
        if (grip.holding()) grip.pull(w,camera+glm::dvec3(forward)*1.6);
        if (id) {
            auto& f=*t.find(*id);
            if (key==SDLK_F) t.act(*id,f.state.open?Action::Close:Action::Open);
            if (key==SDLK_L) t.act(*id,f.state.locked?Action::Unlock:Action::Lock);
            if (key==SDLK_X) t.act(*id,Action::Break);
            if (key==SDLK_R || key==SDLK_T) t.act(*id,key==SDLK_R?Action::Take:Action::Store,&hand,0,99);
            prompt=f.state.locked?"L unlock":f.state.open?"F close":"F open / L lock";
            if (f.kind==Kind::Storage && f.state.open) prompt+="  R take T store ("+std::to_string(f.state.items)+")";
            if (f.kind==Kind::Prop) prompt="X break";
        }
        if (key==SDLK_N) {
            double best=40;
            for (auto& [k,d]:t.districts()) for (auto& n:d->nodes) if (n.area==Area::Entry) {
                if (auto dist=glm::distance(camera,n.position);dist<best) {
                    best=dist;
                    npc.emplace();
                    npc->id=1;
                    npc->feet=n.position;
                    npc->hearing=2;
                }
            }
        }
        auto sounds=t.events();
        for(auto& e:sounds) {
            const char* action=e.action==Action::Take?"take":e.action==Action::Break?"break":"use";
            for(auto& signal:logic.dispatch(action,1)) {
                if(signal.name=="investigate") e.audible*=1+float(std::clamp(signal.value,0.,2.));
            }
        }
        logic.dispatch("tick",-dt*.05);
        if (sound && sound->available()) {
            mixer.listener({{eye.x,eye.y,eye.z},{},{forward.x,forward.y,forward.z}});
            for (auto& e:sounds) {
                auto p=w.local(e.position);
                audio::Play how;
                how.placed=true;
                how.position={p.x,p.y,p.z};
                how.gain=e.action==Action::Break?.6f:.19f;
                audio::Impact knock;
                knock.struck.material=e.action==Action::Break?&audio::materials::Glass:&audio::materials::Wood;
                knock.seed=uint32_t(e.id);
                mixer.play(audio::render(knock),how);
            }
        }
        if (!npc || !w.ready(worldChunk(npc->feet))) return;
        Senses senses;
        senses.player=camera-glm::dvec3(0,1.55,0);
        senses.sounds=sounds;
        senses.visible=[&](auto a,auto b){return !w.physics()->cast(w.local(a),w.local(b),0,physics::SeeObstacles);};
        crowd.tick({&*npc,1},t,senses,dt);
    }
};
}
