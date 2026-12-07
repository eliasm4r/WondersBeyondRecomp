#pragma once

#include <cstddef>
#include <cstdint>

namespace wp::audio {

void update();
void set_silenced(bool silenced);
void chime();
void start_output();
void push(const int16_t* frames, size_t count, uint32_t rate);
uint32_t dumped_frames();
void push_speaker(uint32_t channel, const int16_t* samples, size_t count, uint32_t rate, float volume);

}
