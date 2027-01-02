#pragma once

#include <array>
#include <cstddef>
#include <cstdint>
#include <string>
#include <vector>

#include "wp/keymap.h"
#include "wp/ui_text.h"

namespace wp::options {

enum class Action { Up, Down, Previous, Next, Accept, Close, TabPrevious, TabNext };

enum class Part { None, Label, Previous, Value, Next, Close, Tab, Search };

enum class Kind { Choice, Toggle, Slider, Key, Pad, Button, Info, Swatches };

enum class Device { Keyboard, Gamepad };

struct Hover {
    int row = -1;
    Part part = Part::None;
    int tab = -1;

    bool operator==(const Hover& other) const { return row == other.row && part == other.part && tab == other.tab; }
    bool operator!=(const Hover& other) const { return !(*this == other); }
};

struct Row {
    std::string key;
    std::string label;
    std::string value;
    Kind kind = Kind::Choice;
    bool live = false;
    bool on = false;
    double fraction = 0.0;
    std::vector<uint32_t> swatches;
    uint32_t swatches_taken = 0;
    int swatch = -1;
    std::string help;
    // The title above this row, when it starts a group.
    std::string section;
    int height = 0;
    bool standard = false;
};

constexpr size_t kTabCount = 10;
#ifdef __SWITCH__
constexpr bool tab_shown(size_t tab) { return tab != 7 && tab != 8; }
#else
constexpr bool tab_shown(size_t) { return true; }
#endif

const char* tab_label(size_t tab);
size_t tab_of(const char* label_key);
std::vector<std::string> tab_keys(size_t tab, Device device = Device::Keyboard);
Kind kind(const std::string& key);
bool live(const std::string& key);
std::vector<std::string> choices(const std::string& key);
std::string shown_value(const std::string& key, const std::string& value);
std::string step_value(const std::string& key, const std::string& value, int step);
bool code_entry_key(unsigned key);
bool type_code(const char* text);
bool code_entry_open();
bool text_field_open();
std::string online_status_line();
bool take_coop_asked();
bool name_field_open();
// by_key: the key that opened it also types its letter, which is not part of the search.
void open_search(bool by_key = false);
bool searching();
const std::string& search_text();
bool take_keyboard_request();
void paste_text(const std::string& text);
void cancel_text_field();

class Menu {
public:
    bool open() const { return open_; }
    void set_open(bool open);
    size_t tab() const { return tab_; }
    Device device() const { return device_; }
    void select_tab(size_t tab);
    size_t selection() const { return selection_; }
    void select(size_t index);
    size_t scroll() const { return scroll_; }
    bool popup() const;
    void scroll_by(int rows);
    std::vector<Row> rows() const;
    std::string handle(Action action);
    // Moves the slider of this row to a position between 0 and 1.
    std::string set_fraction(size_t row, double fraction);
    std::string set_toggle(size_t row, bool on);
    std::string set_swatch(size_t row, double fraction);
    // A key or gamepad row waiting for the input to bind.
    bool capturing() const { return capturing_; }
    Kind capture_kind() const;
    void cancel_capture() { capturing_ = false; }
    std::string capture(const std::string& name);
    const Hover& hover() const { return hover_; }
    bool set_hover(const Hover& hover);

private:
    void keep_visible();
    std::vector<std::string> keys() const;

    bool open_ = false;
    bool capturing_ = false;
    size_t tab_ = 0;
    Device device_ = Device::Keyboard;
    size_t selection_ = 0;
    size_t scroll_ = 0;
    Hover hover_;
};

class Repeat {
public:
    Repeat(uint32_t repeating, int64_t delay, int64_t interval) : repeating_(repeating), delay_(delay), interval_(interval) {}
    uint32_t update(uint32_t held, int64_t now);

private:
    uint32_t repeating_;
    int64_t delay_;
    int64_t interval_;
    uint32_t previous_ = 0;
    int64_t next_ = 0;
};

struct Rect {
    int x = 0;
    int y = 0;
    int width = 0;
    int height = 0;
};

// The window and the edges that a title bar or a phone's camera covers.
struct Client {
    int width = 0;
    int height = 0;
    int left = 0;
    int top = 0;
    int right = 0;
};

// The menu is drawn for a picture of 1920 x 1080 and scaled to the window.
struct Layout {
    float scale = 0.0f;
    int width = 0;
    int height = 0;
    int tab_text = 0;
    bool popup = false;
    Rect sign;
    Rect bar;
    Rect close;
    Rect card;
    Rect search;
    Rect list;
    Rect help;
    Rect foot;
    std::array<Rect, kTabCount> tabs;
    // One of each per row, empty when the row is scrolled away.
    std::vector<Rect> rows;
    std::vector<Rect> sections;
    bool scrolls = false;

    int px(double size) const;
};

Layout layout(const Client& client, const Menu& menu, const std::vector<Row>& rows);
Rect popup_rect(const Layout& layout);
Rect popup_button_rect(const Layout& layout, int button);
Rect place(int client_width, int client_height, int width, int height);
Rect control_rect(const Layout& layout, size_t row);
Hover hit_test(const Layout& layout, const Rect& placed, int x, int y);
double slider_fraction(const Layout& layout, const Rect& placed, size_t row, int x);
double control_fraction(const Layout& layout, const Rect& placed, size_t row, int x);

struct Image {
    std::vector<uint32_t> pixels;
    uint32_t width = 0;
    uint32_t height = 0;
};

void show_overlay(Image image);
void hide_overlay();
bool take_overlay(uint64_t& version, Image& image, bool& visible);

}
