#pragma once

#include <array>
#include <string>
#include <vector>

#include "wp/cpu.h"
#include "wp/hle.h"
#include "wp/presence.h"

namespace wp::game {

void message_text_by_index(Cpu& c, HleFunction original);
void coop_menu_layout(Cpu& c);
void coop_menu_frame(bool title);
bool coop_menu_active();
bool coop_lobby_backdrop(uint32_t layout);
void story_stage(Cpu& c, HleFunction original);
void file_menu_input(Cpu& c, HleFunction original);
void file_list_step(Cpu& c, HleFunction original);
uint32_t coop_menu_sound(uint32_t sound);
bool coop_menu_rushing();
uint32_t coop_menu_mask();
uint32_t coop_lobby_players();
uint32_t coop_lobby_seat();
uint32_t coop_lobby_seat_id(uint32_t seat);
void coop_lobby_frame(bool adventure);
uint32_t coop_attraction_seats(const std::vector<uint32_t>& players);
constexpr uint32_t kKeptRemotes = 4;
void coop_lobby_done();
bool coop_lobby_back();
void coop_lobby_left();
bool coop_lobby_waiting();
bool coop_lobby_leaving();
presence::Input coop_lobby_stand_in(uint32_t seat, int64_t poll);
void coop_menu_set_text(const std::string& label, const std::string& text);
void coop_menu_clear_texts();
bool coop_menu_relabel(const std::array<std::string, 3>& texts);
void coop_menu_restore_labels();

}
