#pragma once

#include <cstdint>
#include <string>
#include <vector>

#include "wp/cpu.h"
#include "wp/hle.h"
#include "wp/presence.h"

namespace wp::game {

void step_start(Cpu& c, HleFunction original);
void apply_shared_step(const presence::Event& event);
void coop_steps_frame(Cpu& c, bool park);
bool step_just_shared();
bool step_running();
bool step_waiting();
bool step_on_arrival();
bool script_running(Cpu& c);

}
