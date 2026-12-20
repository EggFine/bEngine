#include "Environment/Irradiance.hpp"
#include "Environment/Weather.hpp"
#include "Scene/Mesh.hpp"
#include "Renderer/SceneView.hpp"
#include <cmath>
#include <cstdio>
#include <stdexcept>

using namespace be;
namespace {
void check(bool ok,const char* message){
    if(!ok)throw std::runtime_error(message);
}
void slab(Mesh& mesh,float y,glm::vec3 tint){
    auto base=uint32_t(mesh.vertices.size());
    for(glm::vec2 xz: {glm::vec2(-8,-8),glm::vec2(8,-8),glm::vec2(8,8),glm::vec2(-8,8)})
        mesh.vertices.push_back({{xz.x,y,xz.y},{0,1,0},{tint,1.f}});
    mesh.parts.push_back({uint32_t(mesh.indices.size()),6,false,0});
    for(auto i:{0u,1u,2u,0u,2u,3u})mesh.indices.push_back(base+i);
}
}
int main()try{
    Weather clear{.14f,.5f,0,.002f,{3,1}},storm{1,1.2f,1,.018f,{7,4}};
    WeatherCycle cycle({{clear,14,4},{storm,8,4}},10);
    check(cycle.duration()==30,"cycle duration");
    check(cycle.sample(14).state==clear&&cycle.sample(18).state==storm,"transition boundaries");
    auto a=cycle.sample(16),b=cycle.sample(46);
    check(std::abs(a.state.rain-.5f)<.00001f&&a.state==b.state,"weather interpolation");
    check(std::abs(b.displacement.x-a.displacement.x-138.f)<.001f,"wind integral across loop");
    check(cycle.sample(30).wetness>.5f&&cycle.sample(41).wetness==0.f,"wetness decay");
    check(cycle.sample(29.99).displacement.x<cycle.sample(30.01).displacement.x,"wind continuity");
    check(cycle.sample(77.5)==cycle.sample(77.5),"deterministic seek");
    bool invalid=false;
    try{WeatherCycle empty({});}catch(const std::invalid_argument&){invalid=true;}
    check(invalid,"empty track accepted");

    Mesh scene;scene.materials.emplace_back();
    slab(scene,0,{.86f,.083f,.03f});
    ProbeSettings opts{{-7.5f,-1.5f,-7.5f},{7.5f,6.f,7.5f},1.f,{.25f,1,0},24,64};
    auto exposed=bakeIrradiance(scene,opts);
    const auto offset=4*((7*3*exposed->size.y+2)*exposed->size.x+7);
    const auto sun=offset+4*exposed->size.x*exposed->size.y;
    check(exposed->rgba[offset+3]>240,"open sky blocked");
    check(exposed->rgba[sun]>100&&exposed->rgba[sun]>exposed->rgba[sun+1]*2,"red ground did not bounce");
    slab(scene,3,{.7f,.7f,.7f});
    auto roof=bakeIrradiance(scene,opts);
    check(roof->rgba[offset+3]<45,"roof light leak");
    check(roof->rgba[sun]<exposed->rgba[sun]/3,"roof did not block bounced sun");
    const auto lamp=sun+4*exposed->size.x*exposed->size.y;
    const PointLight bulb{{0,1.6f,0,4},{1,.61f,.31f,3}};
    const auto room=bakeIrradiance(scene,opts,{&bulb,1});
    check(roof->rgba[lamp]==0&&room->rgba[lamp]>24&&room->rgba[lamp]>room->rgba[lamp+1]*2,
          "indoor lamp bounce lost");
    scene.parts[1].drawDistance=80;
    scene.parts[1].placement={1,0};
    scene.parts[1].originHeight={20,0,0,-1};
    auto shifted=bakeIrradiance(scene,opts);
    check(exposed->rgba==shifted->rgba,"transformed instance still occludes");
    std::printf("Probe sky %u -> %u, red transfer %u -> %u\n",exposed->rgba[offset+3],
                roof->rgba[offset+3],exposed->rgba[sun],roof->rgba[sun]);
    return 0;
}catch(const std::exception& e){std::fprintf(stderr,"%s\n",e.what());return 1;}
