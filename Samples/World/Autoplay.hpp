#pragma once
#include "PlayerStart.hpp"
#include "Platform/Paths.hpp"
#include "Renderer/Perspective.hpp"
#include "Renderer/Renderer.hpp"
#include "Runtime/PlayerGoal.hpp"
#include "Runtime/WorldRenderer.hpp"
#include <SDL3/SDL.h>
#include <iostream>

namespace town {
inline void crosshair(Extent size,bool active,const auto& rect) {
    auto x=size.width*.5f,y=size.height*.5f;
    glm::vec4 tint=active?glm::vec4(.15f,1,.76f,1):glm::vec4(.95f);
    for (float q:{-9.f,3.f}) {
        rect(x+q,y-1,6,2,tint);
        rect(x-1,y+q,2,6,tint);
    }
}

// Run the same goal as the headless client, with the actual Vulkan display.
// Never load a player save, an external plugin or network state.
inline int autoplay(Window& window,Renderer& renderer,WorldRenderer& display,WorldMaterials materials,
                    bool smoke,const char* capture) {
    using Wall=std::chrono::steady_clock;
    auto config=options(true);
    config.renderPages=true;
    config.roomLighting=true;
    config.materials=materials;
    WorldRuntime world(config,&display);
    auto start=approach(world);
    play::Logic logic(basePath()/"Assets"/"Town.be");
    if (!logic.poll()) throw std::runtime_error(logic.error());
    inventory::Item hand;
    play::PlayerControl player(world,logic,hand,world.motor().state().facing);
    auto frame=[&](const char* png) {
        auto size=window.pixelSize();
        if (size.width<=0 || size.height<=0) return;
        auto eye=world.local(player.eye());
        auto view=perspectiveView(size,eye,eye+player.forward(),player.fov,.05f,8000.f,float(player.tick())*play::Clock::Step);
        view.cameraCut=!player.tick();
        auto sky=play::Clock{player.tick()}.sample();
        view.solarHour=sky.hour;
        view.exposureEV=float(std::clamp(logic.get("exposure"),-5.,5.));
        view.environment.enabled=true;
        view.environment.clouds=!smoke;
        view.environment.weather=sky.weather;
        std::vector<Sprite> hud;
        crosshair(size,player.target().has_value(),[&](float x,float y,float w,float h,glm::vec4 tint) {
            Sprite s;
            s.rect={x/size.width,y/size.height,w/size.width,h/size.height};
            s.tint=tint;
            s.effect.w=-1;
            hud.push_back(s);
        });
        view.overlay=hud;
        window.setTitle("bEngine | AI playtest | Collect | tick "+std::to_string(player.tick())+" | bag "+std::to_string(hand.count));
        if (!renderer.draw(view,png) && smoke) throw std::runtime_error("Player frame not rendered");
    };
    frame(nullptr);
    auto next=Wall::now();
    auto advance=[&](play::Controls c) {
        SDL_Event event;
        while (SDL_PollEvent(&event))
            if (event.type==SDL_EVENT_QUIT || (event.type==SDL_EVENT_KEY_DOWN && event.key.key==SDLK_ESCAPE))
                throw std::runtime_error("Player test cancelled");
        if (!smoke) std::this_thread::sleep_until(next);
        auto result=player.step(c);
        settle(world);
        if (!smoke || c.action) frame(c.action==play::Action::Open && c.expected==start.door?capture:nullptr);
        if (!smoke) next=std::max(next+std::chrono::nanoseconds(1000000000/play::Clock::Hz),Wall::now());
        return result;
    };
    auto result=play::pursue(player,world.town(),play::Objective::Collect,0,300,advance);
    if (!result) throw std::runtime_error("Collect failed at tick "+std::to_string(player.tick())+" with "+result.failure);
    if (!renderer.streamedParts() || hand.count!=1 || logic.get("loot")!=1)
        throw std::runtime_error("Expected a rendered pickup and loot=1");
    std::cout<<"Collected through the player motor in "<<player.tick()<<" ticks, hand=1, loot=1\n";
    return 0;
}
} // namespace town
