#include "wp/options_window.h"

#include <algorithm>
#include <array>
#include <cmath>
#include <cstdint>
#include <cctype>
#include <cstdio>
#include <ctime>
#include <string>
#include <vector>

#include "wp/achievements.h"
#include "wp/canvas.h"
#include "wp/control_names.h"
#include "wp/gamepad.h"
#include "wp/input.h"
#include "wp/touch.h"
#include "wp/ui_text.h"

namespace wp::options {

namespace {

using canvas::Align;
using canvas::Canvas;
using canvas::Face;
using canvas::FontId;

constexpr uint32_t kSelected = 0x2C2C30;
constexpr uint32_t kSeparator = 0x3A3A3E;
constexpr uint32_t kText = 0xFFFFFF;
constexpr uint32_t kMuted = 0xA1A1A6;

Face make_face(bool bold, int height) {
    return canvas::make_face(bold ? FontId::SystemBold : FontId::System, height);
}

constexpr uint32_t kPanel = 0xF8F8F6;
constexpr uint32_t kOrange = 0xF27D0C;
constexpr uint32_t kOrangeHover = 0xF59A40;
constexpr uint32_t kInk = 0x3B3531;
constexpr uint32_t kInkMuted = 0x8D847C;
constexpr uint32_t kHelpInk = 0x6B625B;
constexpr uint32_t kChipOffInk = 0x9A928A;
constexpr uint32_t kChip = 0xECE9E4;
constexpr uint32_t kChipHover = 0xF5E6D6;
constexpr uint32_t kRowSelected = 0xFFEBD2;
constexpr uint32_t kRowHover = 0xFFF4E8;
constexpr uint32_t kMarker = 0xE2343B;
constexpr uint32_t kRule = 0xE2DDD6;
constexpr uint32_t kWhite = 0xFFFFFF;
constexpr float kTitleSpacing = 0.12f;
constexpr float kTabSpacing = 0.05f;
constexpr float kRowSpacing = 0.04f;

using Points = std::vector<std::array<float, 2>>;

constexpr float kOutline[][2] = {{0.04f, 0.03f}, {0.55f, 0.0f}, {0.96f, 0.02f}, {1.0f, 0.24f}, {0.98f, 0.95f},
                                 {0.70f, 0.98f}, {0.50f, 1.0f}, {0.30f, 0.97f}, {0.03f, 0.99f}, {0.0f, 0.46f}};

Points outline(float left, float top, float width, float height) {
    Points points;
    for (const auto& point : kOutline) {
        points.push_back({left + point[0] * width, top + point[1] * height});
    }
    return points;
}

void triangle(Canvas& canvas, float cx, float cy, float half, int direction, uint32_t color) {
    if (direction == 0) {
        canvas.fill_polygon({{cx - half, cy + half * 0.8f}, {cx + half, cy + half * 0.8f}, {cx, cy - half * 0.8f}}, color);
    } else if (direction == 2) {
        canvas.fill_polygon({{cx - half, cy - half * 0.8f}, {cx + half, cy - half * 0.8f}, {cx, cy + half * 0.8f}}, color);
    } else {
        float tip = direction > 0 ? half * 0.8f : -half * 0.8f;
        canvas.fill_polygon({{cx - tip, cy - half}, {cx + tip, cy}, {cx - tip, cy + half}}, color);
    }
}

void dashes(Canvas& canvas, int left, int right, int y, int unit) {
    int dash = std::max(3, unit / 2);
    int gap = std::max(2, unit / 3);
    int thickness = std::max(1, unit / 12);
    for (int x = left; x < right; x += dash + gap) {
        canvas.fill(x, y, std::min(x + dash, right), y + thickness, kRule);
    }
}

constexpr uint32_t rgba(uint32_t r, uint32_t g, uint32_t b, uint32_t a = 0xFF) {
    return a << 24 | r << 16 | g << 8 | b;
}

constexpr uint32_t kLockedInk = rgba(118, 112, 108);
constexpr uint32_t kTrack = rgba(226, 222, 216);
constexpr uint32_t kGold = rgba(246, 190, 58);
constexpr uint32_t kSummary = rgba(255, 244, 232);
constexpr uint32_t kNew = rgba(226, 52, 59);
constexpr uint32_t kTierInk = rgba(59, 53, 49);

void progress_bar(Canvas& canvas, int left, int top, int right, int bottom, double fraction, uint32_t fill) {
    int radius = (bottom - top) / 2;
    canvas.fill_round(left, top, right, bottom, radius, kTrack);
    int filled = left + static_cast<int>(std::lround((right - left) * std::clamp(fraction, 0.0, 1.0)));
    if (filled - left >= bottom - top) {
        canvas.fill_round(left, top, filled, bottom, radius, fill);
    }
}

std::string unlock_date(int64_t when) {
    if (when <= 0) {
        return {};
    }
    std::time_t time = static_cast<std::time_t>(when);
    std::tm local{};
#ifdef _WIN32
    localtime_s(&local, &time);
#else
    localtime_r(&time, &local);
#endif
    char text[32];
    std::strftime(text, sizeof text, ui::language() == ui::Language::English ? "%m/%d/%Y" : "%d/%m/%Y", &local);
    return text;
}

std::string tier_name(int tier) {
    std::string name = ui::label(("achievements.tier." + std::to_string(std::clamp(tier, 0, 3))).c_str());
    for (char& c : name) {
        c = static_cast<char>(std::toupper(static_cast<unsigned char>(c)));
    }
    return name;
}

void draw_achievement(Canvas& canvas, const Row& row, const achievements::State& state, Rect r, int unit) {
    float diameter = r.height * 0.78f;
    float cx = r.x + unit * 1.3f + diameter / 2;
    float cy = r.y + r.height / 2.0f;
    canvas.medal(cx, cy, diameter, state.tier, state.earned);
    int left = static_cast<int>(cx + diameter / 2 + unit * 0.7f);
    int status = unit * 9;
    int right = r.x + r.width - unit / 2;
    int text_right = right - status - unit / 2;
    Face title = canvas::make_face(FontId::Heavy, unit, kRowSpacing);
    Face text = canvas::make_face(FontId::Body, unit * 4 / 5);
    Face small = canvas::make_face(FontId::Body, unit * 3 / 4);
    Face pill = canvas::make_face(FontId::Heavy, unit * 3 / 5, 0.08f);
    int middle = r.y + r.height / 2;
    canvas.text(title, state.earned ? kInk : kLockedInk, row.label, left, middle - unit * 13 / 10, text_right, middle, Align::Left, true);
    canvas.text(text, kInkMuted, row.help, left, middle + unit / 10, text_right, middle + unit * 6 / 5, Align::Left, true);
    std::string tier = tier_name(state.tier);
    int pill_height = unit;
    int pill_width = static_cast<int>(std::ceil(canvas::text_width(pill, tier))) + unit;
    if (state.earned) {
        std::string when = row.value;
        std::string date = unlock_date(state.unlocked_at);
        if (!date.empty()) {
            when += " " + date;
        }
        int dot = state.fresh ? unit / 2 : 0;
        canvas.text(small, kHelpInk, when, right - status, middle - unit * 5 / 4, right - (dot ? dot + unit / 4 : 0), middle - unit / 10, Align::Right, true);
        if (state.fresh) {
            canvas.circle(right - dot / 2.0f, middle - unit * 0.66f, dot / 2.0f, kNew);
        }
        int top = middle + unit / 6;
        canvas.fill_round(right - pill_width, top, right, top + pill_height, pill_height / 2, canvas::tier_color(state.tier));
        canvas.text(pill, kTierInk, tier, right - pill_width, top, right, top + pill_height, Align::Center, true);
    } else if (state.goal > 1) {
        char count[48];
        std::snprintf(count, sizeof count, "%d / %d", state.progress, state.goal);
        canvas.text(small, kInkMuted, count, right - status, middle - unit * 5 / 4, right, middle - unit / 10, Align::Right, true);
        int bar = std::max(4, unit * 2 / 5);
        int top = middle + unit / 4;
        progress_bar(canvas, right - status, top, right, top + bar, static_cast<double>(state.progress) / state.goal, kOrange);
    }
}

void draw_achievement_total(Canvas& canvas, const std::vector<achievements::State>& states, Rect r, int unit) {
    int earned = static_cast<int>(std::count_if(states.begin(), states.end(), [](const achievements::State& state) { return state.earned; }));
    int total = static_cast<int>(states.size());
    canvas.fill_round(r.x + unit, r.y + unit / 4, r.x + r.width, r.y + r.height - unit / 4, unit / 2, kSummary);
    Face big = canvas::make_face(FontId::Heavy, unit * 8 / 5);
    Face small = canvas::make_face(FontId::Heavy, unit * 4 / 5);
    int middle = r.y + r.height / 2;
    int left = r.x + unit * 2;
    std::string count = std::to_string(earned);
    int count_width = static_cast<int>(std::ceil(canvas::text_width(big, count)));
    canvas.text(big, kInk, count, left, r.y, left + count_width, r.y + r.height, Align::Left, false);
    std::string of = " / " + std::to_string(total);
    int of_width = static_cast<int>(std::ceil(canvas::text_width(small, of)));
    canvas.text(small, kInkMuted, of, left + count_width, middle - unit / 8, left + count_width + of_width, middle + unit * 3 / 4, Align::Left, false);
    int tiers_left = r.x + r.width - unit;
    float medal_size = unit * 1.4f;
    for (int tier = 3; tier >= 0; tier--) {
        int got = 0;
        int all = 0;
        for (const achievements::State& state : states) {
            if (state.tier == tier) {
                all++;
                got += state.earned;
            }
        }
        std::string text = std::to_string(got) + "/" + std::to_string(all);
        int width = static_cast<int>(std::ceil(canvas::text_width(small, text)));
        canvas.text(small, kInk, text, tiers_left - width, r.y, tiers_left, r.y + r.height, Align::Right, false);
        tiers_left -= width + unit / 4;
        canvas.medal(tiers_left - medal_size / 2, static_cast<float>(middle), medal_size, tier, true);
        tiers_left -= static_cast<int>(medal_size) + unit;
    }
    int bar_left = left + count_width + of_width + unit;
    int bar = std::max(5, unit / 2);
    if (achievements::locked()) {
        Face note = canvas::make_face(FontId::Heavy, unit * 7 / 10);
        std::vector<std::string> lines = canvas::wrap(note, ui::label("achievements.locked"), tiers_left - bar_left, 2);
        int line_height = unit * 9 / 10;
        int top = middle - line_height * static_cast<int>(lines.size()) / 2;
        for (const std::string& line : lines) {
            canvas.text(note, kNew, line, bar_left, top, tiers_left, top + line_height, Align::Left, true);
            top += line_height;
        }
    } else if (tiers_left - bar_left > unit * 3) {
        progress_bar(canvas, bar_left, middle - bar / 2, tiers_left, middle - bar / 2 + bar, total > 0 ? static_cast<double>(earned) / total : 0.0, kGold);
    }
}

constexpr uint32_t kShade = rgba(30, 24, 20, 0xA8);
constexpr uint32_t kDanger = rgba(226, 52, 59);
constexpr uint32_t kDangerHover = rgba(238, 96, 100);

void draw_popup(Canvas& canvas, const Menu& menu, const Layout& frame) {
    int unit = frame.unit;
    float panel_width = static_cast<float>(frame.width - frame.edge);
    float panel_height = static_cast<float>(frame.height - frame.edge);
    canvas.fill_polygon(outline(0.0f, 0.0f, panel_width, panel_height), kShade);
    Rect box = popup_rect(frame);
    int radius = unit;
    canvas.fill_round(box.x + unit / 3, box.y + unit / 3, box.x + box.width + unit / 3, box.y + box.height + unit / 3, radius, kOrange | 0xFF000000u);
    canvas.fill_round(box.x, box.y, box.x + box.width, box.y + box.height, radius, kPanel | 0xFF000000u);
    float cx = box.x + box.width / 2.0f;
    float sign = unit * 1.5f;
    float top = box.y + unit * 1.2f;
    canvas.fill_polygon({{cx, top}, {cx + sign * 1.1f, top + sign * 1.9f}, {cx - sign * 1.1f, top + sign * 1.9f}}, kDanger);
    Face mark = canvas::make_face(FontId::Heavy, static_cast<int>(sign * 1.3f));
    canvas.text(mark, kWhite | 0xFF000000u, "!", static_cast<int>(cx - sign), static_cast<int>(top + sign * 0.45f), static_cast<int>(cx + sign),
                static_cast<int>(top + sign * 1.95f), Align::Center, false);
    Face title = canvas::make_face(FontId::Heavy, unit * 3 / 2, kRowSpacing);
    int y = static_cast<int>(top + sign * 2.2f);
    canvas.text(title, kInk, ui::label("cheats.ask_title"), box.x + unit, y, box.x + box.width - unit, y + unit * 2, Align::Center, true);
    y += unit * 2 + unit / 4;
    Face body = canvas::make_face(FontId::Body, unit * 9 / 10);
    std::string message = std::string(ui::label("cheats.warning")) + " " + ui::label("help.cheats.warning");
    std::vector<std::string> lines = canvas::wrap(body, message, box.width - unit * 3, 3);
    for (const std::string& line : lines) {
        canvas.text(body, kHelpInk, line, box.x + unit, y, box.x + box.width - unit, y + unit * 6 / 5, Align::Center, true);
        y += unit * 6 / 5;
    }
    Face button_face = canvas::make_face(FontId::Heavy, unit * 11 / 10, kTabSpacing);
    const Hover& hover = menu.hover();
    for (int button = 0; button < 2; button++) {
        Rect r = popup_button_rect(frame, button);
        bool selected = menu.selection() == static_cast<size_t>(button);
        bool over = hover.row == button;
        uint32_t fill = button == 0 ? (over ? kDangerHover : kDanger) : (over ? kOrangeHover : kOrange) | 0xFF000000u;
        if (selected) {
            int ring = std::max(3, unit / 5);
            canvas.fill_round(r.x - ring * 2, r.y - ring * 2, r.x + r.width + ring * 2, r.y + r.height + ring * 2, r.height / 2 + ring * 2, kInk | 0xFF000000u);
            canvas.fill_round(r.x - ring, r.y - ring, r.x + r.width + ring, r.y + r.height + ring, r.height / 2 + ring, kPanel | 0xFF000000u);
        }
        canvas.fill_round(r.x, r.y, r.x + r.width, r.y + r.height, r.height / 2, fill);
        canvas.text(button_face, kWhite | 0xFF000000u, ui::label(button == 0 ? "cheats.do.confirm" : "cheats.do.cancel"), r.x, r.y, r.x + r.width, r.y + r.height,
                    Align::Center, true);
    }
}

struct Hint {
    std::vector<std::string> caps;
    const char* word;
};

void key_cap(Canvas& canvas, const Face& face, const std::string& cap, int x, int y, int width, int height) {
    canvas.fill_round(x, y, x + width, y + height, std::max(2, height / 4), kInk);
    float cx = x + width / 2.0f;
    float cy = y + height / 2.0f;
    float half = height * 0.22f;
    if (cap == "up") {
        triangle(canvas, cx, cy, half, 0, kWhite);
    } else if (cap == "down") {
        triangle(canvas, cx, cy, half, 2, kWhite);
    } else if (cap == "left") {
        triangle(canvas, cx, cy, half, -1, kWhite);
    } else if (cap == "right") {
        triangle(canvas, cx, cy, half, 1, kWhite);
    } else if (cap == "pad.cross") {
        canvas.cross(static_cast<int>(cx), static_cast<int>(cy), static_cast<int>(half), std::max(2, height / 10), kWhite);
    } else if (cap == "pad.circle") {
        int r = static_cast<int>(half * 1.1f);
        int line = std::max(2, height / 10);
        canvas.fill_round(static_cast<int>(cx) - r, static_cast<int>(cy) - r, static_cast<int>(cx) + r, static_cast<int>(cy) + r, r, kWhite);
        canvas.fill_round(static_cast<int>(cx) - r + line, static_cast<int>(cy) - r + line, static_cast<int>(cx) + r - line, static_cast<int>(cy) + r - line, r - line, kInk);
    } else {
        canvas.text(face, kWhite, cap, x, y, x + width, y + height, Align::Center, false);
    }
}

int cap_width(const Face& face, const std::string& cap, int height) {
    if (cap == "up" || cap == "down" || cap == "left" || cap == "right" || cap == "pad.cross" || cap == "pad.circle") {
        return height;
    }
    return std::max(height, static_cast<int>(std::ceil(canvas::text_width(face, cap))) + height / 2);
}

std::string pad_cap(int physical, padmap::Family family) {
    bool shapes = family == padmap::Family::PlayStation3 || family == padmap::Family::PlayStation4 || family == padmap::Family::PlayStation5;
    if (shapes && physical == padmap::kSouth) {
        return "pad.cross";
    }
    if (shapes && physical == padmap::kEast) {
        return "pad.circle";
    }
    return control_names::pad_button(physical, family);
}

std::vector<Hint> hints_for(bool pad, bool accepts) {
    if (!pad) {
        std::vector<Hint> hints = {{{"up", "down"}, "hint.choose"}, {{"left", "right"}, "hint.change"}};
        if (accepts) {
            hints.push_back({{ui::label("hint.enter")}, "hint.select"});
        }
        hints.push_back({{"Q", "E"}, "hint.tab"});
        hints.push_back({{ui::label("hint.escape")}, "hint.close"});
        return hints;
    }
    padmap::Family family = gamepad::shown_family();
    bool nintendo = family == padmap::Family::Switch;
    std::vector<Hint> hints = {{{"up", "down"}, "hint.choose"}, {{"left", "right"}, "hint.change"}};
    if (accepts) {
        hints.push_back({{pad_cap(nintendo ? padmap::kEast : padmap::kSouth, family)}, "hint.select"});
    }
    hints.push_back({{pad_cap(padmap::kLeftShoulder, family), pad_cap(padmap::kRightShoulder, family)}, "hint.tab"});
    hints.push_back({{pad_cap(nintendo ? padmap::kSouth : padmap::kEast, family)}, "hint.close"});
    return hints;
}

void draw_hints(Canvas& canvas, const Rect& area, int unit, bool accepts) {
    Face cap_face = canvas::make_face(FontId::Body, unit * 3 / 4);
    Face word_face = canvas::make_face(FontId::Body, unit * 17 / 20, kRowSpacing);
    const std::vector<Hint> hints = touch::in_use() ? std::vector<Hint>{{{}, "hint.tap"}, {{ui::label("hint.back")}, "hint.close"}}
                                                    : hints_for(input::gamepad_in_use(), accepts);
    int cap_height = unit * 6 / 5;
    int inner = std::max(2, unit / 5);
    int after_caps = unit / 3;
    int between = unit + unit / 2;
    int total = 0;
    for (const Hint& hint : hints) {
        for (const std::string& cap : hint.caps) {
            total += cap_width(cap_face, cap, cap_height) + inner;
        }
        total += after_caps - inner + static_cast<int>(std::ceil(canvas::text_width(word_face, ui::label(hint.word)))) + between;
    }
    total -= between;
    int x = area.x + std::max(0, (area.width - total) / 2);
    int y = area.y + (area.height - cap_height) / 2;
    for (const Hint& hint : hints) {
        for (const std::string& cap : hint.caps) {
            int width = cap_width(cap_face, cap, cap_height);
            key_cap(canvas, cap_face, cap, x, y, width, cap_height);
            x += width + inner;
        }
        x += after_caps - inner;
        std::string word = ui::label(hint.word);
        int word_width = static_cast<int>(std::ceil(canvas::text_width(word_face, word)));
        canvas.text(word_face, kInkMuted, word, x, y, x + word_width + 1, y + cap_height, Align::Left, false);
        x += word_width + between;
    }
}

void draw_control(Canvas& canvas, const Menu& menu, const Row& row, bool selected, const Hover& hover, bool hovered, const Rect& control, int unit) {
    Face value_face = canvas::make_face(FontId::Body, unit * 9 / 10, kRowSpacing);
    int cy = control.y + control.height / 2;
    bool over_control = hovered && hover.part != Part::Label && hover.part != Part::None;
    switch (row.kind) {
    case Kind::Info:
        canvas.text(value_face, kInk, row.value, control.x, control.y, control.x + control.width, control.y + control.height, Align::Right, true);
        break;
    case Kind::Toggle: {
        int gap = std::max(2, unit / 3);
        int chip = (control.width - gap) / 2;
        const char* labels[] = {ui::label("menu.yes"), ui::label("menu.no")};
        for (int side = 0; side < 2; side++) {
            int left = control.x + side * (chip + gap);
            bool active = (side == 0) == row.on;
            bool over = over_control && !active && ((side == 0) == (hover.part != Part::Next));
            uint32_t fill = active ? kOrange : over ? kChipHover : kChip;
            canvas.fill_round(left, control.y, left + chip, control.y + control.height, control.height / 2, fill);
            canvas.text(value_face, active ? kWhite : kChipOffInk, labels[side], left + unit / 3, control.y, left + chip - unit / 3, control.y + control.height,
                        Align::Center, true);
        }
        break;
    }
    case Kind::Slider: {
        int left = control.x + unit / 2;
        int right = control.x + control.width - unit * 4;
        int thickness = std::max(4, unit / 3);
        int knob = std::max(5, unit * 11 / 20);
        int fill = left + static_cast<int>(std::lround((right - left) * row.fraction));
        canvas.fill_round(left, cy - thickness / 2, right, cy - thickness / 2 + thickness, thickness / 2, kChip);
        canvas.fill_round(left, cy - thickness / 2, std::max(fill, left + thickness), cy - thickness / 2 + thickness, thickness / 2, kOrange);
        canvas.fill_round(fill - knob, cy - knob, fill + knob, cy + knob, knob, over_control ? kOrangeHover : kOrange);
        canvas.fill_round(fill - knob / 2, cy - knob / 2, fill + knob / 2, cy + knob / 2, knob / 2, kWhite);
        canvas.text(value_face, kInk, row.value, right + unit, control.y, control.x + control.width, control.y + control.height, Align::Right, false);
        break;
    }
    case Kind::Key:
    case Kind::Pad: {
        bool waiting = selected && menu.capturing();
        uint32_t fill = waiting ? kOrange : over_control ? kChipHover : kChip;
        canvas.fill_round(control.x, control.y, control.x + control.width, control.y + control.height, control.height / 2, fill);
        std::string text = waiting ? ui::label(row.kind == Kind::Key ? "menu.press_key" : "menu.press_button") : row.value;
        canvas.text(value_face, waiting ? kWhite : kInk, text, control.x + unit / 2, control.y, control.x + control.width - unit / 2, control.y + control.height,
                    Align::Center, true);
        break;
    }
    case Kind::Button:
        canvas.fill_round(control.x, control.y, control.x + control.width, control.y + control.height, control.height / 2, over_control ? kOrangeHover : kOrange);
        canvas.text(value_face, kWhite, row.value.empty() ? ui::label("menu.reset") : row.value, control.x + unit / 2, control.y, control.x + control.width - unit / 2, control.y + control.height,
                    Align::Center, true);
        break;
    case Kind::Swatches: {
        int count = static_cast<int>(row.swatches.size());
        if (count == 0) {
            break;
        }
        int cell = control.width / count;
        int size = std::min(cell - std::max(2, unit / 4), control.height);
        int ring = std::max(2, unit / 6);
        for (int i = 0; i < count; i++) {
            int left = control.x + i * cell + (cell - size) / 2;
            int top = cy - size / 2;
            bool taken = (row.swatches_taken >> i) & 1u;
            if (i == row.swatch) {
                canvas.fill_round(left - ring, top - ring, left + size + ring, top + size + ring, size / 3 + ring, kOrange);
                canvas.fill_round(left - ring / 2, top - ring / 2, left + size + ring / 2, top + size + ring / 2, size / 3 + ring / 2, kPanel);
            }
            uint32_t fill = i == 0 || taken ? kChip : row.swatches[static_cast<size_t>(i)];
            canvas.fill_round(left, top, left + size, top + size, size / 3, fill);
            if (i == 0) {
                canvas.text(value_face, kInk, "A", left, top, left + size, top + size, Align::Center, false);
            } else if (taken) {
                canvas.cross(left + size / 2, top + size / 2, size / 4, std::max(2, unit / 8), kChipOffInk);
            }
        }
        break;
    }
    case Kind::Choice: {
        float half = unit * 0.42f;
        float arrow = unit * 0.8f;
        bool over_previous = over_control && hover.part == Part::Previous;
        bool over_next = over_control && hover.part == Part::Next;
        triangle(canvas, control.x + arrow, static_cast<float>(cy), half, -1, over_previous ? kOrangeHover : kOrange);
        triangle(canvas, control.x + control.width - arrow, static_cast<float>(cy), half, 1, over_next ? kOrangeHover : kOrange);
        int margin = static_cast<int>(arrow * 2);
        canvas.text(value_face, kInk, row.value, control.x + margin, control.y, control.x + control.width - margin, control.y + control.height, Align::Center, true);
        break;
    }
    }
}

}

Image render(const Menu& menu, int client_height) {
    Image image;
    std::vector<Row> rows = menu.rows();
    Layout frame = layout(client_height, rows.size(), menu.scroll(), menu.visible_rows());
    frame.popup = menu.popup();
    if (frame.width <= 0 || frame.height <= 0 || !canvas::font_ok(FontId::Body)) {
        return image;
    }
    Canvas canvas{frame.width, frame.height, std::vector<uint32_t>(static_cast<size_t>(frame.width) * frame.height, 0)};
    int unit = frame.unit;
    const ui::Text& strings = ui::text();
    const Hover& hover = menu.hover();
    float panel_width = static_cast<float>(frame.width - frame.edge);
    float panel_height = static_cast<float>(frame.height - frame.edge);
    canvas.fill_polygon(outline(static_cast<float>(frame.edge), static_cast<float>(frame.edge), panel_width, panel_height), kOrange);
    canvas.fill_polygon(outline(0.0f, 0.0f, panel_width, panel_height), kPanel);

    Rect close = close_rect(frame);
    Face title_face = canvas::make_face(FontId::Heavy, unit * 3 / 2, kTitleSpacing);
    canvas.text(title_face, kOrange, strings.menu_title, frame.padding, frame.padding, close.x - unit, frame.padding + frame.title_height, Align::Left, true);
    canvas.fill_round(close.x, close.y, close.x + close.width, close.y + close.height, close.width / 2, hover.part == Part::Close ? kOrangeHover : kOrange);
    canvas.cross(close.x + close.width / 2, close.y + close.height / 2, close.width / 5, std::max(2, unit / 7), kWhite);

    Face tab_face = canvas::make_face(FontId::Body, unit, kTabSpacing);
    for (size_t tab = 0; tab < kTabCount; tab++) {
        if (!tab_shown(tab)) {
            continue;
        }
        if (sync_page() && tab != menu.tab()) {
            continue;
        }
        Rect r = tab_rect(frame, sync_page() ? 0 : tab);
        bool active = tab == menu.tab();
        bool over = !active && hover.part == Part::Tab && hover.tab == static_cast<int>(tab);
        float skew = std::tan(12.0f * 3.14159265f / 180.0f) * r.height;
        float left = static_cast<float>(r.x);
        float right = static_cast<float>(r.x + r.width);
        float top = static_cast<float>(r.y);
        float bottom = static_cast<float>(r.y + r.height);
        canvas.fill_polygon({{left + skew, top}, {right, top}, {right - skew, bottom}, {left, bottom}}, active ? kOrange : over ? kChipHover : kChip);
        canvas.text(tab_face, active ? kWhite : kInkMuted, tab_label(tab), r.x + unit / 2, r.y, r.x + r.width - unit / 2, r.y + r.height, Align::Center, true);
    }

    Face label_face = canvas::make_face(FontId::Body, unit, kRowSpacing);
    std::vector<achievements::State> states = menu.tab() == kTabCount - 1 ? achievements::states() : std::vector<achievements::State>{};
    Face note_face = canvas::make_face(FontId::Body, unit * 3 / 4);
    size_t first = frame.scroll;
    size_t last = frame.popup ? first : std::min(rows.size(), first + frame.visible);
    for (size_t index = first; index < last; index++) {
        const Row& row = rows[index];
        size_t visible = index - first;
        Rect r = row_rect(frame, visible);
        Rect control = control_rect(frame, visible);
        bool selected = index == menu.selection();
        bool hovered = hover.row == static_cast<int>(index);
        if (selected || hovered) {
            canvas.fill_round(r.x, r.y + 1, r.x + r.width, r.y + r.height - 1, unit / 3, selected ? kRowSelected : kRowHover);
        }
        if (selected) {
            float cy = r.y + r.height / 2.0f;
            float size = unit * 0.38f;
            canvas.fill_polygon({{r.x + unit * 0.35f, cy - size}, {r.x + unit * 0.35f + size * 1.3f, cy}, {r.x + unit * 0.35f, cy + size}}, kMarker);
        }
        if (index + 1 < last && !selected && index + 1 != menu.selection()) {
            dashes(canvas, r.x + unit / 2, r.x + r.width - unit / 2, r.y + r.height - 1, unit);
        }
        if (row.key.rfind("ach.", 0) == 0) {
            auto state = std::find_if(states.begin(), states.end(), [&](const achievements::State& item) { return "ach." + item.name == row.key; });
            if (state != states.end()) {
                if (selected && state->fresh) {
                    achievements::seen(state->name);
                }
                draw_achievement(canvas, row, *state, r, unit);
                continue;
            }
        }
        int label_left = r.x + unit + unit / 2;
        int label_right = row.kind == Kind::Info && row.value.empty() ? r.x + r.width - unit : control.x - unit / 2;
        if (row.key == "achievements.count") {
            draw_achievement_total(canvas, states, r, unit);
            continue;
        }
        if (!row.live) {
            int note_width = static_cast<int>(std::ceil(canvas::text_width(note_face, std::string(strings.menu_restart))));
            int note_left = std::max(label_left + unit * 4, label_right - note_width);
            canvas.text(note_face, kInkMuted, strings.menu_restart, note_left, r.y, label_right, r.y + r.height, Align::Right, true);
            label_right = note_left - unit / 2;
        }
        canvas.text(label_face, kInk, row.label, label_left, r.y, label_right, r.y + r.height, Align::Left, true);
        draw_control(canvas, menu, row, selected, hover, hovered, control, unit);
    }

    if (rows.size() > frame.visible) {
        Rect area = rows_rect(frame);
        int width = std::max(3, unit / 4);
        int x = area.x + area.width - unit * 3 / 4;
        int top = area.y + unit / 2;
        int height = area.height - unit;
        int thumb = std::max(unit, static_cast<int>(height * frame.visible / rows.size()));
        int offset = static_cast<int>((height - thumb) * static_cast<double>(first) / (rows.size() - frame.visible));
        canvas.fill_round(x, top, x + width, top + height, width / 2, kChip);
        canvas.fill_round(x, top + offset, x + width, top + offset + thumb, width / 2, kOrange);
    }

    Rect help = help_rect(frame);
    canvas.fill(help.x, help.y + unit / 3, help.x + help.width, help.y + unit / 3 + std::max(2, unit / 8), kOrange);
    size_t described = hover.row >= 0 && static_cast<size_t>(hover.row) < rows.size() ? static_cast<size_t>(hover.row) : menu.selection();
    if (described < rows.size()) {
        Face help_face = canvas::make_face(FontId::Body, unit * 17 / 20, 0.02f);
        int line_height = unit * 11 / 10;
        int text_left = help.x + unit + unit / 3;
        int text_top = help.y + unit * 2 / 3;
        triangle(canvas, help.x + unit * 0.4f, text_top + line_height / 2.0f, unit * 0.32f, 1, kOrange);
        std::vector<std::string> lines = canvas::wrap(help_face, rows[described].help, help.x + help.width - text_left, 2);
        for (size_t i = 0; i < lines.size(); i++) {
            int top = text_top + static_cast<int>(i) * line_height;
            canvas.text(help_face, kHelpInk, lines[i], text_left, top, help.x + help.width, top + line_height, Align::Left, true);
        }
    }
    bool accepts = menu.selection() < rows.size() && (rows[menu.selection()].kind == Kind::Key || rows[menu.selection()].kind == Kind::Pad || rows[menu.selection()].kind == Kind::Button);
    draw_hints(canvas, hints_rect(frame), unit, accepts);
    if (frame.popup) {
        draw_popup(canvas, menu, frame);
    }

    image.width = static_cast<uint32_t>(frame.width);
    image.height = static_cast<uint32_t>(frame.height);
    image.pixels = std::move(canvas.pixels);
    return image;
}

Image render_titlebar(int width, int height, const std::string& title, int hover, int pressed, bool maximized, bool focused) {
    Image image;
    if (width <= 0 || height <= 0) {
        return image;
    }
    constexpr uint32_t kBar = 0x161618;
    constexpr uint32_t kCloseHover = 0xE81123;
    constexpr uint32_t kClosePressed = 0xB50E1C;
    constexpr int kButtonCount = 3;
    Canvas canvas{width, height, std::vector<uint32_t>(static_cast<size_t>(width) * height, kBar)};
    int button = height * 46 / 32;
    int stroke = std::max(1, height / 32);
    int half = std::max(4, height * 5 / 32);
    int step = std::max(2, height * 2 / 32);
    int buttons_left = width - button * kButtonCount;
    int margin = height * 12 / 32;
    if (canvas::font_ok(FontId::System)) {
        Face face = make_face(false, std::max(8, height * 13 / 32));
        canvas.text(face, focused ? kText : kMuted, title, margin, 0, std::max(margin, buttons_left - margin), height - stroke, Align::Left, true);
    }
    canvas.fill(0, height - stroke, width, height, kSeparator);
    for (int i = 0; i < kButtonCount; i++) {
        int left = buttons_left + i * button;
        bool close = i == kButtonCount - 1;
        bool over = i == hover;
        if (over) {
            canvas.fill(left, 0, left + button, height - stroke, close ? (pressed == i ? kClosePressed : kCloseHover) : (pressed == i ? kSeparator : kSelected));
        }
        uint32_t color = over && close ? kText : focused ? kText : kMuted;
        int cx = left + button / 2;
        int cy = (height - stroke) / 2;
        if (i == 0) {
            canvas.fill(cx - half, cy, cx + half + 1, cy + stroke, color);
        } else if (i == 1 && !maximized) {
            canvas.fill(cx - half, cy - half, cx + half + 1, cy - half + stroke, color);
            canvas.fill(cx - half, cy + half, cx + half + 1, cy + half + stroke, color);
            canvas.fill(cx - half, cy - half, cx - half + stroke, cy + half + stroke, color);
            canvas.fill(cx + half, cy - half, cx + half + stroke, cy + half + stroke, color);
        } else if (i == 1) {
            canvas.fill(cx - half, cy - half + step, cx + half - step + 1, cy - half + step + stroke, color);
            canvas.fill(cx - half, cy + half, cx + half - step + 1, cy + half + stroke, color);
            canvas.fill(cx - half, cy - half + step, cx - half + stroke, cy + half + stroke, color);
            canvas.fill(cx + half - step, cy - half + step, cx + half - step + stroke, cy + half + stroke, color);
            canvas.fill(cx - half + step, cy - half, cx + half + 1, cy - half + stroke, color);
            canvas.fill(cx + half, cy - half, cx + half + stroke, cy + half - step + stroke, color);
        } else {
            for (int k = -half; k <= half; k++) {
                canvas.fill(cx + k, cy + k, cx + k + stroke, cy + k + stroke, color);
                canvas.fill(cx + k, cy - k, cx + k + stroke, cy - k + stroke, color);
            }
        }
    }
    image.width = static_cast<uint32_t>(width);
    image.height = static_cast<uint32_t>(height);
    image.pixels.resize(canvas.pixels.size());
    for (size_t i = 0; i < canvas.pixels.size(); i++) {
        image.pixels[i] = (canvas.pixels[i] & 0xFFFFFF) | 0xFF000000u;
    }
    return image;
}

}
