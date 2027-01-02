#pragma once

#include <array>
#include <cstdint>
#include <string>

#include "wp/cpu.h"
#include "wp/hle.h"
#include "wp/presence.h"

namespace wp::game {

void hit_taken(Cpu& c, HleFunction original);
void hit_step(Cpu& c, HleFunction original);
void challenge_status(Cpu& c, HleFunction original);
void apply_shared_hit(Cpu& c, const presence::Event& event);
void apply_shared_win(const presence::Event& event);
bool hits_pokemon(Cpu& c);
bool pokemon_motion(uint32_t accessor, const std::string& name, uint32_t flags);
void coop_world_frame(Cpu& c, bool park);
uint32_t coop_place(uint32_t id);
bool hits_waiting();
void join_step_at(Cpu& c, const std::array<float, 3>& place);

}
