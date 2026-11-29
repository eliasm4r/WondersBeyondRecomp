#pragma once

#include <cstdint>

namespace wp::achievements {

void start(const char* console, const char* game);
void event(const char* name, uint64_t frame);
void save_loaded(uint64_t frame);
void casual(const char* reason);

}
