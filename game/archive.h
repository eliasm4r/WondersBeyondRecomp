#pragma once

#include "wp/cpu.h"

namespace wp::game {

// The two halves of loading an area: unpacking the next piece of a file, and the step the game takes once per picture for
// every file it is loading. Both return false to leave the call to the translated function.
bool unpack_piece(Cpu& c);
bool load_archive_step(Cpu& c);

}
