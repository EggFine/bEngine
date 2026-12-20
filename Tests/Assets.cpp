#include "Assets/Gltf.hpp"
#include "Renderer/FreeCamera.hpp"
#include "Renderer/TemporalHistory.hpp"
#include "Renderer/Daylight.hpp"
#include "Hud.hpp"

#include <array>
#include <chrono>
#include <cmath>
#include <cstdio>
#include <filesystem>
#include <fstream>
#include <stdexcept>

namespace {

namespace fs = std::filesystem;

void require(bool ok, const char* text) {
    if (!ok) throw std::runtime_error(text);
}

void externalBuffers() {
    const auto id = std::to_string(std::chrono::steady_clock::now().time_since_epoch().count());
    const auto dir = fs::temp_directory_path() / (u8"bEngine-模型-" + std::u8string(id.begin(),id.end()));
    require(fs::create_directory(dir),"Could not make temporary directory");
    const auto model = dir / u8"三角形.gltf";
    const auto bin = dir / "triangle data.bin";
    const std::array<float,9> xyz{0,0,0, 1,0,0, 0,1,0};
    std::ofstream(bin,std::ios::binary).write(reinterpret_cast<const char*>(xyz.data()), sizeof(xyz));
    std::ofstream(model) << R"({
        "asset":{"version":"2.0"},
        "buffers":[{"uri":"triangle%20data.bin","byteLength":36}],
        "bufferViews":[{"buffer":0,"byteLength":36,"byteStride":12}],
        "accessors":[{"bufferView":0,"componentType":5126,"count":3,"type":"VEC3","min":[0,0,0],"max":[1,1,0]}],
        "materials":[{"pbrMetallicRoughness":{"baseColorFactor":[1,0.5,0.2,1],"roughnessFactor":0.25}}],
        "meshes":[{"primitives":[{"attributes":{"POSITION":0},"material":0}]}],
        "nodes":[{"translation":[3,2,1],"children":[1]},{"mesh":0,"scale":[-2,3,1]}],
        "scenes":[{"nodes":[0]}],"scene":0
    })";
    const auto scene = be::loadGltf(model);
    const auto& mesh = scene.mesh;
    require(mesh.vertices.size()==3 && mesh.indices.size()==3,"Invalid triangle");
    require(mesh.minimum==glm::vec3(1,2,1) && mesh.maximum==glm::vec3(3,5,1),"Node transform failed");
    require(mesh.parts[0].originHeight==glm::vec4(3,2,1,3),"World-space plant pivot or height lost");
    const auto vertex = [&](size_t i) { return mesh.vertices.at(mesh.indices[i]).position; };
    const auto winding = glm::cross(vertex(1)-vertex(0),vertex(2)-vertex(0));
    require(winding.z>0 && mesh.vertices[0].normal.z>.99f,"Mirrored winding or generated normal failed");
    require(mesh.materials.size()==1 && mesh.materials[0].roughness==0.25f,"Missing material");
    be::FreeCamera fit(scene,{720,1280});
    for (const auto& v : mesh.vertices) {
        const auto p=fit.view({720,1280},0,false).viewProjection*glm::vec4(v.position,1);
        require(std::abs(p.x)<p.w && std::abs(p.y)<p.w && p.z>0 && p.z<p.w,"Camera did not frame geometry");
    }
    fs::remove(bin);
    bool missing = false;
    try { (void)be::loadGltf(model); } catch (const std::exception&) { missing = true; }
    require(missing,"Missing external buffer was accepted");
    fs::remove(model);
    fs::remove(dir);
}

void packedScene() {
    const auto scene = be::loadGltf("Cloister.glb");
    const auto& mesh = scene.mesh;
    require(scene.camera.has_value(),"Missing authored camera");
    require(mesh.parts.size()>100 && mesh.indices.size()>300000,"Scene graph incomplete");
    bool mask = false, normal = false, orm = false;
    for (const auto& part : mesh.parts) {
        const auto& m = mesh.materials.at(part.material);
        mask |= m.alpha == be::AlphaMode::Mask;
        for (unsigned i=0;i<m.textures.size();++i) {
            if (m.textures[i]<0) continue;
            const auto& texture = mesh.textures.at(size_t(m.textures[i]));
            require(texture.srgb==(i==0 || i==4),"Invalid color space");
            require(texture.rgba.size()==size_t(texture.width)*texture.height*4,"Wrong texture byte count");
        }
        normal |= m.textures[2] >= 0;
        orm |= m.textures[1]>=0 && m.textures[1]==m.textures[3];
    }
    require(mask && normal && orm,"Missing alpha mask, normal map or shared ORM map");

    const be::Extent viewport{1280,720};
    be::FreeCamera camera(scene,viewport);
    const auto start = camera.view(viewport,0,false);
    require(start.eye==scene.camera->position,"Wrong starting viewpoint");
    camera.update({},{0,0,1,false},0.25f);
    const auto travel = glm::length(camera.view(viewport,0,false).eye-start.eye);
    camera.update({.resetView=true},{},0);
    camera.update({},{1,0,1,false},0.25f);
    const auto diagonal = glm::length(camera.view(viewport,0,false).eye-start.eye);
    require(travel>0 && std::abs(travel-diagonal)<0.0001f,"Unequal diagonal movement");
    camera.update({.dragX=100,.dragY=10000,.wheel=2},{0,1,0,true},0.05f);
    const auto moved = camera.view(viewport,0,false);
    require(moved.eye.y>start.eye.y && std::isfinite(glm::determinant(moved.viewProjection)),"Invalid look/flight");
    camera.update({.resetView=true},{},0);
    require(camera.view(viewport,0,false).viewProjection==start.viewProjection,"Camera reset failed");
    std::vector<be::Sprite> sprites;
    layoutHud(sprites,{640,360},60,false,true,true);
    for (auto s : sprites) {
        require(s.rect.x>=0 && s.rect.y>=0 && s.rect.x+s.rect.z<=1 && s.rect.y+s.rect.w<=1,"HUD clipping");
    }
}

void temporalInputs() {
    const be::Extent size{1280,720};
    be::StaticScene scene;
    scene.mesh.minimum = {-1,-1,-1};
    scene.mesh.maximum = {1,1,1};
    be::FreeCamera camera(scene,size);
    const auto first = camera.view(size,0,false);
    be::TemporalHistory history;
    auto start = history.begin(first,size,size,false);
    require(start.reset && start.jitterPixels==glm::vec2(0),"First frame must be clean");
    history.presented(first);
    auto stable = history.begin(first,{853,480},size,true);
    require(!stable.reset && stable.clipToPrevious==glm::mat4(1) &&
            stable.jitteredViewProjection!=first.viewProjection,"Jitter leaked into motion");
    camera.update({.dragX=8.f},{1,0,0,false},0.03f);
    const auto moved = camera.view(size,0.03f,false);
    auto next = history.begin(moved,{853,480},size,true);
    const glm::vec4 point{0.2f,0.1f,-0.7f,1};
    const auto projected = next.clipToPrevious*(moved.viewProjection*point);
    require(glm::length(projected-first.viewProjection*point)<0.002f,"Wrong motion vector direction");
    require(next.previousViewProjection==first.viewProjection && next.previousSeconds==first.seconds,
            "Surface velocity did not use the last presented frame");
    history.presented(moved);
    auto cut = moved;
    cut.cameraCut = true;
    cut.seconds+=2;
    cut.surfaceParams={.7f,1.f,0.f,.8f};
    const auto reset=history.begin(cut,size,size,true);
    require(reset.reset && reset.previousSeconds==cut.seconds && reset.previousSurface==cut.surfaceParams,
            "Camera teleport left stale surface motion");
    history.presented(cut);
    require(history.begin(moved,size,size,true).previousSurface==cut.surfaceParams,
            "Previous surface controls were not preserved");
    history.invalidate();
    require(history.begin(moved,size,size,true).reset,"Resize left history valid");
    for (const auto h : {0.f,6.f,12.f,17.75f,22.f,24.f}) {
        const auto sun = be::daylight(h);
        require(std::abs(glm::length(sun.direction)-1)<0.0001f && sun.day>=0 && sun.day<=1,"Invalid light");
    }
    require(be::daylight(12).day>be::daylight(0).day,"Day/night lighting did not change");
    require(be::daylight(6).solar.x>.999f&&be::daylight(18).solar.x<-.999f,"Sun must rise east and set west");
    require(be::daylight(18).lunar.x>.999f&&be::daylight(6).lunar.x<-.999f,"Moon must rise east and set west");
    for(int m=0;m<1440;++m){
        const auto a=be::daylight(float(m)/60.f),b=be::daylight(float(m+1)/60.f);
        require(glm::distance(a.solar,b.solar)<.005f&&glm::distance(a.lunar,b.lunar)<.005f,
                "Celestial path jumped at twilight");
        if(m>=360&&m<1080)require(a.solar.x>=b.solar.x,"Sun reversed");
        else require(a.lunar.x>=b.lunar.x,"Moon reversed");
    }
    std::vector<be::Sprite> hud;
    for (const auto viewport : {be::Extent{640,360},be::Extent{1280,720},be::Extent{3840,2160}}) {
        layoutHud(hud,viewport,165,false,false,true,{true,true,false,be::DlssMode::Quality,16.f});
        for (auto spot : hud) {
            require(spot.rect.x>=0 && spot.rect.y>=0 && spot.rect.x+spot.rect.z<=1 &&
                    spot.rect.y+spot.rect.w<=1,"P3 HUD clipping");
        }
    }
}

} // namespace

int main() {
    try {
        externalBuffers();
        packedScene();
        temporalInputs();
        return 0;
    } catch (const std::exception& e) {
        std::fprintf(stderr,"%s\n",e.what());
        return 1;
    }
}
