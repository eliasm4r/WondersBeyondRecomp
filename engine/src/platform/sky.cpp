#include "wp/sky.h"

#include <algorithm>
#include <chrono>
#include <cmath>
#include <cstdlib>
#include <ctime>

#include "wp/settings.h"

namespace wp::sky {

namespace {

constexpr double kDaySeconds = 24 * 60.0;
constexpr double kWeatherSeconds = 4 * 60.0;
constexpr float kSunrise = 6.0f;
constexpr float kSunset = 20.0f;
constexpr float kNoon = 13.0f;
constexpr float kDeepNight = -40.0f;
constexpr float kMoonrise = 20.3f;
constexpr float kMoonHours = 9.4f;
constexpr float kMoonHigh = 46.0f;
constexpr float kLowestLight = 13.0f;
constexpr float kPi = 3.14159265f;
constexpr uint32_t kDesert = 401;
constexpr uint32_t kWinter = 402;

float smooth(float from, float to, float x) {
    float t = std::clamp((x - from) / (to - from), 0.0f, 1.0f);
    return t * t * (3.0f - 2.0f * t);
}

float after(float hour, float start) {
    return std::fmod(hour - start + 48.0f, 24.0f);
}

}

float hour_of(const std::string& choice, double unix_seconds, float clock_hour) {
    if (choice == "cycle") {
        return static_cast<float>(std::fmod(unix_seconds, kDaySeconds) / kDaySeconds * 24.0);
    }
    if (choice == "clock") {
        return clock_hour;
    }
    constexpr struct {
        const char* name;
        float hour;
    } kNamed[] = {{"morning", 7.2f}, {"day", kNoon}, {"evening", 18.8f}, {"night", 0.6f}};
    for (const auto& named : kNamed) {
        if (choice == named.name) {
            return named.hour;
        }
    }
    char* end = nullptr;
    float hour = std::strtof(choice.c_str(), &end);
    return end != choice.c_str() && hour >= 0.0f ? std::fmod(hour, 24.0f) : -1.0f;
}

Light light_at(float hour, float zone_around, float zone_above) {
    Light light;
    float day = after(hour, kSunrise);
    float length = kSunset - kSunrise;
    float sun = day <= length ? zone_above * std::sin(kPi * day / length) : kDeepNight * std::sin(kPi * (day - length) / (24.0f - length));
    float moon = after(hour, kMoonrise) < kMoonHours ? kMoonHigh * std::sin(kPi * after(hour, kMoonrise) / kMoonHours) : -10.0f;
    float sun_around = zone_around + (after(hour, kSunrise) - (kNoon - kSunrise)) * 11.0f;
    float moon_around = zone_around + 140.0f + after(hour, kMoonrise) * 9.0f;
    light.night = smooth(4.0f, -9.0f, sun);
    light.golden = smooth(-9.0f, 0.0f, sun) * smooth(22.0f, 7.0f, sun);
    bool lit_by_sun = sun > -2.0f;
    light.around = lit_by_sun ? sun_around : moon_around;
    light.above = std::max(lit_by_sun ? sun : moon, kLowestLight);
    light.strength = lit_by_sun ? smooth(-1.0f, 9.0f, sun) : smooth(2.0f, 14.0f, moon);
    bool sun_in_sky = sun > -9.0f;
    light.star_around = sun_in_sky ? sun_around : moon_around;
    light.star_above = sun_in_sky ? sun : moon;
    return light;
}

Weather weather_of(const std::string& choice, double unix_seconds, uint32_t zone) {
    Weather weather;
    bool rain = choice == "rain";
    bool snow = choice == "snow";
    bool fog = choice == "fog";
    if (choice == "changing") {
        uint32_t turn = static_cast<uint32_t>(static_cast<uint64_t>(std::max(unix_seconds, 0.0) / kWeatherSeconds)) * 2654435761u;
        uint32_t drawn = (turn >> 16) % 100;
        rain = drawn >= 50 && drawn < 80 && zone != kDesert;
        fog = drawn >= 80;
        if (zone == kWinter) {
            snow = rain;
            rain = false;
        }
    }
    weather.rain = rain ? 1.0f : 0.0f;
    weather.snow = snow ? 1.0f : 0.0f;
    weather.fog = fog ? 1.0f : 0.0f;
    return weather;
}

Now now(uint32_t zone, float zone_around, float zone_above) {
    std::string hour_choice = settings::text("video.hour", "WP_HOUR");
    std::string weather_choice = settings::text("video.weather", "WP_WEATHER");
    double seconds = std::chrono::duration<double>(std::chrono::system_clock::now().time_since_epoch()).count();
    std::time_t clock = static_cast<std::time_t>(seconds);
    std::tm local{};
#ifdef _WIN32
    localtime_s(&local, &clock);
#else
    localtime_r(&clock, &local);
#endif
    Now now;
    float hour = hour_of(hour_choice, seconds, static_cast<float>(local.tm_hour) + static_cast<float>(local.tm_min) / 60.0f);
    now.set = hour >= 0.0f;
    if (now.set) {
        now.light = light_at(hour, zone_around, zone_above);
    }

    // The weather comes and goes little by little, but a new zone starts with its own.
    static Weather shown;
    static uint32_t shown_zone = 0;
    static double shown_at = 0.0;
    Weather wanted = weather_of(weather_choice, seconds, zone);
    float step = zone != shown_zone ? 1.0f : static_cast<float>(std::clamp((seconds - shown_at) / 8.0, 0.0, 1.0));
    auto approach = [step](float& value, float target) { value += std::clamp(target - value, -step, step); };
    approach(shown.rain, wanted.rain);
    approach(shown.snow, wanted.snow);
    approach(shown.fog, wanted.fog);
    shown_zone = zone;
    shown_at = seconds;
    now.weather = shown;
    return now;
}

}
