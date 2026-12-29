#include "Renderer/Layer3D.hpp"
#include "Renderer/Renderer2D.hpp"
#include <SDL3/SDL.h>
#include <SDL3/SDL_main.h>
#include <cstdio>
#include <stdexcept>

namespace {
void check(bool ok) {
    if (!ok) throw std::runtime_error("Unexpected mesh layer result");
}

be::Mesh triangle(float z, glm::vec4 color) {
    be::Mesh m;
    for (glm::vec2 p : {glm::vec2(-1,-1),glm::vec2(1,-1),glm::vec2(0,1)})
        m.vertices.push_back({{p,z},{0,0,1},color});
    m.indices={0,1,2};
    return m;
}
}

int main(int argc, char** argv) try {
    auto red=triangle(.4f,{1,0,0,1}), green=triangle(.8f,{0,1,0,1});
    be::Model3D models[]{{&red},{&green}};
    be::Layer3D scene{models};
    scene.gloss=0;
    scene.ambient={1,1,1};
    scene.light={0,0,0};
    be::LayerBuffer buffer;
    auto pixels=buffer.render({64,64},scene);
    check(pixels[4*(32*64+32)]==255 && pixels[3]==0);
    red.vertices[2].position.z=-1;
    pixels=buffer.render({64,64},scene);
    check(pixels[4*(32*64+32)+1]==255 && pixels[4*(58*64+32)]==255);
    bool rejected=false;
    try { (void)buffer.render({0,1},scene); } catch (const std::invalid_argument&) { rejected=true; }
    check(rejected);
    red.indices[1]=4;
    rejected=false;
    try { (void)buffer.render({64,64},scene); } catch (const std::out_of_range&) { rejected=true; }
    check(rejected);
    red.indices[1]=1;
    models[0].transform[3][0]=4;
    pixels=buffer.render({64,64},scene);
    check(pixels[4*(58*64+32)+1]==255);
    models[0].transform=glm::mat4(1);

    be::VideoSystem video;
    be::Window window("Mixed",{640,360});
    be::Renderer2D canvas(window,{640,360});
    scene.preferGpu=true;
    canvas.begin({0,0,255});
    canvas.render3D("view",{64,64},scene);
    canvas.image("view",{10,10,64,64});
    canvas.fill({39,39,8,8},{255,255,0});
    canvas.render3D("view",{96,96},scene);
    canvas.image("view",{100,0,96,96});
    // Replacing a texture already queued for display must not change the earlier draw.
    red.vertices[2].position.z=.4f;
    canvas.render3D("view",{96,96},scene);
    canvas.image("view",{200,0,96,96});
    auto tile=triangle(.4f,{1,1,1,1});
    be::Model3D instances[]{{&tile,glm::mat4(1),{1,0,0}},{&tile,glm::mat4(1),{0,1,0}}};
    for(auto& instance:instances)instance.transform[0][0]=.45f;
    instances[0].transform[3][0]=-.5f;
    instances[1].transform[3][0]=.5f;
    be::Layer3D batch{instances};
    batch.preferGpu=true;
    batch.shadowRadius=2;
    batch.ambient={1,1,1};batch.light={};batch.gloss=0;
    canvas.render3D("batch",{120,80},batch);
    canvas.image("batch",{300,0,120,80});
    auto receiver=triangle(.8f,{1,1,1,1}),caster=triangle(.2f,{1,1,1,1});
    for(auto& vertex:receiver.vertices)vertex.normal={0,0,-1};
    be::Model3D pair[]{{&receiver},{&caster}};
    pair[1].transform[0][0]=pair[1].transform[1][1]=.2f;
    batch.models=pair;batch.ambient={.2f,.2f,.2f};batch.light={.82f,.82f,.82f};
    batch.toLight={.65f,0,-1};
    canvas.render3D("east",{100,100},batch);canvas.image("east",{0,150,100,100});
    batch.toLight.x=-.65f;
    canvas.render3D("west",{100,100},batch);canvas.image("west",{100,150,100,100});
    auto luminous=triangle(.5f,{1,0,0,1});
    for(auto& v:luminous.vertices)v.uv1={.25f,1};
    be::Model3D glow{&luminous};
    glow.surface={.25f,.1f,1,true};
    be::Layer3D dark{std::span(&glow,1)};
    dark.light=dark.ambient={};
    dark.preferGpu=true;
    dark.antialias=true;
    const auto lit=buffer.render({64,64},dark);
    check(lit[4*(32*64+32)]==255);
    canvas.render3D("lamp",{128,128},dark);
    canvas.image("lamp",{440,0,128,128});
    auto* renderer=SDL_GetRenderer(window.handle());
    std::unique_ptr<SDL_Surface,decltype(&SDL_DestroySurface)> frame(
        SDL_RenderReadPixels(renderer,nullptr),SDL_DestroySurface);
    const auto sample=[&](int x,int y) {
        Uint8 r{},g{},b{},a{};
        check(frame && SDL_ReadSurfacePixel(frame.get(),x,y,&r,&g,&b,&a));
        return (int(r)<<16)|(int(g)<<8)|int(b);
    };
    std::printf("backend=%s gpu=%d corners %06x %06x %06x %06x %06x\n",SDL_GetRendererName(renderer),int(canvas.lastLayerOnGpu()),
        sample(11,11),sample(42,42),sample(42,68),sample(148,48),sample(248,48));
    check(sample(330,40)==0xff0000 && sample(390,40)==0x00ff00);
    check(sample(11,11)==0x0000ff && sample(42,42)==0xffff00 &&
          sample(42,68)==0xff0000 && sample(148,48)==0x00ff00 && sample(248,48)==0xff0000);
    check(sample(504,64)==0xff0000);
    if(canvas.lastLayerOnGpu()){
        bool partial=false;
        for(int x=465;x<480;++x){
            const auto px=sample(x,64);
            if((px&255)>0&&(px>>16)>0)partial=true;
        }
        if(argc>1&&std::string_view(argv[1])=="--gpu")check(partial);
        std::printf("shadow east %06x %06x west %06x %06x\n",sample(30,200),sample(69,200),sample(130,200),sample(169,200));
        check(sample(30,200)<sample(69,200)&&sample(130,200)>sample(169,200));
    }
    if(argc>1 && std::string_view(argv[1])=="--gpu")check(canvas.lastLayerOnGpu());
    std::puts(canvas.lastLayerOnGpu() ? "D3D11 canvas passed" : "Portable canvas passed");
    canvas.present();
    return 0;
} catch (const std::exception& e) {
    std::fprintf(stderr,"%s\n", e.what());
    return 1;
}
