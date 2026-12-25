#pragma once

#include <cstddef>
#include <cstdint>

namespace wp::audio {

void update();
void set_silenced(bool silenced);
// True while clearly less sound is waiting than the output wants, usually after a pause.
bool running_short();
void chime();
void start_output();
void stop_output();
void push(const int16_t* frames, size_t count, uint32_t rate);
void push_speaker(uint32_t channel, const int16_t* samples, size_t count, uint32_t rate, float volume);

}
