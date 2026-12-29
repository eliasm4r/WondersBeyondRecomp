#pragma once

#include "wp/cpu.h"

namespace wp::game {

// The matrix and vector functions the game thread spends most of its time in, on two or four values at a time. Each does
// what the translated function does, bit by bit, and returns false to leave unusual calls to it.
bool matrix_copy(Cpu& c);
bool matrix_concat(Cpu& c);
bool matrix_concat_array(Cpu& c);
bool matrix_identity(Cpu& c);
bool matrix_transform_point(Cpu& c);
bool matrix_to_rotation(Cpu& c);
bool matrix_move_by(Cpu& c);
bool matrix_scale_by(Cpu& c);
bool send_position_matrix(Cpu& c);
bool send_light(Cpu& c);

}
