#include "wp/photo_mode.h"

#include <algorithm>
#include <atomic>
#include <chrono>
#include <cmath>

#include "wp/control_names.h"
#include "wp/free_camera.h"
#include "wp/gamepad.h"
#include "wp/hint.h"
#include "wp/input.h"
#include "wp/keymap.h"
#include "wp/log.h"
#include "wp/options_window.h"
#include "wp/padmap.h"
#include "wp/ui_text.h"
#include "wp/video.h"

namespace wp::photo_mode {

namespace {

using Clock = std::chrono::steady_clock;

constexpr int kKeyEnter = 13;
constexpr int kKeyEscape = 27;
constexpr float kLeastZoom = 0.6f;
constexpr float kMostZoom = 6.0f;
constexpr float kWheelZoom = 1.12f;
constexpr float kZoomSpeed = 1.2f;
constexpr float kTiltSpeed = 40.0f;
constexpr float kMostTilt = 180.0f;
constexpr auto kLargePicture = std::chrono::milliseconds(500);
constexpr int kLargestScale = 6;

// Brightness, contrast, saturation, gamma.
constexpr color::Adjust kLooks[kFilters] = {{1.0f, 1.0f, 1.0f, 1.0f}, {1.03f, 1.12f, 1.38f, 1.0f}, {1.08f, 0.86f, 0.82f, 1.10f}, {1.0f, 1.28f, 0.72f, 0.94f}, {1.02f, 1.18f, 0.0f, 1.0f}};
constexpr const char* kLookNames[kFilters] = {"photo.filter.none", "photo.filter.vivid", "photo.filter.soft", "photo.filter.film", "photo.filter.gray"};

std::atomic<bool> g_on{false};
std::atomic<float> g_zoom{1.0f};
std::atomic<float> g_tilt{0.0f};
std::atomic<int> g_filter{0};
std::atomic<bool> g_help{true};
std::atomic<int64_t> g_photo_at{0};

int64_t now() {
    return Clock::now().time_since_epoch().count();
}

void show_help() {
    if (!g_on || !g_help) {
        hint::clear_tip();
        return;
    }
    std::string filter = std::string(ui::label("photo.filter")) + ": " + ui::label(kLookNames[g_filter]);
    const padmap::Family family = gamepad::shown_family();
    bool pad = input::gamepad_in_use();
    auto named = [&](padmap::Physical button) { return control_names::pad_button(button, family); };
    if (pad) {
        hint::keys({{named(padmap::kSouth), ui::label("photo.take")}, {ui::label("photo.cross"), ui::label("photo.zoom_tilt")}, {named(padmap::kWest), filter}, {named(padmap::kNorth), ui::label("photo.hide")}, {named(padmap::kEast), ui::label("photo.leave")}});
    } else {
        hint::keys({{ui::label("photo.enter"), ui::label("photo.take")}, {ui::label("photo.wheel"), ui::label("photo.zoom")}, {"1  2", ui::label("photo.tilt")}, {"3", filter}, {"H", ui::label("photo.hide")}, {"Esc", ui::label("photo.leave")}});
    }
}

void take() {
    if (g_photo_at == 0) {
        g_photo_at = (Clock::now() + kLargePicture).time_since_epoch().count();
    }
}

void next_filter() {
    g_filter = (g_filter + 1) % kFilters;
    show_help();
}

void swap_help() {
    g_help = !g_help;
    show_help();
}

void zoom_by(float factor) {
    g_zoom = std::clamp(g_zoom * factor, kLeastZoom, kMostZoom);
}

}

bool on() {
    return g_on;
}

void toggle() {
    if (g_on) {
        leave();
        return;
    }
    if (!free_camera::driving()) {
        refuse();
        return;
    }
    g_zoom = 1.0f;
    g_tilt = 0.0f;
    g_filter = 0;
    g_help = true;
    g_photo_at = 0;
    g_on = true;
    free_camera::fly(true);
    log::write("camera", "photo mode");
    show_help();
}

void leave() {
    if (!g_on.exchange(false)) {
        return;
    }
    g_photo_at = 0;
    free_camera::fly(false);
    hint::clear_tip();
}

void refuse() {
    leave();
    hint::player("", ui::label("photo.not_now"), 0xFFFFFF, -1, false);
}

bool press(int code) {
    if (!g_on) {
        return false;
    }
    input::note_gamepad(false);
    if (code == kKeyEscape) {
        leave();
    } else if (code == kKeyEnter || input::bindings().has(keymap::Action::Screenshot, code)) {
        take();
    } else if (code == '3') {
        next_filter();
    } else if (code == 'H') {
        swap_help();
    } else if (code == keymap::kWheelUp || code == keymap::kWheelDown) {
        zoom_by(code == keymap::kWheelUp ? kWheelZoom : 1.0f / kWheelZoom);
    } else if (input::bindings().has(keymap::Action::Photo, code)) {
        leave();
    }
    return true;
}

void step(float seconds, uint32_t touched) {
    static bool before[4] = {};
    static uint32_t touched_before = 0;
    if (!g_on || options::menu_open()) {
        return;
    }
    auto held = [](padmap::Physical button) { return gamepad::physical_held(button) ? 1.0f : 0.0f; };
    auto typed = [](int key) { return video::window_focused() && video::key_down(key) ? 1.0f : 0.0f; };
    float tilt = typed('2') - typed('1') + held(padmap::kDpadRight) - held(padmap::kDpadLeft);
    g_tilt = std::clamp(g_tilt + tilt * kTiltSpeed * seconds, -kMostTilt, kMostTilt);
    float zoom = held(padmap::kDpadUp) - held(padmap::kDpadDown);
    zoom_by(std::exp(zoom * kZoomSpeed * seconds));
    constexpr padmap::Physical kButtons[4] = {padmap::kSouth, padmap::kWest, padmap::kNorth, padmap::kEast};
    constexpr void (*kActs[4])() = {take, next_filter, swap_help, leave};
    constexpr uint32_t kTouched[4] = {input::kButtonOne, input::kButtonPlus, 0, input::kButtonMinus};
    for (int i = 0; i < 4; i++) {
        bool now_held = gamepad::physical_held(kButtons[i]);
        bool tapped = (touched & kTouched[i]) != 0 && (touched_before & kTouched[i]) == 0;
        if ((now_held && !before[i]) || tapped) {
            kActs[i]();
        }
        before[i] = now_held;
    }
    touched_before = touched;
    for (int button = 0; button < padmap::kPhysicalCount; button++) {
        if (gamepad::physical_held(button)) {
            input::note_gamepad(true);
        }
    }
    static bool pad_shown = false;
    if (bool pad = input::gamepad_in_use(); g_on && pad != pad_shown) {
        pad_shown = pad;
        show_help();
    }
}

Lens lens() {
    return g_on ? Lens{g_zoom, g_tilt} : Lens{};
}

color::Adjust filtered(const color::Adjust& adjust) {
    if (!g_on) {
        return adjust;
    }
    const color::Adjust& look = kLooks[g_filter];
    return {adjust.brightness * look.brightness, adjust.contrast * look.contrast, adjust.saturation * look.saturation, adjust.gamma * look.gamma};
}

int scale(int wanted) {
#ifdef __ANDROID__
    return wanted;
#else
    return g_photo_at != 0 ? std::max(wanted, std::min(wanted * 2, kLargestScale)) : wanted;
#endif
}

bool photo_ready() {
    int64_t at = g_photo_at;
    return at != 0 && now() >= at && g_photo_at.compare_exchange_strong(at, 0);
}

void photo_saved(bool ok) {
    hint::player("", ui::label(ok ? "photo.saved" : "photo.failed"), 0xFFFFFF, -1, false);
}

}
