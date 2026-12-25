#pragma once

#include "wp/cpu.h"

// Native version of the game's reverb (docs/NOTES.md, "Reverb on Switch 1"). It returns false, having done nothing, when
// its arguments are not the usual ones; the translated function then runs instead.
namespace wp::game {

bool reverb_block(Cpu& c);

}
