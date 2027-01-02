#pragma once

#include <atomic>
#include <cstdint>
#include <string>
#include <vector>

namespace wp::settings {

void load(const std::string& path);
bool flag(const char* key, const char* variable);
int number(const char* key, const char* variable);
std::string text(const char* key, const char* variable);
std::string default_of(const char* key);
std::string system_language();
void store(const char* key, const std::string& value);
bool reload_if_changed();
std::vector<std::string> keys();
uint32_t revision();

// The pieces of the better graphics that can be turned off one by one.
inline constexpr const char* kGraphicsParts[] = {"video.fx_grass", "video.fx_flowers", "video.fx_leaves", "video.fx_shadows", "video.fx_ground", "video.fx_water", "video.fx_sky", "video.fx_haze", "video.fx_life"};
enum GraphicsPart : uint32_t { kFxGrass = 1, kFxFlowers = 2, kFxLeaves = 4, kFxShadows = 8, kFxGround = 16, kFxWater = 32, kFxSky = 64, kFxHaze = 128, kFxLife = 256 };
uint32_t graphics_parts();

class LiveFlag {
public:
    LiveFlag(const char* key, const char* variable) : key_(key), variable_(variable) {}
    bool operator()() const;

private:
    const char* key_;
    const char* variable_;
    mutable std::atomic<uint64_t> cache_{0};
};

class LiveNumber {
public:
    LiveNumber(const char* key, const char* variable) : key_(key), variable_(variable) {}
    int operator()() const;

private:
    const char* key_;
    const char* variable_;
    mutable std::atomic<uint64_t> cache_{0};
};

/// Images a second that frame generation aims for, 0 when it is off.
int generated_rate();
/// The frame rate the game itself runs at: 60 while frame generation is on.
int game_rate();
/// Images a second to show, whichever way those above 60 are made.
int shown_rate();

}
