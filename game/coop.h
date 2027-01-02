#pragma once

#include <vector>

#include "coop_rules.h"
#include "wp/cpu.h"

namespace wp::game {

void coop_frame(Cpu& c, bool share);
void coop_before_field_load(Cpu& c);
uint32_t coop_zone_to_join(Cpu& c, Arrival& arrival);
void coop_look_for_host();
std::vector<uint32_t> coop_players_past(Cpu& c, bool challenge);
int coop_players_here();
bool coop_challenge_won(Cpu& c, bool challenging);

}
