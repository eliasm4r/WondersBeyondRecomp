#pragma once

#include <cstddef>
#include <cstdint>
#include <string>
#include <vector>

#include "wp/keymap.h"
#include "wp/ui_text.h"

namespace wp::options {

enum class Action { Up, Down, Previous, Next, Accept, Close, TabPrevious, TabNext };

enum class Part { None, Label, Previous, Value, Next, Close, Tab };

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
};

constexpr size_t kTabCount = 10;
#ifdef __SWITCH__
constexpr bool tab_shown(size_t tab) { return tab != 7 && tab != 8; }
#else
constexpr bool tab_shown(size_t) { return true; }
#endif
constexpr int tabs_shown_before(size_t tab) {
    int count = 0;
    for (size_t i = 0; i < tab; i++) {
        count += tab_shown(i) ? 1 : 0;
    }
    return count;
}
constexpr size_t kVisibleRows = 9;
constexpr size_t kTallRows = 6;

const char* tab_label(size_t tab);
size_t tab_of(const char* label_key);
void set_sync_page(bool on);
bool sync_page();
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
    size_t visible_rows() const;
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

struct Layout {
    int unit = 0;
    int width = 0;
    int height = 0;
    int padding = 0;
    int edge = 0;
    int title_height = 0;
    int tabs_width = 0;
    int tab_height = 0;
    int row_height = 0;
    int help_height = 0;
    int hints_height = 0;
    size_t total = 0;
    size_t scroll = 0;
    size_t visible = kVisibleRows;
    bool popup = false;
};

struct Rect {
    int x = 0;
    int y = 0;
    int width = 0;
    int height = 0;
};

Layout layout(int client_height, size_t total_rows, size_t scroll, size_t visible = kVisibleRows);
Rect popup_rect(const Layout& layout);
Rect popup_button_rect(const Layout& layout, int button);
Rect place(int client_width, int client_height, int width, int height);
Rect tab_rect(const Layout& layout, size_t tab);
Rect rows_rect(const Layout& layout);
Rect row_rect(const Layout& layout, size_t visible_row);
Rect control_rect(const Layout& layout, size_t visible_row);
Rect close_rect(const Layout& layout);
Rect help_rect(const Layout& layout);
Rect hints_rect(const Layout& layout);
Hover hit_test(const Layout& layout, const Rect& placed, int x, int y);
double slider_fraction(const Layout& layout, const Rect& placed, size_t visible_row, int x);
double control_fraction(const Layout& layout, const Rect& placed, size_t visible_row, int x);

struct Image {
    std::vector<uint32_t> pixels;
    uint32_t width = 0;
    uint32_t height = 0;
};

void show_overlay(Image image);
void hide_overlay();
bool take_overlay(uint64_t& version, Image& image, bool& visible);

}
