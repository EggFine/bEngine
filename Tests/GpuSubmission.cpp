#include "../Samples/Sandbox/WaterFixture.hpp"
#include "Core/Log.hpp"
#include "Renderer/FreeCamera.hpp"
#include "Renderer/Perspective.hpp"
#include "Renderer/Renderer.hpp"
#include <SDL3/SDL.h>
#include <algorithm>
#include <cmath>
#include <deque>
#include <iostream>
#include <numeric>
#include <stdexcept>

namespace {
using namespace be;
void require(bool ok,const char* what){
    if(!ok)throw std::runtime_error(what);
}

void checkWater(const Snapshot& dry,const Snapshot& wet){
    require(dry.width==wet.width&&dry.height==wet.height,"Water output size changed");
    uint32_t changes{};
    for(uint32_t y=0;y<dry.height;++y)for(uint32_t x=0;x<dry.width;++x){
        const auto at=(size_t(y)*dry.width+x)*4;
        if(std::equal(dry.rgba.data()+at,dry.rgba.data()+at+3,wet.rgba.data()+at))continue;
        // Allow the one-pixel boundary to sample across the two receivers.
        require(x+1>=dry.width/2,"Reflection affected the dry receiver");
        ++changes;
    }
    require(changes>100,"Ray query missed the water fixture");
    std::cout<<"Water reflection changed "<<changes<<" pixels\n";
}

void exercise(const std::filesystem::path& bin,ValidationLog& validation) {
    auto log=makeLogger({});
    VideoSystem video;
    constexpr Extent size{640,360};
    Window window("GPU frame accounting",size,WindowApi::Vulkan);
    auto scene=sandbox::waterFixture();
    for(auto& p:scene.mesh.parts)p.drawDistance=500;
    RendererOptions options;
    options.shaderDirectory=bin/"Shaders";
    options.maxSamples=1;
    options.validation=true;
    options.allowRayToggle=true;
    options.detailedTimings=true;
    Renderer renderer(window,*log,validation,options,scene.mesh);
    window.show();
    auto view=FreeCamera(scene,size).view(size,0,false);
    view.solarHour=15;
    struct Expected {FrameKey key;bool shadows,reflections,details,clouds;float scale;};
    std::deque<Expected> pending;
    uint64_t number=0,previousGeneration=0;
    bool cpuChecked=false,gpuChecked=false;
    const auto frame=[&]{
        renderer.beginInput();
        require(renderer.draw(view),"Unexpected presentation retry");
        auto id=renderer.lastSubmission();
        require(id.submission==++number&&id.generation>=previousGeneration&&id.generation,"Invalid submission id");
        previousGeneration=id.generation;
        const auto done=renderer.timings();
        if(done.key.submission){
            require(!pending.empty()&&pending.front().key==done.key,"Result from a different frame");
            auto expected=pending.front();
            pending.pop_front();
            require(done.presented&&done.inputTimed&&done.samples==1,"Missing completion state");
            require(done.renderWidth==uint32_t(float(done.width)*expected.scale)&&
                    done.renderHeight==uint32_t(float(done.height)*expected.scale),"Mismatched render resolution");
            require(done.rayShadows==expected.shadows&&done.rayReflections==expected.reflections,
                    "Settings attributed to the wrong generation");
            if(done.countsValid){
                require(done.passTriangles[FrameTimings::Scene]==6,"Scene count includes prepass or misses CPU draws");
                require(done.lod.submittedTriangles==6,"Missing matched LOD triangles");
                if(done.gpuDriven)gpuChecked=true;else cpuChecked=true;
            }
            if(done.timed){
                const auto sum=std::accumulate(done.gpu.begin(),done.gpu.end(),0.f);
                require(std::abs(sum-done.gpuTotal)<std::max(.02f,sum*.0001f),"Overlapping GPU intervals");
                require(done.measured[FrameTimings::Upload]==expected.details,"Lost timestamp options");
                require(done.measured[FrameTimings::Pyramid]==(expected.details&&done.occlusion),"Hi-Z timestamp mismatch");
                if(expected.details){
                    require(done.measured[FrameTimings::SnapshotCopy],"Snapshot not attributed");
                    require(done.measured[FrameTimings::Opaque],"Opaque commands not attributed");
                    require(done.measured[FrameTimings::CloudResolve]==expected.clouds,"Wrong cloud history");
                    require(done.measured[FrameTimings::Classify]==done.gpuDriven,"Wrong command path");
                }
            }else require(std::ranges::none_of(done.measured,[](bool v){return v;}),"Stale timestamp");
        }else require(!done.timed&&pending.size()<2,"Missing completed slot");
        pending.push_back({id,renderer.rayShadows(),renderer.rayReflections(),options.detailedTimings,
                           view.environment.enabled&&view.environment.clouds,options.resolutionScale});
    };
    const auto capture=[&]{
        renderer.requestSnapshot(uint32_t(window.pixelSize().width));
        frame();
        auto result=renderer.takeSnapshot(true);
        require(result.has_value(),"Missing screenshot");
        return std::move(*result);
    };
    view.gpuDriven=false;
    auto initial=capture();
    view.occlusionCulling=false;
    require(initial.rgba==capture().rgba,"Hi-Z changed visible pixels");
    view.gpuDriven=true;
    view.occlusionCulling=true;
    require(initial.rgba==capture().rgba,"CPU/GPU draw disagreement");
    auto generation=previousGeneration;
    renderer.displayChanged();
    require(capture().rgba==initial.rgba&&previousGeneration>generation,"Lost swapchain generation");
    const auto change=[&](bool shadows,bool reflections){
        options.rayShadows=shadows;
        options.rayReflections=reflections;
        require(renderer.reconfigure(options,scene.mesh),"Reconfigure failed");
        require(renderer.rayShadows()==shadows&&renderer.rayReflections()==reflections,"Ray flags changed");
        return capture();
    };
    if(renderer.supportsRayQueries()){
        checkWater(initial,change(false,true));
        auto both=change(true,true);
        auto shadows=change(true,false);
        checkWater(shadows,both);
        require(initial.rgba==change(false,false).rgba,"Ray toggle did not restore raster output");
    }
    renderer.reloadShaders(options.shaderDirectory);
    require(initial.rgba==capture().rgba,"Shader reload changed the raster scene");
    options.resolutionScale=.75f;
    require(renderer.reconfigure(options,scene.mesh),"Resolution reconfigure failed");
    require(capture().width==initial.width,"Render scale changed output size");
    require(SDL_SetWindowSize(window.handle(),800,450)&&SDL_SyncWindow(window.handle()),"Window resize failed");
    auto resized=capture();
    require(resized.width==uint32_t(window.pixelSize().width),"Resized capture has the old resolution");
    require(SDL_SetWindowSize(window.handle(),size.width,size.height)&&SDL_SyncWindow(window.handle()),"Window restore failed");
    options.resolutionScale=1;
    options.reverseDepth=true;
    require(renderer.reconfigure(options,scene.mesh),"Reverse-depth reconfigure failed");
    const auto& eye=*scene.camera;
    view=perspectiveView(size,eye.position,eye.position+eye.forward,eye.verticalFov,.05f,200.f,0,true);
    view.cameraCut=true;
    view.occlusionCulling=false;
    auto reverse=capture();
    view.occlusionCulling=true;
    require(reverse.rgba==capture().rgba,"Reverse-depth Hi-Z changed visible pixels");
    view.environment.enabled=true;
    view.environment.clouds=true;
    capture();
    for(auto& p:scene.mesh.parts)p.drawDistance=0;
    renderer.reloadScene(scene.mesh);
    options.detailedTimings=false;
    require(renderer.reconfigure(options,scene.mesh),"Disabling detailed timing failed");
    for(unsigned i=0;i<7;++i){
        view.environment.clouds=i==1||i>=3;
        view.cameraCut=i==4;
        view.seconds=float(i)/60;
        capture();
        if(i>=2)require(!renderer.timings().occlusion,"Unbounded geometry launched Hi-Z");
    }
    // A build with Tests/Planar.slang exercises the optional two-layer
    // atlas. Its second half must be initialized even if the first is empty.
    if(renderer.timings().mirrored){
        const auto layers=[&](uint32_t expected){
            const auto id=number+1;
            do { capture(); } while(renderer.timings().key.submission<id && number<id+4);
            const auto t=renderer.timings();
            require(t.key.submission==id&&t.mirrorLayers==expected&&t.mirrored==(expected!=0),
                    "Mirror capture reused the wrong atlas layers");
        };
        view.reflectionPlanes={0,-2};
        layers(2);
        view.captureReflections=false;
        layers(0);
        view.captureReflections=true;
        for(auto& m:scene.mesh.materials)m.waterSurface=true;
        renderer.reloadScene(scene.mesh);
        view.reflectionPlanes={0,0};
        layers(1);
        layers(0);
        view.reflectionPlanes={0,-2};
        layers(2);
        layers(0);
        std::cout<<"Checked two-plane captures and empty atlas reuse\n";
    }
    require(cpuChecked,"Missing CPU counter test");
    std::cout<<number<<" submissions, "<<previousGeneration<<" generations, GPU-driven "<<gpuChecked<<"\n";
}
} // namespace

int main(int,char** argv)try{
    be::ValidationLog validation;
    exercise(std::filesystem::absolute(argv[0]).parent_path(),validation);
    require(!validation.errors&&!validation.warnings,"Vulkan validation messages");
    return 0;
}catch(const std::exception& e){std::cerr<<e.what()<<'\n';return 1;}
