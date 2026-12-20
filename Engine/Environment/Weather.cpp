#include "Environment/Weather.hpp"
#include <algorithm>
#include <cmath>
#include <stdexcept>
#include <utility>

namespace be {
namespace {
void validate(const Weather& w){
    if(!(w.cover>=0&&w.cover<=1&&w.density>=0&&w.density<=8&&w.rain>=0&&w.rain<=1&&
         w.haze>=0&&w.haze<=1&&glm::length(w.wind)<=250))
        throw std::invalid_argument("Invalid weather parameters");
}
double wrap(double time,double period){
    const double phase=std::fmod(time,period);
    return phase<0?phase+period:phase;
}
glm::vec2 phaseWind(glm::dvec2 p){
    // The shader noise repeats at the same world-space period.
    return {float(wrap(p.x,65536.)),float(wrap(p.y,65536.))};
}
}
WeatherCycle::WeatherCycle(std::vector<WeatherKey> sequence,float dryingSeconds):
    keys(std::move(sequence)),drying(dryingSeconds){
    if(keys.empty()||!std::isfinite(drying)||drying<0)
        throw std::invalid_argument("Weather cycle requires a sequence and a valid drying time");
    for(size_t i=0;i<keys.size();++i){
        const auto& k=keys[i];
        validate(k.state);
        if(!(k.holdSeconds>=0&&k.transitionSeconds>0&&std::isfinite(k.holdSeconds+k.transitionSeconds)))
            throw std::invalid_argument("Invalid weather key duration");
        period+=double(k.holdSeconds)+k.transitionSeconds;
        drift+=glm::dvec2(k.state.wind)*double(k.holdSeconds)+
               glm::dvec2(k.state.wind+keys[(i+1)%keys.size()].state.wind)*(.5*k.transitionSeconds);
    }
}
Weather WeatherCycle::evaluate(double phase,glm::dvec2* displacement) const{
    for(size_t i=0;i<keys.size();++i){
        const auto& k=keys[i];
        const auto& a=k.state;
        const auto& b=keys[(i+1)%keys.size()].state;
        if(displacement)*displacement+=glm::dvec2(a.wind)*std::min(phase,double(k.holdSeconds));
        if(phase<=k.holdSeconds)return a;
        phase-=k.holdSeconds;
        double u=std::min(1.,phase/k.transitionSeconds);
        // Integral of smoothstep. Changing the wind never teleports the clouds.
        if(displacement)*displacement+=(glm::dvec2(a.wind)*u+
            glm::dvec2(b.wind-a.wind)*(u*u*u*(1.-.5*u)))*double(k.transitionSeconds);
        if(phase<=k.transitionSeconds){
            const float t=float(u*u*(3.-2.*u));
            return {glm::mix(a.cover,b.cover,t),glm::mix(a.density,b.density,t),
                glm::mix(a.rain,b.rain,t),glm::mix(a.haze,b.haze,t),glm::mix(a.wind,b.wind,t)};
        }
        phase-=k.transitionSeconds;
    }
    return keys.front().state;
}
WeatherSample WeatherCycle::sample(double time) const{
    if(!std::isfinite(time))throw std::invalid_argument("Invalid weather time");
    auto displacement=drift*std::floor(time/period);
    auto state=evaluate(wrap(time,period),&displacement);
    // Rain fills depressions quickly. Residual water evaporates gradually.
    float water=state.rain;
    for(int i=1;i<=16&&drying>0;++i){
        const float age=i*(1.f/16);
        auto old=evaluate(wrap(time-age*drying,period),nullptr);
        water=std::max(water,old.rain*(1.f-age*age));
    }
    return {state,phaseWind(displacement),std::sqrt(water)};
}
WeatherSample WeatherCycle::fixed(Weather w,double seconds){
    validate(w);
    if(!std::isfinite(seconds))throw std::invalid_argument("Invalid weather time");
    return {w,phaseWind(glm::dvec2(w.wind)*seconds),std::sqrt(w.rain)};
}
}
