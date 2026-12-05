#pragma once

#include <cstddef>
#include <cstdint>
#include <string>
#include <vector>

namespace wp::chat {

constexpr uint32_t kQuickCount = 10;
constexpr size_t kHistory = 8;
constexpr int kButtonRow = static_cast<int>(kQuickCount);
constexpr int kInputRow = kButtonRow + 1;

enum class Mode { Closed, Typing, Quick };

struct Line {
    std::string name;
    uint32_t color = 0xFFFFFF;
    std::string text;
};

struct View {
    std::vector<Line> history;
    Mode mode = Mode::Closed;
    size_t selected = 0;
    std::vector<std::string> choices;
    std::string typed;
    std::string placeholder;
    unsigned opacity = 0;
};

constexpr unsigned kOpaque = 8;

std::string quick_key(uint32_t quick);
bool append_typed(std::string& typed, const std::string& text);
void erase_last(std::string& typed);
unsigned fade_step(double seconds_since_last);

void poll();
bool key(int vk, bool repeat, bool control);
bool text(const std::string& utf8);
void paste(const std::string& utf8);
bool tap(int x, int y);
void open_from_touch();
void close();
bool open();
bool wants_text();
bool holds_key(int vk);
View view();

}
