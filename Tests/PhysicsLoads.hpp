#pragma once
#include "Modules/Physics/Fracture.hpp"
#include <algorithm>
#include <array>
#include <chrono>
#include <cstdio>
#include <ctime>
#include <stdexcept>

// Shared by the local benchmark and by the same-source comparison driver.
// Instrument only the benchmark executable, never a game or the engine.
namespace be::physics::loads {
struct Counters {
    size_t calls{},bytes{};
    void add(size_t size){++calls;bytes+=size;}
};
inline thread_local Counters allocations;
}
#ifdef BENGINE_COUNT_PHYSICS_ALLOCATIONS
// GNU ld --wrap on Linux x86-64. The measured workloads run on one thread.
extern "C" {
void* __real_malloc(size_t);
void* __real_realloc(void*,size_t);
int __real_posix_memalign(void**,size_t,size_t);
void* __real__Znwm(size_t);
void* __real__Znam(size_t);
void* __wrap_malloc(size_t n){be::physics::loads::allocations.add(n);return __real_malloc(n);}
void* __wrap_realloc(void* p,size_t n){be::physics::loads::allocations.add(n);return __real_realloc(p,n);}
int __wrap_posix_memalign(void** p,size_t a,size_t n){be::physics::loads::allocations.add(n);return __real_posix_memalign(p,a,n);}
void* __wrap__Znwm(size_t n){be::physics::loads::allocations.add(n);return __real__Znwm(n);}
void* __wrap__Znam(size_t n){be::physics::loads::allocations.add(n);return __real__Znam(n);}
}
#endif

namespace be::physics::loads {
constexpr double dt=1./60;
struct Sample {
    double ms{},cpu{};
    unsigned awake{};
    size_t contacts{};
    Counters heap{};
};
inline Sample measure(World& w,size_t expected,const auto& kick){
    using Clock=std::chrono::steady_clock;
    const auto cpu=std::clock();
    allocations={};
    const auto start=Clock::now();
    kick();
    w.update(dt);
    const auto elapsed=std::chrono::duration<double,std::milli>(Clock::now()-start).count();
    const auto heap=allocations;
    const auto busy=1000.*double(std::clock()-cpu)/CLOCKS_PER_SEC;
    if(w.stats().full||w.contacts().size()!=expected)throw std::runtime_error("Contact count or solver budget in load test");
    return {elapsed,busy,w.stats().awake,w.contacts().size(),heap};
}
inline void report(const char* tag,std::vector<Sample> samples,bool csv){
    if(csv){
        for(const auto& s:samples)std::printf("%s,%.8f,%.8f,%u,%zu,%zu,%zu\n",tag,s.ms,s.cpu,s.awake,s.contacts,s.heap.calls,s.heap.bytes);
        return;
    }
    std::ranges::sort(samples,{},&Sample::ms);
    const auto n=samples.size();
    std::printf("%-18s median %.5f ms  p95 %.5f  p99 %.5f  awake %u  contacts %zu  lost 0",
                tag,samples[n/2].ms,samples[n*95/100].ms,samples[n*99/100].ms,samples.back().awake,samples.back().contacts);
#ifdef BENGINE_COUNT_PHYSICS_ALLOCATIONS
    std::ranges::sort(samples,{},[](const auto& s){return s.heap.calls;});
    std::printf("  median allocations %zu (%zu bytes)",samples[n/2].heap.calls,samples[n/2].heap.bytes);
#endif
    std::puts("");
}
// A comparison driver can yield to a second executable after each sample.
inline void run(bool csv=false,void (*sampled)()=nullptr){
    constexpr int skip=20,rounds=200;
    using Partition=std::unique_ptr<BreakableWall>;
    for(int count:{0,128,1024}){
        World w({.threads=0,.gravity={0,0,0}});
        w.add({.shape=Shape::box({42,.5f,20}),.motion=Motion::Fixed,.position={0,-.5f,0}});
        std::vector<Partition> walls;
        for(int i=0;i<count;++i){
            WallSpec spec;
            spec.base.position={float(i%32)*5,0,30+float(i/32)*2};
            walls.push_back(std::make_unique<BreakableWall>(w,spec));
        }
        const auto shape=Shape::sphere(.05f);
        std::array<Id,512> balls;
        for(auto& id:balls)id=w.add({.shape=shape});
        std::vector<Sample> samples;
        for(int trial=-skip;trial<rounds;++trial)for(bool hit:{false,true}){
            for(size_t i=0;i<balls.size();++i){
                w.place(balls[i],{{float(i%32),hit?.051f:1.f,float(i/32)}});
                w.setVelocity(balls[i],{0,hit?-4.f:0.f,0});
            }
            const auto s=measure(w,hit?balls.size():0,[]{});
            if(hit&&trial>=0){
                samples.push_back(s);
                if(sampled)sampled();
            }
        }
        report(count==0?"contact-0":count==128?"contact-128":"contact-1024",std::move(samples),csv);
    }
    // Save a fractured wall once. Recreate the same 512 sleeping fragments
    // before each trial. Only their simultaneous wake and first step are timed.
    WallSpec spec;
    spec.columns=spec.rows=4;spec.size={2,2,.15f};
    WallState state;
    {
        World w({.threads=0,.gravity={0,0,0}});
        BreakableWall wall(w,spec);
        for(uint16_t i=0;i<16;++i)wall.hit(i+1,wall.centre(i),{0,0,200});
        w.update(dt);
        state=wall.save();
        if(state.debris.size()!=16)throw std::runtime_error("Expected 16 detached pieces");
        for(auto& g:state.debris){g.asleep=true;g.velocity={};g.spin={};}
    }
    for(bool wake:{true,false}){
        World w({.threads=0,.gravity={0,0,0}});
        std::vector<Sample> samples;
        const auto shape=Shape::sphere(.05f);
        for(int trial=-skip;trial<rounds;++trial){
            std::vector<Partition> walls;
            std::vector<Id> ids;
            for(int i=0;i<32;++i){
                spec.base.position={float(i%8)*4,0,float(i/8)*5};
                auto& wall=*walls.emplace_back(std::make_unique<BreakableWall>(w,spec,wake?state:WallState{}));
                if(wake){
                    for(unsigned j=0;j<16;++j){
                        const auto id=wall.groupBody(j);
                        if(w.awake(id))throw std::runtime_error("Fragment should be asleep");
                        ids.push_back(id);
                    }
                }else{
                    ids.push_back(w.add({.shape=shape,.mass=1.6f,.position=wall.centre(6)-glm::vec3(0,0,1),
                                         .velocity={0,0,120},.collision=CollisionMode::Continuous}));
                }
            }
            const auto s=measure(w,wake?0:32,[&]{if(wake)for(auto id:ids)w.push(id,{0,0,40});});
            if(wake&&s.awake!=512)throw std::runtime_error("Missing simultaneous wake");
            if(!wake){
                for(const auto& wall:walls)if(wall->groups()!=1)throw std::runtime_error("Missing simultaneous fracture");
                for(auto id:ids)w.remove(id);
            }
            if(trial>=0){
                samples.push_back(s);
                if(sampled)sampled();
            }
        }
        report(wake?"wake-512":"fracture-32",std::move(samples),csv);
    }
}
} // namespace be::physics::loads
