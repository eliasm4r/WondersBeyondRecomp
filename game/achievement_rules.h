#pragma once

#include <cstddef>
#include <cstdint>
#include <vector>

namespace wp::game {

constexpr size_t kSaveDataSize = 0x14c0;
constexpr int kSpecies = 198;

std::vector<const char*> earned_achievements(const uint8_t* save, const uint8_t* species_slots, const uint8_t* species_groups);

}
