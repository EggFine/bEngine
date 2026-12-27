#pragma once
#include "Runtime/Session.hpp"
#include <SDL3/SDL.h>
#include <algorithm>

namespace {
using namespace be;
struct Remote {
    play::Client client;
    double since{},inputAge=1;
    bool update(WorldRuntime& w,double dt,glm::vec2 move,glm::dvec3& camera,glm::vec3 forward,
                SDL_Keycode action,inventory::Item& hand,std::string& prompt) {
        const auto changed=client.poll();
        if(client.closed()) throw std::runtime_error("Server disconnected");
        since=changed?0:since+dt;
        inputAge+=dt;
        const auto& state=client.state();
        auto self=client.sample(state.self,since*10);
        if(!self) return false;
        camera=self->feet+glm::dvec3(0,1.55,0);
        hand.count=self->items;
        client.apply(w.town());
        play::Input input;
        input.move=glm::length(move)>1?glm::normalize(move):move;
        prompt="Connected  /  "+std::to_string(state.players.size())+" actors";
        if(auto id=w.town().select(camera,forward,3)) {
            auto& f=*w.town().find(*id);
            using play::Action;
            prompt=f.state.open?"F close":"F open";
            if(f.kind==play::Kind::Storage) prompt+="  R take  T store";
            input.feature=*id;
            switch(action) {
            case SDLK_F:input.action=f.state.open?Action::Close:Action::Open;break;
            case SDLK_L:input.action=f.state.locked?Action::Unlock:Action::Lock;break;
            case SDLK_R:input.action=Action::Take;break;
            case SDLK_T:input.action=Action::Store;break;
            case SDLK_X:input.action=Action::Break;break;
            default:input.feature=0;break;
            }
        }
        if(inputAge>=play::Clock::Step || input.feature) {client.send(input);inputAge=0;}
        return true;
    }
    void markers(WorldRuntime& w,std::vector<glm::vec3>& out) const {
        for(auto& actor:client.state().players) {
            if(actor.id==client.state().self) continue;
            auto p=w.local(client.sample(actor.id,since*10)->feet);
            out.push_back(p+glm::vec3(0,.4f,0));
            out.push_back(p+glm::vec3(0,1.2f,0));
        }
    }
};
}
