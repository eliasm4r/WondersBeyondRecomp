#include "wp/bottom_screen.h"

#include "wp/input.h"

#include <algorithm>
#include <atomic>
#include <cstdio>
#include <cstring>
#include <map>
#include <string>
#include <vector>

#ifdef __3DS__
#include "wp/gx_render.h"
#endif

namespace wp::bottom {

namespace {

enum Kind : uint32_t { kOpaque, kMasked, kShape };

struct Entry {
    char name[16];
    int16_t x;
    int16_t y;
    int16_t width;
    int16_t height;
    uint32_t kind;
    uint32_t start;
};
static_assert(sizeof(Entry) == 32);

struct Picture {
    Entry entry{};
    std::vector<uint8_t> data;
};

constexpr uint16_t kShadow = 0x1886;
constexpr int kNumberRight = 295;
constexpr int kBerriesY = 24;
constexpr int kFriendsY = 46;
constexpr int kDigitOverlap = 2;
constexpr int kThousandsGap = 2;
constexpr int kLoadingBand = 200;
constexpr const char* kRunners[] = {"poka", "tsuta", "miju", "pika"};
constexpr int kMostSteps = 12;

std::FILE* g_file = nullptr;
std::map<std::string, Entry> g_entries;
std::map<std::string, Picture> g_kept;
std::atomic<Screen> g_shown{Screen::None};

const Picture* picture(const std::string& name) {
    auto kept = g_kept.find(name);
    if (kept != g_kept.end()) {
        return &kept->second;
    }
    auto found = g_entries.find(name);
    if (found == g_entries.end()) {
        return nullptr;
    }
    const Entry& entry = found->second;
    const size_t area = static_cast<size_t>(entry.width) * entry.height;
    Picture loaded{entry, std::vector<uint8_t>(area * (entry.kind == kOpaque ? 2 : entry.kind == kMasked ? 3 : 1))};
    if (std::fseek(g_file, static_cast<long>(entry.start), SEEK_SET) != 0 || std::fread(loaded.data.data(), 1, loaded.data.size(), g_file) != loaded.data.size()) {
        return nullptr;
    }
    return &g_kept.emplace(name, std::move(loaded)).first->second;
}

uint16_t mix(uint16_t under, uint16_t over, int alpha) {
    auto channel = [&](int shift, int mask) {
        const int a = under >> shift & mask;
        const int b = over >> shift & mask;
        return (a + (b - a) * alpha / 255) << shift;
    };
    return static_cast<uint16_t>(channel(11, 31) | channel(5, 63) | channel(0, 31));
}

void draw(const Picture& picture, int left, int top, uint16_t* pixels) {
    const Entry& entry = picture.entry;
    const size_t area = static_cast<size_t>(entry.width) * entry.height;
    const uint8_t* colors = picture.data.data();
    const uint8_t* alpha = entry.kind == kMasked ? colors + area * 2 : colors;
    for (int y = std::max(0, -top); y < entry.height && top + y < kHeight; y++) {
        for (int x = std::max(0, -left); x < entry.width && left + x < kWidth; x++) {
            const size_t at = static_cast<size_t>(y) * entry.width + x;
            uint16_t color = kShadow;
            if (entry.kind != kShape) {
                std::memcpy(&color, colors + at * 2, 2);
            }
            uint16_t& out = pixels[(top + y) * kWidth + left + x];
            out = entry.kind == kOpaque ? color : mix(out, color, alpha[at]);
        }
    }
}

bool draw(const std::string& name, uint16_t* pixels) {
    const Picture* found = picture(name);
    if (found) {
        draw(*found, found->entry.x, found->entry.y, pixels);
    }
    return found != nullptr;
}

void draw_number(int value, int y, uint16_t* pixels) {
    const std::string digits = std::to_string(std::max(0, value));
    int x = kNumberRight;
    for (size_t i = 0; i < digits.size(); i++) {
        const Picture* digit = picture(std::string("digit") + digits[digits.size() - 1 - i]);
        if (!digit) {
            return;
        }
        x -= digit->entry.width - kDigitOverlap + (i > 0 && i % 3 == 0 ? kThousandsGap : 0);
        draw(*digit, x, y, pixels);
    }
}

std::string goal_name(int chapter) {
    std::string best;
    for (auto it = g_entries.lower_bound("GU_"); it != g_entries.end() && it->first.compare(0, 3, "GU_") == 0; ++it) {
        if (std::atoi(it->first.c_str() + 3) <= chapter) {
            best = it->first;
        }
    }
    return best;
}

void hide_goal_title(uint16_t* pixels) {
    constexpr int kLeft = 166;
    constexpr int kRight = 303;
    constexpr int kTitleTop = 65;
    constexpr int kBlankTop = 83;
    constexpr int kRows = 17;
    for (int y = 0; y < kRows; y++) {
        const uint16_t* blank = pixels + (kBlankTop + y) * kWidth;
        std::copy(blank + kLeft, blank + kRight, pixels + (kTitleTop + y) * kWidth + kLeft);
    }
}

void draw_book(const State& state, uint16_t* pixels) {
    char name[16];
    std::snprintf(name, sizeof name, "Fd%04x", static_cast<unsigned>(state.zone & 0xffff));
    if (!draw(name, pixels)) {
        std::snprintf(name, sizeof name, "Fd%02x", static_cast<unsigned>(state.zone >> 8 & 0xff));
        draw(name, pixels);
    }
    if (!draw(goal_name(state.chapter), pixels)) {
        hide_goal_title(pixels);
    }
    draw_number(state.berries, kBerriesY, pixels);
    draw_number(state.friends, kFriendsY, pixels);
}

void darken(int light, uint16_t* pixels) {
    if (light >= kFullLight) {
        return;
    }
    for (int i = 0; i < kWidth * kHeight; i++) {
        pixels[i] = mix(0, pixels[i], light * 255 / kFullLight);
    }
}

void draw_runners(int step, uint16_t* pixels) {
    for (const char* runner : kRunners) {
        char name[16];
        int steps = 0;
        while (steps < kMostSteps) {
            std::snprintf(name, sizeof name, "run_%s%02d", runner, steps);
            if (g_entries.find(name) == g_entries.end()) {
                break;
            }
            steps++;
        }
        if (steps > 0) {
            std::snprintf(name, sizeof name, "run_%s%02d", runner, step % steps);
            draw(name, pixels);
        }
    }
}

}

bool State::operator==(const State& other) const {
    return screen == other.screen && zone == other.zone && chapter == other.chapter && berries == other.berries && friends == other.friends &&
           step == other.step && fill == other.fill && band == other.band && light == other.light;
}

bool open(const char* path) {
    g_entries.clear();
    g_kept.clear();
    if (g_file) {
        std::fclose(g_file);
    }
    g_file = std::fopen(path, "rb");
    char magic[4];
    uint32_t count = 0;
    if (!g_file || std::fread(magic, 1, 4, g_file) != 4 || std::memcmp(magic, "PP2S", 4) != 0 || std::fread(&count, 4, 1, g_file) != 1 || count > 1024) {
        return false;
    }
    for (uint32_t i = 0; i < count; i++) {
        Entry entry;
        if (std::fread(&entry, sizeof entry, 1, g_file) != 1 || entry.width <= 0 || entry.height <= 0 || entry.width > kWidth || entry.height > kHeight ||
            entry.kind > kShape) {
            g_entries.clear();
            return false;
        }
        g_entries.emplace(std::string(entry.name, strnlen(entry.name, sizeof entry.name)), entry);
    }
    return true;
}

bool compose(const State& state, uint16_t* pixels) {
    static Screen kept = Screen::None;
    if (kept != state.screen) {
        kept = state.screen;
        g_kept.clear();
    }
    switch (state.screen) {
    case Screen::None:
        return false;
    case Screen::Title:
        return draw("title", pixels);
    case Screen::Night:
        return draw("night", pixels);
    case Screen::Book:
        if (!draw("book", pixels)) {
            return false;
        }
        draw_book(state, pixels);
        darken(state.light, pixels);
        return true;
    case Screen::Loading:
        std::fill(pixels, pixels + kLoadingBand * kWidth, state.fill);
        std::fill(pixels + kLoadingBand * kWidth, pixels + kHeight * kWidth, state.band);
        if (!draw("loading", pixels)) {
            return false;
        }
        darken(state.light, pixels);
        return true;
    case Screen::Dusk:
    case Screen::DuskSkip:
        if (!draw(state.screen == Screen::DuskSkip ? "dusk_skip" : "dusk", pixels)) {
            return false;
        }
        draw_runners(state.step, pixels);
        darken(state.light, pixels);
        return true;
    }
    return false;
}

void show(const State& state) {
    static State last;
    if (state == last) {
        return;
    }
    static std::vector<uint16_t> pixels(kWidth * kHeight);
    const bool drawn = compose(state, pixels.data());
#ifdef __3DS__
    if (!gx::render::set_bottom_picture(drawn ? pixels.data() : nullptr, state.screen == Screen::Loading)) {
        return;
    }
#endif
    last = state;
    g_shown = drawn ? state.screen : Screen::None;
}

Screen shown() {
    return g_shown;
}

uint32_t touched_buttons(Screen screen, int x, int y) {
    constexpr int kButtonsLeft = 160;
    constexpr int kButtonsRight = 306;
    constexpr int kPadTop = 158;
    constexpr int kPhotoTop = 193;
    constexpr int kButtonsBottom = 228;
    constexpr int kSkipTop = 200;
    if (screen == Screen::Title) {
        return input::kButtonTwo;
    }
    if (screen == Screen::DuskSkip) {
        return y >= kSkipTop ? input::kButtonPlus : 0;
    }
    if (screen != Screen::Book || x < kButtonsLeft || x >= kButtonsRight || y < kPadTop || y >= kButtonsBottom) {
        return 0;
    }
    return y < kPhotoTop ? input::kButtonPlus : input::kButtonMinus;
}

}
