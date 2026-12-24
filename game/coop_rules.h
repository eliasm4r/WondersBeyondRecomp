#pragma once

#include <cstddef>
#include <cstdint>
#include <string>
#include <vector>

#include "wp/presence.h"

namespace wp::game {

constexpr uint32_t kSharedHit = 11;
constexpr uint32_t kAttractionResult = 12;
constexpr uint32_t kSharedWin = 13;
constexpr uint32_t kSharedStep = 14;

bool shared_step(uint32_t list, const std::string& name);
struct Vote {
    uint32_t place;
    int answer;
};
int vote_result(std::vector<Vote> votes);
size_t event_to_drop(const std::vector<presence::Event>& events);
uint16_t save_chapter(const uint8_t* save);
bool plausible_save(const uint8_t* save);
bool merge_progress(uint8_t* mine, const uint8_t* theirs);
bool won_beyond(const uint8_t* mine, const uint8_t* theirs);

}
