#include "Runtime/Simulation.hpp"
#include <iomanip>
#include <locale>
#include <sstream>
#include <algorithm>

namespace be::play {
Conditions Clock::sample() const {
    static const WeatherCycle cycle({
        {{.28f,.6f,0,.002f,{4,1}},120,80},
        {{.94f,1.4f,.72f,.007f,{8,-3}},60,95},
        {{.55f,.9f,0,.004f,{2,1}},100,90}});
    constexpr double day=1200;
    double t=tick*Step;
    const auto days=t/day+8.5/24;
    const auto hour=float((days-std::floor(days))*24);
    auto sample=cycle.sample(t);
    Calendar calendar;
    return {date(calendar,days),hour,airTemperature(calendar,days,hour,sample.state),sample};
}
size_t Population::step(Town& town,std::span<const glm::dvec3> observers,std::span<const Event> sounds,size_t budget) {
    ++time.tick;
    active_.clear();indices_.clear();
    if(people.empty()) return 0;
    const auto weather=time.sample();
    const size_t count=std::min(people.size(),budget);
    for(size_t j=0;j<count;++j) {
        const auto k=(cursor_+j)%people.size();
        auto& c=people[k];
        const auto dt=double(time.tick-c.updated)*Clock::Step;
        c.updated=time.tick;
        const auto start=7.f+float(c.actor.id%3);
        bool shift=weather.hour>=start && weather.hour<start+9 && weather.weather.state.rain<.7f;
        c.energy=std::clamp(c.energy+dt*(shift?-.0015:.001),0.,1.);
        const auto destination=shift?c.work:c.home;
        const bool near=std::ranges::any_of(observers,[&](auto p){return glm::distance(p,c.actor.feet)<80;});
        if(!near) {
            c.actor.go(destination,Intent::Idle);
            c.actor.feet=destination;
            c.actor.route={};
        } else {
            if(c.working!=shift || (c.actor.intent==Intent::Idle && glm::distance(destination,c.actor.feet)>1.5))
                c.actor.go(destination,Intent::Investigate);
            indices_.push_back(k);
            active_.push_back(std::move(c.actor));
        }
        c.working=shift;
    }
    cursor_=(cursor_+count)%people.size();
    const double dt=std::min(1.,Clock::Step*people.size()/std::max<size_t>(1,count));
    crowd_.tick(active_,town,{{},sounds,{},{}},dt);
    for(size_t i=0;i<active_.size();++i) people[indices_[i]].actor=std::move(active_[i]);
    return active_.size();
}
std::string Population::save() const {
    std::ostringstream out;
    out.imbue(std::locale::classic());
    out<<std::setprecision(17)<<"BESIM1 "<<time.tick<<' '<<people.size()<<' '<<cursor_<<'\n';
    for (auto& c:people) {
        for (auto p:{c.home,c.work}) out<<p.x<<' '<<p.y<<' '<<p.z<<' ';
        out<<c.updated<<' '<<c.energy<<' '<<c.working<<' '<<std::quoted(c.actor.save())<<'\n';
    }
    return out.str();
}
Population Population::load(std::string_view data) {
    std::istringstream in{std::string(data)};
    in.imbue(std::locale::classic());
    Population result;
    std::string tag;
    size_t count{};
    auto valid=[](bool ok){if(!ok)throw std::invalid_argument("Invalid population save");};
    valid(in>>tag>>result.time.tick>>count>>result.cursor_ && tag=="BESIM1" && count<=1000000 &&
        result.time.tick<10000000000000ull && result.cursor_<std::max<size_t>(1,count));
    for(size_t i=0;i<count;++i) {
        Citizen c;
        for(auto* p:{&c.home,&c.work}) valid(in>>p->x>>p->y>>p->z && std::isfinite(glm::length(*p)));
        std::string agent;
        valid(in>>c.updated>>c.energy>>c.working>>std::quoted(agent) && c.updated<=result.time.tick && c.energy>=0 && c.energy<=1);
        c.actor=Agent::load(agent);
        result.people.push_back(std::move(c));
    }
    in>>std::ws;valid(in.eof());
    return result;
}
} // namespace be::play
