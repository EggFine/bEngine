#include "Environment/Climate.hpp"
#include "Environment/Irradiance.hpp"
#include "Environment/Weather.hpp"
#include "Scene/Mesh.hpp"
#include "Renderer/SceneView.hpp"
#include "Renderer/RoomLight.hpp"
#include <array>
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
    {
        // Seasons, the daily curve and weather.
        Calendar cal;
        const Weather clear{0,.8f,0,.003f,{0,0}},storm{1,1.2f,1,.01f,{12,4}};
        const auto d=date(cal,9.25);
        check(d.day==9&&d.season==Season::Winter&&d.dayOfSeason==1&&std::abs(d.progress-.3125f)<1e-4f,"Calendar date");
        check(date(cal,16.).season==Season::Summer&&date(cal,12.5).season==Season::Spring&&date(cal,5).season==Season::Autumn,"Seasons wrap after a year");
        check(airTemperature(cal,2,15,clear)>airTemperature(cal,2,4,clear)+8,"Afternoon is warmer than dawn");
        check(airTemperature(cal,2,15,clear)>30&&airTemperature(cal,10,15,clear)<12,"Summer is warm, winter cold");
        check(std::abs(airTemperature(cal,3.999,12,clear)-airTemperature(cal,4.001,12,clear))<.05f,"Seasons blend at the boundary");
        check(airTemperature(cal,2,15,storm)<airTemperature(cal,2,15,clear)-4,"Rain and wind cool the afternoon");
        check(feelsLike(5,10,1,0)<feelsLike(5,0,0,0)-6&&feelsLike(5,0,0,6)==11.f,"Wind chill, wet clothes and warmth");
    }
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
    {
        const auto early=cycle.sample(15).surfaceWater(),late=cycle.sample(32).surfaceWater();
        check(early.x>early.y && early.y>early.z && early.x>early.w,"Different uptake times required");
        check(late.x<late.y && late.x<late.z && late.w>0,"A dry pane must not evaporate the road");
        for(int tick=-240;tick<=480;++tick){
            const auto t=double(tick)/16.;
            const auto water=cycle.sample(t).surfaceWater();
            check(glm::all(glm::greaterThanEqual(water,glm::vec4(0)))&&glm::all(glm::lessThanEqual(water,glm::vec4(1))),"Unbounded surface water");
            check(water==cycle.sample(t+cycle.duration()).surfaceWater(),"Drying changed across cycle boundary");
        }
        check(WeatherCycle({{clear,1,1}},0).sample(0).surfaceWater()==glm::vec4(0),"Dry preview retained water");
        check(WeatherCycle::fixed(storm,0).surfaceWater()==glm::vec4(1),"Storm preview was not soaked");
    }
    {
        // Split roof with a courtyard, a raised storey and a projecting awning.
        const std::array<RainRoof::Slab,4> slabs{{
            {{-5,-3},{-1,3},3},{{1,-3},{5,3},3},{{1,-3},{3,2},6},{{-4,3},{-1,4},2.5f}}};
        const RainRoof roof(slabs);
        check(!roof.sheltered({0,1,0}) && !roof.sheltered({-3,3,1}),"Courtyard or rooftop sheltered");
        check(roof.sheltered({-2,1,3.5f}) && !roof.sheltered({-2,2.6f,3.5f}),"Awning height missing");
        check(roof.sheltered({2,4,1}) && !roof.sheltered({4,4,1}) && !roof.sheltered({5,1,1}),"Stepped roof footprint");
        RoomLight::Room room;
        room.low={-5,-3};room.high={-1,3};room.first=room.last={-2,1,1};room.light={0};
        const float floors[]{0,3};
        RoomLight light({},{1,0},floors,{&room,1});
        const auto original=light.words.size();
        light.addRoof(roof);
        const auto total=light.words.size();
        light.addRoof(roof);
        check(light.roofOffset==original && total==original+4+roof.heights.size() && light.words.size()==total,
              "Changing the roof corrupted the room data");
    }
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
