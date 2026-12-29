#include "Renderer/LodSelection.hpp"
#include "Renderer/Renderer.hpp"
#include "Assets/AutoLod.hpp"
#include "Assets/Gltf.hpp"
#include "Renderer/FreeCamera.hpp"
#include "Core/Log.hpp"
#include <glm/ext/matrix_transform.hpp>
#include <glm/ext/matrix_clip_space.hpp>
#include <algorithm>
#include <iostream>
#include <set>
#include <stdexcept>

namespace {
using namespace be;
namespace fs=std::filesystem;
void expect(bool ok, const char* message) {if (!ok) throw std::runtime_error(message);}
SceneView camera(float distance) {
    SceneView v{};
    v.eye={0,0,distance};
    v.fov=glm::radians(60.f);
    v.nearPlane=.02f;v.farPlane=2000;
    v.projection=glm::perspectiveRH_ZO(v.fov,16/9.f,v.nearPlane,v.farPlane);
    v.projection[1][1]*=-1;
    v.cameraView=glm::lookAtRH(v.eye,glm::vec3(0),glm::vec3(0,1,0));
    v.viewProjection=v.projection*v.cameraView;
    return v;
}
Mesh plane() {
    Mesh m;
    m.materials.emplace_back();
    constexpr unsigned side=33;
    for (unsigned j=0;j<side;++j) for (unsigned i=0;i<side;++i) {
        const float u=i/float(side-1),v=j/float(side-1);
        m.vertices.push_back({{u*2-1,v*2-1,0},{0,0,1},{1,1,1,1},{u,v}});
        if (!i||!j) continue;
        const auto c=j*side+i;
        m.indices.insert(m.indices.end(),{c-side-1,c-side,c,c-side-1,c,c-1});
    }
    m.minimum={-1,-1,-.01};m.maximum={1,1,.01};
    m.parts.push_back({0,uint32_t(m.indices.size())});
    auto& p=m.parts.front();
    p.radius=1.415f;
    auto chain=simplifyLods(m.vertices,m.indices);
    appendLods(m,p,chain,0,glm::mat3(1));
    expect(p.lods.back().indexCount>0,"Grid should have three lower levels");
    uint32_t previous=p.indexCount;
    for (const auto& l:p.lods) {
        expect(l.indexCount<previous && l.indexCount%3==0,"LOD budget");
        const auto ix=m.lodIndices.begin()+l.firstIndex;
        std::set<uint32_t> used(ix,ix+l.indexCount);
        expect(*used.rbegin()<m.vertices.size(),"Out of bounds");
        for (uint32_t i=0;i<side;++i) {
            expect(used.contains(i) && used.contains(i*side) && used.contains(side*i+side-1) &&
                   used.contains(side*(side-1)+i),"Border vertices must survive");
        }
        previous=l.indexCount;
    }
    glm::mat3 mirror(1);mirror[0][0]=-2;
    std::vector<uint8_t> corners(m.vertices.size());
    for(unsigned i:{0u,side-1,side*(side-1),side*side-1})corners[i]=1;
    const auto pinned=simplifyLods(m.vertices,m.indices,corners);
    expect(!pinned.levels.front().indices.empty(),"Pinned surface simplification");
    for(const auto& l:pinned.levels)if(!l.indices.empty()) {
        for(size_t j=0;j<corners.size();++j) if(corners[j])
            expect(std::find(l.indices.begin(),l.indices.end(),uint32_t(j))!=l.indices.end(),"Lost pinned corner");
    }
    Mesh other;DrawRange q{};
    appendLods(other,q,chain,17,mirror);
    expect(other.lodIndices[0]==m.lodIndices[1]+17 && other.lodIndices[1]==m.lodIndices[0]+17,"Mirrored winding");
    expect(chooseLod(p,camera(2),1080,0)==0 && chooseLod(p,camera(90),1080,0)==3,"Near/far selection");
    expect(chooseLod(p,camera(14),2160,0)<chooseLod(p,camera(14),720,0),"Resolution sensitivity");
    // Pick a point inside the screen-size dead band, independent of the
    // simplifier's returned error (covered separately below).
    auto v=camera(8);
    v.lodPixelError=10;
    expect(chooseLod(p,v,1080,0)==0 && chooseLod(p,v,1080,1)==1,"Hysteresis band");
    v.cameraCut=true;
    expect(chooseLod(p,v,1080,1)==0,"Cut invalidates history");
    auto authored=p;
    authored.levelsByError=true;
    expect(chooseLod(authored,v,1080,0)>0,"Authored levels ignore the diameter limit");
    authored.lods[0].error=2.f;
    expect(chooseLod(authored,v,1080,0)==0,"Authored levels still respect pixel error");
    v=camera(90);v.lodPixelError=0;
    expect(chooseLod(p,v,1080,3)==0,"LOD0 override");
    auto unsafe=p;unsafe.lods[0].error=2.f;
    expect(chooseLod(unsafe,camera(90),1080,0)==0,"Screen error bound");
    return m;
}
void inspect(const fs::path& path) {
    const auto m=loadGltf(path).mesh;
    size_t levels=0;
    uint64_t orig=0,low=0;
    for(const auto& p:m.parts){
        auto n=p.indexCount;orig+=n;
        for(const auto& l:p.lods) {
            if(!l.indexCount)continue;
            expect(l.firstIndex+l.indexCount<=m.lodIndices.size() && l.indexCount<n,"Bad LOD range");
            expect(m.materials.at(p.material).alpha!=AlphaMode::Blend,"Unexpected blend simplification");
            n=l.indexCount;
        }
        if(n!=p.indexCount)++levels;
        low+=n;
    }
    for(auto v:m.lodIndices)expect(v<m.vertices.size(),"Invalid LOD vertex");
    std::cout<<path.filename().string()<<","<<m.parts.size()<<","<<levels<<","<<orig/3<<","<<low/3<<","<<m.textures.size()<<std::endl;
}
void gpu(StaticScene& scene,const fs::path& bin,bool probeAsset) {
    auto& m=scene.mesh;
    VideoSystem video;
    auto log=makeLogger(bin/"lod-qa.log");
    ValidationLog val;
    {
        Window window("LOD validation",probeAsset?Extent{1920,1080}:Extent{960,540},WindowApi::Vulkan);
        RendererOptions options{bin/"Shaders",bin/"Assets"/"Lighting.png","",true};
        if(!probeAsset)options.streamedParts=1024;
        Renderer r(window,*log,val,options,m);
        // GPU culling reports its counts when the frame slot is reused.
        // Hold the view through both in-flight frames and their readback.
        const auto measure = [&](const SceneView& view) {
            for (unsigned frame=0; frame<3; ++frame) expect(r.draw(view),"No frame");
            return r.lodStats();
        };
        if (probeAsset) {
            FreeCamera home(scene,window.pixelSize());
            auto first=home.view(window.pixelSize(),0,false);
            first.cameraCut=true;
            const auto start=measure(first);
            std::cout<<"home "<<window.pixelSize().width<<"x"<<window.pixelSize().height<<" draws:";
            for(auto n:start.draws) std::cout<<" "<<n;
            std::cout<<" triangles="<<start.submittedTriangles<<"/"<<start.sourceTriangles<<std::endl;
            const auto center=(m.minimum+m.maximum)*.5f;
            const float radius=glm::length(m.maximum-m.minimum)*.5f;
            for (float factor:{2.5f,6.f,12.f,40.f,120.f,2.5f}) {
                if(factor*radius>1900.f) continue;
                auto v=camera(factor*radius);
                v.eye+=center;
                v.cameraView=glm::lookAtRH(v.eye,center,glm::vec3(0,1,0));
                v.viewProjection=v.projection*v.cameraView;
                const auto st=measure(v);
                std::cout<<"camera distance="<<(factor*radius)<<"m draws:";
                for(auto n:st.draws) std::cout<<" "<<n;
                std::cout<<" triangles="<<st.submittedTriangles<<"/"<<st.sourceTriangles<<std::endl;
                expect(st.submittedTriangles<=st.sourceTriangles,"LOD increased the mesh");
                v.lodPixelError=0;
                expect(measure(v).submittedTriangles==st.sourceTriangles,"Full resolution override");
            }
        } else for (int step=0;step<2;++step) {
            std::array<bool,4> used{};
            for (float dist:{2.f,5.f,7.6f,12.f,60.f,2.f}) {
                auto v=camera(dist);v.cameraCut=true;
                const auto stats=measure(v);
                const auto expected=chooseLod(m.parts[0],v,window.pixelSize().height,0);
                used[expected]=true;
                const auto count=expected?m.parts[0].lods[expected-1].indexCount:m.parts[0].indexCount;
                std::cout<<"distance="<<dist<<" level="<<int(expected)<<" triangles="<<stats.submittedTriangles<<std::endl;
                expect(stats.draws[expected]==1 && stats.submittedTriangles==count/3,"Wrong GPU range");
            }
            expect(std::all_of(used.begin(),used.end(),[](bool hit){return hit;}),"Untested LOD level");
            if(!step) {
                // Leave a hole between the base scene and a live chunk. The
                // CPU fallback must skip both unused capacity and fading slots.
                auto a=r.addChunk(m.parts);
                auto b=r.addChunk(m.parts);
                auto v=camera(2);
                v.gpuDriven=false;
                v.cameraCut=true;
                expect(measure(v).draws[0]==3,"Missing streamed parts");
                r.removeChunk(a);
                expect(measure(v).draws[0]==2,"Removed part still visible");
                a=r.addChunk(m.parts);
                r.removeChunk(b);
                expect(measure(v).draws[0]==2,"Live part lost after removal");
                v.gpuDriven=true;
                expect(measure(v).draws[0]==2,"Different live counts on CPU and GPU");
                // A fading part is still submitted by the GPU until its
                // transition ends. Only the CPU path drops it immediately.
                r.removeChunk(a,true);
                v.gpuDriven=false;
                expect(measure(v).draws[0]==1 && !r.streamedParts(),"Fading slot in CPU draw list");
                r.reloadScene(m);
            }
        }
    }
    expect(!val.errors&&!val.warnings,"Vulkan validation");
}
} // namespace
int main(int argc,char** argv) try {
    StaticScene scene{plane(),std::nullopt};
    if(argc>=2 && std::string_view(argv[1])=="--gpu") {
        if (argc>2) scene=loadGltf(argv[2]);
        gpu(scene,fs::absolute(argv[0]).parent_path(),argc>2);
    }
    else for (int i=1;i<argc;++i) {
        const fs::path path=argv[i];
        if(!fs::is_directory(path)) inspect(path);
        else for (auto const& item:fs::recursive_directory_iterator(path)) {
            const auto ext=item.path().extension();
            if(ext==".gltf"||ext==".glb")inspect(item.path());
        }
    }
    return 0;
} catch(const std::exception& e) {std::cerr<<e.what()<<std::endl;return 1;}
