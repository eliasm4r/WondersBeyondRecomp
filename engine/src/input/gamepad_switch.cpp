// Controllers on the Switch, read through libnx. The same interface as gamepad.cpp, which needs SDL3.
//
// Player 1 is the attached Joy-Con (handheld mode) and controller 1 together; players 2 to 4 are controllers 2 to 4.
// A single Joy-Con is held sideways, so its stick and buttons are turned. The turned button order is the one
// devkitPro's SDL uses for a single Joy-Con.
#include "wp/gamepad.h"

#include <switch.h>

#include <algorithm>
#include <array>
#include <chrono>
#include <cmath>
#include <mutex>

#include "wp/attraction.h"
#include "wp/input.h"
#include "wp/log.h"
#include "wp/padmap.h"
#include "wp/settings.h"
#include "wp/touch.h"

namespace wp::gamepad {

namespace {

using Clock = std::chrono::steady_clock;

constexpr float kStickPointerSpeed = 1.6f;
constexpr float kStickDeadZone = 0.15f;
constexpr float kPointerLimit = 1.3f;
constexpr float kLongestStep = 0.1f;
constexpr auto kPollInterval = std::chrono::milliseconds(4);
// + and - together open the options. One of them always arrives first, and the game would pause on it, so each waits this
// long for the other before the game hears of it. A shorter press reaches the game when it ends. The game sees every press
// for at least kTapLength.
constexpr auto kPartnerWait = std::chrono::milliseconds(120);
constexpr auto kTapLength = std::chrono::milliseconds(80);

struct Source {
    uint64_t button;
    padmap::Physical physical;
};

constexpr Source kFullPad[] = {
    {HidNpadButton_B, padmap::kSouth},          {HidNpadButton_A, padmap::kEast},           {HidNpadButton_Y, padmap::kWest},
    {HidNpadButton_X, padmap::kNorth},          {HidNpadButton_Minus, padmap::kBack},       {HidNpadButton_Plus, padmap::kStart},
    {HidNpadButton_StickL, padmap::kLeftStick}, {HidNpadButton_StickR, padmap::kRightStick}, {HidNpadButton_L, padmap::kLeftShoulder},
    {HidNpadButton_R, padmap::kRightShoulder},  {HidNpadButton_ZL, padmap::kLeftTrigger},   {HidNpadButton_ZR, padmap::kRightTrigger},
    {HidNpadButton_Up, padmap::kDpadUp},        {HidNpadButton_Down, padmap::kDpadDown},    {HidNpadButton_Left, padmap::kDpadLeft},
    {HidNpadButton_Right, padmap::kDpadRight},
};

// Rail up: the button that pointed right now points up. The only menu button becomes +, and L or ZL shakes.
constexpr Source kLeftJoyCon[] = {
    {HidNpadButton_Left, padmap::kSouth},          {HidNpadButton_Down, padmap::kEast},           {HidNpadButton_Up, padmap::kWest},
    {HidNpadButton_Right, padmap::kNorth},         {HidNpadButton_Minus, padmap::kStart},         {HidNpadButton_StickL, padmap::kLeftStick},
    {HidNpadButton_LeftSL, padmap::kLeftShoulder}, {HidNpadButton_LeftSR, padmap::kRightShoulder}, {HidNpadButton_L, padmap::kLeftTrigger},
    {HidNpadButton_ZL, padmap::kLeftTrigger},
};

constexpr Source kRightJoyCon[] = {
    {HidNpadButton_A, padmap::kSouth},              {HidNpadButton_X, padmap::kEast},               {HidNpadButton_B, padmap::kWest},
    {HidNpadButton_Y, padmap::kNorth},              {HidNpadButton_Plus, padmap::kStart},           {HidNpadButton_StickR, padmap::kLeftStick},
    {HidNpadButton_RightSL, padmap::kLeftShoulder}, {HidNpadButton_RightSR, padmap::kRightShoulder}, {HidNpadButton_R, padmap::kLeftTrigger},
    {HidNpadButton_ZR, padmap::kLeftTrigger},
};

enum class Kind { None, Handheld, Pro, Pair, Left, Right, Other };

struct Snapshot {
    bool connected = false;
    padmap::Pressed pressed;
    // The same without the + and - that belong to the options menu.
    padmap::Pressed for_game;
    float left_x = 0.0f;
    float left_y = 0.0f;
    float right_x = 0.0f;
    float right_y = 0.0f;
    bool pointer_valid = false;
    float pointer_x = 0.0f;
    float pointer_y = 0.0f;
};

struct HeldBack {
    bool down = false;
    bool passed = false;
    Clock::time_point since{};
    Clock::time_point tap_until{};
};

struct Pad {
    PadState state{};
    HeldBack plus;
    HeldBack minus;
    bool menu_press = false;
    Kind kind = Kind::None;
    bool used = false;
    bool aiming = false;
    bool recenter_held = false;
    float pointer_x = 0.0f;
    float pointer_y = 0.0f;
};

std::mutex g_mutex;
bool g_started = false;
Clock::time_point g_updated{};
std::array<Pad, kSlots> g_pads;
std::array<Snapshot, kSlots> g_snapshots;
padmap::Mapping g_mapping;
uint32_t g_mapping_revision = 0;

bool enabled() {
    static const settings::LiveFlag value("input.gamepads", "WP_GAMEPAD");
    return value();
}

// How far a stick must be pushed to count as a direction, from the "stick dead zone" setting.
float stick_threshold() {
    static const settings::LiveNumber percent("input.stick_deadzone", "WP_STICK_DEADZONE");
    return std::clamp(percent(), 10, 90) / 100.0f;
}

const char* kind_name(Kind kind) {
    switch (kind) {
    case Kind::Handheld:
        return "attached Joy-Con";
    case Kind::Pro:
        return "Pro Controller";
    case Kind::Pair:
        return "Joy-Con pair";
    case Kind::Left:
        return "single left Joy-Con, held sideways";
    case Kind::Right:
        return "single right Joy-Con, held sideways";
    case Kind::Other:
        return "other controller";
    default:
        return "none";
    }
}

Kind kind_of(const PadState& state) {
    if (!padIsConnected(&state)) {
        return Kind::None;
    }
    u32 style = padGetStyleSet(&state);
    if (style & HidNpadStyleTag_NpadFullKey) {
        return Kind::Pro;
    }
    if (style & HidNpadStyleTag_NpadJoyDual) {
        return Kind::Pair;
    }
    if (style & HidNpadStyleTag_NpadHandheld) {
        return Kind::Handheld;
    }
    if (style & HidNpadStyleTag_NpadJoyLeft) {
        return Kind::Left;
    }
    if (style & HidNpadStyleTag_NpadJoyRight) {
        return Kind::Right;
    }
    return Kind::Other;
}

float axis(s32 value) {
    return std::clamp(static_cast<float>(value) / static_cast<float>(JOYSTICK_MAX), -1.0f, 1.0f);
}

template <size_t Count>
void press(padmap::Pressed& pressed, u64 buttons, const Source (&sources)[Count]) {
    for (const Source& source : sources) {
        if (buttons & source.button) {
            pressed.held[source.physical] = true;
        }
    }
}

void aim(Pad& pad, Snapshot& snapshot, float dt) {
    bool free_aim = attraction::mode() == attraction::Mode::Aim;
    bool aiming = padmap::held(g_mapping[padmap::kPointerAction], snapshot.pressed) || free_aim;
    if (aiming && !pad.aiming) {
        pad.pointer_x = 0.0f;
        pad.pointer_y = 0.0f;
    }
    pad.aiming = aiming;
    float x = free_aim ? snapshot.left_x : snapshot.right_x;
    float y = free_aim ? snapshot.left_y : snapshot.right_y;
    bool motion_mode = snapshot.pressed.held[padmap::kLeftShoulder];
    if (aiming && (free_aim || !motion_mode) && (std::fabs(x) > kStickDeadZone || std::fabs(y) > kStickDeadZone)) {
        pad.pointer_x += x * kStickPointerSpeed * dt;
        pad.pointer_y += y * kStickPointerSpeed * dt;
    }
    bool recenter = snapshot.pressed.held[padmap::kRightStick];
    if (recenter && !pad.recenter_held && aiming) {
        pad.pointer_x = 0.0f;
        pad.pointer_y = 0.0f;
    }
    pad.recenter_held = recenter;
    pad.pointer_x = std::clamp(pad.pointer_x, -kPointerLimit, kPointerLimit);
    pad.pointer_y = std::clamp(pad.pointer_y, -kPointerLimit, kPointerLimit);
    snapshot.pointer_valid = aiming && std::fabs(pad.pointer_x) < 1.0f && std::fabs(pad.pointer_y) < 1.0f;
    snapshot.pointer_x = pad.pointer_x;
    snapshot.pointer_y = pad.pointer_y;
}

bool pass_on(HeldBack& button, bool down, Clock::time_point now) {
    if (down) {
        if (!button.down) {
            button = HeldBack{true, false, now, {}};
        }
        if (!button.passed && now - button.since >= kPartnerWait) {
            button.passed = true;
            button.tap_until = now + kTapLength; // Even when it is let go right after, the game must not miss it.
        }
        return button.passed;
    }
    if (button.down && !button.passed) {
        button.tap_until = now + kTapLength;
    }
    button.down = false;
    return now < button.tap_until;
}

void hide_menu_press(Pad& pad, Snapshot& snapshot, Clock::time_point now) {
    bool plus = snapshot.pressed.held[padmap::kStart];
    bool minus = snapshot.pressed.held[padmap::kBack];
    pad.menu_press = (plus && minus) || (pad.menu_press && (plus || minus));
    if (pad.menu_press) {
        pad.plus = HeldBack{};
        pad.minus = HeldBack{};
        plus = minus = false;
    } else {
        plus = pass_on(pad.plus, plus, now);
        minus = pass_on(pad.minus, minus, now);
    }
    snapshot.for_game.held[padmap::kStart] = plus;
    snapshot.for_game.held[padmap::kBack] = minus;
}

Snapshot read(Pad& pad, size_t slot, float dt) {
    padUpdate(&pad.state);
    Snapshot snapshot;
    Kind kind = kind_of(pad.state);
    if (kind != pad.kind) {
        log::write("input", "player %u: %s", static_cast<unsigned>(slot + 1), kind == Kind::None ? "controller disconnected" : kind_name(kind));
        pad.kind = kind;
        pad.used = false;
    }
    if (kind == Kind::None) {
        pad.aiming = false;
        return snapshot;
    }
    snapshot.connected = true;
    u64 buttons = padGetButtons(&pad.state);
    HidAnalogStickState left = padGetStickPos(&pad.state, 0);
    HidAnalogStickState right = padGetStickPos(&pad.state, 1);
    // The Switch counts up as positive; the game side counts down as positive, like SDL.
    if (kind == Kind::Left) {
        press(snapshot.pressed, buttons, kLeftJoyCon);
        snapshot.left_x = -axis(left.y);
        snapshot.left_y = -axis(left.x);
    } else if (kind == Kind::Right) {
        press(snapshot.pressed, buttons, kRightJoyCon);
        snapshot.left_x = axis(right.y);
        snapshot.left_y = axis(right.x);
    } else {
        press(snapshot.pressed, buttons, kFullPad);
        snapshot.left_x = axis(left.x);
        snapshot.left_y = -axis(left.y);
        snapshot.right_x = axis(right.x);
        snapshot.right_y = -axis(right.y);
    }
    snapshot.pressed.held[padmap::kRightStickUp] = snapshot.right_y < -stick_threshold();
    snapshot.pressed.held[padmap::kRightStickDown] = snapshot.right_y > stick_threshold();
    snapshot.pressed.held[padmap::kRightStickLeft] = snapshot.right_x < -stick_threshold();
    snapshot.pressed.held[padmap::kRightStickRight] = snapshot.right_x > stick_threshold();
    if (!pad.used && buttons != 0) {
        pad.used = true;
        log::write("input", "player %u: first button 0x%llx", static_cast<unsigned>(slot + 1), static_cast<unsigned long long>(buttons));
    }
    aim(pad, snapshot, dt);
    snapshot.for_game = snapshot.pressed;
    if (kind != Kind::Left && kind != Kind::Right) { // A single Joy-Con has only one of the two buttons.
        hide_menu_press(pad, snapshot, Clock::now());
    }
    return snapshot;
}

void start() {
    padConfigureInput(kSlots, HidNpadStyleSet_NpadStandard);
    // Lets the system's controller screen take a single Joy-Con held sideways.
    hidSetNpadJoyHoldType(HidNpadJoyHoldType_Horizontal);
    padInitialize(&g_pads[0].state, HidNpadIdType_No1, HidNpadIdType_Handheld);
    padInitialize(&g_pads[1].state, HidNpadIdType_No2);
    padInitialize(&g_pads[2].state, HidNpadIdType_No3);
    padInitialize(&g_pads[3].state, HidNpadIdType_No4);
    log::write("input", "controllers ready for 4 players");
}

// Reading a controller only copies shared memory, so the caller's thread does it, at most every 4 ms.
void refresh() {
    Clock::time_point now = Clock::now();
    if (g_started && now - g_updated < kPollInterval) {
        return;
    }
    if (!g_started) {
        g_started = true;
        g_updated = now;
        start();
    }
    if (settings::revision() != g_mapping_revision) {
        g_mapping_revision = settings::revision();
        g_mapping = padmap::current_mapping();
    }
    float dt = std::min(std::chrono::duration<float>(now - g_updated).count(), kLongestStep);
    g_updated = now;
    for (size_t slot = 0; slot < kSlots; slot++) {
        g_snapshots[slot] = read(g_pads[slot], slot, dt);
    }
}

Snapshot snapshot(uint32_t slot) {
    if (slot >= kSlots || !enabled()) {
        return Snapshot{};
    }
    std::lock_guard<std::mutex> lock(g_mutex);
    refresh();
    return g_snapshots[slot];
}

uint32_t mapped(const padmap::Pressed& pressed) {
    std::lock_guard<std::mutex> lock(g_mutex);
    return padmap::buttons(pressed, g_mapping);
}

}

bool connected(uint32_t slot) {
    if (slot >= kSlots || !enabled()) {
        return false;
    }
    std::lock_guard<std::mutex> lock(g_mutex);
    refresh();
    return g_snapshots[slot].connected;
}

bool camera_stick(float& x, float& y) {
    x = 0.0f;
    y = 0.0f;
    Snapshot current = snapshot(0);
    if (!current.connected || current.pressed.held[padmap::kLeftShoulder]) {
        return false;
    }
    {
        std::lock_guard<std::mutex> lock(g_mutex);
        if (padmap::held(g_mapping[padmap::kPointerAction], current.pressed)) {
            return false;
        }
    }
    x = current.right_x;
    y = current.right_y;
    return true;
}

bool fly_controls(float& forward, float& side, float& rise, bool& fast) {
    Snapshot current = snapshot(0);
    auto live = [](float value) { return std::fabs(value) > kStickDeadZone ? value : 0.0f; };
    forward = -live(current.left_y);
    side = live(current.left_x);
    rise = (current.pressed.held[padmap::kRightTrigger] ? 1.0f : 0.0f) - (current.pressed.held[padmap::kLeftTrigger] ? 1.0f : 0.0f);
    fast = current.pressed.held[padmap::kRightShoulder];
    return current.connected;
}

void set_outputs(uint32_t, bool, uint8_t) {}

padmap::Family shown_family() {
    return padmap::Family::Switch;
}

int held_physical() {
    for (uint32_t slot = 0; slot < kSlots; slot++) {
        Snapshot current = snapshot(slot);
        for (int i = 0; i < padmap::kPhysicalCount; i++) {
            if (current.pressed.held[i]) {
                return i;
            }
        }
    }
    return -1;
}

bool physical_held(int physical) {
    if (physical < 0 || physical >= padmap::kPhysicalCount) {
        return false;
    }
    for (uint32_t slot = 0; slot < kSlots; slot++) {
        if (snapshot(slot).pressed.held[static_cast<size_t>(physical)]) {
            return true;
        }
    }
    return false;
}

uint32_t menu_buttons() {
    constexpr float kMenuStick = 0.6f;
    uint32_t result = 0;
    for (uint32_t slot = 0; slot < kSlots; slot++) {
        Snapshot current = snapshot(slot);
        const auto& held = current.pressed.held;
        bool vertical = std::fabs(current.left_y) >= std::fabs(current.left_x);
        result |= held[padmap::kDpadUp] || (vertical && current.left_y < -kMenuStick) ? kMenuUp : 0;
        result |= held[padmap::kDpadDown] || (vertical && current.left_y > kMenuStick) ? kMenuDown : 0;
        result |= held[padmap::kDpadLeft] || (!vertical && current.left_x < -kMenuStick) ? kMenuLeft : 0;
        result |= held[padmap::kDpadRight] || (!vertical && current.left_x > kMenuStick) ? kMenuRight : 0;
        result |= held[padmap::kEast] ? kMenuAccept : 0;
        result |= held[padmap::kSouth] ? kMenuCancel : 0;
        result |= held[padmap::kLeftShoulder] ? kMenuTabPrevious : 0;
        result |= held[padmap::kRightShoulder] ? kMenuTabNext : 0;
        result |= held[padmap::kStart] && held[padmap::kBack] ? kMenuToggle : 0;
    }
    return result;
}

State poll(uint32_t slot, bool sideways) {
    Snapshot current = snapshot(slot);
    State state;
    if (!current.connected) {
        return state;
    }
    state.connected = true;
    const auto& held = current.pressed.held;
    float threshold = stick_threshold();
    uint32_t& b = state.buttons;
    b |= mapped(current.for_game);
    if (b != 0 || std::fabs(current.left_x) > threshold || std::fabs(current.left_y) > threshold || std::fabs(current.right_x) > threshold ||
        std::fabs(current.right_y) > threshold) {
        touch::other_input();
    }
    bool motion_mode = held[padmap::kLeftShoulder];
    bool left = held[padmap::kDpadLeft] || current.left_x < -threshold;
    bool right = held[padmap::kDpadRight] || current.left_x > threshold;
    bool up = (held[padmap::kDpadUp] && !motion_mode) || current.left_y < -threshold;
    bool down = (held[padmap::kDpadDown] && !motion_mode) || current.left_y > threshold;
    if (sideways) {
        b |= (left ? input::kButtonUp : 0) | (right ? input::kButtonDown : 0) | (up ? input::kButtonRight : 0) | (down ? input::kButtonLeft : 0);
    } else {
        b |= (left ? input::kButtonLeft : 0) | (right ? input::kButtonRight : 0) | (up ? input::kButtonUp : 0) | (down ? input::kButtonDown : 0);
    }
    state.stick_x = current.left_x;
    state.stick_y = current.left_y;
    state.pointer_valid = current.pointer_valid;
    state.pointer_x = current.pointer_x;
    state.pointer_y = current.pointer_y;
    return state;
}

}
