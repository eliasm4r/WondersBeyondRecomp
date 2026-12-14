#pragma once

#include "wp/cpu.h"
#include "wp/hle.h"

namespace wp::game {

void pick_scene(Cpu& c, HleFunction original);
void add_scene_parameter(Cpu& c, HleFunction original);
void field_data_load(Cpu& c, HleFunction original);
void end_scene(Cpu& c, HleFunction original);
void scene_manager_run_begin(Cpu& c, HleFunction original);
void dance_frame(Cpu& c, HleFunction original);
void dance_frame_second_part(Cpu& c, HleFunction original);
void dance_judge(Cpu& c, HleFunction original);
bool skip_scene(Cpu& c, bool scene, bool over, bool title);
void layout_draw(Cpu& c, HleFunction original);
bool coop_waiting();
bool coop_in_scene();
void coop_challenge_step();
void battle_step(Cpu& c, HleFunction original);

}
