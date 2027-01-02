#pragma once

#include <cstdint>
#include <string>
#include <utility>
#include <vector>

#include "wp/options.h"

namespace wp::hint {

void hold(const char* label_key, const std::string& button, double seconds, double elapsed);
void busy(const char* label_key, const std::string& button);
void hide();
void tip(const char* label_key, const std::string& button, bool working = false);
void clear_tip();
// The keys of a mode and what they do: {key, what}.
void keys(const std::vector<std::pair<std::string, std::string>>& list);
options::Image keys_preview(const std::vector<std::pair<std::string, std::string>>& list, int client_height);
void note(const std::vector<std::string>& lines, double progress);
// Shares the place of the note: {name, score}.
void scores(const std::string& title, const std::vector<std::pair<std::string, std::string>>& list);
options::Image scores_preview(const std::string& title, const std::vector<std::pair<std::string, std::string>>& list, int client_height);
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
// hero: 0 to 3 for the head beside the text, -1 for none.
void player(const std::string& name, const std::string& text, uint32_t color, int hero, bool gone);
options::Image toast_preview(const std::string& title, const std::string& text, int tier, int earned, int total, int client_height);
options::Image player_preview(const std::string& name, const std::string& text, uint32_t color, int hero, bool gone, int client_height);
options::Image note_preview(const std::vector<std::string>& lines, double progress, int client_height);
options::Image key_preview(const char* label_key, const std::string& button, double progress, int client_height);
bool take(uint64_t& version, options::Image& image, bool& visible);
options::Rect place(int client_width, int client_height, int width, int height);
bool hit(int x, int y, int client_width, int client_height);

}
