#include "Environment/CloudField.hpp"
#include <glm/glm.hpp>
#include <algorithm>
#include <array>
#include <atomic>
#include <cmath>
#include <thread>
#include <vector>

namespace be {
namespace {
using glm::vec3;
using glm::ivec3;
uint32_t scramble(uint32_t v){
    v^=v>>16;v*=0x7feb352du;v^=v>>15;v*=0x846ca68bu;
    return v^(v>>16);
}
struct Lattice {
    int side;
    std::vector<vec3> data;
    Lattice(int n,uint32_t seed,bool cells):side(n),data(size_t(n)*n*n){
        constexpr vec3 directions[]={{1,1,0},{-1,1,0},{1,-1,0},{-1,-1,0},{1,0,1},{-1,0,1},
                                     {1,0,-1},{-1,0,-1},{0,1,1},{0,-1,1},{0,1,-1},{0,-1,-1}};
        for(uint32_t i=0;i<data.size();++i){
            uint32_t v=scramble(i+seed);
            if(cells)data[i]=.06f+.88f*vec3(v&1023,(v>>10)&1023,(v>>20)&1023)/1023.f;
            else data[i]=directions[v%12];
        }
    }
    const vec3& at(int x,int y,int z)const{
        const auto wrap=[this](int i){return i<0?i+side:i>=side?i-side:i;};
        return data[(wrap(z)*side+wrap(y))*side+wrap(x)];
    }
    float gradient(vec3 p)const{
        p*=float(side);
        const ivec3 i(p);
        const auto f=p-vec3(i);
        const auto w=f*f*f*(f*(f*6.f-15.f)+10.f);
        const auto pair=[&](int y,int z){
            vec3 d=f-vec3(0,y,z);
            return glm::mix(glm::dot(at(i.x,i.y+y,i.z+z),d),
                            glm::dot(at(i.x+1,i.y+y,i.z+z),d-vec3(1,0,0)),w.x);
        };
        return glm::mix(glm::mix(pair(0,0),pair(1,0),w.y),glm::mix(pair(0,1),pair(1,1),w.y),w.z);
    }
    float cellular(vec3 p)const{
        p*=float(side);
        const ivec3 i(p);
        const auto f=p-vec3(i);
        float distance2=1.f;
        for(int z=-1;z<=1;++z)for(int y=-1;y<=1;++y)for(int x=-1;x<=1;++x){
            vec3 delta=vec3(x,y,z)+at(i.x+x,i.y+y,i.z+z)-f;
            distance2=std::min(distance2,glm::dot(delta,delta));
        }
        return 1.f-std::sqrt(distance2);
    }
};
std::vector<uint8_t> generate(){
    constexpr unsigned n=CloudFieldSize;
    std::vector<uint8_t> image(size_t(n)*n*n*4);
    const Lattice g0(4,1250,false),g1(8,523,false),g2(16,9981,false),g3(32,11012,false);
    const Lattice low(5,1003,true),mid(11,71,true),high(24,2579,true);
    std::atomic_uint slice{};
    auto work=[&]{
        for(;;){
            const auto z=slice.fetch_add(1);
            if(z>=n)return;
            size_t offset=size_t(z)*n*n*4;
            for(unsigned y=0;y<n;++y)for(unsigned x=0;x<n;++x){
                vec3 p=(vec3(x,y,z)+.5f)/float(n);
                float fbm=.5f+.434f*g0.gradient(p)+.216f*g1.gradient(p)+.107f*g2.gradient(p)+.052f*g3.gradient(p);
                for(float c:{fbm,low.cellular(p),mid.cellular(p),high.cellular(p)})
                    image[offset++]=uint8_t(glm::clamp(c,0.f,1.f)*255.f+.5f);
            }
        }
    };
    {
        std::vector<std::jthread> jobs;
        for(unsigned i=1;i<std::clamp(std::thread::hardware_concurrency(),1u,6u);++i)jobs.emplace_back(work);
        work();
    }
    // Each level averages the one before it: distant clouds lose detail that
    // their pixels cannot hold instead of flickering through it.
    static_assert(n==1u<<(CloudFieldLevels-1));
    size_t from=0;
    for(size_t side=n/2;side;side/=2){
        const size_t above=side*2,to=image.size();
        image.resize(to+side*side*side*4);
        for(size_t z=0;z<side;++z)for(size_t y=0;y<side;++y)for(size_t x=0;x<side;++x)for(size_t c=0;c<4;++c){
            unsigned sum=4;
            for(size_t k=0;k<8;++k)
                sum+=image[from+(((z*2+(k>>2))*above+y*2+((k>>1)&1))*above+x*2+(k&1))*4+c];
            image[to+((z*side+y)*side+x)*4+c]=uint8_t(sum/8);
        }
        from=to;
    }
    return image;
}
}
std::span<const uint8_t> cloudFieldTexels(){
    static const auto field=generate();
    return field;
}
}
