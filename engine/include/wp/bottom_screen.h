#pragma once

#include <cstdint>

namespace wp::bottom {

constexpr int kWidth = 320;
constexpr int kHeight = 240;
constexpr int kFullLight = 16;

enum class Screen { None, Title, Night, Book, Loading, Dusk };

struct State {
    Screen screen = Screen::None;
    int zone = 0;
    int chapter = 0;
    int berries = 0;
    int friends = 0;
    bool skip = false;
    int step = 0;
    uint16_t fill = 0;
    uint16_t band = 0;
    int light = kFullLight;

    bool operator==(const State& other) const;
};

bool open(const char* path);
bool compose(const State& state, uint16_t* pixels);
void show(const State& state);
Screen shown();
uint32_t touched_buttons(Screen screen, int x, int y);

}
