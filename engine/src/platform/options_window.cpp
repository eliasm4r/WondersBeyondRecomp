#include "wp/options_window.h"

#include <algorithm>
#include <atomic>
#include <chrono>
#include <cstdint>
#include <string>
#include <vector>

#include "wp/cloud_sync.h"
#include "wp/coop_sign.h"
#include "wp/online.h"
#include "wp/game.h"
#include "wp/gamepad.h"
#include "wp/hd_textures.h"
#include "wp/input.h"
#include "wp/keymap.h"
#include "wp/log.h"
#include "wp/nand.h"
#include "wp/padmap.h"
#include "wp/runtime.h"
#include "wp/settings.h"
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
constexpr unsigned kKeyQ = 'Q';

Layout current_layout(int client_height) {
    Layout frame = layout(client_height, g_menu.rows().size(), g_menu.scroll(), g_menu.visible_rows());
    frame.popup = g_menu.popup();
    return frame;
}

int client_height() {
    int width = 0;
    int height = 0;
    return video::client_size(width, height) ? height : 0;
}

constexpr const char* kLobbyHeroes[] = {"pikachu", "oshawott", "snivy", "tepig"};
constexpr int kLobbyHeroCount = 4;
bool g_ready = false;
std::atomic<bool> g_launch{false};

bool lobby_active() {
    online::State state = online::state();
    return g_menu.open() && sync_page() && (state == online::State::Hosting || state == online::State::Joined);
}

bool lobby_hosting() {
    return online::state() == online::State::Hosting;
}

int own_hero() {
    std::string chosen = settings::text("online.hero", nullptr);
    for (int i = 0; i < kLobbyHeroCount; i++) {
        if (chosen == kLobbyHeroes[i]) {
            return i;
        }
    }
    return -1;
}

uint32_t heroes_before_me() {
    uint32_t taken = 0;
    bool hosting = lobby_hosting();
    for (const presence::Peer& peer : online::peers()) {
        if (peer.pose.character < kLobbyHeroCount && !hosting && (peer.hosting || peer.id < online::own_id())) {
            taken |= 1u << peer.pose.character;
        }
    }
    return taken;
}

uint32_t heroes_of_others() {
    uint32_t taken = 0;
    for (const presence::Peer& peer : online::peers()) {
        if (peer.pose.character < kLobbyHeroCount) {
            taken |= 1u << peer.pose.character;
        }
    }
    return taken;
}

void pick_hero(int step) {
    uint32_t taken = step == 0 ? heroes_before_me() : heroes_of_others();
    int hero = own_hero();
    if (step == 0 && hero >= 0 && (taken & 1u << hero) == 0) {
        return;
    }
    int from = hero < 0 ? -1 : hero;
    int direction = step < 0 ? -1 : 1;
    for (int k = 1; k <= kLobbyHeroCount; k++) {
        int next = ((from + direction * k) % kLobbyHeroCount + kLobbyHeroCount) % kLobbyHeroCount;
        if ((taken & 1u << next) == 0) {
            settings::store("online.hero", kLobbyHeroes[next]);
            return;
        }
    }
}

std::string replace_number(std::string text, int value) {
    size_t at = text.find("%d");
    if (at != std::string::npos) {
        text.replace(at, 2, std::to_string(value));
    }
    return text;
}

Image lobby_image() {
    int width = 0;
    int height = 0;
    if (!video::client_size(width, height)) {
        return {};
    }
    coop_sign::Lobby lobby;
    std::string code = online::room_code();
    lobby.title = std::string(ui::label("lobby.room")) + (code.empty() ? "" : "  " + code);
    for (const char* hero : kLobbyHeroes) {
        lobby.heroes.push_back(ui::label(("menu.hero." + std::string(hero)).c_str()));
    }
    bool hosting = lobby_hosting();
    std::string name;
    uint32_t character = 0;
    uint32_t zone = 0;
    online::own_state(name, character, zone);
    coop_sign::Card own{name.empty() ? settings::text("online.name", nullptr) : name, own_hero(), hosting || g_ready, hosting, true};
    if (hosting) {
        lobby.cards.push_back(own);
    }
    std::vector<presence::Peer> peers = online::peers();
    std::stable_sort(peers.begin(), peers.end(), [](const presence::Peer& a, const presence::Peer& b) { return a.hosting && !b.hosting; });
    for (const presence::Peer& peer : peers) {
        if (!hosting && !peer.hosting && lobby.cards.size() == 1 && lobby.cards[0].host) {
            lobby.cards.push_back(own);
        }
        int hero = peer.pose.character < kLobbyHeroCount ? static_cast<int>(peer.pose.character) : -1;
        lobby.cards.push_back({peer.name, hero, peer.hosting || peer.pose.ready, peer.hosting, false});
    }
    if (std::none_of(lobby.cards.begin(), lobby.cards.end(), [](const coop_sign::Card& card) { return card.own; })) {
        lobby.cards.push_back(own);
    }
    int ready = static_cast<int>(std::count_if(lobby.cards.begin(), lobby.cards.end(), [](const coop_sign::Card& card) { return card.ready; }));
    lobby.host_tag = ui::label("lobby.host");
    lobby.waiting = ui::label("lobby.waiting");
    lobby.status = replace_number(replace_number(ui::label("lobby.ready_count"), ready), static_cast<int>(lobby.cards.size()));
    if (hosting) {
        lobby.button = ui::label("lobby.launch");
        lobby.button_on = ready == static_cast<int>(lobby.cards.size());
    } else {
        lobby.status = ui::label("lobby.wait_host");
    }
    bool pad = gamepad::pad_last();
    lobby.keys = {{"< >", ui::label("lobby.change")},
                  {pad ? "A" : "Enter", ui::label(hosting ? "lobby.launch" : "lobby.ready")},
                  {pad ? "B" : "Esc", ui::label("lobby.leave")}};
    return coop_sign::render_lobby(width, height, lobby);
}

int g_home_item = 0;
bool g_join_page = false;

bool home_active() {
    return g_menu.open() && sync_page() && !lobby_active();
}

bool select_key(const char* key) {
    std::vector<Row> rows = g_menu.rows();
    auto found = std::find_if(rows.begin(), rows.end(), [&](const Row& row) { return row.key == key; });
    if (found == rows.end()) {
        return false;
    }
    g_menu.select(static_cast<size_t>(found - rows.begin()));
    return true;
}

std::string row_value(const char* key) {
    for (const Row& row : g_menu.rows()) {
        if (row.key == key) {
            return row.value;
        }
    }
    return "";
}

std::string without_cursor(std::string text) {
    if (!text.empty() && text.back() == '_') {
        text.pop_back();
    }
    return text;
}

Image home_image() {
    int width = 0;
    int height = 0;
    if (!video::client_size(width, height)) {
        return {};
    }
    coop_sign::Home home;
    home.title = ui::label(g_join_page ? "home.join" : "title.coop");
    home.join = g_join_page;
    home.selected = g_home_item;
    home.items[0][0] = ui::label("home.create");
    home.items[0][1] = ui::label("home.create_sub");
    home.items[1][0] = ui::label("home.join");
    home.items[1][1] = ui::label("home.join_sub");
    home.name_label = ui::label("home.name");
    home.editing_name = name_field_open();
    home.name = home.editing_name ? row_value("online.name") : settings::text("online.name", nullptr);
    home.modify = ui::label("home.modify");
    home.code_label = ui::label("home.code");
    std::string typed = text_field_open() && !name_field_open() ? without_cursor(row_value("online.address")) : settings::text("online.address", nullptr);
    home.code = online::clean_code(typed).size() == online::kCodeLength || typed.find('.') == std::string::npos ? online::clean_code(typed) : typed;
    home.join_button = ui::label("home.join_button");
    home.hint = ui::label("home.paste");
    online::State state = online::state();
    home.status = state == online::State::Connecting || state == online::State::Failed ? row_value("online.status") : "";
    bool pad = gamepad::pad_last();
    home.keys = {{pad ? "A" : "Enter", ui::label(g_join_page ? "home.join_button" : "home.ok")}, {pad ? "B" : "Esc", ui::label("home.back")}};
    return coop_sign::render_home(width, height, home);
}

void home_action(Action action) {
    if (text_field_open()) {
        bool confirm = (action == Action::Accept && !gamepad::pad_last()) || action == Action::Up || action == Action::Down;
        if (!confirm) {
            g_menu.handle(action);
        } else if (name_field_open()) {
            g_menu.handle(Action::Down);
        } else {
            g_menu.handle(Action::Down);
            if (!settings::text("online.address", nullptr).empty() && select_key("online.join")) {
                g_menu.handle(Action::Accept);
            }
        }
        if (!text_field_open() && action == Action::Close) {
            g_join_page = false;
        }
        return;
    }
    switch (action) {
    case Action::Up:
        g_home_item = g_join_page ? g_home_item : (g_home_item + 2) % 3;
        break;
    case Action::Down:
        g_home_item = g_join_page ? g_home_item : (g_home_item + 1) % 3;
        break;
    case Action::Accept:
        if (g_join_page) {
            if (select_key("online.join")) {
                g_menu.handle(Action::Accept);
            }
        } else if (g_home_item == 0) {
            if (select_key("online.host")) {
                g_menu.handle(Action::Accept);
            }
        } else if (g_home_item == 1) {
            g_join_page = true;
            settings::store("online.address", "");
            if (select_key("online.address")) {
                g_menu.handle(Action::Accept);
            }
        } else if (select_key("online.name")) {
            g_menu.handle(Action::Accept);
        }
        break;
    case Action::Close:
        if (online::running()) {
            online::leave();
        } else if (g_join_page) {
            g_join_page = false;
        } else {
            g_menu.set_open(false);
        }
        break;
    default:
        break;
    }
}

bool all_ready() {
    std::vector<presence::Peer> peers = online::peers();
    return std::all_of(peers.begin(), peers.end(), [](const presence::Peer& peer) { return peer.pose.ready || peer.hosting; });
}

void lobby_action(Action action) {
    bool hosting = lobby_hosting();
    switch (action) {
    case Action::Previous:
    case Action::Next:
        if (hosting || !g_ready) {
            pick_hero(action == Action::Previous ? -1 : 1);
        }
        break;
    case Action::Accept:
        if (!hosting) {
            g_ready = !g_ready;
            online::set_lobby(g_ready, false);
        } else if (all_ready()) {
            log::write("online", "the host starts the synced co-op adventure");
            online::set_lobby(true, true);
            g_launch = true;
            g_menu.set_open(false);
        }
        break;
    case Action::Close:
        online::leave();
        g_ready = false;
        online::set_lobby(false, false);
        break;
    default:
        break;
    }
}

void sync(void*) {
    if (lobby_active()) {
        show_overlay(lobby_image());
        if (!g_shown) {
            g_shown = true;
            input::set_blocked(true);
        }
    } else if (home_active()) {
        show_overlay(home_image());
        if (!g_shown) {
            g_shown = true;
            input::set_blocked(true);
        }
    } else if (g_menu.open()) {
        show_overlay(render(g_menu, client_height()));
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
    if (lobby_active()) {
        lobby_action(action);
        sync(window);
        return "";
    }
    if (home_active()) {
        home_action(action);
        sync(window);
        return "";
    }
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
    int width = 0;
    int height = 0;
    if (!video::client_size(width, height)) {
        return false;
    }
    frame = current_layout(height);
    placed = place(width, height, frame.width, frame.height);
    result = hit_test(frame, placed, x, y);
    return true;
}

}

bool menu_open() {
    return g_menu.open();
}

bool menu_covers(void* window, int x, int y) {
    Layout frame;
    Rect placed;
    Hover target;
    if (!g_menu.open() || !hit(window, x, y, frame, placed, target)) {
        return false;
    }
    return x >= placed.x && y >= placed.y && x < placed.x + placed.width && y < placed.y + placed.height;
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
    set_sync_page(false);
    sync(window);
}

void set_title_screen(bool on) {
    g_title_screen = on;
}

bool title_screen() {
    return g_title_screen;
}

bool take_launch() {
    std::vector<presence::Peer> peers = online::peers();
    if (g_ready && online::state() == online::State::Joined && std::any_of(peers.begin(), peers.end(), [](const presence::Peer& peer) { return peer.hosting && peer.pose.launch; })) {
        log::write("online", "the host started the synced co-op adventure");
        g_ready = false;
        g_launch = true;
        g_menu.set_open(false);
        sync(nullptr);
    }
    return g_launch.exchange(false);
}

bool open_online_from_title(void* window) {
    if (!g_title_screen || g_menu.open() || !menu_enabled()) {
        return false;
    }
    g_menu.set_open(true);
    set_sync_page(true);
    g_home_item = 0;
    g_join_page = false;
    g_menu.select_tab(tab_of("tab.online"));
    sync(window);
    return true;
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
    if (lobby_active() || home_active()) {
        // shortcut: the co-op screens take no mouse clicks besides right click to go back; add click targets later.
        return right ? act(window, Action::Close) : "";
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
        std::string changed = g_menu.set_fraction(row, slider_fraction(frame, placed, row - g_menu.scroll(), x));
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
        std::string changed = g_menu.set_swatch(row, control_fraction(frame, placed, row - g_menu.scroll(), x));
        sync(window);
        return changed;
    }
    if (type == Kind::Toggle) {
        std::string changed = g_menu.set_toggle(row, control_fraction(frame, placed, row - g_menu.scroll(), x) < 0.5);
        sync(window);
        return changed;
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
    std::string changed = g_menu.set_fraction(row, slider_fraction(frame, placed, row - g_menu.scroll(), x));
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
    if (g_menu.open() && cloud::version() != cloud_shown) {
        cloud_shown = cloud::version();
        sync(window);
    }
    if (g_menu.open() && online::version() != online_shown) {
        online_shown = online::version();
        sync(window);
    }
    static int64_t lobby_drawn = 0;
    int64_t clock = std::chrono::duration_cast<std::chrono::milliseconds>(std::chrono::steady_clock::now().time_since_epoch()).count();
    if (sync_page() && (online::state() == online::State::Hosting || online::state() == online::State::Joined)) {
        pick_hero(0);
        if (lobby_active() && clock - lobby_drawn > 250) {
            lobby_drawn = clock;
            sync(window);
        }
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
