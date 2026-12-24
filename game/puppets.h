#pragma once

#include <array>

#include "wp/cpu.h"
#include "wp/hle.h"

namespace wp::game {

bool puppets_blocks_motion(uint32_t accessor);
bool puppets_owns(uint32_t accessor);
bool puppets_number(uint32_t number);
bool puppets_effect_loaded(Cpu& c, uint32_t id);
bool puppets_shot_starting(uint32_t accessor);
void puppets_frame(Cpu& c, bool park, bool active);
void puppets_free_beam(Cpu& c);
void puppets_widen_beams(Cpu& c, HleFunction original);
void puppets_skip_in_search(Cpu& c, HleFunction original);
uint32_t puppets_model_object(Cpu& c, uint32_t accessor);
bool scene_changing();
void puppets_scene_change(Cpu& c);
void puppets_scene_motion(Cpu& c, uint32_t accessor, uint32_t name);
void puppets_visibility_step(Cpu& c, HleFunction original);
void puppets_character_stop(Cpu& c, HleFunction original);
bool puppets_position(uint32_t peer, std::array<float, 3>& position);
std::array<float, 2> puppets_push(float x, float y, float z);

}
