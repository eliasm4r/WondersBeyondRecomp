#pragma once

#include <cstdint>
#include <string>
#include <vector>

#include "wp/options.h"

namespace wp::hint {

void show(const char* label_key, double progress);
void hold(const char* label_key, double seconds, double elapsed);
void busy(const char* label_key);
void hide();
void note(const std::vector<std::string>& lines, double progress);
void clear_note();

struct Player {
    uint32_t hero = 0;
    bool ready = false;
};
void set_portraits(std::vector<options::Image> portraits);
void players(const std::vector<Player>& players);
options::Image players_preview(const std::vector<Player>& players, int client_height);
void sign(const std::string& title, const std::string& action, const std::string& pad);
void hover_sign(bool over);
void clear_sign();
void toast(const std::string& title, const std::string& text, int tier, int earned, int total);
options::Image toast_preview(const std::string& title, const std::string& text, int tier, int earned, int total, int client_height);
bool take(uint64_t& version, options::Image& image, bool& visible);
options::Rect place(int client_width, int client_height, int width, int height);
bool hit(int x, int y, int client_width, int client_height);

}
