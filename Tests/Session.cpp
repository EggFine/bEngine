#include "../Samples/World/TownStart.hpp"
#include <iostream>
#include <cmath>

using namespace be;
using namespace be::play;
using namespace std::chrono_literals;
namespace {
void check(bool ok,const char* msg){if(!ok)throw std::runtime_error(msg);}
void simulation() {
    Population pop;
    Town t;
    for(unsigned i=0;i<100;++i) {
        Citizen c;
        c.actor.id=i+1;
        c.home={500,0,0};c.work={1000,0,0};
        pop.people.push_back(c);
    }
    for(int k=0;k<100;++k) pop.step(t,{}, {},5);
    auto copy=Population::load(pop.save());
    check(copy.save()==pop.save(),"Simulation round trip");
    check(copy.people[2].actor.feet.x==1000 && copy.people[2].energy<1,"Offscreen work");
    copy.time.tick=1200*Clock::Hz;
    auto now=copy.time.sample();
    check(now.date.day==1 && std::abs(now.hour-8.5f)<.001 && std::isfinite(now.temperature),"Clock");
    check(Clock{180*Clock::Hz}.sample().weather.state.rain>0,"Rain");
}
void network() {
    WorldRuntime world(town::options(true));
    auto start=town::prepare(world);
    check(!world.stats().gpuBytes && !world.stats().uploadedBytes,"Headless geometry");
    Server server(world,{start.feet});
    Client a,b;
    auto connect=[&](Client& c){check(c.connect("127.0.0.1",server.port()),"Connect");};
    connect(a);
    auto run=[&](int n) {
        for(int i=0;i<n;++i) {
            server.tick();
            if(!a.closed()) a.poll();
            if(!b.closed()) b.poll();
            std::this_thread::sleep_for(2ms);
        }
    };
    run(12);
    check(a.state().self && server.players()==1,"First join");
    a.send({{},start.door,Action::Open});
    run(15);
    check(a.state().ack==1 && a.state().edits.contains(start.door) && a.state().edits.at(start.door).open,"Door replication");
    connect(b);run(15);
    check(b.state().self!=a.state().self && b.state().players.size()==2 && b.state().edits.at(start.door).open,"Late join");
    auto before=a.state().find(a.state().self)->feet;
    a.send({{999,0}});
    b.send({{},1234567,Action::Take});
    run(9);
    check(server.refused()>=2 && a.state().ack==1 && b.state().find(b.state().self)->items==0,"Authority");
    b.send({{},start.door,Action::Close});
    for(int i=0;i<4;++i){a.send({{1,0}});run(4);}
    check(!a.state().edits.at(start.door).open,"Peer action");
    auto cur=a.sample(a.state().self,.5);
    check(cur && glm::distance(before,cur->feet)<6 && glm::distance(before,cur->feet)>.05,"Movement");
    net::Channel bad;
    check(bad.connect("127.0.0.1",server.port()),"Raw peer");
    run(5);bad.poll(512*1024,15s);
    bad.send("BEI1 1 0 0 0 0");bad.send("BEI1 1 0 0 0 0");bad.send("bad");bad.flush();
    run(15);
    check(server.refused()>=4,"Replay and bad packet");
    bad.close();b.close();run(18);
    check(server.players()==1 && a.state().players.size()==1,"Cleanup");
}
}
int main() try {simulation();network();std::cout<<"Multiplayer passed\n";}
catch(const std::exception& e){std::cerr<<e.what()<<'\n';return 1;}
