#pragma once

#include "wp/cpu.h"

namespace wp::game {

void coop_frame(Cpu& c, bool share);
void coop_before_field_load(Cpu& c);
uint32_t coop_zone_to_join(Cpu& c);
int coop_players_here();
bool coop_challenge_won(Cpu& c, bool challenging);

}
