#include "wp/titlebar.h"
#include "wp/video.h"

#include "gl_window.h"

#include <SDL3/SDL.h>
#ifdef WP_METAL
#include <SDL3/SDL_metal.h>
#endif
#ifdef __ANDROID__
#include <jni.h>
#endif

#include <algorithm>
#include <atomic>
#include <condition_variable>
#include <cstdio>
#include <cstdint>
#include <cstdlib>
#include <cstring>
#include <cmath>
#include <ctime>
#include <filesystem>
#include <mutex>
#include <string>
#include <thread>
#include <utility>
#include <vector>

#include "wp/chat.h"
#include "wp/text_entry.h"
#include "wp/dsp.h"
#include "wp/free_camera.h"
#include "wp/game.h"
#include "wp/gx.h"
#include "wp/ghosts.h"
#include "wp/gamepad.h"
#include "wp/hint.h"
#include "wp/gx_render.h"
#include "wp/host_stacks.h"
#include "wp/input.h"
#include "wp/keymap.h"
#include "wp/log.h"
#include "wp/memory.h"
#include "wp/nand.h"
#include "wp/online.h"
#include "wp/options_window.h"
#include "wp/perf_overlay.h"
#include "wp/play_time.h"
#include "wp/color.h"
#include "wp/photo_mode.h"
#include "wp/screenshot.h"
#include "wp/settings.h"
#include "wp/ui_text.h"
#include "wp/touch.h"

#ifdef WP_VULKAN
namespace wp::gx::render {
bool choose_vulkan();
}
#endif

namespace wp::video {

namespace {

constexpr uint32_t kDisplayConfig = 0xCC002002;
constexpr uint32_t kGameCodeAddress = 0x80000000;
constexpr uint32_t kGameCodeLength = 6;
constexpr int kWindowWidth = 1280;
constexpr double kStandardAspect = 4.0 / 3.0;
constexpr double kWideAspect = 16.0 / 9.0;
constexpr int kMenuPeriodMs = 16;
constexpr int kLeftButton = 0x01;
constexpr int kRightButton = 0x02;
constexpr int kMiddleButton = 0x04;
constexpr int kExtraButton1 = 0x05;
constexpr int kExtraButton2 = 0x06;
constexpr int kF1 = 0x70;
constexpr int kF11 = 0x7A;

struct KeyPair {
    int vk;
    SDL_Scancode scancode;
};

constexpr KeyPair kKeys[] = {
    {0x08, SDL_SCANCODE_BACKSPACE}, {0x09, SDL_SCANCODE_TAB},        {0x0D, SDL_SCANCODE_RETURN},       {0x13, SDL_SCANCODE_PAUSE},
    {0x14, SDL_SCANCODE_CAPSLOCK},  {0x1B, SDL_SCANCODE_ESCAPE},     {0x20, SDL_SCANCODE_SPACE},        {0x21, SDL_SCANCODE_PAGEUP},
    {0x22, SDL_SCANCODE_PAGEDOWN},  {0x23, SDL_SCANCODE_END},        {0x24, SDL_SCANCODE_HOME},         {0x25, SDL_SCANCODE_LEFT},
    {0x26, SDL_SCANCODE_UP},        {0x27, SDL_SCANCODE_RIGHT},      {0x28, SDL_SCANCODE_DOWN},         {0x2D, SDL_SCANCODE_INSERT},
    {0x2E, SDL_SCANCODE_DELETE},    {0x60, SDL_SCANCODE_KP_0},       {0x61, SDL_SCANCODE_KP_1},         {0x62, SDL_SCANCODE_KP_2},
    {0x63, SDL_SCANCODE_KP_3},      {0x64, SDL_SCANCODE_KP_4},       {0x65, SDL_SCANCODE_KP_5},         {0x66, SDL_SCANCODE_KP_6},
    {0x67, SDL_SCANCODE_KP_7},      {0x68, SDL_SCANCODE_KP_8},       {0x69, SDL_SCANCODE_KP_9},         {0x6A, SDL_SCANCODE_KP_MULTIPLY},
    {0x6B, SDL_SCANCODE_KP_PLUS},   {0x6D, SDL_SCANCODE_KP_MINUS},   {0x6E, SDL_SCANCODE_KP_PERIOD},    {0x6F, SDL_SCANCODE_KP_DIVIDE},
    {0xA0, SDL_SCANCODE_LSHIFT},    {0xA1, SDL_SCANCODE_RSHIFT},     {0xA2, SDL_SCANCODE_LCTRL},        {0xA3, SDL_SCANCODE_RCTRL},
    {0xA4, SDL_SCANCODE_LALT},      {0xA5, SDL_SCANCODE_RALT},       {0xBA, SDL_SCANCODE_SEMICOLON},    {0xBB, SDL_SCANCODE_EQUALS},
    {0xBC, SDL_SCANCODE_COMMA},     {0xBD, SDL_SCANCODE_MINUS},      {0xBE, SDL_SCANCODE_PERIOD},       {0xBF, SDL_SCANCODE_SLASH},
    {0xC0, SDL_SCANCODE_GRAVE},     {0xDB, SDL_SCANCODE_LEFTBRACKET}, {0xDC, SDL_SCANCODE_BACKSLASH},   {0xDD, SDL_SCANCODE_RIGHTBRACKET},
    {0xDE, SDL_SCANCODE_APOSTROPHE},
};

SDL_Scancode scancode_for(int vk) {
    if (vk >= 'A' && vk <= 'Z') {
        return static_cast<SDL_Scancode>(SDL_SCANCODE_A + (vk - 'A'));
    }
    if (vk >= '1' && vk <= '9') {
        return static_cast<SDL_Scancode>(SDL_SCANCODE_1 + (vk - '1'));
    }
    if (vk == '0') {
        return SDL_SCANCODE_0;
    }
    if (vk >= 0x70 && vk <= 0x7B) {
        return static_cast<SDL_Scancode>(SDL_SCANCODE_F1 + (vk - 0x70));
    }
    if (vk >= 0x7C && vk <= 0x87) {
        return static_cast<SDL_Scancode>(SDL_SCANCODE_F13 + (vk - 0x7C));
    }
    for (const KeyPair& pair : kKeys) {
        if (pair.vk == vk) {
            return pair.scancode;
        }
    }
    return SDL_SCANCODE_UNKNOWN;
}

int vk_for(SDL_Scancode scancode) {
    if (scancode >= SDL_SCANCODE_A && scancode <= SDL_SCANCODE_Z) {
        return 'A' + (scancode - SDL_SCANCODE_A);
    }
    if (scancode >= SDL_SCANCODE_1 && scancode <= SDL_SCANCODE_9) {
        return '1' + (scancode - SDL_SCANCODE_1);
    }
    if (scancode == SDL_SCANCODE_0) {
        return '0';
    }
    if (scancode >= SDL_SCANCODE_F1 && scancode <= SDL_SCANCODE_F12) {
        return 0x70 + (scancode - SDL_SCANCODE_F1);
    }
    if (scancode >= SDL_SCANCODE_F13 && scancode <= SDL_SCANCODE_F24) {
        return 0x7C + (scancode - SDL_SCANCODE_F13);
    }
    for (const KeyPair& pair : kKeys) {
        if (pair.scancode == scancode) {
            return pair.vk;
        }
    }
    return 0;
}

int vk_for_button(uint8_t button) {
    switch (button) {
    case SDL_BUTTON_LEFT:
        return kLeftButton;
    case SDL_BUTTON_RIGHT:
        return kRightButton;
    case SDL_BUTTON_MIDDLE:
        return kMiddleButton;
    case SDL_BUTTON_X1:
        return kExtraButton1;
    case SDL_BUTTON_X2:
        return kExtraButton2;
    default:
        return 0;
    }
}

struct Window {
    std::mutex lock;
    std::condition_variable changed;
    bool finished = false;
    bool started = false;
    bool vulkan = false;
    SDL_Window* window = nullptr;
    SDL_GLContext context = nullptr;
};

Window g_state;
#ifdef WP_METAL
constexpr bool kMetal = true;
#else
constexpr bool kMetal = false;
#endif
std::atomic<SDL_Window*> g_window{nullptr};
std::atomic<bool> g_screenshot_requested{false};
std::atomic<bool> g_title_changed{false};
double g_aspect = kStandardAspect;
std::mutex g_title_mutex;
std::string g_title;
bool g_fullscreen = false;

bool hide_cursor() {
    static const settings::LiveFlag value("input.hide_cursor", "WP_HIDE_CURSOR");
    return value();
}

void apply_interface_language() {
    ui::set_language(settings::text("system.interface_language", "WP_INTERFACE_LANGUAGE"));
}

void set_fullscreen(SDL_Window* window, bool enable) {
    SDL_SetWindowFullscreen(window, enable);
    g_fullscreen = enable;
}

void note_press(int code) {
    if (photo_mode::press(code)) {
        return;
    }
    if (code != 0 && input::bindings().has(keymap::Action::Screenshot, code)) {
        g_screenshot_requested = true;
    }
    if (code != 0 && input::bindings().has(keymap::Action::FlyCamera, code)) {
        free_camera::toggle_fly();
    }
    if (code != 0 && input::bindings().has(keymap::Action::Photo, code)) {
        photo_mode::toggle();
    }
    if (code != 0 && input::bindings().has(keymap::Action::PlayerList, code)) {
        ghosts::toggle_list();
    }
}

void apply_option(SDL_Window* window, const std::string& key) {
    if (key == "system.interface_language") {
        apply_interface_language();
        options::refresh_menu(window);
    }
    if (key == "video.fullscreen") {
        bool enable = settings::flag("video.fullscreen", nullptr);
        if (enable != g_fullscreen) {
            set_fullscreen(window, enable);
        }
    }
}

std::string game_code() {
    std::string code;
    for (uint32_t i = 0; i < kGameCodeLength; i++) {
        char ch = static_cast<char>(rd8(kGameCodeAddress + i));
        if (ch != 0) {
            code.push_back(ch);
        }
    }
    return code;
}

std::string window_title(double fps) {
    const ui::Text& text = ui::text();
    bool pal = (rd16(kDisplayConfig) & 0x0300) == 0x0100;
    std::string code = game_code();
    bool pal_disc = code.size() >= 4 && code[3] == 'P';
    const char* region = pal ? "PAL" : pal_disc ? "PAL60" : "NTSC";
    dsp::Status status = dsp::status();
    char statistics[128];
    if (status.loaded) {
        std::snprintf(statistics, sizeof statistics, "%s: %.0f | %s: %s (%.0f%%)", text.fps, fps, text.dsp,
                      status.native ? text.dsp_native : text.dsp_interpreted, status.load_percent);
    } else {
        std::snprintf(statistics, sizeof statistics, "%s: %.0f | %s: %s", text.fps, fps, text.dsp, text.dsp_stopped);
    }
    (void)region;
    static const settings::LiveFlag show_statistics("video.show_fps", "WP_SHOW_FPS");
    std::string title = game::description().app_name;
    return show_statistics() ? title + " | " + gx::render::api_name() + " | " + statistics : title;
}

struct Background {
    std::mutex lock;
    std::condition_variable changed;
    bool wanted = false;
    bool parked = false;
};

Background g_background;

bool on_app_event(void*, SDL_Event* event) {
    if (event->type == SDL_EVENT_WILL_ENTER_BACKGROUND) {
        std::unique_lock<std::mutex> hold(g_background.lock);
        g_background.wanted = true;
        g_background.changed.notify_all();
        g_background.changed.wait_for(hold, std::chrono::seconds(2), [] { return g_background.parked; });
        log::write("video", "app in the background");
    } else if (event->type == SDL_EVENT_DID_ENTER_FOREGROUND) {
        std::lock_guard<std::mutex> hold(g_background.lock);
        g_background.wanted = false;
        g_background.changed.notify_all();
        log::write("video", "app in the foreground");
    }
    return true;
}

struct MenuFinger {
    SDL_FingerID id = 0;
    bool down = false;
    bool slider = false;
    bool scrolled = false;
    float start_y = 0.0f;
    float scroll_y = 0.0f;
};

MenuFinger g_menu_finger;

void menu_finger(SDL_Window* window, const SDL_Event& event, int x, int y, int height) {
    MenuFinger& finger = g_menu_finger;
    if (event.type == SDL_EVENT_FINGER_DOWN) {
        if (finger.down) {
            return;
        }
        finger = MenuFinger{event.tfinger.fingerID, true, options::menu_slider_at(window, x, y), false, static_cast<float>(y), static_cast<float>(y)};
        options::menu_hover(window, x, y);
        if (finger.slider) {
            apply_option(window, options::menu_click(window, x, y, false));
        }
        return;
    }
    if (!finger.down || event.tfinger.fingerID != finger.id) {
        return;
    }
    if (event.type == SDL_EVENT_FINGER_MOTION) {
        if (finger.slider) {
            apply_option(window, options::menu_drag(window, x, y));
            return;
        }
        float step = 0.06f * static_cast<float>(height);
        if (std::fabs(static_cast<float>(y) - finger.start_y) > 0.03f * static_cast<float>(height)) {
            finger.scrolled = true;
        }
        while (finger.scrolled && std::fabs(static_cast<float>(y) - finger.scroll_y) >= step) {
            bool down = static_cast<float>(y) > finger.scroll_y;
            apply_option(window, options::menu_wheel(window, down ? 120 : -120));
            finger.scroll_y += down ? step : -step;
        }
        return;
    }
    finger.down = false;
    if (finger.slider || finger.scrolled) {
        return;
    }
    if (options::menu_covers(window, x, y)) {
        apply_option(window, options::menu_click(window, x, y, false));
    } else {
        options::toggle_menu(window);
    }
}

#ifndef __ANDROID__
std::atomic<int> g_screen_hz{0};
#endif

void note_screen_rate(SDL_Window* window) {
#ifndef __ANDROID__
    const SDL_DisplayMode* mode = SDL_GetCurrentDisplayMode(SDL_GetDisplayForWindow(window));
    g_screen_hz = mode ? static_cast<int>(mode->refresh_rate + 0.5f) : 0;
#else
    (void)window;
#endif
}

void update_insets(SDL_Window* window) {
    SDL_Rect safe{};
    int width = 0;
    int height = 0;
    if (!SDL_GetWindowSafeArea(window, &safe) || !SDL_GetWindowSize(window, &width, &height) || safe.w <= 0 || safe.h <= 0) {
        touch::set_insets(0, 0, 0, 0);
        return;
    }
    float density = SDL_GetWindowPixelDensity(window);
    density = density > 0.0f ? density : 1.0f;
    float scale = SDL_GetWindowDisplayScale(window);
    touch::set_density(scale > 0.0f ? scale : 0.0f);
    touch::set_insets(static_cast<int>(safe.x * density), static_cast<int>(safe.y * density), static_cast<int>((width - safe.x - safe.w) * density),
                      static_cast<int>((height - safe.y - safe.h) * density));
}

void handle_event(SDL_Window* window, const SDL_Event& event) {
    if (titlebar::handle_event(window, event)) {
        return;
    }
    switch (event.type) {
    case SDL_EVENT_QUIT:
    case SDL_EVENT_WINDOW_CLOSE_REQUESTED:
        online::say_goodbye();
        play_time::save();
        log::flush();
        std::_Exit(0);
    case SDL_EVENT_FINGER_DOWN:
    case SDL_EVENT_FINGER_MOTION:
    case SDL_EVENT_FINGER_UP:
    case SDL_EVENT_FINGER_CANCELED: {
        int width = 0;
        int height = 0;
        SDL_GetWindowSizeInPixels(window, &width, &height);
        float x = event.tfinger.x * static_cast<float>(width);
        float y = event.tfinger.y * static_cast<float>(height);
        if (options::menu_open()) {
            touch::release_all();
            menu_finger(window, event, static_cast<int>(x), static_cast<int>(y), height);
            return;
        }
        if (chat::open()) {
            touch::release_all();
            if (event.type == SDL_EVENT_FINGER_DOWN) {
                chat::tap(static_cast<int>(x), static_cast<int>(y));
            }
            return;
        }
        g_menu_finger.down = false;
        touch::Phase phase = event.type == SDL_EVENT_FINGER_DOWN ? touch::Phase::Down : event.type == SDL_EVENT_FINGER_MOTION ? touch::Phase::Move : touch::Phase::Up;
        touch::finger(static_cast<int64_t>(event.tfinger.fingerID), phase, x, y, width, height);
        if (touch::take_menu_press()) {
            options::toggle_menu(window);
        }
        if (touch::take_chat_press()) {
            touch::release_all();
            chat::open_from_touch();
        }
        return;
    }
    case SDL_EVENT_WINDOW_DISPLAY_CHANGED:
    case SDL_EVENT_DISPLAY_CURRENT_MODE_CHANGED:
        note_screen_rate(window);
        return;
    case SDL_EVENT_WINDOW_SAFE_AREA_CHANGED:
        update_insets(window);
        return;
    case SDL_EVENT_SENSOR_UPDATE: {
        constexpr float kGravity = 9.80665f;
        touch::phone_motion(event.sensor.data[0] / kGravity, event.sensor.data[1] / kGravity, event.sensor.data[2] / kGravity);
        return;
    }
    case SDL_EVENT_TEXT_INPUT:
        if (entry::text(event.text.text)) {
            return;
        }
        if (!options::menu_open() && chat::text(event.text.text)) {
            return;
        }
        if (options::menu_open() && options::type_code(event.text.text)) {
            options::refresh_menu(window);
        }
        return;
    case SDL_EVENT_KEY_DOWN: {
        gamepad::note_keyboard();
        if (event.key.scancode == SDL_SCANCODE_AC_BACK) {
            if (!event.key.repeat) {
                if (chat::open()) {
                    chat::close();
                } else {
                    options::toggle_menu(window);
                }
            }
            return;
        }
        touch::other_input();
        int vk = vk_for(event.key.scancode);
        bool repeat = event.key.repeat;
        if (vk == 'V' && (event.key.mod & SDL_KMOD_CTRL) && options::menu_open() && options::text_field_open()) {
            options::paste_text(clipboard());
            options::refresh_menu(window);
            return;
        }
        if (options::menu_open() && options::code_entry_open() && ((vk >= '0' && vk <= '9') || (vk >= 'A' && vk <= 'Z') || (vk >= 0x60 && vk <= 0x69) || vk == 0x6E || vk == 0xBC || vk == 0xBE)) {
            return;
        }
        if (vk == kF11 && !repeat) {
            set_fullscreen(window, !g_fullscreen);
            settings::store("video.fullscreen", g_fullscreen ? "1" : "0");
            options::refresh_menu(window);
            return;
        }
        if (vk == kF1) {
            if (!repeat) {
                options::toggle_menu(window);
            }
            return;
        }
        if (entry::active()) {
            if (vk == 'V' && (event.key.mod & SDL_KMOD_CTRL) != 0) {
                entry::paste(clipboard());
            } else {
                entry::key(vk, repeat);
            }
            return;
        }
        if (vk == 'M' && !repeat && options::open_online_from_title(window)) {
            return;
        }
        if (!repeat && !options::menu_capturing() && input::bindings().has(keymap::Action::Overlay, vk)) {
            settings::store("overlay.show", settings::flag("overlay.show", nullptr) ? "0" : "1");
            perf::update();
            options::refresh_menu(window);
            return;
        }
        if (!options::menu_open()) {
            bool control = (event.key.mod & SDL_KMOD_CTRL) != 0;
            if (vk == 'V' && control && chat::open()) {
                chat::paste(clipboard());
                return;
            }
            if (chat::key(vk, repeat, control)) {
                return;
            }
        }
        if (options::menu_open()) {
            apply_option(window, options::menu_key(window, static_cast<unsigned>(vk), repeat));
            return;
        }
        if (!repeat) {
            note_press(vk);
            if (vk == 0xA0 || vk == 0xA1) {
                note_press(0x10);
            } else if (vk == 0xA2 || vk == 0xA3) {
                note_press(0x11);
            } else if (vk == 0xA4 || vk == 0xA5) {
                note_press(0x12);
            }
        }
        return;
    }
    case SDL_EVENT_MOUSE_BUTTON_DOWN: {
        int vk = vk_for_button(event.button.button);
        if (!options::menu_open() && chat::open()) {
            float density = SDL_GetWindowPixelDensity(window);
            chat::tap(static_cast<int>(event.button.x * density), static_cast<int>(event.button.y * density));
            return;
        }
        if (vk == kLeftButton && !options::menu_open() && options::title_screen()) {
            float density = SDL_GetWindowPixelDensity(window);
            int width = 0;
            int height = 0;
            SDL_GetWindowSizeInPixels(window, &width, &height);
            if (hint::hit(static_cast<int>(event.button.x * density), static_cast<int>(event.button.y * density), width, height) && options::open_online_from_title(window)) {
                return;
            }
        }
        if (options::menu_open()) {
            if (vk == kLeftButton || vk == kRightButton) {
                float density = SDL_GetWindowPixelDensity(window);
                apply_option(window, options::menu_click(window, static_cast<int>(event.button.x * density), static_cast<int>(event.button.y * density),
                                                         vk == kRightButton));
            }
            return;
        }
        note_press(vk);
        return;
    }
    case SDL_EVENT_MOUSE_MOTION: {
        if (SDL_GetWindowRelativeMouseMode(window)) {
            free_camera::add_mouse(event.motion.xrel, event.motion.yrel);
            return;
        }
        if (!options::menu_open() && options::title_screen()) {
            float density = SDL_GetWindowPixelDensity(window);
            int width = 0;
            int height = 0;
            SDL_GetWindowSizeInPixels(window, &width, &height);
            hint::hover_sign(hint::hit(static_cast<int>(event.motion.x * density), static_cast<int>(event.motion.y * density), width, height));
        }
        if (options::menu_open()) {
            float density = SDL_GetWindowPixelDensity(window);
            int x = static_cast<int>(event.motion.x * density);
            int y = static_cast<int>(event.motion.y * density);
            options::menu_hover(window, x, y);
            if (event.motion.state & SDL_BUTTON_LMASK) {
                apply_option(window, options::menu_drag(window, x, y));
            }
        }
        return;
    }
    case SDL_EVENT_MOUSE_WHEEL: {
        int delta = static_cast<int>(event.wheel.y * 120.0f);
        if (options::menu_open()) {
            options::menu_wheel(window, delta);
            return;
        }
        input::note_wheel(delta);
        if (delta != 0) {
            note_press(delta > 0 ? keymap::kWheelUp : keymap::kWheelDown);
        }
        return;
    }
    case SDL_EVENT_WINDOW_PIXEL_SIZE_CHANGED:
        update_insets(window);
        options::refresh_menu(window);
        return;
    default:
        return;
    }
}

void drain_events(SDL_Window* window) {
    SDL_PumpEvents();
    SDL_Event event;
    while (SDL_PeepEvents(&event, 1, SDL_GETEVENT, SDL_EVENT_FIRST, SDL_EVENT_JOYSTICK_AXIS_MOTION - 1) > 0 ||
           SDL_PeepEvents(&event, 1, SDL_GETEVENT, SDL_EVENT_FINGER_DOWN, SDL_EVENT_LAST) > 0) {
        handle_event(window, event);
    }
}

struct MainRequest {
    std::mutex lock;
    std::condition_variable changed;
    bool requested = false;
    bool visible = false;
};

MainRequest g_main;

void finish_start(SDL_Window* window, SDL_GLContext context) {
    std::lock_guard<std::mutex> hold(g_state.lock);
    g_state.window = window;
    g_state.context = context;
    g_state.finished = true;
    g_state.changed.notify_all();
}

void window_thread(bool visible) {
    {
        std::lock_guard<std::mutex> hold(g_state.lock);
        g_state.started = true;
    }
    if (touch::enabled()) {
        SDL_SetHint(SDL_HINT_TOUCH_MOUSE_EVENTS, "0");
    }
    SDL_SetHint(SDL_HINT_ANDROID_TRAP_BACK_BUTTON, "1");
    if (!SDL_InitSubSystem(SDL_INIT_VIDEO)) {
        std::fprintf(stderr, "cannot open a window: %s\n", SDL_GetError());
        finish_start(nullptr, nullptr);
        return;
    }
#ifdef __ANDROID__
    const bool embedded = true;
#else
    const char* wanted = std::getenv("WP_GLES");
    const bool embedded = wanted && *wanted && *wanted != '0';
#endif
    bool vulkan = false;
#ifdef WP_VULKAN
    // A Mac only draws through Vulkan for the better graphics, which Metal does not have.
    vulkan = (visible || std::getenv("WP_VK_HIDDEN")) && (!kMetal || settings::number("video.effects", "WP_EFFECTS") != 0) && gx::render::choose_vulkan();
#endif
    {
        std::lock_guard<std::mutex> hold(g_state.lock);
        g_state.vulkan = vulkan;
    }
    if (vulkan) {
    } else if (embedded && !kMetal) {
        SDL_GL_SetAttribute(SDL_GL_CONTEXT_MAJOR_VERSION, 3);
        SDL_GL_SetAttribute(SDL_GL_CONTEXT_MINOR_VERSION, 2);
        SDL_GL_SetAttribute(SDL_GL_CONTEXT_PROFILE_MASK, SDL_GL_CONTEXT_PROFILE_ES);
    } else if (!kMetal) {
        SDL_GL_SetAttribute(SDL_GL_CONTEXT_MAJOR_VERSION, 4);
        SDL_GL_SetAttribute(SDL_GL_CONTEXT_MINOR_VERSION, 1);
        SDL_GL_SetAttribute(SDL_GL_CONTEXT_PROFILE_MASK, SDL_GL_CONTEXT_PROFILE_CORE);
        SDL_GL_SetAttribute(SDL_GL_CONTEXT_FLAGS, SDL_GL_CONTEXT_FORWARD_COMPATIBLE_FLAG);
    }
    if (!kMetal && !vulkan) {
        SDL_GL_SetAttribute(SDL_GL_DOUBLEBUFFER, 1);
        SDL_GL_SetAttribute(SDL_GL_DEPTH_SIZE, 0);
        SDL_GL_SetAttribute(SDL_GL_STENCIL_SIZE, 0);
    }
    int client_width = kWindowWidth;
    int client_height = static_cast<int>(client_width / g_aspect + 0.5);
    SDL_Rect usable{};
    SDL_DisplayID display = SDL_GetPrimaryDisplay();
    if (display && SDL_GetDisplayUsableBounds(display, &usable)) {
        while ((client_width > usable.w || client_height + 48 > usable.h) && client_width > 320) {
            client_width -= 16;
            client_height = static_cast<int>(client_width / g_aspect + 0.5);
        }
    }
#ifdef __ANDROID__
    SDL_SetHint(SDL_HINT_ORIENTATIONS, "LandscapeLeft LandscapeRight");
#endif
    SDL_WindowFlags flags = (vulkan ? SDL_WINDOW_VULKAN : (kMetal ? SDL_WINDOW_METAL : SDL_WINDOW_OPENGL)) | SDL_WINDOW_RESIZABLE | SDL_WINDOW_BORDERLESS | (visible ? 0 : SDL_WINDOW_HIDDEN);
    SDL_Window* window = SDL_CreateWindow(game::description().app_name, client_width, client_height, flags);
#ifdef WP_METAL
    SDL_GLContext context = window && !vulkan ? reinterpret_cast<SDL_GLContext>(SDL_Metal_CreateView(window)) : nullptr;
#else
    SDL_GLContext context = window && !vulkan ? SDL_GL_CreateContext(window) : nullptr;
#endif
    if (!context && !(vulkan && window)) {
        std::fprintf(stderr, "cannot create a %s context: %s\n", kMetal ? "Metal" : (embedded ? "OpenGL ES 3.2" : "OpenGL 4.1"), SDL_GetError());
        if (window) {
            SDL_DestroyWindow(window);
        }
        finish_start(nullptr, nullptr);
        return;
    }
    titlebar::install(window);
    titlebar::set_title(game::description().app_name);
    SDL_SetWindowSize(window, client_width, client_height + titlebar::height(window));
    if (!kMetal && !vulkan) {
        SDL_GL_MakeCurrent(window, nullptr);
    }
    finish_start(window, context);
    if (!visible) {
        return;
    }
    g_window = window;
#ifdef __ANDROID__
    const bool whole_screen = true;
#else
    const char* deck = std::getenv("SteamDeck");
    const bool whole_screen = deck && std::strcmp(deck, "1") == 0;
#endif
    if (whole_screen || settings::flag("video.fullscreen", "WP_FULLSCREEN")) {
        set_fullscreen(window, true);
    }
    update_insets(window);
    note_screen_rate(window);
#ifdef _WIN32
    SDL_SetHint(SDL_HINT_FORCE_RAISEWINDOW, "1");
    SDL_RaiseWindow(window);
#endif
#ifdef __ANDROID__
    SDL_AddEventWatch(on_app_event, nullptr);
    if (SDL_InitSubSystem(SDL_INIT_SENSOR)) {
        int count = 0;
        SDL_SensorID* sensors = SDL_GetSensors(&count);
        for (int i = 0; sensors && i < count; i++) {
            if (SDL_GetSensorTypeForID(sensors[i]) == SDL_SENSOR_ACCEL && SDL_OpenSensor(sensors[i])) {
                log::write("input", "phone accelerometer open");
                break;
            }
        }
        SDL_free(sensors);
    }
#endif
    bool cursor_hidden = false;
    while (true) {
#ifdef __ANDROID__
        SDL_Delay(4);
#else
        SDL_WaitEventTimeout(nullptr, kMenuPeriodMs);
#endif
        drain_events(window);
        if (g_title_changed.exchange(false)) {
            std::string title;
            {
                std::lock_guard<std::mutex> hold(g_title_mutex);
                title = g_title;
            }
            SDL_SetWindowTitle(window, title.c_str());
            titlebar::set_title(title);
        }
        apply_option(window, options::poll_gamepads(window));
        chat::poll();
        {
            static int typing = 0;
            int wanted = entry::active() || (options::menu_open() && options::code_entry_open()) ? 1 : chat::wants_text() ? 2 : 0;
            bool asked = options::take_keyboard_request();
            if (wanted != 0 && ((asked && wanted == 1) || typing != wanted)) {
                SDL_StopTextInput(window);
                SDL_PropertiesID properties = SDL_CreateProperties();
                if (wanted == 1) {
                    SDL_SetNumberProperty(properties, SDL_PROP_TEXTINPUT_TYPE_NUMBER, SDL_TEXTINPUT_TYPE_TEXT_PASSWORD_VISIBLE);
                    SDL_SetNumberProperty(properties, SDL_PROP_TEXTINPUT_CAPITALIZATION_NUMBER, SDL_CAPITALIZE_LETTERS);
                    SDL_SetBooleanProperty(properties, SDL_PROP_TEXTINPUT_AUTOCORRECT_BOOLEAN, false);
                } else {
                    SDL_SetNumberProperty(properties, SDL_PROP_TEXTINPUT_TYPE_NUMBER, SDL_TEXTINPUT_TYPE_TEXT);
                    SDL_SetNumberProperty(properties, SDL_PROP_TEXTINPUT_CAPITALIZATION_NUMBER, SDL_CAPITALIZE_SENTENCES);
                    SDL_SetBooleanProperty(properties, SDL_PROP_TEXTINPUT_AUTOCORRECT_BOOLEAN, true);
                }
                SDL_StartTextInputWithProperties(window, properties);
                SDL_DestroyProperties(properties);
                typing = wanted;
            } else if (wanted == 0 && typing != 0) {
                SDL_StopTextInput(window);
                typing = 0;
            }
        }
        perf::update();
#ifdef __ANDROID__
        bool capture = false;
#else
        bool capture = (free_camera::current().enabled || free_camera::flying()) && free_camera::driving() && (SDL_GetWindowFlags(window) & SDL_WINDOW_INPUT_FOCUS) &&
                       !options::menu_open() && !free_camera::pointer_held();
#endif
        if (capture != SDL_GetWindowRelativeMouseMode(window)) {
            SDL_SetWindowRelativeMouseMode(window, capture);
        }
        bool hide = hide_cursor() && !options::menu_open();
        if (hide != cursor_hidden) {
            cursor_hidden = hide;
            if (hide) {
                SDL_HideCursor();
            } else {
                SDL_ShowCursor();
            }
        }
    }
}

std::tm local_time() {
    std::time_t now = std::time(nullptr);
    std::tm time{};
#ifdef _WIN32
    localtime_s(&time, &now);
#else
    localtime_r(&now, &time);
#endif
    return time;
}

void save_screenshot(double aspect) {
    std::vector<uint32_t> pixels;
    uint32_t width = 0;
    uint32_t height = 0;
    if (!gx::render::read_frame(pixels, width, height)) {
        return;
    }
    color::apply(pixels, color::current());
    screenshot::to_shape(pixels, width, height, aspect);
    std::error_code error;
    std::filesystem::create_directories(screenshot::kFolder, error);
    std::tm time = local_time();
    std::string path;
    FILE* file = nullptr;
    for (int attempt = 1; attempt < 1000 && !file; attempt++) {
        path = std::string(screenshot::kFolder) + "/" + screenshot::file_name(game::description().short_name, time, attempt);
        file = std::fopen(path.c_str(), "wbx");
        if (!file && !std::filesystem::exists(path, error)) {
            break;
        }
    }
    if (!file) {
        std::fprintf(stderr, "screenshot could not be saved to %s\n", path.c_str());
        log::write("video", "screenshot could not be saved to %s", path.c_str());
        return;
    }
    std::thread([file, path, pixels = std::move(pixels), width, height] {
        std::vector<uint8_t> png = encode_png(pixels, width, height);
        bool ok = std::fwrite(png.data(), 1, png.size(), file) == png.size();
        ok = std::fclose(file) == 0 && ok;
        if (!ok) {
            std::remove(path.c_str());
        }
        std::fprintf(stderr, ok ? "screenshot saved to %s\n" : "screenshot could not be written to %s\n", path.c_str());
        log::write("video", ok ? "screenshot saved to %s" : "screenshot could not be written to %s", path.c_str());
        if (photo_mode::on()) {
            photo_mode::photo_saved(ok);
        }
    }).detach();
}

std::string g_next_frame_path;

void present_on_gpu(SDL_Window* window, double aspect) {
    if (window) {
        gx::render::present_frame(window, aspect);
    }
    if (photo_mode::photo_ready()) {
        save_screenshot(aspect);
    }
    if (g_screenshot_requested.exchange(false)) {
        save_screenshot(aspect);
    }
    if (!g_next_frame_path.empty()) {
        std::vector<uint32_t> pixels;
        uint32_t width = 0;
        uint32_t height = 0;
        if (gx::render::read_frame(pixels, width, height)) {
            save_png(g_next_frame_path.c_str(), pixels, width, height);
        }
        g_next_frame_path.clear();
    }
    static int frames = 0;
    const char* save = std::getenv("WP_SAVE_FRAME");
    static const int every = std::getenv("WP_SAVE_EVERY") ? std::atoi(std::getenv("WP_SAVE_EVERY")) : 100;
    if (save && ++frames % every == 0) {
        std::vector<uint32_t> pixels;
        uint32_t width = 0;
        uint32_t height = 0;
        if (gx::render::read_frame(pixels, width, height)) {
            char path[512];
            std::snprintf(path, sizeof path, save, frames / every);
            save_png(path, pixels, width, height);
        }
    }
}

}

void park_while_background() {
    std::unique_lock<std::mutex> hold(g_background.lock);
    if (!g_background.wanted) {
        return;
    }
    SDL_Window* window = g_state.window;
    SDL_GLContext context = g_state.context;
    if (!kMetal && context) {
        SDL_GL_MakeCurrent(window, nullptr);
    }
    g_background.parked = true;
    g_background.changed.notify_all();
    g_background.changed.wait(hold, [] { return !g_background.wanted; });
    g_background.parked = false;
    if (!kMetal && context) {
        SDL_GL_MakeCurrent(window, context);
        SDL_GL_SetSwapInterval(0);
    }
}

bool background_wanted() {
    std::lock_guard<std::mutex> hold(g_background.lock);
    return g_background.wanted;
}

int display_rate(int wanted, int& highest) {
    highest = 0;
#ifdef __ANDROID__
    JNIEnv* env = static_cast<JNIEnv*>(SDL_GetAndroidJNIEnv());
    jobject activity = static_cast<jobject>(SDL_GetAndroidActivity());
    if (!env || !activity) {
        return 0;
    }
    jclass type = env->GetObjectClass(activity);
    jmethodID rate = type ? env->GetMethodID(type, "displayRate", "(I)I") : nullptr;
    jmethodID best = rate ? env->GetMethodID(type, "highestRate", "()I") : nullptr;
    int current = 0;
    if (rate && best) {
        current = env->CallIntMethod(activity, rate, static_cast<jint>(wanted));
        if (!env->ExceptionCheck()) {
            highest = env->CallIntMethod(activity, best);
        }
    }
    if (env->ExceptionCheck()) {
        env->ExceptionClear();
        current = 0;
        highest = 0;
    }
    if (type) {
        env->DeleteLocalRef(type);
    }
    env->DeleteLocalRef(activity);
    return current;
#else
    (void)wanted;
    return g_screen_hz;
#endif
}

int vulkan_window() {
    std::unique_lock<std::mutex> hold(g_state.lock);
    if (!g_state.started) {
        return -1;
    }
    g_state.changed.wait(hold, [] { return g_state.finished; });
    return g_state.vulkan && g_state.window ? 1 : 0;
}

void* metal_view() {
    std::unique_lock<std::mutex> hold(g_state.lock);
    g_state.changed.wait(hold, [] { return g_state.finished; });
    return kMetal ? static_cast<void*>(g_state.context) : nullptr;
}

bool make_gl_current() {
    std::unique_lock<std::mutex> hold(g_state.lock);
    g_state.changed.wait(hold, [] { return g_state.finished; });
    if (!g_state.context || !SDL_GL_MakeCurrent(g_state.window, g_state.context)) {
        return false;
    }
    SDL_GL_SetSwapInterval(0);
    return true;
}

void start() {
    log::write("video", "build %s", WP_BUILD);
    g_aspect = nand::widescreen() ? kWideAspect : kStandardAspect;
    apply_interface_language();
    std::lock_guard<std::mutex> hold(g_main.lock);
    g_main.visible = std::getenv("WP_HEADLESS") == nullptr;
    g_main.requested = true;
    g_main.changed.notify_all();
}

void serve_main_thread() {
    host_stacks::watch_current_thread("window");
    bool visible = false;
    {
        std::unique_lock<std::mutex> hold(g_main.lock);
        g_main.changed.wait(hold, [] { return g_main.requested; });
        visible = g_main.visible;
    }
    window_thread(visible);
    while (true) {
        std::this_thread::sleep_for(std::chrono::hours(1));
    }
}

void* window_handle() {
    return g_window.load();
}

bool image_point(long x, long y, long client_width, long client_height, float& out_x, float& out_y) {
    if (client_width <= 0 || client_height <= 0) {
        return false;
    }
    double width = client_width;
    double height = width / g_aspect;
    if (height > client_height) {
        height = client_height;
        width = height * g_aspect;
    }
    double left = (client_width - width) / 2;
    double top = (client_height - height) / 2;
    double u = (x - left) / width;
    double v = (y - top) / height;
    if (u < 0.0 || u >= 1.0 || v < 0.0 || v >= 1.0) {
        return false;
    }
    out_x = static_cast<float>(u * 2.0 - 1.0);
    out_y = static_cast<float>(v * 2.0 - 1.0);
    return true;
}

bool window_focused() {
    SDL_Window* window = g_window;
    return window != nullptr && (SDL_GetWindowFlags(window) & SDL_WINDOW_INPUT_FOCUS) != 0;
}

int content_top() {
    return g_window ? titlebar::height(g_window) : 0;
}

bool client_size(int& width, int& height) {
    SDL_Window* window = g_window;
    return window && SDL_GetWindowSizeInPixels(window, &width, &height);
}

void set_clipboard(const std::string& text) {
    SDL_SetClipboardText(text.c_str());
}

std::string clipboard() {
    char* bytes = SDL_GetClipboardText();
    std::string text = bytes ? bytes : "";
    SDL_free(bytes);
    return text;
}

bool key_down(int key) {
    if (key == kLeftButton || key == kRightButton || key == kMiddleButton || key == kExtraButton1 || key == kExtraButton2) {
        SDL_MouseButtonFlags buttons = SDL_GetMouseState(nullptr, nullptr);
        uint8_t button = key == kLeftButton ? SDL_BUTTON_LEFT
                         : key == kRightButton ? SDL_BUTTON_RIGHT
                         : key == kMiddleButton ? SDL_BUTTON_MIDDLE
                         : key == kExtraButton1 ? SDL_BUTTON_X1
                                                : SDL_BUTTON_X2;
        return (buttons & SDL_BUTTON_MASK(button)) != 0;
    }
    const bool* state = SDL_GetKeyboardState(nullptr);
    if (!state) {
        return false;
    }
    switch (key) {
    case 0x10:
        return state[SDL_SCANCODE_LSHIFT] || state[SDL_SCANCODE_RSHIFT];
    case 0x11:
        return state[SDL_SCANCODE_LCTRL] || state[SDL_SCANCODE_RCTRL];
    case 0x12:
        return state[SDL_SCANCODE_LALT] || state[SDL_SCANCODE_RALT];
    default: {
        SDL_Scancode scancode = scancode_for(key);
        return scancode != SDL_SCANCODE_UNKNOWN && state[scancode];
    }
    }
}

bool cursor_position(long& x, long& y) {
    if (!g_window.load()) {
        return false;
    }
    float fx = 0.0f;
    float fy = 0.0f;
    SDL_GetMouseState(&fx, &fy);
    x = static_cast<long>(fx);
    y = static_cast<long>(fy);
    return true;
}

bool cursor_on_image(float& x, float& y) {
    SDL_Window* window = g_window;
    if (!window || SDL_GetMouseFocus() != window) {
        return false;
    }
    float fx = 0.0f;
    float fy = 0.0f;
    SDL_GetMouseState(&fx, &fy);
    int width = 0;
    int height = 0;
    SDL_GetWindowSize(window, &width, &height);
    int bar = static_cast<int>(titlebar::height(window) / SDL_GetWindowPixelDensity(window));
    return image_point(static_cast<long>(fx), static_cast<long>(fy) - bar, width, height - bar, x, y);
}

void update_statistics(double fps) {
    if (!g_window.load()) {
        return;
    }
    std::string title = window_title(fps);
    {
        std::lock_guard<std::mutex> hold(g_title_mutex);
        if (title == g_title) {
            return;
        }
        g_title = title;
    }
    g_title_changed = true;
}

void save_next_frame(const char* path) {
    g_next_frame_path = path;
}

void present() {
    game::retrace();
    SDL_Window* window = g_window;
    static const bool saving = std::getenv("WP_SAVE_FRAME") || std::getenv("WP_CAPTURE_AT");
    if (!window && !saving) {
        gx::process();
        return;
    }
    double aspect = g_aspect;
    gx::run_frame_task([window, aspect] { present_on_gpu(window, aspect); });
}

}
