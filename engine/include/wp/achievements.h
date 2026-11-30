#pragma once

#include <cstdint>
#include <string>
#include <vector>

namespace wp::achievements {

struct State {
    std::string name;
    bool earned = false;
    int progress = 0;
    int goal = 0;
};

void start(const char* console, const char* game);
void event(const char* name, uint64_t frame);
void save_loaded(uint64_t frame);
void casual(const char* reason);
void poll();
bool quiet();
void publish(std::vector<State> states);
std::vector<State> states();

}
