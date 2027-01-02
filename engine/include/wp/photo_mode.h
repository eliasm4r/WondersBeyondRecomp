#pragma once

#include <cstdint>

#include "wp/color.h"

namespace wp::photo_mode {

constexpr int kFilters = 5;

struct Lens {
    float zoom = 1.0f;
    float tilt = 0.0f;
};

bool on();
void toggle();
void leave();
// Leaves too, and says that the game is not ready for it.
void refuse();
// Every key while the camera is out is for the photo, not for the game.
bool press(int code);
void step(float seconds, uint32_t touched);
Lens lens();
color::Adjust filtered(const color::Adjust& adjust);
// The picture is drawn larger for the time of a photo.
int scale(int wanted);
bool photo_ready();
void photo_saved(bool ok);

}
