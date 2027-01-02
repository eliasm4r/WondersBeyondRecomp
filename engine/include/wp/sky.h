#pragma once

#include <cstdint>
#include <string>

// The time of day and the weather of the better graphics, where the player chose them.
namespace wp::sky {

struct Weather {
    float rain = 0.0f;
    float snow = 0.0f;
    float fog = 0.0f;
};

// Where the light comes from at an hour, in degrees, and what is left of the day.
struct Light {
    float around = 0.0f;
    float above = 0.0f;
    float star_around = 0.0f;
    float star_above = 0.0f;
    float strength = 1.0f;
    float night = 0.0f;
    float golden = 0.0f;
};

struct Now {
    bool set = false;
    Light light;
    Weather weather;
};

// Hours from 0 to 24 for a choice of video.hour; negative when the zone keeps its own light.
// The cycle only depends on the clock of the world, so friends who play together share the same sun.
float hour_of(const std::string& choice, double unix_seconds, float clock_hour);
Light light_at(float hour, float zone_around, float zone_above);
Weather weather_of(const std::string& choice, double unix_seconds, uint32_t zone);
Now now(uint32_t zone, float zone_around, float zone_above);

}
