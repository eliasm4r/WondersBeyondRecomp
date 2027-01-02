#pragma once

#include <cstdint>
#include <functional>

#include "wp/keymap.h"

namespace wp::input {

constexpr uint32_t kButtonLeft = 0x0001;
constexpr uint32_t kButtonRight = 0x0002;
constexpr uint32_t kButtonDown = 0x0004;
constexpr uint32_t kButtonUp = 0x0008;
constexpr uint32_t kButtonPlus = 0x0010;
constexpr uint32_t kButtonTwo = 0x0100;
constexpr uint32_t kButtonOne = 0x0200;
constexpr uint32_t kButtonB = 0x0400;
constexpr uint32_t kButtonA = 0x0800;
constexpr uint32_t kButtonMinus = 0x1000;
constexpr uint32_t kButtonHome = 0x8000;
constexpr uint32_t kMotionShake = 0x10000;
constexpr uint32_t kMotionSwingUp = 0x20000;
constexpr uint32_t kMotionSwingDown = 0x40000;
constexpr uint32_t kMotionTiltLeft = 0x80000;
constexpr uint32_t kMotionTiltRight = 0x100000;
constexpr uint32_t kMotionTiltUp = 0x200000;
constexpr uint32_t kMotionTiltDown = 0x400000;
constexpr uint32_t kMotionSideways = 0x800000;
constexpr uint32_t kMotionShakeLeft = 0x1000000;
constexpr uint32_t kMotionShakeRight = 0x2000000;

struct MouseMotionState {
    bool tracking = false;
    long x = 0;
    long y = 0;
    int64_t time = 0;
    uint32_t held = 0;
    int64_t until = 0;
};

uint32_t mouse_motion(MouseMotionState& state, bool active, long x, long y, int64_t now);

struct Sample {
    uint32_t buttons = 0;
    bool pointer_valid = false;
    float pointer_x = 0.0f;
    float pointer_y = 0.0f;
    bool motion_valid = false;
    float accel[3] = {0.0f, 0.0f, 1.0f};
    float stick_x = 0.0f;
    float stick_y = 0.0f;
};

bool connected(uint32_t channel);
Sample sample(uint32_t channel);
// Player 1 taps A by itself, to get through a screen that waits for it.
void set_auto_confirm(bool enabled, uint32_t buttons = kButtonA);
bool wakes_remote(uint32_t channel);
void note_wheel(int delta);
const keymap::Bindings& bindings();
uint32_t keyboard_buttons(const keymap::Bindings& keys, const std::function<bool(int code)>& down, bool aiming);
void upgrade_bindings();
void set_blocked(bool blocked);
void set_chat_blocked(bool blocked);
void set_masked_buttons(uint32_t buttons);
void set_injected_buttons(uint32_t buttons);
void set_seats(uint32_t own, uint32_t count);
void set_seat_buttons(uint32_t seat, uint32_t buttons);
bool gamepad_in_use();
/// For a mode that reads the devices itself, while the game gets nothing from them.
void note_gamepad(bool used);
uint32_t held(uint32_t channel);

}
