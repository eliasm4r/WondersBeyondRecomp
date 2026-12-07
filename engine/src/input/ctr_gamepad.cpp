#include "wp/gamepad.h"

#include "wp/input.h"
#include "wp/padmap.h"

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstring>

#include <3ds.h>

namespace wp::gamepad {

namespace {

constexpr float kThreshold = 0.35f;
constexpr char kSeparators[] = " ,;\t\r\n";

bool g_started = false;
u32 g_held = 0;
float g_left_x = 0.0f;
float g_left_y = 0.0f;
float g_right_x = 0.0f;
float g_right_y = 0.0f;

float axis(int value, float range) {
    return std::clamp(static_cast<float>(value) / range, -1.0f, 1.0f);
}

void scan() {
    if (!g_started) {
        irrstInit();
        g_started = true;
    }
    hidScanInput();
    g_held = hidKeysHeld();
    static u64 checked = 0;
    static u32 scripted = 0;
    static const bool scripting = [] {
        FILE* file = std::fopen("sdmc:/pokepark2/press.txt", "rb");
        if (file) {
            std::fclose(file);
        }
        return file != nullptr;
    }();
    u64 now = svcGetSystemTick();
    if (scripting && now - checked > SYSCLOCK_ARM11) {
        checked = now;
        scripted = 0;
        if (FILE* file = std::fopen("sdmc:/pokepark2/press.txt", "rb")) {
            char text[64] = {};
            std::fread(text, 1, sizeof text - 1, file);
            std::fclose(file);
            static const struct {
                const char* name;
                u32 key;
            } kNames[] = {{"A", KEY_A}, {"B", KEY_B}, {"X", KEY_X}, {"Y", KEY_Y}, {"START", KEY_START}, {"SELECT", KEY_SELECT}, {"L", KEY_L}, {"R", KEY_R},
                          {"UP", KEY_DUP}, {"DOWN", KEY_DDOWN}, {"LEFT", KEY_DLEFT}, {"RIGHT", KEY_DRIGHT}, {"ZL", KEY_ZL}, {"ZR", KEY_ZR}};
            for (char* word = std::strtok(text, kSeparators); word; word = std::strtok(nullptr, kSeparators)) {
                for (const auto& name : kNames) {
                    if (std::strcmp(word, name.name) == 0) {
                        scripted |= name.key;
                    }
                }
            }
        }
    }
    g_held |= scripted;
    circlePosition circle;
    hidCircleRead(&circle);
    g_left_x = axis(circle.dx, 150.0f);
    g_left_y = -axis(circle.dy, 150.0f);
    circlePosition cstick;
    hidCstickRead(&cstick);
    g_right_x = axis(cstick.dx, 146.0f);
    g_right_y = -axis(cstick.dy, 146.0f);
}

padmap::Pressed physical_state() {
    padmap::Pressed pressed;
    pressed.held[padmap::kSouth] = (g_held & KEY_A) != 0;
    pressed.held[padmap::kEast] = (g_held & KEY_B) != 0;
    pressed.held[padmap::kWest] = (g_held & KEY_X) != 0;
    pressed.held[padmap::kNorth] = (g_held & KEY_Y) != 0;
    pressed.held[padmap::kBack] = (g_held & KEY_SELECT) != 0;
    pressed.held[padmap::kStart] = (g_held & KEY_START) != 0;
    pressed.held[padmap::kLeftShoulder] = (g_held & KEY_L) != 0;
    pressed.held[padmap::kRightShoulder] = (g_held & KEY_R) != 0;
    pressed.held[padmap::kDpadUp] = (g_held & KEY_DUP) != 0;
    pressed.held[padmap::kDpadDown] = (g_held & KEY_DDOWN) != 0;
    pressed.held[padmap::kDpadLeft] = (g_held & KEY_DLEFT) != 0;
    pressed.held[padmap::kDpadRight] = (g_held & KEY_DRIGHT) != 0;
    pressed.held[padmap::kLeftTrigger] = (g_held & KEY_ZL) != 0;
    pressed.held[padmap::kRightTrigger] = (g_held & KEY_ZR) != 0;
    pressed.held[padmap::kRightStickUp] = g_right_y < -kThreshold;
    pressed.held[padmap::kRightStickDown] = g_right_y > kThreshold;
    pressed.held[padmap::kRightStickLeft] = g_right_x < -kThreshold;
    pressed.held[padmap::kRightStickRight] = g_right_x > kThreshold;
    return pressed;
}

}

bool connected(uint32_t slot) {
    return slot == 0;
}

State poll(uint32_t slot, bool sideways) {
    State state;
    if (slot != 0) {
        return state;
    }
    scan();
    static const padmap::Mapping mapping = padmap::current_mapping();
    state.connected = true;
    uint32_t& b = state.buttons;
    b |= padmap::buttons(physical_state(), mapping);
    bool left = (g_held & KEY_DLEFT) != 0 || g_left_x < -kThreshold;
    bool right = (g_held & KEY_DRIGHT) != 0 || g_left_x > kThreshold;
    bool up = (g_held & KEY_DUP) != 0 || g_left_y < -kThreshold;
    bool down = (g_held & KEY_DDOWN) != 0 || g_left_y > kThreshold;
    if (sideways) {
        b |= (left ? input::kButtonUp : 0) | (right ? input::kButtonDown : 0) | (up ? input::kButtonRight : 0) | (down ? input::kButtonLeft : 0);
    } else {
        b |= (left ? input::kButtonLeft : 0) | (right ? input::kButtonRight : 0) | (up ? input::kButtonUp : 0) | (down ? input::kButtonDown : 0);
    }
    state.stick_x = g_left_x;
    state.stick_y = g_left_y;
    return state;
}

void set_outputs(uint32_t, bool, uint8_t) {}

bool camera_stick(float& x, float& y) {
    x = g_right_x;
    y = g_right_y;
    return std::fabs(x) > kThreshold || std::fabs(y) > kThreshold;
}

bool fly_controls(float& forward, float& side, float& rise, bool& fast) {
    forward = side = rise = 0.0f;
    fast = false;
    return false;
}

uint32_t menu_buttons() {
    return 0;
}

int held_physical() {
    padmap::Pressed pressed = physical_state();
    for (int i = 0; i < padmap::kPhysicalCount; i++) {
        if (pressed.held[i]) {
            return i;
        }
    }
    return -1;
}

bool physical_held(int physical) {
    return physical >= 0 && physical < padmap::kPhysicalCount && physical_state().held[physical];
}

padmap::Family shown_family() {
    return padmap::Family::Xbox;
}

}
