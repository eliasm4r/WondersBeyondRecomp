#include "wp/chat.h"

#include <chrono>
#include <deque>
#include <mutex>

#include "wp/attraction.h"
#include "wp/disc.h"
#include "wp/gamepad.h"
#include "wp/ghosts.h"
#include "wp/input.h"
#include "wp/keymap.h"
#include "wp/online.h"
#include "wp/options.h"
#include "wp/options_window.h"
#include "wp/padmap.h"
#include "wp/presence.h"
#include "wp/ui_text.h"
#include "wp/video.h"

namespace wp::chat {

namespace {

using Clock = std::chrono::steady_clock;

constexpr double kShownSeconds = 10.0;
constexpr double kFadeSeconds = 1.0;
constexpr int kEnter = 0x0D;
constexpr int kEscape = 0x1B;
constexpr int kBackspace = 0x08;
constexpr int kUp = 0x26;
constexpr int kDown = 0x28;
constexpr uint32_t kRepeating = gamepad::kMenuUp | gamepad::kMenuDown;

struct Entry {
    uint32_t id = 0;
    std::string name;
    uint32_t quick = 0;
    std::string text;
};

std::mutex g_mutex;
std::deque<Entry> g_history;
Clock::time_point g_last_message{};
Mode g_mode = Mode::Closed;
size_t g_selected = 0;
std::string g_typed;
bool g_from_keyboard = false;
bool g_swallow_key_letter = false;
Clock::time_point g_opened_at{};
bool g_was_running = false;
bool g_pad_was_held = false;
options::Repeat g_repeat(kRepeating, 400, 120);

const char* game_label(const char* key) {
    std::string language = disc::game_language();
    return language.empty() ? ui::label(key) : ui::label(key, ui::language_of(language));
}

size_t characters(const std::string& text) {
    size_t count = 0;
    for (char c : text) {
        count += (static_cast<unsigned char>(c) & 0xC0) != 0x80;
    }
    return count;
}

void add_entry(Entry entry) {
    g_history.push_back(std::move(entry));
    while (g_history.size() > kHistory) {
        g_history.pop_front();
    }
    g_last_message = Clock::now();
}

void set_mode(Mode mode) {
    g_mode = mode;
    if (mode != Mode::Typing) {
        g_typed.clear();
    }
    if (mode == Mode::Closed) {
        g_from_keyboard = false;
        g_swallow_key_letter = false;
    }
    input::set_chat_blocked(mode != Mode::Closed);
}

void send(uint32_t quick, const std::string& text) {
    if (online::send_chat(quick, text)) {
        std::string name;
        uint32_t character = 0;
        uint32_t zone = 0;
        online::own_state(name, character, zone);
        add_entry({online::own_id(), name, quick, quick != 0 ? "" : presence::clean_chat(text)});
    }
    set_mode(Mode::Closed);
}

void choose(size_t row) {
    if (row < kQuickCount) {
        send(static_cast<uint32_t>(row + 1), "");
    } else {
        set_mode(Mode::Typing);
    }
}

void open_picking(bool from_keyboard) {
    g_selected = from_keyboard ? kQuickCount : 0;
    g_from_keyboard = from_keyboard;
    g_swallow_key_letter = from_keyboard;
    g_opened_at = Clock::now();
    set_mode(Mode::Picking);
}

bool chat_pad_held() {
    if (!video::window_focused() || attraction::mode() == attraction::Mode::Aim) {
        return false;
    }
    return gamepad::physical_held(padmap::kRightStick);
}

}

std::string quick_key(uint32_t quick) {
    return "chat.quick." + std::to_string(quick);
}

bool append_typed(std::string& typed, const std::string& text) {
    std::string added;
    for (size_t i = 0; i < text.size(); i++) {
        unsigned char c = static_cast<unsigned char>(text[i]);
        if (c >= 0x20 && c != 0x7F) {
            added.push_back(text[i]);
        }
    }
    if (added.empty()) {
        return false;
    }
    std::string candidate = typed + added;
    if (characters(candidate) > presence::kChatCharacters || candidate.size() > presence::kChatBytes) {
        return false;
    }
    typed = std::move(candidate);
    return true;
}

void erase_last(std::string& typed) {
    while (!typed.empty()) {
        unsigned char c = static_cast<unsigned char>(typed.back());
        typed.pop_back();
        if ((c & 0xC0) != 0x80) {
            break;
        }
    }
}

unsigned fade_step(double seconds) {
    if (seconds < kShownSeconds) {
        return kOpaque;
    }
    double left = 1.0 - (seconds - kShownSeconds) / kFadeSeconds;
    if (left <= 0.0) {
        return 0;
    }
    return static_cast<unsigned>(left * kOpaque + 0.999);
}

void poll() {
    std::lock_guard<std::mutex> lock(g_mutex);
    bool running = online::running();
    if (!running) {
        if (g_was_running) {
            g_history.clear();
        }
        g_was_running = false;
        if (g_mode != Mode::Closed) {
            set_mode(Mode::Closed);
        }
        g_pad_was_held = false;
        return;
    }
    g_was_running = true;
    for (online::Chat& message : online::take_chat()) {
        add_entry({message.id, std::move(message.name), message.quick, std::move(message.text)});
    }
    if (options::menu_open()) {
        if (g_mode != Mode::Closed) {
            set_mode(Mode::Closed);
        }
        return;
    }
    bool pad_held = chat_pad_held();
    bool pad_pressed = pad_held && !g_pad_was_held;
    g_pad_was_held = pad_held;
    int64_t now = std::chrono::duration_cast<std::chrono::milliseconds>(Clock::now().time_since_epoch()).count();
    uint32_t fired = g_repeat.update(video::window_focused() ? gamepad::menu_buttons() : 0, now);
    if (g_mode == Mode::Closed) {
        if (pad_pressed) {
            open_picking(false);
        }
        return;
    }
    if (pad_pressed || (fired & gamepad::kMenuCancel)) {
        set_mode(Mode::Closed);
        return;
    }
    if (g_mode != Mode::Picking) {
        return;
    }
    if (fired & gamepad::kMenuUp) {
        g_selected = g_selected == 0 ? kQuickCount : g_selected - 1;
        g_swallow_key_letter = false;
    }
    if (fired & gamepad::kMenuDown) {
        g_selected = g_selected >= kQuickCount ? 0 : g_selected + 1;
        g_swallow_key_letter = false;
    }
    if (fired & gamepad::kMenuAccept) {
        g_from_keyboard = false;
        choose(g_selected);
    }
}

bool key(int vk, bool repeat, bool control) {
    std::lock_guard<std::mutex> lock(g_mutex);
    if (g_mode == Mode::Closed) {
        if (!repeat && !control && online::running() && !options::menu_open() && input::bindings().has(keymap::Action::Chat, vk)) {
            open_picking(true);
            return true;
        }
        return false;
    }
    if (vk == kEscape) {
        if (!repeat) {
            set_mode(Mode::Closed);
        }
        return true;
    }
    if (g_mode == Mode::Picking) {
        if (vk == kUp) {
            g_selected = g_selected == 0 ? kQuickCount : g_selected - 1;
        } else if (vk == kDown) {
            g_selected = g_selected >= kQuickCount ? 0 : g_selected + 1;
        } else if (vk == kEnter && !repeat) {
            choose(g_selected);
        } else if (!repeat && !control && vk >= '0' && vk <= '9') {
            send(vk == '0' ? kQuickCount : static_cast<uint32_t>(vk - '0'), "");
        } else if (!repeat && !control && vk >= 0x60 && vk <= 0x69) {
            send(vk == 0x60 ? kQuickCount : static_cast<uint32_t>(vk - 0x60), "");
        }
        return true;
    }
    if (vk == kEnter && !repeat) {
        std::string typed = g_typed;
        if (presence::clean_chat(typed).empty()) {
            set_mode(Mode::Closed);
        } else {
            send(0, typed);
        }
    } else if (vk == kBackspace) {
        erase_last(g_typed);
    }
    return true;
}

bool text(const std::string& utf8) {
    std::lock_guard<std::mutex> lock(g_mutex);
    if (g_mode == Mode::Closed) {
        return false;
    }
    bool swallow = g_swallow_key_letter && Clock::now() - g_opened_at < std::chrono::milliseconds(150);
    g_swallow_key_letter = false;
    if (g_mode == Mode::Picking) {
        if (!g_from_keyboard) {
            return true;
        }
        if (swallow && (utf8 == "t" || utf8 == "T")) {
            return true;
        }
        if (utf8.size() == 1 && utf8[0] >= '0' && utf8[0] <= '9') {
            return true;
        }
        std::string typed;
        if (!append_typed(typed, utf8) || typed == " ") {
            return true;
        }
        set_mode(Mode::Typing);
        g_typed = typed;
        return true;
    }
    append_typed(g_typed, utf8);
    return true;
}

void paste(const std::string& utf8) {
    std::lock_guard<std::mutex> lock(g_mutex);
    if (g_mode != Mode::Typing) {
        return;
    }
    std::string line = utf8.substr(0, utf8.find_first_of("\r\n"));
    for (size_t i = 0; i < line.size();) {
        size_t length = 1;
        while (i + length < line.size() && (static_cast<unsigned char>(line[i + length]) & 0xC0) == 0x80) {
            length++;
        }
        if (!append_typed(g_typed, line.substr(i, length))) {
            break;
        }
        i += length;
    }
}

bool tap(int x, int y) {
    int row = ghosts::chat_row_at(x, y);
    std::lock_guard<std::mutex> lock(g_mutex);
    if (g_mode == Mode::Closed) {
        return false;
    }
    if (g_mode == Mode::Picking && row >= 0) {
        g_from_keyboard = false;
        choose(static_cast<size_t>(row));
    } else if (g_mode == Mode::Typing && row >= 0) {
        return true;
    } else {
        set_mode(Mode::Closed);
    }
    return true;
}

void open_from_keyboard() {
    std::lock_guard<std::mutex> lock(g_mutex);
    if (online::running()) {
        open_picking(true);
    }
}

void open_from_touch() {
    std::lock_guard<std::mutex> lock(g_mutex);
    if (online::running()) {
        open_picking(false);
    }
}

void close() {
    std::lock_guard<std::mutex> lock(g_mutex);
    if (g_mode != Mode::Closed) {
        set_mode(Mode::Closed);
    }
}

bool open() {
    std::lock_guard<std::mutex> lock(g_mutex);
    return g_mode != Mode::Closed;
}

bool wants_text() {
    std::lock_guard<std::mutex> lock(g_mutex);
    return g_mode == Mode::Typing || (g_mode == Mode::Picking && g_from_keyboard);
}

bool holds_key(int vk) {
    return online::running() && input::bindings().has(keymap::Action::Chat, vk);
}

View view() {
    std::lock_guard<std::mutex> lock(g_mutex);
    View result;
    if (!online::running()) {
        return result;
    }
    for (const Entry& entry : g_history) {
        result.history.push_back({entry.name, online::player_color(entry.id), entry.quick != 0 ? game_label(quick_key(entry.quick).c_str()) : entry.text});
    }
    result.mode = g_mode;
    result.selected = g_selected;
    if (g_mode == Mode::Picking) {
        for (uint32_t quick = 1; quick <= kQuickCount; quick++) {
            result.choices.push_back(game_label(quick_key(quick).c_str()));
        }
        result.choices.push_back(game_label("chat.write"));
    }
    result.typed = g_typed;
    if (g_mode != Mode::Closed) {
        result.opacity = kOpaque;
    } else if (!g_history.empty()) {
        result.opacity = fade_step(std::chrono::duration<double>(Clock::now() - g_last_message).count());
    }
    return result;
}

}
