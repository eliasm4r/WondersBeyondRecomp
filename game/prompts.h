#pragma once

#include "wp/cpu.h"
#include "wp/hle.h"

namespace wp::game {

void font_resource(Cpu& c, HleFunction original);
void update_prompts();
void message_file_init(Cpu& c, HleFunction original);
void texture_bind(Cpu& c, HleFunction original);
float text_width(uint32_t text, uint32_t length, float scale, float spacing);

}
