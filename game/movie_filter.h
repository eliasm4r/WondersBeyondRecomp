#pragma once

#include "wp/cpu.h"

// Native versions of the movie player's picture output (docs/NOTES.md, "Movie pictures on Switch 1"). Each returns false,
// having done nothing, when its arguments are not the usual ones; the translated function then runs instead.
namespace wp::game {

bool movie_luma_row(Cpu& c);
bool movie_chroma_row(Cpu& c);
bool movie_row_edge(Cpu& c);

}
