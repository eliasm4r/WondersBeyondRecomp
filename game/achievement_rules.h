#pragma once

#include <cstddef>
#include <cstdint>
#include <vector>

namespace wp::game {

constexpr size_t kSaveDataSize = 0x14c0;
constexpr int kSpecies = 198;

struct Achievement {
    const char* name;
    bool earned;
    int progress;
    int goal;
};

int achievement_tier(const char* name);

std::vector<Achievement> achievement_states(const uint8_t* save, const uint8_t* species_slots, const uint8_t* species_groups);

}
