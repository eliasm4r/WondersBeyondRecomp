#pragma once

#include <cstdint>

namespace wp::bottom {

constexpr int kWidth = 320;
constexpr int kHeight = 240;

enum class Screen { None, Title, Night, Book, Loading, Dusk, DuskSkip };

struct State {
    Screen screen = Screen::None;
    int zone = 0;
    int chapter = 0;
    int berries = 0;
    int friends = 0;
    int step = 0;
    uint16_t fill = 0;
    uint16_t band = 0;

    bool operator==(const State& other) const;
};

bool open(const char* path);
bool compose(const State& state, uint16_t* pixels);
void show(const State& state);
Screen shown();
/// The head of a hero for the map: a 32x32 picture with 4-bit indices, then its 16 RGB5A3 colors. Null without the pack.
constexpr uint32_t kHeadBytes = 544;
const uint8_t* head(uint32_t character);
uint32_t touched_buttons(Screen screen, int x, int y);

}
