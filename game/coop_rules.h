#pragma once

#include <cstddef>
#include <cstdint>
#include <vector>

#include "wp/presence.h"

namespace wp::game {

constexpr uint32_t kSharedHit = 11;
constexpr uint32_t kAttractionResult = 12;
constexpr uint32_t kSharedWin = 13;

size_t event_to_drop(const std::vector<presence::Event>& events);
uint16_t save_chapter(const uint8_t* save);
bool merge_progress(uint8_t* mine, const uint8_t* theirs);
bool won_beyond(const uint8_t* mine, const uint8_t* theirs);

}
