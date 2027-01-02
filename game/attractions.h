#pragma once

#include <string>
#include <vector>

#include "wp/cpu.h"
#include "wp/hle.h"
#include "wp/presence.h"

namespace wp::game {

void pick_scene(Cpu& c, HleFunction original);
void sequencer_multi_next(Cpu& c, HleFunction original);
void add_scene_parameter(Cpu& c, HleFunction original);
void field_data_load(Cpu& c, HleFunction original);
void end_scene(Cpu& c, HleFunction original);
void scene_manager_run_begin(Cpu& c, HleFunction original);
void loop_phase_run(Cpu& c, HleFunction original);
void dance_frame(Cpu& c, HleFunction original);
void dance_frame_second_part(Cpu& c, HleFunction original);
void dance_judge(Cpu& c, HleFunction original);
void bash_step(Cpu& c, HleFunction original);
void flight_score(Cpu& c, HleFunction original);
void cake_score(Cpu& c, HleFunction original);
void kpad_read(Cpu& c, HleFunction original);
void pokemon_choice_input(Cpu& c, HleFunction original);
void rand_hook(Cpu& c, HleFunction original);
bool skip_scene(Cpu& c, bool scene, bool over, bool title);
bool movie_playing();
bool scene_skipping();
void rush_menus(Cpu& c, bool active);
bool coop_going_to_park();
void layout_draw(Cpu& c, HleFunction original);
void music_play(Cpu& c, HleFunction original);
bool coop_waiting();
void coop_step_talk(uint32_t id);
void show_players(const std::vector<uint32_t>& away);
void show_waiting(const std::vector<uint32_t>& away);
void clear_waiting();
void find_portraits();
bool coop_in_scene();
bool coop_skip_ready(bool wanted, bool skipping);
void coop_dialogue_label(const std::string& label);
void coop_message_window(uint32_t window);
bool coop_talk_holds();
bool coop_talks_with(const presence::Peer& peer);
bool coop_alone();
bool coop_talk_pressed(uint32_t target, uint32_t species, bool pressed);
void message_bubble_step(Cpu& c, HleFunction original);
bool coop_talking();
void coop_challenge_step();
void battle_step(Cpu& c, HleFunction original);
void attraction_result(const std::string& name, uint32_t attraction, uint32_t score);

// True while the game draws no hearts, map or berries, as on its loading screens.
bool hud_away();
bool in_park();

}
