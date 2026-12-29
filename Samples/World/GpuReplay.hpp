#pragma once

#include "../GpuBenchmark.hpp"
#include "PlayerStart.hpp"
#include "Runtime/PlayerGoal.hpp"
#include "Runtime/WorldRenderer.hpp"
#include "Renderer/Perspective.hpp"
#include "Platform/Paths.hpp"
#include "WallView.hpp"
#include "Palette.hpp"
#include <SDL3/SDL.h>
#include <iostream>

namespace town {
// Build the motion once. Replaying the same poses keeps GPU work independent
// of render speed and of the number of physics workers.
inline uint32_t addTrialMaterials(Mesh& mesh){
    const auto floor=addMaterial(mesh,{.35f,.38f,.42f});
    const auto first=uint32_t(mesh.indices.size()),base=uint32_t(mesh.vertices.size());
    for(float z:{-14.f,14.f})for(float x:{-14.f,14.f})
        mesh.vertices.push_back({{x,0,z},{0,1,0},glm::vec4(1)});
    for(auto i:{0u,2u,1u,1u,2u,3u})mesh.indices.push_back(base+i);
    mesh.parts.push_back({first,6,false,floor});
    auto dynamic=addMaterial(mesh,{1,1,1});
    mesh.materials.back().animatedCaster=true;
    mesh.nearShadowRadius=8;
    mesh.farShadowRadius=32;
    return dynamic;
}

template<typename Frame>
void replay(Window& window,Renderer& renderer,const bench::Options& options,bench::Recorder& recorder,Frame make){
    window.show();
    for(uint32_t frame=0;;++frame){
        auto begin=std::chrono::steady_clock::now();
        renderer.beginInput();
        SDL_Event e;
        while(window.pollEvent(e))
            if(e.type==SDL_EVENT_QUIT||e.type==SDL_EVENT_WINDOW_CLOSE_REQUESTED)
                throw std::runtime_error("GPU replay cancelled");
        bench::Load load;
        auto view=make(frame,load);
        options.configure(view);
        if(!renderer.draw(view,options.shot(frame)))throw std::runtime_error("GPU replay presentation changed");
        if(recorder.submitted(renderer,begin,view,load))return;
    }
}

inline void knockdown(Window& window,Renderer& renderer,const bench::Options& options,
                      bench::Recorder& recorder,uint32_t material){
    const auto trace=play::runWall(play::wallCase("knockdown"));
    if(auto failure=play::checkWall("knockdown",trace);!failure.empty())throw std::runtime_error(failure);
    std::cout<<"Knockdown replay | "<<trace.frames.size()<<" steps | knocked "<<trace.knocked
             <<" | blocked "<<trace.blocked<<" | stood "<<trace.stood<<'\n';
    Mesh geometry;
    std::optional<uint32_t> chunk;
    replay(window,renderer,options,recorder,[&](uint32_t frame,bench::Load& load){
        // Start on contact so even a single-frame probe includes the two systems.
        const auto i=uint32_t((frame+trace.knocked-1)%trace.frames.size());
        play::wallGeometry(trace,i+1,geometry,material);
        if(chunk)renderer.removeChunk(*chunk);
        chunk=renderer.addChunk({geometry.vertices,geometry.indices,{}},geometry.parts);
        load.uploaded=geometry.vertices.size()*sizeof(Vertex)+geometry.indices.size()*sizeof(uint32_t);
        const glm::vec3 target{0,1.42f,1.34f};
        auto view=perspectiveView(window.pixelSize(),target+glm::vec3(6,2.6f,3.2f),target,
                                  .85f,.04f,8000.f,float(frame)/60);
        view.cameraCut=!frame||!i;
        view.solarHour=14.5f;
        return view;
    });
    if(chunk)renderer.removeChunk(*chunk);
}

inline void entry(Window& window,Renderer& renderer,WorldRenderer& display,const bench::Options& options,
                  bench::Recorder& recorder,WorldMaterials materials){
    // Use the same isolated building and player motor as world.player.vulkan.
    auto config=town::options(true);
    config.renderPages=config.roomLighting=true;
    config.materials=materials;
    WorldRuntime world(config,&display);
    const auto spawn=approach(world);
    play::Logic logic(basePath()/"Assets"/"Town.be");
    if(!logic.poll())throw std::runtime_error(logic.error());
    inventory::Item hand;
    play::PlayerControl player(world,logic,hand,world.motor().state().facing);
    struct Key {glm::vec3 eye,forward;bool open;};
    std::vector<Key> keys;
    const auto open=[&]{
        const auto* feature=world.town().find(spawn.door);
        if(!feature)throw std::runtime_error("Lost entry door");
        return feature->state.open;
    };
    auto result=play::pursue(player,world.town(),play::Objective::Enter,spawn.door,300,[&](play::Controls c){
        auto step=player.step(c);
        settle(world);
        keys.push_back({world.local(player.eye()),player.forward(),open()});
        return step;
    });
    if(!result||keys.size()<2)throw std::runtime_error("Entry replay failed: "+result.failure);
    const auto firstOpen=std::ranges::find(keys,true,&Key::open);
    if(firstOpen==keys.end()||keys.back().open)throw std::runtime_error("Expected a complete door cycle");
    const auto opening=uint32_t(firstOpen-keys.begin());
    std::cout<<"Entry replay | "<<keys.size()<<" steps | door opens at "<<opening<<'\n';
    const auto end=uint32_t(keys.size()-1);
    glm::vec3 previous{};
    replay(window,renderer,options,recorder,[&](uint32_t frame,bench::Load& load){
        // Cross the threshold in both directions. Keep door collision and mesh
        // on the same revision, including the frame of each state change.
        const auto phase=(frame+opening)%(2*end);
        const auto& key=keys[phase>end?2*end-phase:phase];
        const bool changed=open()!=key.open;
        if(changed){
            if(!world.town().act(spawn.door,key.open?play::Action::Open:play::Action::Close))
                throw std::runtime_error("Cannot replay door transition");
            settle(world,[&](const WorldStats& step){
                load.uploaded+=step.uploadedBytes;
                load.commits+=step.commits;
                load.commit+=step.commitMilliseconds;
                load.ready=std::max(load.ready,step.readyMilliseconds);
            });
        }
        const auto& s=world.stats();
        load.tiles=s.tiles;load.queued=s.queued;load.resident=s.gpuBytes;load.rejected=s.rejected;
        load.desired=s.desired;load.cancelled=s.cancelled;
        load.focusReady=world.ready(worldChunk(world.absolute(key.eye)));
        if(!load.focusReady||open()!=key.open)throw std::runtime_error("Incomplete door transition");
        auto view=perspectiveView(window.pixelSize(),key.eye,key.eye+key.forward,player.fov,.05f,8000.f,float(frame*play::Clock::Step));
        view.cameraCut=!frame||glm::dot(previous,key.forward)<.5f;
        previous=key.forward;
        view.solarHour=17.75f;
        bench::weather(view,frame);
        return view;
    });
}
} // namespace town
