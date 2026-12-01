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
    int tier = 0;
    int64_t unlocked_at = 0;
    bool fresh = false;
};

void start(const char* console, const char* game);
void event(const char* name, uint64_t frame);
void save_loaded(uint64_t frame);
void casual(const char* reason);
void poll();
bool quiet();
void publish(std::vector<State> states, bool from_save = true);
std::vector<State> states();
void keep_dates(const std::string& path);
void unlocked(const std::string& name);
void seen(const std::string& name);

}
