#pragma once

#include <array>

#include "wp/cpu.h"
#include "wp/hle.h"

namespace wp::game {

uint32_t save_data(Cpu& c);
void force_hero(Cpu& c);
std::array<float, 3> keep_publishing();
std::array<float, 3> hero_position();
bool coop_on();
void modifiers_frame(Cpu& c, bool park);
void kinetic_energy_update(Cpu& c, HleFunction original);
void chase_step(Cpu& c, HleFunction original);
void note_field_camera(uint32_t camera);
uint32_t shown_camera(Cpu& c);
bool ground_axes(std::array<float, 3>& right, std::array<float, 3>& back);
void player_move(Cpu& c, HleFunction original);
void motion_start(Cpu& c, HleFunction original);
void sound_play(Cpu& c, HleFunction original);
void beam_start(Cpu& c, HleFunction original);
void beam_set(Cpu& c, HleFunction original);
void beam_move(Cpu& c, HleFunction original);
void beam_stop(Cpu& c, HleFunction original);
void minimap_update(Cpu& c, HleFunction original);
void sound_stop(Cpu& c, HleFunction original);
void sound_stop_all(Cpu& c, HleFunction original);
void effect_at(Cpu& c, HleFunction original);
void effect_placed(Cpu& c, HleFunction original);
void shot_start(Cpu& c, HleFunction original);
void shot_effect_at(Cpu& c, HleFunction original);
void effect_on(Cpu& c, HleFunction original);
void note_effect_stop(Cpu& c, uint32_t slot);
template <uint32_t Slot>
void effect_stop(Cpu& c, HleFunction original) {
    note_effect_stop(c, Slot);
    original(c);
}
void life_damage(Cpu& c, HleFunction original);
constexpr uint32_t kSharedDamage = 11;
void apply_shared_damage(Cpu& c, uint32_t life, float damage, float most, float after);
constexpr uint32_t kAttractionResult = 12;
void send_attraction_result(uint32_t attraction, uint32_t score);

}
