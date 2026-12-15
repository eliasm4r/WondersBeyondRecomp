#pragma once

#include <cstdint>

namespace wp::game {

uint16_t save_chapter(const uint8_t* save);
bool merge_progress(uint8_t* mine, const uint8_t* theirs);
bool won_beyond(const uint8_t* mine, const uint8_t* theirs);

}
