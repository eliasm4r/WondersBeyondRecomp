#include "wp/touch.h"

#include <algorithm>
#include <chrono>
#include <cmath>
#include <cstdlib>
#include <cstring>
#include <mutex>
#include <string>
#include <vector>

#include "wp/attraction.h"
#include "wp/canvas.h"
#include "wp/free_camera.h"
#include "wp/input.h"
#include "wp/online.h"
#include "wp/settings.h"
#include "wp/ui_text.h"

namespace wp::touch {

namespace {

using Clock = std::chrono::steady_clock;

enum class Kind { Button, Menu, Chat };
enum class Corner { TopLeft, TopRight, BottomRight };

struct Place {
    Kind kind;
    const char* label;
    uint32_t button;
    Corner corner;
    float x;
    float y;
    float radius;
};

struct Spot {
    Kind kind;
    const char* label;
    uint32_t button;
    float x;
    float y;
    float radius;
    bool hidden = false;
};

struct Finger {
    int64_t id = 0;
    int spot = -1;
    bool stick = false;
    bool look = false;
    float x = 0.0f;
    float y = 0.0f;
    float start_x = 0.0f;
    float start_y = 0.0f;
    Clock::time_point start;
};

constexpr int kNone = -1;
constexpr float kStickZone = 0.45f;
constexpr float kStickRadius = 0.13f;
constexpr float kStickDead = 0.3f;
constexpr float kGrab = 1.3f;
constexpr float kLetGo = 1.8f;
constexpr float kImageScale = 1.0f;
constexpr float kLookCounts = 1900.0f;
constexpr float kTapTravel = 0.04f;
constexpr auto kTapTime = std::chrono::milliseconds(300);
constexpr auto kFireTime = std::chrono::milliseconds(150);
constexpr auto kShakeTime = std::chrono::milliseconds(250);
constexpr float kShakeForce = 1.1f;
constexpr uint32_t kFace = 0x58000000;
constexpr uint32_t kRing = 0xB4FFFFFF;
constexpr uint32_t kPressed = 0x8CFFFFFF;
constexpr uint32_t kLabel = 0xF0FFFFFF;
constexpr uint32_t kBase = 0x40000000;
constexpr uint32_t kKnob = 0xA8FFFFFF;
constexpr float kRingShare = 0.08f;
constexpr auto kShortestPress = std::chrono::milliseconds(90);
constexpr float kKnobShare = 0.45f;
constexpr float kNarrowest = 1.3f;
constexpr float kLargestDp = 430.0f;
constexpr float kRowGap = 0.05f;
constexpr float kAimStickReach = 1.6f;

constexpr Place kPlaces[] = {
    {Kind::Menu, "Menu", 0, Corner::TopLeft, 0.09f, 0.08f, 0.055f},
    {Kind::Chat, "touch.chat", 0, Corner::TopLeft, 0.23f, 0.08f, 0.055f},
    {Kind::Button, "+", input::kButtonPlus, Corner::TopRight, 0.08f, 0.08f, 0.05f},
    {Kind::Button, "-", input::kButtonMinus, Corner::TopRight, 0.21f, 0.08f, 0.05f},
    {Kind::Button, "2", input::kButtonTwo, Corner::BottomRight, 0.15f, 0.17f, 0.11f},
    {Kind::Button, "1", input::kButtonOne, Corner::BottomRight, 0.39f, 0.12f, 0.09f},
    {Kind::Button, "A", input::kButtonA, Corner::BottomRight, 0.19f, 0.44f, 0.09f},
    {Kind::Button, "B", input::kButtonB, Corner::BottomRight, 0.42f, 0.36f, 0.075f},
    {Kind::Button, "touch.shake", input::kMotionShake, Corner::BottomRight, 0.10f, 0.66f, 0.065f},
};

const settings::LiveFlag g_wanted("input.touch", nullptr);
const settings::LiveFlag g_phone_shake("input.phone_shake", nullptr);
const settings::LiveNumber g_size("input.touch_size", nullptr);
const settings::LiveNumber g_opacity("input.touch_opacity", nullptr);
const settings::LiveNumber g_touch_speed("camera.touch_speed", nullptr);
const settings::LiveNumber g_mouse_speed("camera.mouse_speed", nullptr);

std::mutex g_lock;
bool g_enabled = [] {
#ifdef __ANDROID__
    return true;
#else
    const char* wanted = std::getenv("WP_TOUCH");
    return wanted && *wanted && *wanted != '0';
#endif
}();
bool g_hidden = false;
bool g_menu_pressed = false;
bool g_chat_pressed = false;
bool g_chat_shown = false;
int g_width = 0;
int g_height = 0;
int g_inset_left = 0;
int g_inset_top = 0;
int g_inset_right = 0;
int g_inset_bottom = 0;
float g_density = 0.0f;
int g_drawn_size = 0;
int g_drawn_opacity = 0;
std::vector<Finger> g_fingers;
uint32_t g_held = 0;
uint32_t g_latched = 0;
Clock::time_point g_latched_until[32];
bool g_stick_active = false;
float g_stick_origin_x = 0.0f;
float g_stick_origin_y = 0.0f;
float g_stick_x = 0.0f;
float g_stick_y = 0.0f;
bool g_pointer_set = false;
float g_pointer_x = 0.0f;
float g_pointer_y = 0.0f;
Clock::time_point g_fire_until;
Clock::time_point g_shake_until;
uint64_t g_version = 1;

bool active() {
    return g_enabled && g_wanted();
}

float size_factor() {
    return std::clamp(g_size(), 50, 200) / 100.0f;
}

float needed_height() {
    float top = 0.0f;
    float bottom = 0.0f;
    for (const Place& place : kPlaces) {
        float reach = place.y + place.radius;
        if (place.corner == Corner::BottomRight) {
            bottom = std::max(bottom, reach);
        } else {
            top = std::max(top, reach);
        }
    }
    return top + bottom + kRowGap;
}

float unit(int height) {
    float u = static_cast<float>(height);
    if (g_width > 0) {
        u = std::min(u, static_cast<float>(g_width) / kNarrowest);
    }
    if (g_density > 0.0f) {
        u = std::min(u, kLargestDp * g_density);
    }
    u *= size_factor();
    float usable_height = static_cast<float>(std::max(1, height - g_inset_top - g_inset_bottom));
    u = std::min(u, usable_height / needed_height());
    if (g_width > 0) {
        float usable_width = static_cast<float>(std::max(1, g_width - g_inset_left - g_inset_right));
        u = std::min(u, usable_width / kNarrowest);
    }
    return u;
}

bool aiming() {
    return attraction::mode() == attraction::Mode::Aim;
}

std::vector<Spot> spots(int width, int height) {
    float u = unit(height);
    float w = static_cast<float>(width);
    float h = static_cast<float>(height);
    std::vector<Spot> result;
    for (const Place& place : kPlaces) {
        float x = place.corner == Corner::TopLeft ? g_inset_left + place.x * u : w - g_inset_right - place.x * u;
        float y = place.corner == Corner::BottomRight ? h - g_inset_bottom - place.y * u : g_inset_top + place.y * u;
        result.push_back({place.kind, place.label, place.button, x, y, place.radius * u, place.kind == Kind::Chat && !g_chat_shown});
    }
    return result;
}

float stick_radius(int height) {
    return kStickRadius * unit(height);
}

float rest_x(int height) {
    return g_inset_left + 0.24f * unit(height);
}

float rest_y(int height) {
    return static_cast<float>(height) - g_inset_bottom - 0.26f * unit(height);
}

int nearest_spot(const std::vector<Spot>& all, float x, float y) {
    int best = kNone;
    float best_distance = 0.0f;
    for (size_t i = 0; i < all.size(); i++) {
        float distance = std::hypot(x - all[i].x, y - all[i].y);
        if (!all[i].hidden && distance <= all[i].radius * kGrab && (best == kNone || distance < best_distance)) {
            best = static_cast<int>(i);
            best_distance = distance;
        }
    }
    return best;
}

void latch(uint32_t button, Clock::time_point since) {
    Clock::time_point until = since + kShortestPress;
    if (Clock::now() >= until) {
        return;
    }
    for (int bit = 0; bit < 32; bit++) {
        if (button & (1u << bit)) {
            g_latched |= 1u << bit;
            g_latched_until[bit] = std::max(g_latched_until[bit], until);
        }
    }
}

uint32_t latched(Clock::time_point now) {
    for (int bit = 0; bit < 32; bit++) {
        if ((g_latched & (1u << bit)) && now >= g_latched_until[bit]) {
            g_latched &= ~(1u << bit);
        }
    }
    return g_latched;
}

void update_held(const std::vector<Spot>& all) {
    uint32_t held = 0;
    for (const Finger& finger : g_fingers) {
        if (finger.spot >= 0 && all[static_cast<size_t>(finger.spot)].kind == Kind::Button) {
            held |= all[static_cast<size_t>(finger.spot)].button;
        }
    }
    g_held = held;
}

void move_stick(float x, float y) {
    float radius = stick_radius(g_height);
    float dx = (x - g_stick_origin_x) / radius;
    float dy = (y - g_stick_origin_y) / radius;
    float length = std::hypot(dx, dy);
    if (length > 1.0f) {
        dx /= length;
        dy /= length;
    }
    g_stick_x = dx;
    g_stick_y = dy;
}

void move_look(Finger& finger, float x, float y) {
    if (aiming()) {
        g_pointer_set = true;
        g_pointer_x = x;
        g_pointer_y = y;
    } else if (g_height > 0) {
        float scale = kLookCounts / static_cast<float>(g_height) * static_cast<float>(std::max(1, g_touch_speed())) /
                      static_cast<float>(std::max(1, g_mouse_speed()));
        free_camera::add_mouse((x - finger.x) * scale, (y - finger.y) * scale);
    }
    finger.x = x;
    finger.y = y;
}

void end_look(const Finger& finger) {
    if (!aiming()) {
        return;
    }
    float travel = std::hypot(finger.x - finger.start_x, finger.y - finger.start_y);
    if (Clock::now() - finger.start < kTapTime && travel < kTapTravel * static_cast<float>(g_height)) {
        g_fire_until = Clock::now() + kFireTime;
    }
}

uint32_t faded(uint32_t color) {
    uint32_t alpha = (color >> 24) * static_cast<uint32_t>(std::clamp(g_opacity(), 10, 100)) / 100;
    return (alpha << 24) | (color & 0xFFFFFF);
}

void draw_disc(canvas::Canvas& image, float x, float y, float radius, float ring, uint32_t color) {
    color = faded(color);
    int left = std::max(0, static_cast<int>(std::floor(x - radius - 1.0f)));
    int top = std::max(0, static_cast<int>(std::floor(y - radius - 1.0f)));
    int right = std::min(image.width - 1, static_cast<int>(std::ceil(x + radius + 1.0f)));
    int bottom = std::min(image.height - 1, static_cast<int>(std::ceil(y + radius + 1.0f)));
    for (int py = top; py <= bottom; py++) {
        for (int px = left; px <= right; px++) {
            float distance = std::hypot(px + 0.5f - x, py + 0.5f - y);
            float coverage = std::clamp(radius - distance + 0.5f, 0.0f, 1.0f);
            if (ring > 0.0f) {
                coverage = std::min(coverage, std::clamp(distance - (radius - ring) + 0.5f, 0.0f, 1.0f));
            }
            if (coverage > 0.0f) {
                image.blend(px, py, color, static_cast<unsigned>(coverage * 255.0f + 0.5f));
            }
        }
    }
}

void draw_button(canvas::Canvas& image, float x, float y, float radius) {
    draw_disc(image, x, y, radius, 0.0f, kFace);
    draw_disc(image, x, y, radius, std::max(1.5f, radius * kRingShare), kRing);
}

std::string shown_label(const Spot& spot) {
    return std::strchr(spot.label, '.') ? ui::label(spot.label) : spot.label;
}

options::Image render(int width, int height) {
    options::Image result;
    int image_width = std::max(1, static_cast<int>(width * kImageScale));
    int image_height = std::max(1, static_cast<int>(height * kImageScale));
    canvas::Canvas image;
    image.width = image_width;
    image.height = image_height;
    image.pixels.assign(static_cast<size_t>(image_width) * image_height, 0);
    std::vector<Spot> all = spots(width, height);
    bool fonts = canvas::font_ok(canvas::FontId::Heavy);
    for (size_t i = 0; i < all.size(); i++) {
        const Spot& spot = all[i];
        if (spot.hidden) {
            continue;
        }
        float x = spot.x * kImageScale;
        float y = spot.y * kImageScale;
        float radius = spot.radius * kImageScale;
        draw_button(image, x, y, radius);
        if (fonts) {
            std::string label = shown_label(spot);
            float share = label.size() > 1 ? 0.5f : 1.1f;
            canvas::Face face = canvas::make_face(canvas::FontId::Heavy, std::max(8, static_cast<int>(radius * share)));
            float wide = canvas::text_width(face, label);
            if (wide > radius * 1.7f) {
                face = canvas::make_face(canvas::FontId::Heavy, std::max(8, static_cast<int>(radius * share * radius * 1.7f / wide)));
            }
            image.text(face, faded(kLabel), label, static_cast<int>(x - radius), static_cast<int>(y - radius), static_cast<int>(x + radius),
                       static_cast<int>(y + radius), canvas::Align::Center, false);
        }
    }
    result.pixels = std::move(image.pixels);
    result.width = static_cast<uint32_t>(image_width);
    result.height = static_cast<uint32_t>(image_height);
    return result;
}

options::Image render_base(int height) {
    options::Image result;
    float radius = stick_radius(height);
    int size = std::max(4, static_cast<int>(std::lround(radius * 2.0f)) + 4);
    canvas::Canvas image;
    image.width = size;
    image.height = size;
    image.pixels.assign(static_cast<size_t>(size) * size, 0);
    draw_disc(image, size * 0.5f, size * 0.5f, radius, 0.0f, kBase);
    draw_disc(image, size * 0.5f, size * 0.5f, radius, std::max(1.5f, radius * 0.05f), kRing);
    result.pixels = std::move(image.pixels);
    result.width = static_cast<uint32_t>(size);
    result.height = static_cast<uint32_t>(size);
    return result;
}

options::Image render_pressed() {
    options::Image result;
    constexpr int kSize = 128;
    canvas::Canvas image;
    image.width = kSize;
    image.height = kSize;
    image.pixels.assign(static_cast<size_t>(kSize) * kSize, 0);
    draw_disc(image, kSize * 0.5f, kSize * 0.5f, kSize * 0.5f - 1.0f, 0.0f, kPressed);
    result.pixels = std::move(image.pixels);
    result.width = kSize;
    result.height = kSize;
    return result;
}

options::Image render_knob(int height) {
    options::Image result;
    float radius = stick_radius(height) * kImageScale * kKnobShare;
    int size = std::max(2, static_cast<int>(std::lround(radius * 2.0f)) + 2);
    canvas::Canvas image;
    image.width = size;
    image.height = size;
    image.pixels.assign(static_cast<size_t>(size) * size, 0);
    draw_disc(image, size * 0.5f, size * 0.5f, radius, 0.0f, kKnob);
    result.pixels = std::move(image.pixels);
    result.width = static_cast<uint32_t>(size);
    result.height = static_cast<uint32_t>(size);
    return result;
}

}

bool enabled() {
    std::lock_guard<std::mutex> hold(g_lock);
    return active();
}

void set_enabled(bool on) {
    std::lock_guard<std::mutex> hold(g_lock);
    if (g_enabled != on) {
        g_enabled = on;
        g_version++;
    }
}

bool in_use() {
    std::lock_guard<std::mutex> hold(g_lock);
    return active() && !g_hidden;
}

void set_density(float pixels_per_dp) {
    std::lock_guard<std::mutex> hold(g_lock);
    if (pixels_per_dp != g_density) {
        g_density = pixels_per_dp;
        g_version++;
    }
}

void set_insets(int left, int top, int right, int bottom) {
    std::lock_guard<std::mutex> hold(g_lock);
    if (left != g_inset_left || top != g_inset_top || right != g_inset_right || bottom != g_inset_bottom) {
        g_inset_left = std::max(0, left);
        g_inset_top = std::max(0, top);
        g_inset_right = std::max(0, right);
        g_inset_bottom = std::max(0, bottom);
        g_version++;
    }
}

void insets(int& left, int& right) {
    std::lock_guard<std::mutex> hold(g_lock);
    left = g_inset_left;
    right = g_inset_right;
}

void finger(int64_t id, Phase phase, float x, float y, int width, int height) {
    std::lock_guard<std::mutex> hold(g_lock);
    if (!active() || width <= 0 || height <= 0) {
        return;
    }
    if (width != g_width || height != g_height) {
        g_width = width;
        g_height = height;
        g_version++;
    }
    std::vector<Spot> all = spots(width, height);
    auto found = std::find_if(g_fingers.begin(), g_fingers.end(), [id](const Finger& finger) { return finger.id == id; });
    if (phase == Phase::Down) {
        if (g_hidden) {
            g_hidden = false;
            g_version++;
        }
        if (found != g_fingers.end()) {
            g_fingers.erase(found);
        }
        Finger added;
        added.id = id;
        added.x = added.start_x = x;
        added.y = added.start_y = y;
        added.start = Clock::now();
        added.spot = nearest_spot(all, x, y);
        if (added.spot >= 0 && all[static_cast<size_t>(added.spot)].kind == Kind::Menu) {
            g_menu_pressed = true;
            added.spot = kNone;
        } else if (added.spot >= 0 && all[static_cast<size_t>(added.spot)].kind == Kind::Chat) {
            g_chat_pressed = true;
            added.spot = kNone;
        } else if (added.spot == kNone && !g_stick_active &&
                   (aiming() ? std::hypot(x - rest_x(height), y - rest_y(height)) < kAimStickReach * stick_radius(height) : x < kStickZone * width)) {
            added.stick = true;
            g_stick_active = true;
            g_stick_origin_x = x;
            g_stick_origin_y = y;
            g_stick_x = 0.0f;
            g_stick_y = 0.0f;
        } else if (added.spot == kNone) {
            added.look = true;
            if (aiming()) {
                g_pointer_set = true;
                g_pointer_x = x;
                g_pointer_y = y;
            }
        }
        g_fingers.push_back(added);
        update_held(all);
        return;
    }
    if (found == g_fingers.end()) {
        return;
    }
    if (phase == Phase::Move) {
        if (found->stick) {
            move_stick(x, y);
        } else if (found->look) {
            move_look(*found, x, y);
        } else if (found->spot >= 0) {
            const Spot& spot = all[static_cast<size_t>(found->spot)];
            if (std::hypot(x - spot.x, y - spot.y) > spot.radius * kLetGo) {
                found->spot = nearest_spot(all, x, y);
                if (found->spot >= 0 && all[static_cast<size_t>(found->spot)].kind != Kind::Button) {
                    found->spot = kNone;
                }
            }
        } else {
            int spot = nearest_spot(all, x, y);
            if (spot >= 0 && all[static_cast<size_t>(spot)].kind == Kind::Button) {
                found->spot = spot;
            }
        }
        update_held(all);
        return;
    }
    if (found->stick) {
        g_stick_active = false;
        g_stick_x = 0.0f;
        g_stick_y = 0.0f;
    }
    if (found->look) {
        move_look(*found, x, y);
        end_look(*found);
    }
    if (found->spot >= 0 && all[static_cast<size_t>(found->spot)].kind == Kind::Button) {
        latch(all[static_cast<size_t>(found->spot)].button, found->start);
    }
    g_fingers.erase(found);
    update_held(all);
}

void release_all() {
    std::lock_guard<std::mutex> hold(g_lock);
    if (g_fingers.empty()) {
        return;
    }
    g_fingers.clear();
    g_stick_active = false;
    g_stick_x = 0.0f;
    g_stick_y = 0.0f;
    g_held = 0;
}

void other_input() {
    std::lock_guard<std::mutex> hold(g_lock);
    if (active() && !g_hidden && g_fingers.empty()) {
        g_hidden = true;
        g_version++;
    }
}

void phone_motion(float x, float y, float z) {
    std::lock_guard<std::mutex> hold(g_lock);
    if (!active() || !g_phone_shake()) {
        return;
    }
    if (std::fabs(std::sqrt(x * x + y * y + z * z) - 1.0f) > kShakeForce) {
        g_shake_until = Clock::now() + kShakeTime;
    }
}

State poll(bool sideways) {
    std::lock_guard<std::mutex> hold(g_lock);
    State state;
    if (!active()) {
        return state;
    }
    Clock::time_point now = Clock::now();
    state.buttons = g_held | latched(now);
    if (now < g_shake_until) {
        state.buttons |= input::kMotionShake;
    }
    state.stick_x = g_stick_x;
    state.stick_y = g_stick_y;
    bool left = g_stick_x < -kStickDead;
    bool right = g_stick_x > kStickDead;
    bool up = g_stick_y < -kStickDead;
    bool down = g_stick_y > kStickDead;
    if (sideways) {
        state.buttons |= (left ? input::kButtonUp : 0) | (right ? input::kButtonDown : 0) | (up ? input::kButtonRight : 0) | (down ? input::kButtonLeft : 0);
    } else {
        state.buttons |= (left ? input::kButtonLeft : 0) | (right ? input::kButtonRight : 0) | (up ? input::kButtonUp : 0) | (down ? input::kButtonDown : 0);
    }
    attraction::Mode mode = attraction::mode();
    if (mode == attraction::Mode::Aim) {
        if (now < g_fire_until) {
            state.buttons |= input::kButtonA;
        }
        state.pointer_valid = g_pointer_set;
        state.pointer_x = g_pointer_x;
        state.pointer_y = g_pointer_y;
        state.width = g_width;
        state.height = g_height;
    } else {
        g_pointer_set = false;
    }
    if (mode == attraction::Mode::Shake && (state.buttons & input::kButtonA)) {
        state.buttons = (state.buttons & ~input::kButtonA) | input::kMotionShakeLeft;
    }
    return state;
}

bool take_menu_press() {
    std::lock_guard<std::mutex> hold(g_lock);
    bool pressed = g_menu_pressed;
    g_menu_pressed = false;
    return pressed;
}

bool take_chat_press() {
    std::lock_guard<std::mutex> hold(g_lock);
    bool pressed = g_chat_pressed;
    g_chat_pressed = false;
    return pressed;
}

bool take(uint64_t& version, options::Image& image, options::Image& knob, bool& visible, int width, int height) {
    std::lock_guard<std::mutex> hold(g_lock);
    bool chat = online::running();
    if (chat != g_chat_shown) {
        g_chat_shown = chat;
        g_version++;
    }
    if (width != g_width || height != g_height) {
        g_width = width;
        g_height = height;
        g_version++;
    }
    int size = g_size();
    int opacity = g_opacity();
    if (size != g_drawn_size || opacity != g_drawn_opacity) {
        g_drawn_size = size;
        g_drawn_opacity = opacity;
        g_version++;
    }
    bool show = active() && !g_hidden && width > 0 && height > 0;
    if (version == g_version && visible == show) {
        return false;
    }
    version = g_version;
    visible = show;
    if (show) {
        image = render(width, height);
        knob = render_knob(height);
    }
    return true;
}

bool take_extras(uint64_t& version, options::Image& pressed, options::Image& base, int height) {
    std::lock_guard<std::mutex> hold(g_lock);
    uint64_t wanted = (static_cast<uint64_t>(g_version) << 8) ^ static_cast<uint64_t>(std::clamp(g_opacity(), 10, 100)) ^ (static_cast<uint64_t>(height) << 40);
    if (version == wanted || height <= 0) {
        return false;
    }
    version = wanted;
    pressed = render_pressed();
    base = render_base(height);
    return true;
}

options::Rect base_rect(int height) {
    std::lock_guard<std::mutex> hold(g_lock);
    float x = g_stick_active ? g_stick_origin_x : rest_x(height);
    float y = g_stick_active ? g_stick_origin_y : rest_y(height);
    int size = std::max(4, static_cast<int>(std::lround(stick_radius(height) * 2.0f)) + 4);
    return options::Rect{static_cast<int>(std::lround(x - size * 0.5f)), static_cast<int>(std::lround(y - size * 0.5f)), size, size};
}

void pressed_rects(std::vector<options::Rect>& rects) {
    std::lock_guard<std::mutex> hold(g_lock);
    rects.clear();
    if (!active() || g_hidden || g_width <= 0 || g_height <= 0) {
        return;
    }
    uint32_t shown = g_held | latched(Clock::now());
    if (shown == 0) {
        return;
    }
    for (const Spot& spot : spots(g_width, g_height)) {
        if (spot.kind == Kind::Button && (shown & spot.button)) {
            int left = static_cast<int>(std::lround(spot.x - spot.radius));
            int top = static_cast<int>(std::lround(spot.y - spot.radius));
            int size = static_cast<int>(std::lround(spot.radius * 2.0f));
            rects.push_back(options::Rect{left, top, size, size});
        }
    }
}

options::Rect knob_rect(int height) {
    std::lock_guard<std::mutex> hold(g_lock);
    float base_x = g_stick_active ? g_stick_origin_x : rest_x(height);
    float base_y = g_stick_active ? g_stick_origin_y : rest_y(height);
    float radius = stick_radius(height);
    float half = radius * kKnobShare + 1.0f / kImageScale;
    float x = base_x + g_stick_x * radius;
    float y = base_y + g_stick_y * radius;
    return options::Rect{static_cast<int>(std::lround(x - half)), static_cast<int>(std::lround(y - half)), static_cast<int>(std::lround(half * 2.0f)),
                         static_cast<int>(std::lround(half * 2.0f))};
}

}
