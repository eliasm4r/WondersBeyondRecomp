#include "wp/options_window.h"

#include <algorithm>
#include <atomic>
#include <chrono>
#include <cstdint>
#include <string>
#include <vector>

#include "wp/cloud_sync.h"
#include "wp/control_names.h"
#include "wp/online.h"
#include "wp/game.h"
#include "wp/gamepad.h"
#include "wp/hd_textures.h"
#include "wp/input.h"
#include "wp/hint.h"
#include "wp/keymap.h"
#include "wp/log.h"
#include "wp/menu_art.h"
#include "wp/nand.h"
#include "wp/padmap.h"
#include "wp/runtime.h"
#include "wp/settings.h"
#include "wp/touch.h"
#include "wp/ui_text.h"
#include "wp/video.h"

namespace wp::options {

namespace {

constexpr uint32_t kRepeating = gamepad::kMenuUp | gamepad::kMenuDown | gamepad::kMenuLeft | gamepad::kMenuRight;
constexpr int64_t kRepeatDelay = 400;
constexpr int64_t kRepeatInterval = 120;

Menu g_menu;
bool g_shown = false;
// A gamepad binding waits for every button to be released first, so the button that opened it is not bound.
bool g_pad_capture_armed = false;

bool menu_enabled() {
    static const settings::LiveFlag value("system.options_menu", "WP_OPTIONS_MENU");
    return value();
}

constexpr unsigned kKeyBack = 0x08;
constexpr unsigned kKeyTab = 0x09;
constexpr unsigned kKeyReturn = 0x0D;
constexpr unsigned kKeyShift = 0x10;
constexpr unsigned kKeyEscape = 0x1B;
constexpr unsigned kKeySpace = 0x20;
constexpr unsigned kKeyPageUp = 0x21;
constexpr unsigned kKeyPageDown = 0x22;
constexpr unsigned kKeyLeft = 0x25;
constexpr unsigned kKeyUp = 0x26;
constexpr unsigned kKeyRight = 0x27;
constexpr unsigned kKeyDown = 0x28;
constexpr unsigned kKeyE = 'E';
constexpr unsigned kKeyF = 'F';
constexpr unsigned kKeyQ = 'Q';

void sync(void*) {
    if (g_menu.open()) {
        show_overlay(render(g_menu, client_area()));
        if (!g_shown) {
            g_shown = true;
            input::set_blocked(true);
        }
    } else if (g_shown) {
        g_shown = false;
        hide_overlay();
        input::set_blocked(false);
    }
}

std::string act(void* window, Action action) {
    std::string changed = g_menu.handle(action);
    g_pad_capture_armed = false;
    sync(window);
    return changed;
}

std::string capture(void* window, const std::string& name) {
    std::string changed = g_menu.capture(name);
    sync(window);
    return changed;
}

bool hit(void* window, int x, int y, Layout& frame, Rect& placed, Hover& result) {
    (void)window;
    Client client = client_area();
    if (client.width <= 0) {
        return false;
    }
    frame = layout(client, g_menu, g_menu.rows());
    placed = place(client.width, client.height, frame.width, frame.height);
    result = hit_test(frame, placed, x, y);
    return true;
}

}

// Says how to open this menu until the player has opened it once.
void show_menu_tip() {
    constexpr double kFrom = 8.0;
    constexpr double kUntil = 23.0;
    static const auto started = std::chrono::steady_clock::now();
    static bool over = settings::flag("system.menu_found", nullptr);
    static bool told = false;
    if (over) {
        return;
    }
    double age = std::chrono::duration<double>(std::chrono::steady_clock::now() - started).count();
    if (g_menu.open()) {
        settings::store("system.menu_found", "1");
    }
    if (g_menu.open() || age >= kUntil || !menu_enabled()) {
        over = true;
        hint::clear_tip();
    } else if (age >= kFrom && !told && !touch::in_use()) {
        told = true;
        padmap::Family family = gamepad::shown_family();
        hint::tip("hint.open_settings", input::gamepad_in_use() ? control_names::pad_button(padmap::kStart, family) + " + " + control_names::pad_button(padmap::kBack, family) : "F1");
    }
}

bool menu_open() {
    return g_menu.open();
}

Client client_area() {
    Client client;
    if (!video::client_size(client.width, client.height)) {
        return Client{};
    }
    touch::insets(client.left, client.right);
    client.top = video::content_top();
    return client;
}

bool menu_covers(void* window, int x, int y) {
    Layout frame;
    Rect placed;
    Hover target;
    if (!g_menu.open() || !hit(window, x, y, frame, placed, target)) {
        return false;
    }
    int bx = static_cast<int>(static_cast<int64_t>(x - placed.x) * frame.width / placed.width);
    int by = static_cast<int>(static_cast<int64_t>(y - placed.y) * frame.height / placed.height);
    for (const Rect& rect : {frame.bar, frame.card, frame.help, frame.foot}) {
        if (bx >= rect.x && by >= rect.y && bx < rect.x + rect.width && by < rect.y + rect.height) {
            return true;
        }
    }
    return frame.popup;
}

bool menu_slider_at(void* window, int x, int y) {
    Layout frame;
    Rect placed;
    Hover target;
    if (!g_menu.open() || !hit(window, x, y, frame, placed, target) || target.row < 0 || target.part == Part::Label) {
        return false;
    }
    return g_menu.rows()[static_cast<size_t>(target.row)].kind == Kind::Slider;
}

bool menu_capturing() {
    return g_menu.open() && g_menu.capturing();
}

std::atomic<bool> g_title_screen{false};

void toggle_menu(void* window) {
    if (!g_menu.open() && !menu_enabled()) {
        return;
    }
    g_menu.set_open(!g_menu.open());
    sync(window);
    log::write("options", "menu %s", g_menu.open() ? "opened" : "closed");
}

void set_title_screen(bool on) {
    g_title_screen = on;
}

bool title_screen() {
    return g_title_screen;
}

std::atomic<bool> g_coop_asked{false};

bool open_online_from_title(void*) {
    if (!g_title_screen || g_menu.open() || !menu_enabled()) {
        return false;
    }
    g_coop_asked = true;
    return true;
}

bool take_coop_asked() {
    return g_coop_asked.exchange(false);
}

std::string menu_key(void* window, unsigned key, bool repeat) {
    if (!g_menu.open()) {
        return "";
    }
    if (g_menu.capturing()) {
        if (repeat) {
            return "";
        }
        if (key == kKeyEscape || g_menu.capture_kind() != Kind::Key) {
            return act(window, Action::Close);
        }
        std::string name = keymap::key_name(static_cast<int>(key));
        if (name.empty() || keymap::reserved(static_cast<int>(key))) {
            return "";
        }
        return capture(window, name);
    }
    if (key != kKeyUp && key != kKeyDown && ((key != kKeyLeft && key != kKeyRight) || text_field_open()) && code_entry_key(key)) {
        sync(window);
        return "";
    }
    switch (key) {
    case kKeyUp:
        return act(window, Action::Up);
    case kKeyDown:
        return act(window, Action::Down);
    case kKeyLeft:
        return act(window, Action::Previous);
    case kKeyRight:
        return act(window, Action::Next);
    case kKeyQ:
    case kKeyPageUp:
        return repeat ? "" : act(window, Action::TabPrevious);
    case kKeyE:
    case kKeyPageDown:
    case kKeyTab:
        return repeat ? "" : act(window, Action::TabNext);
    case kKeyF:
        open_search(true);
        sync(window);
        return "";
    case kKeyReturn:
    case kKeySpace:
        return repeat ? "" : act(window, Action::Accept);
    case kKeyEscape:
    case kKeyBack:
        return repeat ? "" : act(window, Action::Close);
    default:
        (void)kKeyShift;
        return "";
    }
}

std::string menu_wheel(void* window, int delta) {
    if (!g_menu.open() || delta == 0) {
        return "";
    }
    g_menu.scroll_by(delta > 0 ? -1 : 1);
    sync(window);
    return "";
}

std::string menu_click(void* window, int x, int y, bool right) {
    if (!g_menu.open()) {
        return "";
    }
    if (g_menu.capturing() && g_menu.capture_kind() == Kind::Key) {
        return capture(window, right ? "MouseRight" : "MouseLeft");
    }
    if (right) {
        cancel_text_field();
        return act(window, Action::Close);
    }
    Layout frame;
    Rect placed;
    Hover target;
    if (!hit(window, x, y, frame, placed, target)) {
        return "";
    }
    if (target.part == Part::Close) {
        cancel_text_field();
        return act(window, Action::Close);
    }
    if (target.part == Part::Search) {
        open_search();
        g_menu.select(0);
        sync(window);
        return "";
    }
    if (target.part == Part::Tab) {
        g_menu.select_tab(static_cast<size_t>(target.tab));
        sync(window);
        return "";
    }
    if (target.row < 0) {
        return "";
    }
    size_t row = static_cast<size_t>(target.row);
    g_menu.select(row);
    Kind type = g_menu.rows()[row].kind;
    if (type == Kind::Slider && target.part != Part::Label) {
        std::string changed = g_menu.set_fraction(row, slider_fraction(frame, placed, row, x));
        sync(window);
        return changed;
    }
    if (type == Kind::Key || type == Kind::Pad || type == Kind::Button) {
        return act(window, Action::Accept);
    }
    if (target.part == Part::Label) {
        sync(window);
        return "";
    }
    if (type == Kind::Info) {
        return act(window, Action::Accept);
    }
    if (type == Kind::Swatches) {
        std::string changed = g_menu.set_swatch(row, control_fraction(frame, placed, row, x));
        sync(window);
        return changed;
    }
    if (type == Kind::Toggle) {
        return act(window, Action::Accept);
    }
    return act(window, target.part == Part::Previous ? Action::Previous : Action::Next);
}

std::string menu_drag(void* window, int x, int y) {
    if (!g_menu.open()) {
        return "";
    }
    Layout frame;
    Rect placed;
    Hover target;
    if (!hit(window, x, y, frame, placed, target) || target.row < 0 || static_cast<size_t>(target.row) != g_menu.selection()) {
        return "";
    }
    size_t row = static_cast<size_t>(target.row);
    if (g_menu.rows()[row].kind != Kind::Slider) {
        return "";
    }
    std::string changed = g_menu.set_fraction(row, slider_fraction(frame, placed, row, x));
    sync(window);
    return changed;
}

void menu_hover(void* window, int x, int y) {
    if (!g_menu.open()) {
        return;
    }
    Layout frame;
    Rect placed;
    Hover target;
    hit(window, x, y, frame, placed, target);
    if (g_menu.set_hover(target)) {
        sync(window);
    }
}

std::string poll_gamepads(void* window) {
    static Repeat repeat(kRepeating, kRepeatDelay, kRepeatInterval);
    static hd_textures::Progress shown;
    static uint64_t cloud_shown = 0;
    static uint64_t online_shown = 0;
    static uint32_t art_shown = 0;
    menu_art::prepare();
    show_menu_tip();
    if (g_menu.open() && menu_art::version() != art_shown) {
        art_shown = menu_art::version();
        sync(window);
    }
    if (g_menu.open() && cloud::version() != cloud_shown) {
        cloud_shown = cloud::version();
        sync(window);
    }
    if (g_menu.open() && online::version() != online_shown) {
        online_shown = online::version();
        sync(window);
    }
    hd_textures::Progress job = hd_textures::progress();
    if (g_menu.open() && (job.version != shown.version || job.seconds_left / 60 != shown.seconds_left / 60)) {
        shown = job;
        sync(window);
    }
    int64_t now = std::chrono::duration_cast<std::chrono::milliseconds>(std::chrono::steady_clock::now().time_since_epoch()).count();
    bool focused = video::window_focused();
    if (g_menu.open() && g_menu.capturing() && g_menu.capture_kind() == Kind::Pad) {
        int physical = focused ? gamepad::held_physical() : -1;
        if (!g_pad_capture_armed) {
            g_pad_capture_armed = physical < 0;
            return "";
        }
        if (physical < 0) {
            return "";
        }
        g_pad_capture_armed = false;
        repeat.update(gamepad::menu_buttons(), now);
        return capture(window, padmap::physical_name(physical));
    }
    uint32_t fired = repeat.update(focused ? gamepad::menu_buttons() : 0, now);
    if (fired & gamepad::kMenuToggle) {
        toggle_menu(window);
        return "";
    }
    if ((fired & gamepad::kMenuSync) && open_online_from_title(window)) {
        return "";
    }
    if (!g_menu.open() || fired == 0) {
        return "";
    }
    if (fired & gamepad::kMenuCancel) {
        return act(window, Action::Close);
    }
    std::string changed;
    if (fired & gamepad::kMenuTabPrevious) {
        act(window, Action::TabPrevious);
    }
    if (fired & gamepad::kMenuTabNext) {
        act(window, Action::TabNext);
    }
    if (fired & gamepad::kMenuUp) {
        act(window, Action::Up);
    }
    if (fired & gamepad::kMenuDown) {
        act(window, Action::Down);
    }
    if (fired & gamepad::kMenuLeft) {
        changed = act(window, Action::Previous);
    }
    if (fired & gamepad::kMenuRight) {
        changed = act(window, Action::Next);
    }
    if (fired & gamepad::kMenuAccept) {
        changed = act(window, Action::Accept);
    }
    return changed;
}

void refresh_menu(void* window) {
    if (g_menu.open()) {
        sync(window);
    }
}

}
