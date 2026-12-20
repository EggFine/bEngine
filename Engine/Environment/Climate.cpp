#include "Environment/Climate.hpp"
#include <algorithm>
#include <cmath>

namespace be {
Date date(const Calendar& c,double days){
    Date d;
    const double clamped=std::max(0.,days);
    const int length=std::max(1,c.daysPerSeason);
    d.day=int(std::floor(clamped));
    const double seasons=clamped/length;
    const int passed=int(std::floor(seasons));
    d.season=Season((int(c.first)+passed)%4);
    d.dayOfSeason=d.day-passed*length;
    d.progress=float(seasons-passed);
    return d;
}
float airTemperature(const Calendar& c,double days,float hour,const Weather& w){
    const auto d=date(c,days);
    // Each season's climate holds at its middle and blends into its neighbours.
    const int now=int(d.season),next=(now+1)%4,last=(now+3)%4;
    const float t=d.progress-.5f;
    const auto& here=c.seasons[size_t(now)];
    const auto& other=c.seasons[size_t(t<0?last:next)];
    const float blend=.5f*std::abs(t)*2.f*std::abs(t)*2.f; // Eases in near each boundary.
    const float mean=std::lerp(here.mean,other.mean,blend);
    const float swing=std::lerp(here.swing,other.swing,blend);
    // Cloud and rain keep nights warmer and afternoons cooler.
    const float damp=1.f-.55f*std::clamp(w.cover,0.f,1.f)*(.6f+.4f*std::clamp(w.rain,0.f,1.f));
    const float phase=6.2831853f*(hour-c.warmestHour)/24.f;
    return mean+swing*damp*std::cos(phase)-2.5f*std::clamp(w.rain,0.f,1.f)-.08f*glm::length(w.wind);
}
float feelsLike(float air,float windSpeed,float wetness,float insulation){
    // Wind takes more heat when it is cold, and wet clothes cost several degrees.
    const float chill=std::clamp((24.f-air)/24.f,0.f,1.f)*.55f*std::sqrt(std::max(0.f,windSpeed));
    return air+insulation-chill-5.f*std::clamp(wetness,0.f,1.f);
}
} // namespace be
