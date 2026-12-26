#include "wp/bottom_screen.h"
#include "wp/input.h"

#include <cstdio>
#include <cstring>
#include <string>
#include <vector>

using namespace wp;

namespace {

int g_failures = 0;

void check(bool passed, const char* what) {
    if (!passed) {
        std::printf("FAILED: %s\n", what);
        g_failures++;
    }
}

void add(std::string& head, std::string& body, uint32_t start, const char* name, int x, int y, int width, int height, uint16_t color) {
    char title[16] = {};
    std::strncpy(title, name, sizeof title);
    const int16_t place[4] = {static_cast<int16_t>(x), static_cast<int16_t>(y), static_cast<int16_t>(width), static_cast<int16_t>(height)};
    const uint32_t tail[2] = {0, start + static_cast<uint32_t>(body.size())};
    head.append(title, sizeof title).append(reinterpret_cast<const char*>(place), 8).append(reinterpret_cast<const char*>(tail), 8);
    for (int i = 0; i < width * height; i++) {
        body.append(reinterpret_cast<const char*>(&color), 2);
    }
}

}

int main() {
    constexpr uint32_t kCount = 8;
    std::string head;
    std::string body;
    const uint32_t start = 8 + 32 * kCount;
    add(head, body, start, "book", 0, 0, bottom::kWidth, bottom::kHeight, 1);
    add(head, body, start, "Fd0301", 18, 19, 4, 4, 2);
    add(head, body, start, "Fd04", 18, 19, 4, 4, 3);
    add(head, body, start, "Fd05", 200, 70, 4, 4, 7);
    add(head, body, start, "loading", 100, 100, 4, 4, 0xffff);
    add(head, body, start, "GU_3000", 166, 82, 4, 4, 4);
    add(head, body, start, "GU_3060", 166, 82, 4, 4, 5);
    add(head, body, start, "GU_4000", 166, 82, 4, 4, 6);
    const char* path = "bottom_screen_test.pak";
    std::FILE* file = std::fopen(path, "wb");
    std::fwrite("PP2S", 1, 4, file);
    std::fwrite(&kCount, 4, 1, file);
    std::fwrite(head.data(), 1, head.size(), file);
    std::fwrite(body.data(), 1, body.size(), file);
    std::fclose(file);

    std::vector<uint16_t> pixels(bottom::kWidth * bottom::kHeight);
    auto at = [&](int x, int y) { return pixels[y * bottom::kWidth + x]; };
    check(bottom::open(path), "the pack opens");
    bottom::State state;
    state.screen = bottom::Screen::Book;
    state.zone = 0x0301;
    state.chapter = 3070;
    check(bottom::compose(state, pixels.data()), "the book is drawn");
    check(at(0, 0) == 1 && at(18, 19) == 2, "the zone's own name");
    check(at(166, 82) == 5, "the last goal the story has reached");
    state.zone = 0x0402;
    state.chapter = 100;
    bottom::compose(state, pixels.data());
    check(at(18, 19) == 3, "the area's name when the zone has none");
    check(at(166, 82) == 1, "no goal before the first one");
    state.zone = 0x0501;
    bottom::compose(state, pixels.data());
    check(at(200, 70) == 1, "the goal's title is hidden without a goal");
    state.chapter = 3070;
    bottom::compose(state, pixels.data());
    check(at(200, 70) == 7, "the goal's title stays with a goal");
    state.screen = bottom::Screen::Loading;
    state.fill = 0xf800;
    bottom::compose(state, pixels.data());
    check(at(0, 0) == 0xf800 && at(100, 100) == 0xffff, "loading at full light");
    state.light = 0;
    bottom::compose(state, pixels.data());
    check(at(0, 0) == 0 && at(100, 100) == 0, "loading faded to black, word included");
    state.screen = bottom::Screen::Title;
    check(!bottom::compose(state, pixels.data()), "a missing picture is reported");
    check(bottom::touched_buttons(bottom::Screen::Book, 230, 175) == input::kButtonPlus, "touching Pad");
    check(bottom::touched_buttons(bottom::Screen::Book, 230, 210) == input::kButtonMinus, "touching Photo");
    check(bottom::touched_buttons(bottom::Screen::Book, 80, 120) == 0, "touching the map does nothing");
    check(bottom::touched_buttons(bottom::Screen::DuskSkip, 160, 220) == input::kButtonPlus, "touching Skip");
    check(bottom::touched_buttons(bottom::Screen::Dusk, 160, 220) == 0, "no button where none is shown");
    check(!bottom::open("missing.pak"), "a missing pack is refused");
    std::remove(path);
    std::printf(g_failures == 0 ? "bottom screen tests passed\n" : "%d failures\n", g_failures);
    return g_failures != 0;
}
