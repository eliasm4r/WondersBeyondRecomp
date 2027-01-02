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
#include "wp/menu_art.h"
#include "wp/touch.h"
#include "wp/ui_text.h"
#include "wp/update_check.h"

namespace wp::options {

namespace {

using canvas::Align;
using canvas::Canvas;
using canvas::Face;
using canvas::FontId;
using namespace menu_art;

constexpr uint32_t kSelected = 0x2C2C30;
constexpr uint32_t kSeparator = 0x3A3A3E;
constexpr uint32_t kText = 0xFFFFFF;
constexpr uint32_t kMuted = 0xA1A1A6;

Face make_face(bool bold, int height) {
    return canvas::make_face(bold ? FontId::SystemBold : FontId::System, height);
}

// Everything here is measured on a picture of 1920 x 1080.
constexpr uint32_t kHoverRow = 0xFFFFF0DC;
constexpr uint32_t kRule = 0xFFECE0CF;
constexpr uint32_t kTrack = 0xFFD9CDBD;
constexpr uint32_t kTabInk = 0xFF6D4C30;
constexpr uint32_t kTitleGroup = 0xFFC05A12;
constexpr uint32_t kHoverOrange = 0xFFFF9A45;
constexpr uint32_t kOnOrange = 0xFFD95F00;
constexpr uint32_t kRed = 0xFFE2343B;
constexpr uint32_t kRedHover = 0xFFEE6064;
constexpr uint32_t kChipOffInk = 0xFF9A928A;
constexpr uint32_t kLockedInk = 0xFF8D7F72;
constexpr uint32_t kGold = 0xFFF6BE3A;
constexpr uint32_t kVeil = 0x0014243D;

void fill_round(Canvas& canvas, const Rect& r, int radius, uint32_t color) {
    canvas.fill_round(r.x, r.y, r.x + r.width, r.y + r.height, radius, color);
}

void write(Canvas& canvas, const Face& face, uint32_t color, const std::string& text, const Rect& r, Align align) {
    canvas.text(face, color, text, r.x, r.y, r.x + r.width, r.y + r.height, align, true);
}

void arrow(Canvas& canvas, float cx, float cy, float half, int direction, uint32_t color) {
    if (direction == 0 || direction == 2) {
        float tip = direction == 0 ? -half * 0.7f : half * 0.7f;
        canvas.fill_polygon({{cx - half, cy - tip}, {cx + half, cy - tip}, {cx, cy + tip}}, color);
    } else {
        float tip = direction > 0 ? half * 0.7f : -half * 0.7f;
        canvas.fill_polygon({{cx - tip, cy - half}, {cx + tip, cy}, {cx - tip, cy + half}}, color);
    }
}

void progress_bar(Canvas& canvas, int left, int top, int right, int bottom, double fraction, uint32_t fill, uint32_t track) {
    int radius = (bottom - top) / 2;
    canvas.fill_round(left, top, right, bottom, radius, track);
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

void draw_achievement(Canvas& canvas, const Layout& frame, const Row& row, const achievements::State& state, const Rect& r, bool selected) {
    auto px = [&](double size) { return frame.px(size); };
    int size = px(52);
    int middle = r.y + r.height / 2;
    canvas.medal(static_cast<float>(r.x + px(16) + size / 2), static_cast<float>(middle), static_cast<float>(size), state.tier, state.earned);
    int left = r.x + px(16) + size + px(16);
    int right = r.x + r.width - px(16);
    int status = px(180);
    Face title = canvas::make_face(FontId::Heavy, px(22.5));
    Face small = canvas::make_face(FontId::Body, px(16.5));
    Face side = canvas::make_face(FontId::Heavy, px(17));
    uint32_t ink = selected ? kWhite : state.earned ? kInk : kLockedInk;
    uint32_t soft = selected ? kWhite : kSoft;
    int text_right = right - status - px(10);
    if (selected) {
        menu_art::outlined(canvas, title, ink, kOrangeEdge, frame.scale * 1.8f, row.label, left, middle - px(30), text_right, middle + px(2), Align::Left);
    } else {
        canvas.text(title, ink, row.label, left, middle - px(30), text_right, middle + px(2), Align::Left, true);
    }
    canvas.text(small, soft, row.help, left, middle + px(3), text_right, middle + px(27), Align::Left, true);
    std::string tier = ui::label(("achievements.tier." + std::to_string(std::clamp(state.tier, 0, 3))).c_str());
    if (state.earned) {
        canvas.text(side, selected ? kWhite : kTitleGroup, tier, right - status, middle - px(28), right, middle, Align::Right, true);
        std::string date = unlock_date(state.unlocked_at);
        std::string when = date.empty() ? row.value : row.value + " " + date;
        canvas.text(small, soft, when, right - status, middle + px(2), right, middle + px(26), Align::Right, true);
        if (state.fresh) {
            float width = canvas::text_width(side, tier);
            canvas.circle(static_cast<float>(right) - width - static_cast<float>(px(14)), static_cast<float>(middle - px(14)), static_cast<float>(px(6)), kRed);
        }
    } else {
        bool counts = state.goal > 1;
        canvas.text(side, soft, counts ? std::to_string(state.progress) + " / " + std::to_string(state.goal) : tier, right - status, middle - px(counts ? 28 : 14), right,
                    middle + px(counts ? 0 : 14), Align::Right, true);
        if (counts) {
            progress_bar(canvas, right - status, middle + px(9), right, middle + px(18), static_cast<double>(state.progress) / state.goal, selected ? kWhite : kOrange,
                         selected ? 0x38000000 : kTrack);
        }
    }
}

void draw_achievement_total(Canvas& canvas, const Layout& frame, const std::vector<achievements::State>& states, const Rect& r) {
    auto px = [&](double size) { return frame.px(size); };
    int earned = static_cast<int>(std::count_if(states.begin(), states.end(), [](const achievements::State& state) { return state.earned; }));
    int total = static_cast<int>(states.size());
    fill_round(canvas, {r.x, r.y + px(4), r.width, r.height - px(12)}, px(14), kWell);
    int middle = r.y + (r.height - px(4)) / 2;
    Face big = canvas::make_face(FontId::Heavy, px(34));
    Face small = canvas::make_face(FontId::Heavy, px(19));
    int left = r.x + px(22);
    std::string count = std::to_string(earned);
    int count_width = static_cast<int>(std::ceil(canvas::text_width(big, count)));
    canvas.text(big, kInk, count, left, middle - px(24), left + count_width, middle + px(24), Align::Left, false);
    std::string of = " / " + std::to_string(total);
    int of_width = static_cast<int>(std::ceil(canvas::text_width(small, of)));
    canvas.text(small, kSoft, of, left + count_width, middle - px(12), left + count_width + of_width, middle + px(22), Align::Left, false);
    int right = r.x + r.width - px(20);
    int medal = px(32);
    for (int tier = 3; tier >= 0; tier--) {
        int got = 0;
        int all = 0;
        for (const achievements::State& state : states) {
            all += state.tier == tier;
            got += state.tier == tier && state.earned;
        }
        std::string text = std::to_string(got) + "/" + std::to_string(all);
        int width = static_cast<int>(std::ceil(canvas::text_width(small, text)));
        canvas.text(small, kInk, text, right - width, middle - px(20), right, middle + px(20), Align::Right, false);
        right -= width + px(6);
        canvas.medal(static_cast<float>(right - medal / 2), static_cast<float>(middle), static_cast<float>(medal), tier, true);
        right -= medal + px(18);
    }
    int bar_left = left + count_width + of_width + px(22);
    if (achievements::locked()) {
        Face note = canvas::make_face(FontId::Heavy, px(15));
        std::vector<std::string> lines = canvas::wrap(note, ui::label("achievements.locked"), right - bar_left, 2);
        int top = middle - px(19) * static_cast<int>(lines.size()) / 2;
        for (const std::string& line : lines) {
            canvas.text(note, kRed, line, bar_left, top, right, top + px(19), Align::Left, true);
            top += px(19);
        }
    } else if (right - bar_left > px(60)) {
        progress_bar(canvas, bar_left, middle - px(6), right, middle + px(6), total > 0 ? static_cast<double>(earned) / total : 0.0, kGold, kTrack);
    }
}

void draw_popup(Canvas& canvas, const Menu& menu, const Layout& frame) {
    auto px = [&](double size) { return frame.px(size); };
    canvas.fill(0, 0, frame.width, frame.height, 0xB014243D);
    Rect box = popup_rect(frame);
    menu_art::panel(canvas, box.x, box.y, box.x + box.width, box.y + box.height, px(22), px(5));
    float cx = box.x + box.width / 2.0f;
    float top = static_cast<float>(box.y + px(30));
    float size = static_cast<float>(px(34));
    canvas.fill_polygon({{cx, top}, {cx + size * 1.15f, top + size * 1.95f}, {cx - size * 1.15f, top + size * 1.95f}}, kRed);
    Face mark = canvas::make_face(FontId::Heavy, px(44));
    canvas.text(mark, kWhite, "!", box.x, static_cast<int>(top + size * 0.5f), box.x + box.width, static_cast<int>(top + size * 1.95f), Align::Center, false);
    int y = static_cast<int>(top + size * 2.1f);
    canvas.text(canvas::make_face(FontId::Heavy, px(34)), kTitle, ui::label("cheats.ask_title"), box.x + px(30), y, box.x + box.width - px(30), y + px(48), Align::Center, true);
    y += px(56);
    Face body = canvas::make_face(FontId::Body, px(21));
    std::string message = std::string(ui::label("cheats.warning")) + " " + ui::label("help.cheats.warning");
    for (const std::string& line : canvas::wrap(body, message, box.width - px(90), 4)) {
        canvas.text(body, kInk, line, box.x + px(30), y, box.x + box.width - px(30), y + px(29), Align::Center, true);
        y += px(29);
    }
    Face face = canvas::make_face(FontId::Heavy, px(24));
    for (int button = 0; button < 2; button++) {
        Rect r = popup_button_rect(frame, button);
        bool over = menu.hover().row == button;
        if (menu.selection() == static_cast<size_t>(button)) {
            canvas.fill_round(r.x - px(9), r.y - px(9), r.x + r.width + px(9), r.y + r.height + px(9), r.height / 2 + px(9), kInk);
            canvas.fill_round(r.x - px(5), r.y - px(5), r.x + r.width + px(5), r.y + r.height + px(5), r.height / 2 + px(5), kPaper);
        }
        fill_round(canvas, r, r.height / 2, button == 0 ? (over ? kRedHover : kRed) : over ? kHoverOrange : kOrange);
        write(canvas, face, kWhite, ui::label(button == 0 ? "cheats.do.confirm" : "cheats.do.cancel"), r, Align::Center);
    }
}

struct Hint {
    std::vector<std::string> caps;
    const char* word;
};

void key_cap(Canvas& canvas, const Face& face, const std::string& cap, int x, int y, int width, int height) {
    int edge = std::max(1, height / 11);
    canvas.fill_round(x, y, x + width, y + height, height / 4, kInk);
    canvas.fill_round(x + edge, y + edge, x + width - edge, y + height - edge, height / 4 - edge, kWhite);
    float cx = x + width / 2.0f;
    float cy = y + height / 2.0f;
    float half = height * 0.22f;
    if (cap == "up" || cap == "down") {
        arrow(canvas, cx, cy, half, cap == "up" ? 0 : 2, kInk);
    } else if (cap == "left" || cap == "right") {
        arrow(canvas, cx, cy, half, cap == "left" ? -1 : 1, kInk);
    } else if (cap == "pad.cross") {
        canvas.cross(static_cast<int>(cx), static_cast<int>(cy), static_cast<int>(half), std::max(2, height / 10), kInk);
    } else if (cap == "pad.circle") {
        canvas.circle(cx, cy, half * 1.15f, kInk);
        canvas.circle(cx, cy, half * 1.15f - std::max(2.0f, height * 0.09f), kWhite);
    } else {
        canvas.text(face, kInk, cap, x, y, x + width, y + height, Align::Center, false);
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

void draw_hints(Canvas& canvas, const Layout& frame, int from, int until, bool accepts) {
    auto px = [&](double size) { return frame.px(size); };
    Face cap_face = canvas::make_face(FontId::Heavy, px(16));
    Face word_face = canvas::make_face(FontId::Body, px(19));
    const std::vector<Hint> hints = touch::in_use() ? std::vector<Hint>{{{}, "hint.tap"}, {{ui::label("hint.back")}, "hint.close"}}
                                                    : hints_for(input::gamepad_in_use(), accepts);
    int height = px(32);
    int x = from;
    int y = frame.foot.y + px(5) + (frame.foot.height - px(5) - height) / 2;
    for (const Hint& hint : hints) {
        std::string word = ui::label(hint.word);
        int word_width = static_cast<int>(std::ceil(canvas::text_width(word_face, word)));
        int total = word_width + px(3);
        for (const std::string& cap : hint.caps) {
            total += cap_width(cap_face, cap, height) + px(6);
        }
        if (x + total > until) {
            break;
        }
        for (const std::string& cap : hint.caps) {
            int width = cap_width(cap_face, cap, height);
            key_cap(canvas, cap_face, cap, x, y, width, height);
            x += width + px(6);
        }
        x += px(3);
        canvas.text(word_face, kTabInk, word, x, y, x + word_width + 1, y + height, Align::Left, false);
        x += word_width + px(28);
    }
}

void draw_control(Canvas& canvas, const Menu& menu, const Layout& frame, const Row& row, bool selected, bool hovered, const Rect& control) {
    auto px = [&](double size) { return frame.px(size); };
    const Hover& hover = menu.hover();
    Face face = canvas::make_face(FontId::Body, px(20.5));
    int middle = control.y + control.height / 2;
    int radius = control.height / 2;
    bool over = hovered && hover.part != Part::Label && hover.part != Part::None;
    uint32_t well = selected ? kPaper : kWell;
    uint32_t on_row = selected ? kWhite : kInk;
    switch (row.kind) {
    case Kind::Info: {
        Rect wide = control;
        wide.x -= px(110);
        wide.width += px(110);
        write(canvas, face, on_row, row.value, wide, Align::Right);
        break;
    }
    case Kind::Toggle: {
        int width = px(78);
        int left = control.x + control.width - width;
        int knob = control.height - px(8);
        uint32_t track = row.on ? (selected ? kWhite : over ? kHoverOrange : kOrange) : (selected ? 0x48000000 : kTrack);
        canvas.fill_round(left, control.y, left + width, control.y + control.height, radius, track);
        int x = row.on ? left + width - px(4) - knob : left + px(4);
        canvas.fill_round(x, control.y + px(4), x + knob, control.y + px(4) + knob, knob / 2, row.on && selected ? kOrange : kWhite);
        break;
    }
    case Kind::Slider: {
        int left = control.x + px(11);
        int right = control.x + control.width - px(90);
        int thickness = std::max(4, px(10));
        int fill = left + static_cast<int>(std::lround((right - left) * row.fraction));
        int top = middle - thickness / 2;
        canvas.fill_round(left, top, right, top + thickness, thickness / 2, selected ? 0x48000000 : kTrack);
        canvas.fill_round(left, top, std::max(fill, left + thickness), top + thickness, thickness / 2, selected ? kWhite : kOrange);
        float knob = static_cast<float>(px(over ? 13 : 12));
        canvas.circle(static_cast<float>(fill), static_cast<float>(middle), knob, selected ? kWhite : kOrange);
        canvas.circle(static_cast<float>(fill), static_cast<float>(middle), knob - static_cast<float>(px(4)), selected ? kOrange : kWhite);
        write(canvas, face, on_row, row.value, {right + px(14), control.y, control.x + control.width - right - px(14), control.height}, Align::Right);
        break;
    }
    case Kind::Key:
    case Kind::Pad: {
        bool waiting = selected && menu.capturing();
        fill_round(canvas, control, radius, waiting ? kOnOrange : well);
        std::string text = waiting ? ui::label(row.kind == Kind::Key ? "menu.press_key" : "menu.press_button") : row.value;
        write(canvas, face, waiting ? kWhite : kInk, text, {control.x + px(12), control.y, control.width - px(24), control.height}, Align::Center);
        break;
    }
    case Kind::Button: {
        fill_round(canvas, control, radius, selected ? kPaper : over ? kHoverOrange : kOrange);
        std::string text = row.value.empty() ? ui::label("menu.reset") : row.value;
        write(canvas, face, selected ? kOnOrange : kWhite, text, {control.x + px(12), control.y, control.width - px(24), control.height}, Align::Center);
        break;
    }
    case Kind::Swatches: {
        int count = static_cast<int>(row.swatches.size());
        if (count == 0) {
            break;
        }
        fill_round(canvas, control, px(10), well);
        int cell = control.width / count;
        int size = std::min(cell - px(6), control.height - px(10));
        int ring = std::max(2, px(3));
        for (int i = 0; i < count; i++) {
            int left = control.x + i * cell + (cell - size) / 2;
            int top = middle - size / 2;
            bool taken = (row.swatches_taken >> i) & 1u;
            if (i == row.swatch) {
                canvas.fill_round(left - ring, top - ring, left + size + ring, top + size + ring, size / 3 + ring, kInk);
            }
            canvas.fill_round(left, top, left + size, top + size, size / 3, i == 0 || taken ? kTrack : row.swatches[static_cast<size_t>(i)] | 0xFF000000u);
            if (i == 0) {
                canvas.text(face, kInk, "A", left, top, left + size, top + size, Align::Center, false);
            } else if (taken) {
                canvas.cross(left + size / 2, top + size / 2, size / 4, std::max(2, px(3)), kChipOffInk);
            }
        }
        break;
    }
    case Kind::Choice: {
        fill_round(canvas, control, radius, well);
        float half = static_cast<float>(px(8));
        arrow(canvas, static_cast<float>(control.x + px(20)), static_cast<float>(middle), half, -1, over && hover.part == Part::Previous ? kOnOrange : kOrange);
        arrow(canvas, static_cast<float>(control.x + control.width - px(20)), static_cast<float>(middle), half, 1, over && hover.part == Part::Next ? kOnOrange : kOrange);
        Face value = canvas::text_width(face, row.value) > static_cast<float>(control.width - px(76)) ? menu_art::fitted(FontId::Body, px(20.5), row.value, control.width - px(76)) : face;
        write(canvas, value, kInk, row.value, {control.x + px(38), control.y, control.width - px(76), control.height}, Align::Center);
        break;
    }
    }
}

void draw_sign(Canvas& canvas, const Layout& frame) {
    auto px = [&](double size) { return frame.px(size); };
    const Rect& sign = frame.sign;
    int top = frame.bar.y + px(6);
    int bottom = top + px(66);
    if (!menu_art::draw(canvas, menu_art::Art::Sign, sign.x, sign.y, sign.width, sign.height)) {
        canvas.fill_round(sign.x + px(4), top, sign.x + sign.width - px(4), bottom, px(12), 0xFF6B3918);
        canvas.fill_round(sign.x + px(4), top, sign.x + sign.width - px(4), bottom - px(6), px(12), 0xFFB98050);
        canvas.fill_round(sign.x + px(18), top + px(11), sign.x + sign.width - px(18), bottom - px(17), px(5), kWhite);
    }
    int width = px(200);
    int left = sign.x + sign.width / 2 - width / 2;
    std::string title = ui::text().menu_title;
    int middle = frame.bar.y + px(33.5);
    menu_art::outlined(canvas, menu_art::fitted(FontId::Heavy, px(27), title, width), 0xFFF0660C, 0xFFFFF2C9, frame.scale * 2.0f, title, left, middle - px(20), left + width,
                       middle + px(20), Align::Center);
}

void draw_bar(Canvas& canvas, const Menu& menu, const Layout& frame) {
    auto px = [&](double size) { return frame.px(size); };
    const Hover& hover = menu.hover();
    canvas.fill(0, frame.bar.y, frame.width, frame.bar.y + frame.bar.height - px(5), kPaper);
    canvas.fill(0, frame.bar.y + frame.bar.height - px(5), frame.width, frame.bar.y + frame.bar.height, kWood);
    Face face = canvas::make_face(FontId::Heavy, frame.tab_text);
    for (size_t tab = 0; tab < kTabCount; tab++) {
        const Rect& r = frame.tabs[tab];
        if (r.width <= 0) {
            continue;
        }
        if (tab == menu.tab() && search_text().empty()) {
            menu_art::orange_ticket(canvas, r.x, r.y, r.width, r.height);
            menu_art::outlined(canvas, face, kWhite, kOrangeEdge, frame.scale * 2.0f, tab_label(tab), r.x, r.y, r.x + r.width, r.y + r.height, Align::Center);
        } else {
            if (hover.part == Part::Tab && hover.tab == static_cast<int>(tab)) {
                fill_round(canvas, {r.x, r.y + px(5), r.width, r.height - px(10)}, px(14), kWell);
            }
            write(canvas, face, kTabInk, tab_label(tab), r, Align::Center);
        }
    }
    const Rect& close = frame.close;
    fill_round(canvas, close, close.width / 2, hover.part == Part::Close ? kRedHover : kRed);
    canvas.cross(close.x + close.width / 2, close.y + close.height / 2, close.width / 5, std::max(2, px(4)), kWhite);
    draw_sign(canvas, frame);
}

void draw_search(Canvas& canvas, const Menu& menu, const Layout& frame) {
    auto px = [&](double size) { return frame.px(size); };
    const Rect& r = frame.search;
    bool active = searching();
    fill_round(canvas, r, r.height / 2, active ? kOrange : menu.hover().part == Part::Search ? kTitleGroup : 0xFFCDB698);
    int edge = std::max(1, px(active ? 3 : 2));
    canvas.fill_round(r.x + edge, r.y + edge, r.x + r.width - edge, r.y + r.height - edge, r.height / 2 - edge, kWhite);
    float cx = static_cast<float>(r.x + px(28));
    float cy = static_cast<float>(r.y + r.height / 2 - px(2));
    float lens = static_cast<float>(px(8));
    float line = std::max(1.5f, frame.scale * 3.0f);
    canvas.fill_polygon({{cx + lens * 0.5f, cy + lens * 0.9f}, {cx + lens * 0.9f, cy + lens * 0.5f}, {cx + lens * 1.9f, cy + lens * 1.5f}, {cx + lens * 1.5f, cy + lens * 1.9f}}, kSoft);
    canvas.circle(cx, cy, lens, kSoft);
    canvas.circle(cx, cy, lens - line, kWhite);
    Face face = canvas::make_face(FontId::Body, px(20));
    bool empty = search_text().empty();
    std::string text = empty && !active ? ui::label("menu.search") : search_text() + (active ? "|" : "");
    canvas.text(face, empty && !active ? kSoft : kInk, text, r.x + px(50), r.y, r.x + r.width - px(60), r.y + r.height, Align::Left, true);
    if (!active && !touch::in_use() && !input::gamepad_in_use()) {
        int height = px(28);
        key_cap(canvas, canvas::make_face(FontId::Heavy, px(15)), "F", r.x + r.width - px(12) - height, r.y + (r.height - height) / 2, height, height);
    }
}

void draw_help(Canvas& canvas, const Menu& menu, const Layout& frame, const std::vector<Row>& rows) {
    auto px = [&](double size) { return frame.px(size); };
    const Hover& hover = menu.hover();
    size_t described = hover.row >= 0 && static_cast<size_t>(hover.row) < rows.size() ? static_cast<size_t>(hover.row) : menu.selection();
    if (described >= rows.size() || rows[described].help.empty() || rows[described].key.rfind("ach.", 0) == 0) {
        return;
    }
    const Row& row = rows[described];
    Face title = canvas::make_face(FontId::Heavy, px(26));
    Face body = canvas::make_face(FontId::Body, px(20.5));
    Face note = canvas::make_face(FontId::Body, px(18));
    int inner = frame.help.width - px(64);
    std::vector<std::string> lines = canvas::wrap(body, row.help, inner, 6);
    std::string extra = !row.live ? ui::text().menu_restart : row.standard ? ui::label("menu.default") : "";
    if (!extra.empty()) {
        extra[0] = static_cast<char>(std::toupper(static_cast<unsigned char>(extra[0])));
    }
    int height = px(22 + 34 + 6) + px(28) * static_cast<int>(lines.size()) + (extra.empty() ? 0 : px(34)) + px(22);
    int bottom = frame.help.y + frame.help.height;
    int top = bottom - height;
    menu_art::panel(canvas, frame.help.x, top, frame.help.x + frame.help.width, bottom, px(18), px(5));
    int left = frame.help.x + px(32);
    int y = top + px(22);
    canvas.text(title, kTitle, row.label, left, y, left + inner, y + px(34), Align::Left, true);
    y += px(40);
    for (const std::string& line : lines) {
        canvas.text(body, kInk, line, left, y, left + inner, y + px(28), Align::Left, true);
        y += px(28);
    }
    if (!extra.empty()) {
        canvas.text(note, kSoft, extra, left, y + px(8), left + inner, y + px(34), Align::Left, true);
    }
}

void draw_rows(Canvas& canvas, const Menu& menu, const Layout& frame, const std::vector<Row>& rows) {
    auto px = [&](double size) { return frame.px(size); };
    const Hover& hover = menu.hover();
    std::vector<achievements::State> states = menu.tab() == kTabCount - 1 ? achievements::states() : std::vector<achievements::State>{};
    Face label_face = canvas::make_face(FontId::Body, px(22.5));
    Face strong_face = canvas::make_face(FontId::Heavy, px(22.5));
    Face title_face = canvas::make_face(FontId::Heavy, px(19));
    if (rows.empty()) {
        Rect r = frame.list;
        r.height = px(90);
        write(canvas, title_face, kSoft, ui::label("menu.search.none"), r, Align::Center);
    }
    for (size_t index = 0; index < rows.size(); index++) {
        const Row& row = rows[index];
        const Rect& r = frame.rows[index];
        if (r.width <= 0) {
            continue;
        }
        const Rect& section = frame.sections[index];
        if (section.width > 0) {
            canvas.text(title_face, kTitleGroup, row.section, section.x + px(14), section.y + px(12), section.x + section.width, section.y + section.height, Align::Left, true);
        }
        Rect control = control_rect(frame, index);
        bool total = row.key == "achievements.count";
        bool selected = index == menu.selection() && !total;
        bool hovered = hover.row == static_cast<int>(index);
        bool next_selected = index + 1 == menu.selection();
        if (selected) {
            menu_art::orange_ticket(canvas, r.x - px(13), r.y - px(3), r.width + px(frame.scrolls ? 20 : 26), r.height + px(6));
        } else if (hovered && !total) {
            fill_round(canvas, {r.x, r.y + px(2), r.width, r.height - px(3)}, px(12), kHoverRow);
        }
        if (!selected && !next_selected && !total && index + 1 < rows.size() && frame.rows[index + 1].width > 0 && rows[index + 1].section.empty()) {
            canvas.fill(r.x + px(4), r.y + r.height - std::max(1, px(2)), r.x + r.width - px(4), r.y + r.height, kRule);
        }
        if (total) {
            draw_achievement_total(canvas, frame, states, r);
            continue;
        }
        auto state = std::find_if(states.begin(), states.end(), [&](const achievements::State& item) { return "ach." + item.name == row.key; });
        if (state != states.end()) {
            if (selected && state->fresh) {
                achievements::seen(state->name);
            }
            draw_achievement(canvas, frame, row, *state, r, selected);
            continue;
        }
        int left = r.x + px(16);
        int right = row.kind == Kind::Toggle ? control.x + control.width - px(96) : control.x - px(12);
        if (row.kind == Kind::Info) {
            Face value = canvas::make_face(FontId::Body, px(20.5));
            int width = std::min(px(382), static_cast<int>(std::ceil(canvas::text_width(value, row.value))));
            right = r.x + r.width - px(16) - width - (width > 0 ? px(16) : 0);
        }
        if (selected) {
            Face face = canvas::text_width(strong_face, row.label) > static_cast<float>(right - left) ? menu_art::fitted(FontId::Heavy, px(22.5), row.label, right - left) : strong_face;
            menu_art::outlined(canvas, face, kWhite, kOrangeEdge, frame.scale * 2.0f, row.label, left, r.y, right, r.y + r.height, Align::Left);
        } else {
            Face face = canvas::text_width(label_face, row.label) > static_cast<float>(right - left) ? menu_art::fitted(FontId::Body, px(22.5), row.label, right - left) : label_face;
            canvas.text(face, kInk, row.label, left, r.y, right, r.y + r.height, Align::Left, true);
        }
        draw_control(canvas, menu, frame, row, selected, hovered, control);
    }
    if (frame.scrolls) {
        auto extent = [&](size_t from, size_t to) {
            int sum = 0;
            for (size_t i = from; i < to; i++) {
                sum += px(rows[i].height) + (rows[i].section.empty() ? 0 : px(44));
            }
            return sum;
        };
        int width = std::max(3, px(6));
        int x = frame.card.x + frame.card.width - px(5) - px(4) - width;
        const Rect& list = frame.list;
        int whole = std::max({1, extent(0, rows.size()), extent(0, menu.scroll()) + list.height});
        int thumb = std::max(px(40), static_cast<int>(static_cast<int64_t>(list.height) * list.height / whole));
        int at = static_cast<int>(static_cast<int64_t>(list.height - thumb) * extent(0, menu.scroll()) / std::max(1, whole - list.height));
        canvas.fill_round(x, list.y, x + width, list.y + list.height, width / 2, kWell);
        canvas.fill_round(x, list.y + at, x + width, list.y + at + thumb, width / 2, kOrange);
    }
}

// Darkens the game on the left, where the menu is.
void draw_veil(Canvas& canvas, const Layout& frame) {
    for (int x = 0; x < frame.width; x++) {
        float at = static_cast<float>(x) / static_cast<float>(frame.width);
        float dark = at < 0.46f ? 0.85f - (0.85f - 0.55f) * at / 0.46f : std::max(0.0f, 0.55f * (0.76f - at) / 0.30f);
        canvas.pixels[static_cast<size_t>(x)] = static_cast<uint32_t>(dark * 255.0f) << 24 | kVeil;
    }
    for (int y = 1; y < frame.height; y++) {
        std::copy_n(canvas.pixels.begin(), frame.width, canvas.pixels.begin() + static_cast<std::ptrdiff_t>(y) * frame.width);
    }
}

}

Image render(const Menu& menu, const Client& client) {
    Image image;
    std::vector<Row> rows = menu.rows();
    Layout frame = layout(client, menu, rows);
    if (frame.width <= 0 || frame.height <= 0 || !canvas::font_ok(FontId::Body)) {
        return image;
    }
    Canvas canvas{frame.width, frame.height, std::vector<uint32_t>(static_cast<size_t>(frame.width) * frame.height, 0)};
    auto px = [&](double size) { return frame.px(size); };
    draw_veil(canvas, frame);
    draw_bar(canvas, menu, frame);
    const Rect& card = frame.card;
    menu_art::panel(canvas, card.x, card.y, card.x + card.width, card.y + card.height, px(18), px(5));
    draw_search(canvas, menu, frame);
    if (!frame.popup) {
        draw_rows(canvas, menu, frame, rows);
        draw_help(canvas, menu, frame, rows);
    }
    const Rect& foot = frame.foot;
    canvas.fill(0, foot.y, frame.width, foot.y + px(5), kWood);
    canvas.fill(0, foot.y + px(5), frame.width, frame.height, kPaper);
    Kind kind = menu.selection() < rows.size() ? rows[menu.selection()].kind : Kind::Info;
    Face small = canvas::make_face(FontId::Body, px(16));
    std::string version = update::version();
    int right = frame.close.x + frame.close.width;
    int version_left = right - static_cast<int>(std::ceil(canvas::text_width(small, version)));
    canvas.text(small, kSoft, version, version_left, foot.y + px(5), right + 1, frame.height, Align::Left, false);
    draw_hints(canvas, frame, card.x, version_left - px(20), kind == Kind::Key || kind == Kind::Pad || kind == Kind::Button || kind == Kind::Toggle);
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
