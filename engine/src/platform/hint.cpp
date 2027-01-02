#include "wp/hint.h"

#include <algorithm>
#include <chrono>
#include <cmath>
#include <deque>
#include <mutex>
#include <string>
#include <utility>

#include "wp/audio.h"
#include "wp/canvas.h"
#include "wp/coop_sign.h"
#include "wp/menu_art.h"
#include "wp/touch.h"
#include "wp/ui_text.h"
#include "wp/video.h"

namespace wp::hint {

namespace {

using canvas::Align;
using canvas::Canvas;
using canvas::FontId;

constexpr int kTimedSteps = 240;
constexpr int kNoteSteps = 200;
constexpr int kBusySteps = 96;
constexpr int kFadeSteps = 16;
constexpr size_t kMostWaiting = 5;
constexpr double kBusySeconds = 1.2;
constexpr double kMargin = 0.037;
constexpr double kToastSeconds = 6.0;
constexpr double kPlayerSeconds = 4.5;
constexpr double kEnterSeconds = 0.26;
constexpr double kLeaveSeconds = 0.2;
constexpr double kSlide = 46.0;
constexpr double kOvershoot = 1.70158;
constexpr double kSignEnterSeconds = 0.45;
constexpr double kSignLeaveSeconds = 0.3;

constexpr uint32_t kPortraitReady = 0xFFFFFFFF;
constexpr uint32_t kPortraitAway = 0xB0707880;
constexpr uint32_t kPortraitDark = 0xC0202428;

enum class Look { Key, Keys, Textures, Achievement, Player, Players, Scores, Sign };
enum class Motion { Still, Timed, Busy };

using Time = std::chrono::steady_clock::time_point;

struct Entry {
    bool on = false;
    Look look = Look::Key;
    std::vector<std::string> lines;
    std::string button;
    int step = 0;
    int steps = kTimedSteps;
    Motion motion = Motion::Still;
    Time started{};
    double seconds = 0.0;
    int tier = 0;
    uint32_t color = 0;
    int hero = -1;
    bool gone = false;
    bool hovered = false;

    bool operator==(const Entry&) const = default;
};

std::mutex g_mutex;
options::Image g_picture;
bool g_changed = false;
bool g_visible = false;
bool g_leaving = false;
int g_fade = -1;
Time g_entered{};
Time g_left{};
uint64_t g_version = 0;
Entry g_hint;
Entry g_tip;
Entry g_note;
Entry g_sign;
Entry g_players;
std::vector<options::Image> g_portraits;
Entry g_toast;
std::deque<Entry> g_toasts;
Entry g_drawn;
int g_drawn_height = -1;

struct Sheet {
    Canvas canvas;
    float scale;

    int px(double size) const { return static_cast<int>(std::lround(size * scale)); }
};

float scale_for(int client_height) {
    return static_cast<float>(std::max(client_height, 480)) / 1080.0f * (touch::in_use() ? 1.2f : 1.0f);
}

// Room around the shape for its shadow.
constexpr double kAir = 14.0;

Sheet sheet(float scale, int width, int height) {
    Sheet result{{}, scale};
    int air = result.px(kAir);
    result.canvas.width = width + air * 2;
    result.canvas.height = height + air * 2;
    result.canvas.pixels.assign(static_cast<size_t>(result.canvas.width) * result.canvas.height, 0);
    return result;
}

options::Image finished(Sheet& sheet) {
    options::Image image;
    image.width = static_cast<uint32_t>(sheet.canvas.width);
    image.height = static_cast<uint32_t>(sheet.canvas.height);
    image.pixels = std::move(sheet.canvas.pixels);
    return image;
}

int width_of(const canvas::Face& face, const std::string& text) {
    return static_cast<int>(std::ceil(canvas::text_width(face, text)));
}

options::Image render_key(const Entry& entry, float scale) {
    auto px = [&](double size) { return static_cast<int>(std::lround(size * scale)); };
    canvas::Face face = canvas::make_face(FontId::Heavy, px(25));
    int button = entry.button.empty() ? 0 : std::max(px(60), width_of(face, entry.button) + px(36));
    int text = width_of(face, entry.lines[0]);
    int height = px(76);
    int left = px(13);
    int text_left = button ? left + button + px(16) : px(32);
    int width = text_left + text + px(32);
    Sheet sheet = hint::sheet(scale, width, height);
    Canvas& canvas = sheet.canvas;
    int air = px(kAir);
    int radius = height / 2;
    menu_art::panel(canvas, air, air, air + width, air + height, radius, px(4));
    double from = 0.0;
    double to = static_cast<double>(entry.step) / entry.steps;
    if (entry.motion == Motion::Busy) {
        constexpr double kLong = 0.35;
        double head = to * (1.0 + kLong);
        from = std::clamp(head - kLong, 0.0, 1.0);
        to = std::clamp(head, 0.0, 1.0);
    }
    if (entry.motion != Motion::Still && to > from) {
        int border = px(4);
        int inner = width - border * 2;
        int fill_left = static_cast<int>(inner * from);
        int fill_right = static_cast<int>(inner * to);
        Canvas full{width, height, std::vector<uint32_t>(static_cast<size_t>(width) * height, 0)};
        full.fill_round(border, border, width - border, height - border, radius - border, 0xFFFFC77D);
        for (int y = 0; y < height; y++) {
            for (int x = border + fill_left; x < border + fill_right; x++) {
                uint32_t color = full.pixels[static_cast<size_t>(y) * width + x];
                canvas.blend(air + x, air + y, color | 0xFF000000u, color >> 24);
            }
        }
    }
    if (button) {
        int key_height = px(46);
        int top = air + (height - key_height) / 2;
        canvas.fill_round(air + left, top, air + left + button, top + key_height, key_height / 2, menu_art::kOrangeEdge);
        canvas.fill_round(air + left + px(3), top + px(3), air + left + button - px(3), top + key_height - px(3), key_height / 2 - px(3), menu_art::kOrange);
        canvas.text(face, menu_art::kWhite, entry.button, air + left, top, air + left + button, top + key_height, Align::Center, false);
    }
    canvas.text(face, menu_art::kInk, entry.lines[0], air + text_left, air, air + text_left + text + 1, air + height, Align::Left, false);
    return finished(sheet);
}

options::Image render_keys(const Entry& entry, float scale) {
    auto px = [&](double size) { return static_cast<int>(std::lround(size * scale)); };
    constexpr size_t kPerRow = 3;
    canvas::Face face = canvas::make_face(FontId::Heavy, px(21));
    size_t count = entry.lines.size() / 2;
    size_t rows = (count + kPerRow - 1) / kPerRow;
    auto cap_width = [&](size_t i) { return std::max(px(44), width_of(face, entry.lines[i * 2]) + px(24)); };
    int columns[kPerRow] = {};
    for (size_t i = 0; i < count; i++) {
        columns[i % kPerRow] = std::max(columns[i % kPerRow], cap_width(i) + px(10) + width_of(face, entry.lines[i * 2 + 1]) + px(28));
    }
    int width = px(20) + columns[0] + columns[1] + columns[2];
    int line = px(46);
    int height = px(28) + line * static_cast<int>(rows);
    Sheet sheet = hint::sheet(scale, width, height);
    Canvas& canvas = sheet.canvas;
    int air = px(kAir);
    menu_art::panel(canvas, air, air, air + width, air + height, px(22), px(4));
    for (size_t i = 0; i < count; i++) {
        int left = air + px(20);
        for (size_t column = 0; column < i % kPerRow; column++) {
            left += columns[column];
        }
        int top = air + px(14) + line * static_cast<int>(i / kPerRow) + px(4);
        int bottom = top + line - px(8);
        int cap = cap_width(i);
        canvas.fill_round(left, top, left + cap, bottom, px(10), menu_art::kOrangeEdge);
        canvas.fill_round(left + px(2), top + px(2), left + cap - px(2), bottom - px(2), px(8), menu_art::kOrange);
        canvas.text(face, menu_art::kWhite, entry.lines[i * 2], left, top, left + cap, bottom, Align::Center, false);
        canvas.text(face, menu_art::kInk, entry.lines[i * 2 + 1], left + cap + px(10), top, left + columns[i % kPerRow], bottom, Align::Left, false);
    }
    return finished(sheet);
}

options::Image render_textures(const Entry& entry, float scale) {
    auto px = [&](double size) { return static_cast<int>(std::lround(size * scale)); };
    canvas::Face title = canvas::make_face(FontId::Heavy, px(24));
    canvas::Face big = canvas::make_face(FontId::Heavy, px(32));
    canvas::Face small = canvas::make_face(FontId::Body, px(18));
    int width = px(680);
    int picture = px(122);
    int text_left = px(16) + picture + px(20);
    int text_right = width - px(20);
    std::vector<std::string> lines;
    for (size_t i = 1; i < entry.lines.size(); i++) {
        for (const std::string& line : canvas::wrap(small, entry.lines[i], text_right - text_left, 2)) {
            lines.push_back(line);
        }
    }
    lines.resize(std::min<size_t>(lines.size(), 3));
    int content = px(38) + px(28) + px(24) * static_cast<int>(lines.size());
    int height = std::max(picture, content) + px(32);
    Sheet sheet = hint::sheet(scale, width, height);
    Canvas& canvas = sheet.canvas;
    int air = px(kAir);
    menu_art::panel(canvas, air, air, air + width, air + height, px(16), px(4));
    double done = static_cast<double>(entry.step) / entry.steps;
    int picture_left = air + px(16);
    int picture_top = air + (height - picture) / 2;
    if (menu_art::draw_portrait(canvas, picture_left, picture_top, picture, done)) {
        int edge = picture_left + static_cast<int>(std::lround(picture * done));
        if (done > 0.0 && done < 1.0) {
            canvas.fill(edge - px(3), picture_top, edge + px(3), picture_top + picture, 0x50000000);
            canvas.fill(edge - px(2), picture_top, edge + px(2), picture_top + picture, menu_art::kWhite);
        }
    } else {
        canvas.fill_round(picture_left, picture_top, picture_left + picture, picture_top + picture, px(12), menu_art::kOrange);
        canvas.text(canvas::make_face(FontId::Heavy, px(48)), menu_art::kWhite, "HD", picture_left, picture_top, picture_left + picture, picture_top + picture, Align::Center, false);
    }
    int left = air + text_left;
    int right = air + text_right;
    int top = air + (height - content) / 2;
    int percent_width = 0;
    if (entry.step > 0) {
        std::string percent = std::to_string(static_cast<int>(done * 100.0)) + " %";
        percent_width = width_of(big, percent) + px(14);
        canvas.text(big, menu_art::kTitle, percent, left, top, right, top + px(38), Align::Right, false);
    }
    canvas.text(title, menu_art::kInk, entry.lines[0], left, top, right - percent_width, top + px(38), Align::Left, true);
    top += px(42);
    int bar = px(16);
    canvas.fill_round(left, top, right, top + bar, bar / 2, 0xFFE8DCC8);
    int filled = left + static_cast<int>(std::lround((right - left) * done));
    if (filled - left >= bar) {
        canvas.fill_round(left, top, filled, top + bar, bar / 2, menu_art::kOrange);
    }
    top += px(24);
    for (const std::string& line : lines) {
        canvas.text(small, menu_art::kSoft, line, left, top, right, top + px(24), Align::Left, true);
        top += px(24);
    }
    return finished(sheet);
}

// Every achievement has a ticket of the same size, the text adapts to it.
options::Image render_achievement(const Entry& entry, float scale) {
    auto px = [&](double size) { return static_cast<int>(std::lround(size * scale)); };
    int width = px(740);
    int height = px(156);
    Sheet sheet = hint::sheet(scale, width, height);
    Canvas& canvas = sheet.canvas;
    int air = px(kAir);
    menu_art::paper_ticket(canvas, air, air, width, height);
    int star_width = px(92);
    int star_height = px(112);
    int star_left = air + px(54);
    int star_top = air + (height - star_height) / 2;
    if (!menu_art::draw_star(canvas, entry.tier, star_left, star_top, star_width, star_height)) {
        canvas.medal(star_left + star_width / 2.0f, air + height / 2.0f, static_cast<float>(star_width), entry.tier, true);
    }
    int left = star_left + star_width + px(22);
    int right = air + width - px(52);
    canvas::Face small = canvas::make_face(FontId::Heavy, px(16));
    canvas::Face text = canvas::make_face(FontId::Body, px(18));
    std::vector<std::string> lines = canvas::wrap(text, entry.lines[1], right - left, 2);
    int top = air + (height - px(26 + 38) - px(23) * static_cast<int>(lines.size())) / 2;
    int pill = width_of(small, entry.lines[3]) + px(24);
    canvas.fill_round(left, top, left + pill, top + px(25), px(25) / 2, canvas::tier_color(entry.tier));
    canvas.text(small, 0xFF3A1F0B, entry.lines[3], left, top, left + pill, top + px(25), Align::Center, false);
    canvas.text(small, menu_art::kSoft, entry.lines[2], left + pill + px(12), top, right, top + px(25), Align::Left, true);
    top += px(26);
    canvas.text(menu_art::fitted(FontId::Heavy, px(28), entry.lines[0], right - left), 0xFF1E5FD0, entry.lines[0], left, top, right, top + px(38), Align::Left, true);
    top += px(38);
    for (const std::string& line : lines) {
        canvas.text(text, 0xFF7D5C40, line, left, top, right, top + px(23), Align::Left, true);
        top += px(23);
    }
    return finished(sheet);
}

// The color of a player, dark enough to be read on paper.
uint32_t readable(uint32_t color) {
    float r = static_cast<float>(color >> 16 & 0xFF);
    float g = static_cast<float>(color >> 8 & 0xFF);
    float b = static_cast<float>(color & 0xFF);
    float light = r * 0.3f + g * 0.59f + b * 0.11f;
    float keep = std::min(1.0f, 112.0f / std::max(light, 1.0f));
    return 0xFF000000u | static_cast<uint32_t>(r * keep) << 16 | static_cast<uint32_t>(g * keep) << 8 | static_cast<uint32_t>(b * keep);
}

options::Image render_player(const Entry& entry, float scale) {
    auto px = [&](double size) { return static_cast<int>(std::lround(size * scale)); };
    canvas::Face face = canvas::make_face(FontId::Heavy, px(24));
    const std::string& name = entry.lines[0];
    std::string text = entry.lines[1];
    int name_width = name.empty() ? 0 : width_of(face, name) + px(8);
    int icon = entry.hero >= 0 ? px(56) : 0;
    int text_left = icon ? px(16) + icon + px(14) : px(26);
    int text_width = std::min(width_of(face, text), px(720));
    int width = text_left + name_width + text_width + px(26);
    int height = px(80);
    Sheet sheet = hint::sheet(scale, width, height);
    Canvas& canvas = sheet.canvas;
    int air = px(kAir);
    uint32_t edge = name.empty() ? menu_art::kWood : entry.gone ? 0xFF8D99A5 : entry.color | 0xFF000000u;
    menu_art::panel(canvas, air, air, air + width, air + height, px(22), px(4), edge);
    if (icon) {
        constexpr menu_art::Art kHeads[] = {menu_art::Art::Pikachu, menu_art::Art::Oshawott, menu_art::Art::Snivy, menu_art::Art::Tepig};
        int top = air + (height - icon) / 2;
        if (!menu_art::draw(canvas, kHeads[entry.hero % 4], air + px(16), top, icon, icon, entry.gone ? 110 : 255)) {
            canvas.circle(air + px(16) + icon / 2.0f, air + height / 2.0f, icon * 0.4f, edge);
        }
    }
    int left = air + text_left;
    canvas.text(face, entry.gone ? menu_art::kSoft : readable(entry.color), name, left, air, left + name_width, air + height, Align::Left, false);
    canvas.text(face, menu_art::kInk, text, left + name_width, air, left + name_width + text_width + 1, air + height, Align::Left, true);
    return finished(sheet);
}

options::Image render_players(const Entry& entry, int client_height) {
    int size = std::max(28, client_height / 11);
    int border = std::max(2, size / 18);
    int gap = size / 6;
    int count = static_cast<int>(entry.lines[0].size()) / 2;
    int width = count * size + (count - 1) * gap;
    canvas::Canvas canvas{width, size, std::vector<uint32_t>(static_cast<size_t>(width) * size, 0)};
    std::vector<options::Image> portraits;
    {
        std::lock_guard<std::mutex> lock(g_mutex);
        portraits = g_portraits;
    }
    for (int i = 0; i < count; i++) {
        size_t hero = static_cast<size_t>(entry.lines[0][2 * i] - '0');
        bool ready = entry.lines[0][2 * i + 1] == '1';
        int left = i * (size + gap);
        canvas.fill_round(left, 0, left + size, size, size / 4, ready ? kPortraitReady : kPortraitAway);
        canvas.fill_round(left + border, border, left + size - border, size - border, size / 4 - border, kPortraitDark);
        if (hero >= portraits.size()) {
            continue;
        }
        const options::Image& portrait = portraits[hero];
        int inner = size - 2 * border;
        float round = static_cast<float>(size / 4 - border);
        int scale_w = static_cast<int>(portrait.width);
        int scale_h = static_cast<int>(portrait.height);
        for (int y = 0; y < inner; y++) {
            for (int x = 0; x < inner; x++) {
                float corner_x = std::max({round - x - 0.5f, x + 0.5f - (inner - round), 0.0f});
                float corner_y = std::max({round - y - 0.5f, y + 0.5f - (inner - round), 0.0f});
                float inside = std::clamp(round + 0.5f - std::hypot(corner_x, corner_y), 0.0f, 1.0f);
                float at_x = (x + 0.5f) * scale_w / inner - 0.5f;
                float at_y = (y + 0.5f) * scale_h / inner - 0.5f;
                float sum[4] = {};
                for (int corner = 0; corner < 4; corner++) {
                    int px = static_cast<int>(std::floor(at_x)) + (corner & 1);
                    int py = static_cast<int>(std::floor(at_y)) + (corner >> 1);
                    float weight = (1.0f - std::fabs(at_x - px)) * (1.0f - std::fabs(at_y - py));
                    uint32_t color = portrait.pixels[static_cast<size_t>(std::clamp(py, 0, scale_h - 1)) * scale_w + std::clamp(px, 0, scale_w - 1)];
                    float alpha = weight * (color >> 24);
                    sum[0] += alpha;
                    sum[1] += alpha * (color >> 16 & 0xFF);
                    sum[2] += alpha * (color >> 8 & 0xFF);
                    sum[3] += alpha * (color & 0xFF);
                }
                if (sum[0] < 1.0f) {
                    continue;
                }
                uint32_t r = static_cast<uint32_t>(sum[1] / sum[0]);
                uint32_t g = static_cast<uint32_t>(sum[2] / sum[0]);
                uint32_t b = static_cast<uint32_t>(sum[3] / sum[0]);
                if (!ready) {
                    r = g = b = (r * 3 + g * 6 + b) / 10 * 45 / 100;
                }
                canvas.blend(left + border + x, border + y, 0xFF000000u | r << 16 | g << 8 | b, static_cast<unsigned>(std::min(255.0f, sum[0]) * inside));
            }
        }
    }
    options::Image image;
    image.width = static_cast<uint32_t>(width);
    image.height = static_cast<uint32_t>(size);
    image.pixels = std::move(canvas.pixels);
    return image;
}

options::Image render_scores(const Entry& entry, float scale) {
    auto px = [&](double size) { return static_cast<int>(std::lround(size * scale)); };
    canvas::Face title = canvas::make_face(FontId::Heavy, px(24));
    canvas::Face face = canvas::make_face(FontId::Heavy, px(21));
    int line = px(34);
    int width = width_of(title, entry.lines[0]);
    for (size_t i = 1; i + 1 < entry.lines.size(); i += 2) {
        width = std::max(width, width_of(face, entry.lines[i]) + px(36) + width_of(face, entry.lines[i + 1]));
    }
    width += px(48);
    int height = px(36) + line * static_cast<int>(1 + entry.lines.size() / 2);
    Sheet sheet = hint::sheet(scale, width, height);
    Canvas& canvas = sheet.canvas;
    int air = px(kAir);
    menu_art::panel(canvas, air, air, air + width, air + height, px(22), px(4));
    int left = air + px(24);
    int right = air + width - px(24);
    int top = air + px(16);
    canvas.text(title, menu_art::kTitle, entry.lines[0], left, top, right + 1, top + line, Align::Left, false);
    for (size_t i = 1; i + 1 < entry.lines.size(); i += 2) {
        top += line;
        canvas.text(face, menu_art::kInk, entry.lines[i], left, top, right, top + line, Align::Left, false);
        canvas.text(face, menu_art::kInk, entry.lines[i + 1], left, top, right, top + line, Align::Right, false);
    }
    return finished(sheet);
}

options::Image render(const Entry& entry, int client_height) {
    if (!canvas::font_ok(FontId::Heavy) || !canvas::font_ok(FontId::Body) || entry.lines.empty() || client_height <= 0) {
        return {};
    }
    float scale = scale_for(client_height);
    switch (entry.look) {
    case Look::Keys:
        return render_keys(entry, scale);
    case Look::Textures:
        return render_textures(entry, scale);
    case Look::Achievement:
        return render_achievement(entry, scale);
    case Look::Player:
        return render_player(entry, scale);
    case Look::Players:
        return render_players(entry, client_height);
    case Look::Scores:
        return render_scores(entry, scale);
    case Look::Sign:
        return coop_sign::render(client_height, entry.hovered, entry.button, entry.lines[0], entry.lines[1]);
    default:
        return render_key(entry, scale);
    }
}

const Entry& shown() {
    return g_hint.on ? g_hint : g_toast.on ? g_toast : g_sign.on ? g_sign : g_players.on ? g_players : g_note.on ? g_note : g_tip;
}

double seconds_since(Time time) {
    return std::chrono::duration<double>(std::chrono::steady_clock::now() - time).count();
}

// The same notification with other words, so it does not arrive again.
bool continues(const Entry& before, const Entry& now) {
    bool single = now.look == Look::Achievement || now.look == Look::Player;
    return g_visible && !g_leaving && before.look == now.look && (!single || before.started == now.started);
}

void refresh(std::unique_lock<std::mutex>& lock) {
    while (true) {
        Entry wanted = shown();
        if (!wanted.on) {
            if (g_visible && !g_leaving) {
                g_leaving = true;
                g_left = std::chrono::steady_clock::now();
            }
            return;
        }
        int client_width = 0;
        int client_height = 0;
        lock.unlock();
        bool sized = video::client_size(client_width, client_height) && client_height > 0;
        lock.lock();
        if (!sized || (g_visible && !g_leaving && wanted == g_drawn && client_height == g_drawn_height)) {
            return;
        }
        lock.unlock();
        options::Image image = render(wanted, client_height);
        lock.lock();
        if (!(wanted == shown())) {
            continue;
        }
        if (!continues(g_drawn, wanted)) {
            g_entered = std::chrono::steady_clock::now();
        }
        g_picture = std::move(image);
        g_drawn = std::move(wanted);
        g_drawn_height = client_height;
        g_visible = true;
        g_leaving = false;
        g_changed = true;
        return;
    }
}

Entry keys_entry(const std::vector<std::pair<std::string, std::string>>& list) {
    Entry entry;
    entry.on = true;
    entry.look = Look::Keys;
    for (const auto& [key, what] : list) {
        entry.lines.push_back(key);
        entry.lines.push_back(what);
    }
    return entry;
}

int step_of(double progress, int steps) {
    return std::clamp(static_cast<int>(progress * steps), 0, steps);
}

// How much of the way in is done, fast first and then slower.
double arrived() {
    double t = 1.0 - std::clamp(seconds_since(g_entered) / kEnterSeconds, 0.0, 1.0);
    return 1.0 - t * t * t;
}

double leaving() {
    return g_leaving ? std::clamp(seconds_since(g_left) / (g_drawn.look == Look::Sign ? kSignLeaveSeconds : kLeaveSeconds), 0.0, 1.0) : 0.0;
}

void fade() {
    if (!g_visible) {
        return;
    }
    double left = leaving();
    if (left >= 1.0) {
        g_visible = false;
        g_leaving = false;
        g_drawn = Entry{};
        g_fade = -1;
        g_version++;
        return;
    }
    // The sign only moves.
    int level = g_drawn.look == Look::Sign ? kFadeSteps : std::max(1, static_cast<int>(std::lround(arrived() * (1.0 - left) * kFadeSteps)));
    if (level != g_fade || g_changed) {
        g_fade = level;
        g_changed = false;
        g_version++;
    }
}

bool next_toast() {
    bool was = g_toast.on;
    if (g_toast.on && seconds_since(g_toast.started) < g_toast.seconds) {
        return false;
    }
    g_toast = Entry{};
    if (!g_toasts.empty()) {
        g_toast = std::move(g_toasts.front());
        g_toasts.pop_front();
        g_toast.on = true;
        g_toast.started = std::chrono::steady_clock::now();
        if (g_toast.look == Look::Achievement) {
            audio::chime();
        }
    }
    return was || g_toast.on;
}

bool advance(Entry& entry) {
    if (!entry.on || entry.motion == Motion::Still) {
        return false;
    }
    double seconds = seconds_since(entry.started);
    int step = entry.motion == Motion::Timed ? step_of(entry.seconds > 0.0 ? seconds / entry.seconds : 1.0, entry.steps)
                                             : static_cast<int>(std::fmod(seconds, kBusySeconds) / kBusySeconds * entry.steps);
    if (step == entry.step) {
        return false;
    }
    entry.step = step;
    return true;
}

void start(const char* label_key, const std::string& button, Motion motion, double seconds, double elapsed) {
    std::unique_lock<std::mutex> lock(g_mutex);
    std::string label = ui::label(label_key);
    if (!(g_hint.on && g_hint.motion == motion && g_hint.lines.size() == 1 && g_hint.lines[0] == label && g_hint.button == button && g_hint.seconds == seconds)) {
        g_hint = Entry{};
        g_hint.on = true;
        g_hint.lines.assign(1, label);
        g_hint.button = button;
        g_hint.motion = motion;
        g_hint.steps = motion == Motion::Timed ? kTimedSteps : kBusySteps;
        g_hint.seconds = seconds;
        g_hint.started = std::chrono::steady_clock::now() - std::chrono::duration_cast<std::chrono::steady_clock::duration>(std::chrono::duration<double>(elapsed));
    }
    advance(g_hint);
    refresh(lock);
}

void wait_in_line(Entry entry) {
    std::unique_lock<std::mutex> lock(g_mutex);
    if (entry.look == Look::Player) {
        auto players = std::count_if(g_toasts.begin(), g_toasts.end(), [](const Entry& other) { return other.look == Look::Player; });
        if (static_cast<size_t>(players) >= kMostWaiting) {
            g_toasts.erase(std::find_if(g_toasts.begin(), g_toasts.end(), [](const Entry& other) { return other.look == Look::Player; }));
        }
    }
    g_toasts.push_back(std::move(entry));
    if (next_toast()) {
        refresh(lock);
    }
}

Entry achievement(const std::string& title, const std::string& text, int tier, int earned, int total) {
    Entry entry;
    entry.look = Look::Achievement;
    entry.tier = std::clamp(tier, 0, 3);
    entry.seconds = kToastSeconds;
    entry.lines = {title, text, std::string(ui::label("achievements.unlocked")) + " \xC2\xB7 " + std::to_string(earned) + " / " + std::to_string(total),
                   ui::label(("achievements.tier." + std::to_string(entry.tier)).c_str())};
    return entry;
}

Entry player_entry(const std::string& name, const std::string& text, uint32_t color, int hero, bool gone) {
    Entry entry;
    entry.look = Look::Player;
    entry.seconds = kPlayerSeconds;
    entry.lines = {name, text};
    entry.color = color;
    entry.hero = hero;
    entry.gone = gone;
    return entry;
}

Entry textures_entry(const std::vector<std::string>& lines, double progress) {
    Entry entry;
    entry.on = !lines.empty();
    entry.look = Look::Textures;
    entry.lines = lines;
    entry.steps = kNoteSteps;
    entry.step = step_of(progress, kNoteSteps);
    return entry;
}

Entry players_entry(const std::vector<Player>& players) {
    Entry entry;
    entry.on = !players.empty();
    entry.look = Look::Players;
    std::string line;
    for (const Player& player : players) {
        line += static_cast<char>('0' + std::min<uint32_t>(player.hero, 9));
        line += player.ready ? '1' : '0';
    }
    entry.lines = {line};
    return entry;
}

Entry scores_entry(const std::string& title, const std::vector<std::pair<std::string, std::string>>& list) {
    Entry entry;
    entry.on = true;
    entry.look = Look::Scores;
    entry.lines = {title};
    for (const auto& [name, score] : list) {
        entry.lines.push_back(name);
        entry.lines.push_back(score);
    }
    return entry;
}

void clear(Entry& entry) {
    std::unique_lock<std::mutex> lock(g_mutex);
    if (entry.on) {
        entry = Entry{};
        refresh(lock);
    }
}

}

void hold(const char* label_key, const std::string& button, double seconds, double elapsed) {
    start(label_key, button, Motion::Timed, seconds, elapsed);
}

void busy(const char* label_key, const std::string& button) {
    start(label_key, button, Motion::Busy, kBusySeconds, 0.0);
}

void hide() {
    clear(g_hint);
}

void tip(const char* label_key, const std::string& button, bool working) {
    std::unique_lock<std::mutex> lock(g_mutex);
    g_tip = Entry{};
    g_tip.on = true;
    g_tip.lines.assign(1, ui::label(label_key));
    g_tip.button = button;
    g_tip.motion = working ? Motion::Busy : Motion::Still;
    g_tip.steps = kBusySteps;
    g_tip.started = std::chrono::steady_clock::now();
    refresh(lock);
}

void keys(const std::vector<std::pair<std::string, std::string>>& list) {
    std::unique_lock<std::mutex> lock(g_mutex);
    g_tip = keys_entry(list);
    refresh(lock);
}

options::Image keys_preview(const std::vector<std::pair<std::string, std::string>>& list, int client_height) {
    return render(keys_entry(list), client_height);
}

void clear_tip() {
    clear(g_tip);
}

void note(const std::vector<std::string>& lines, double progress) {
    std::unique_lock<std::mutex> lock(g_mutex);
    g_note = textures_entry(lines, progress);
    refresh(lock);
}

void scores(const std::string& title, const std::vector<std::pair<std::string, std::string>>& list) {
    std::unique_lock<std::mutex> lock(g_mutex);
    g_note = scores_entry(title, list);
    refresh(lock);
}

options::Image scores_preview(const std::string& title, const std::vector<std::pair<std::string, std::string>>& list, int client_height) {
    return render(scores_entry(title, list), client_height);
}

void clear_note() {
    clear(g_note);
}

void sign(const std::string& title, const std::string& action, const std::string& pad) {
    std::unique_lock<std::mutex> lock(g_mutex);
    Entry entry;
    entry.on = true;
    entry.look = Look::Sign;
    entry.lines = {title, action};
    entry.button = pad;
    entry.hovered = g_sign.hovered;
    if (!(entry == g_sign)) {
        g_sign = std::move(entry);
        refresh(lock);
    }
}

void hover_sign(bool over) {
    std::unique_lock<std::mutex> lock(g_mutex);
    if (g_sign.on && g_sign.hovered != over) {
        g_sign.hovered = over;
        refresh(lock);
    }
}

void clear_sign() {
    clear(g_sign);
}

void set_portraits(std::vector<options::Image> portraits) {
    std::lock_guard<std::mutex> lock(g_mutex);
    g_portraits = std::move(portraits);
}

void players(const std::vector<Player>& players) {
    std::unique_lock<std::mutex> lock(g_mutex);
    Entry entry = players_entry(players);
    if (entry == g_players || (!entry.on && !g_players.on)) {
        return;
    }
    g_players = std::move(entry);
    refresh(lock);
}

options::Image players_preview(const std::vector<Player>& players, int client_height) {
    return render_players(players_entry(players), client_height);
}

void toast(const std::string& title, const std::string& text, int tier, int earned, int total) {
    wait_in_line(achievement(title, text, tier, earned, total));
}

void player(const std::string& name, const std::string& text, uint32_t color, int hero, bool gone) {
    wait_in_line(player_entry(name, text, color, hero, gone));
}

options::Image toast_preview(const std::string& title, const std::string& text, int tier, int earned, int total, int client_height) {
    return render(achievement(title, text, tier, earned, total), client_height);
}

options::Image player_preview(const std::string& name, const std::string& text, uint32_t color, int hero, bool gone, int client_height) {
    return render(player_entry(name, text, color, hero, gone), client_height);
}

options::Image note_preview(const std::vector<std::string>& lines, double progress, int client_height) {
    return render(textures_entry(lines, progress), client_height);
}

options::Image key_preview(const char* label_key, const std::string& button, double progress, int client_height) {
    Entry entry;
    entry.lines.assign(1, ui::label(label_key));
    entry.button = button;
    entry.motion = progress >= 0.0 ? Motion::Timed : Motion::Still;
    entry.step = step_of(progress, entry.steps);
    return render(entry, client_height);
}

bool take(uint64_t& version, options::Image& image, bool& visible) {
    std::unique_lock<std::mutex> lock(g_mutex);
    bool moved = advance(g_hint);
    moved = advance(g_tip) || moved;
    if (next_toast() || moved) {
        refresh(lock);
    }
    fade();
    if (version == g_version) {
        return false;
    }
    version = g_version;
    visible = g_visible;
    image = g_visible ? g_picture : options::Image{};
    if (g_fade < kFadeSteps) {
        for (uint32_t& pixel : image.pixels) {
            pixel = (pixel & 0x00FFFFFFu) | (pixel >> 24) * static_cast<uint32_t>(g_fade) / kFadeSteps << 24;
        }
    }
    return true;
}

options::Rect place(int client_width, int client_height, int width, int height) {
    options::Rect result;
    if (client_width <= 0 || client_height <= 0 || width <= 0 || height <= 0) {
        return result;
    }
    int air = static_cast<int>(std::lround(kAir * scale_for(client_height)));
    int margin = std::max(0, static_cast<int>(std::lround(std::min(client_width, client_height) * kMargin)) - air);
    double scale = std::min({1.0, static_cast<double>(client_width - margin * 2) / width, static_cast<double>(client_height - margin * 2) / height});
    result.width = std::max(1, static_cast<int>(width * scale));
    result.height = std::max(1, static_cast<int>(height * scale));
    result.x = client_width - margin - result.width;
    result.y = client_height - margin - result.height;
    std::lock_guard<std::mutex> lock(g_mutex);
    if (!g_visible) {
        return result;
    }
    if (g_drawn.look == Look::Sign) {
        double enter = std::clamp(seconds_since(g_entered) / kSignEnterSeconds, 0.0, 1.0) - 1.0;
        double left = leaving();
        double shown = std::min(1.0 + (kOvershoot + 1.0) * enter * enter * enter + kOvershoot * enter * enter, left > 0.0 ? 1.0 - left * left : 2.0);
        result.y = client_height - result.height * 4 / 5 + static_cast<int>(std::lround(result.height * (1.0 - shown)));
        return result;
    }
    int slide = static_cast<int>(std::lround(kSlide * scale_for(client_height) * (1.0 - arrived())));
    if (g_drawn.look == Look::Players) {
        result.x = margin + air - slide;
        return result;
    }
#ifdef __ANDROID__
    if (g_drawn.look == Look::Achievement || g_drawn.look == Look::Player) {
        result.y = margin;
    }
#endif
    result.x += slide;
    return result;
}

bool hit(int x, int y, int client_width, int client_height) {
    int width = 0;
    int height = 0;
    {
        std::lock_guard<std::mutex> lock(g_mutex);
        if (!g_visible || g_leaving || g_drawn.look != Look::Sign) {
            return false;
        }
        width = static_cast<int>(g_picture.width);
        height = static_cast<int>(g_picture.height);
    }
    options::Rect rect = place(client_width, client_height, width, height);
    return rect.width > 0 && x >= rect.x && x < rect.x + rect.width && y >= rect.y && y < rect.y + rect.height;
}

}
