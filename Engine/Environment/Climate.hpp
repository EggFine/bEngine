#pragma once
#include "Environment/Weather.hpp"
#include <array>

// Seasons and air temperature for games with a day cycle. Deliberately simple:
// a daily mean and range per season, blended across season boundaries, then
// shaped by the hour, cloud, rain and wind of the current weather.
namespace be {
enum class Season {Spring,Summer,Autumn,Winter};
struct SeasonClimate {
    float mean=15; // Daily mean air temperature, Celsius.
    float swing=5; // Half the difference between afternoon high and pre-dawn low.
};
struct Calendar {
    std::array<SeasonClimate,4> seasons{{{15,5},{28,5},{18,5},{5,4}}};
    int daysPerSeason=4;
    Season first=Season::Summer; // Season of day zero.
    float warmestHour=15;
};
struct Date {
    int day{};          // Whole days since the start, from zero.
    Season season{};
    int dayOfSeason{};  // From zero.
    float progress{};   // Through the season, 0 to 1.
};
// `days` counts continuous days since the start, so 2.5 is noon of the third day.
Date date(const Calendar&,double days);
// Air temperature in Celsius at the given time of day.
float airTemperature(const Calendar&,double days,float hour,const Weather&);
// What the body feels: wind chill, wet clothes and the warmth of what is worn.
// `wetness` runs 0 to 1. `insulation` is in degrees Celsius of warmth gained.
float feelsLike(float air,float windSpeed,float wetness,float insulation);
} // namespace be
