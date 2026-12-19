#include "wp/hint.h"

#include <algorithm>
#include <array>
#include <chrono>
#include <cmath>
#include <cstdlib>
#include <cstring>
#include <cctype>
#include <deque>
#include <mutex>
#include <string>
#include <utility>

#include "wp/audio.h"
#include "wp/canvas.h"
#include "wp/coop_sign.h"
#include "wp/ui_text.h"
#include "wp/video.h"

namespace wp::hint {

namespace {

constexpr uint32_t kBox = 0x9E080A0E;
constexpr uint32_t kWhite = 0xFFFFFF;
constexpr uint32_t kDim = 0xC8D2DC;
constexpr uint32_t kTrack = 0x50FFFFFF;
constexpr uint32_t kFill = 0xFFFFFFFF;
constexpr int kSteps = 32;
constexpr int kNoteSteps = 200;
constexpr int kTimedSteps = 240;
constexpr int kBusySteps = 96;
constexpr double kBusySeconds = 1.2;
constexpr double kBusyWidth = 0.3;
constexpr double kMargin = 0.04;
constexpr double kToastSeconds = 6.0;
constexpr double kEnterSeconds = 0.55;
constexpr double kLeaveSeconds = 0.35;
constexpr double kOvershoot = 1.70158;
constexpr double kSignEnterSeconds = 0.45;
constexpr double kSignLeaveSeconds = 0.3;

constexpr uint32_t rgba(uint32_t r, uint32_t g, uint32_t b, uint32_t a = 0xFF) {
    return a << 24 | r << 16 | g << 8 | b;
}

constexpr uint32_t kToastBack = rgba(24, 27, 44, 0xF4);
constexpr uint32_t kToastSheen = rgba(255, 255, 255, 0x0A);
constexpr uint32_t kToastTitle = rgba(255, 255, 255);
constexpr uint32_t kToastText = rgba(196, 204, 222);
constexpr uint32_t kSparkle = rgba(255, 236, 170);
constexpr double kPi = 3.14159265358979323846;

enum class Motion { Still, Timed, Busy, Toast, Sign };

struct Entry {
    bool on = false;
    std::vector<std::string> lines;
    int step = 0;
    int steps = kSteps;
    Motion motion = Motion::Still;
    std::chrono::steady_clock::time_point started{};
    double seconds = 0.0;
    int variant = 0;
};

bool operator==(const Entry& a, const Entry& b) {
    return a.on == b.on && a.lines == b.lines && a.step == b.step && a.steps == b.steps && a.motion == b.motion && a.variant == b.variant;
}

std::mutex g_mutex;
options::Image g_image;
bool g_visible = false;
int g_shown_width = 0;
int g_shown_height = 0;
uint64_t g_version = 0;
Entry g_hint;
Entry g_note;
Entry g_sign;
bool g_sign_leaving = false;
std::chrono::steady_clock::time_point g_sign_left{};
Entry g_toast;
std::deque<std::vector<std::string>> g_toasts;
Entry g_drawn;
int g_drawn_height = -1;

options::Image render_toast(const Entry& entry, int client_height) {
    options::Image image;
    if (!canvas::font_ok(canvas::FontId::Heavy) || entry.lines.size() < 3) {
        return image;
    }
    int unit = std::max(12, client_height / 34);
    canvas::Face kicker = canvas::make_face(canvas::FontId::Heavy, unit * 7 / 10, 0.14f);
    canvas::Face title = canvas::make_face(canvas::FontId::Heavy, unit * 23 / 20, 0.02f);
    canvas::Face text = canvas::make_face(canvas::FontId::Body, unit * 17 / 20, 0.01f);
    int pad = unit * 4 / 5;
    int border = std::max(2, unit / 9);
    int coin = unit * 7 / 2;
    int kicker_height = unit;
    int title_height = unit * 3 / 2;
    int text_height = unit * 23 / 20;
    int widest = unit * 17;
    int tier = entry.lines.size() > 4 ? std::atoi(entry.lines[4].c_str()) : 2;
    const std::string detail = entry.lines.size() > 3 ? entry.lines[3] : std::string();
    uint32_t accent = canvas::tier_color(tier);
    std::vector<std::string> lines = canvas::wrap(text, entry.lines[2], widest, 2);
    float measured = std::max(canvas::text_width(kicker, entry.lines[0]) + canvas::text_width(kicker, detail) + unit, canvas::text_width(title, entry.lines[1]));
    for (const std::string& line : lines) {
        measured = std::max(measured, canvas::text_width(text, line));
    }
    int text_width = std::clamp(static_cast<int>(std::ceil(measured)), unit * 12, widest);
    int content = kicker_height + title_height + text_height * static_cast<int>(lines.size());
    int height = std::max(coin, content) + pad * 2;
    int width = pad + coin + pad + text_width + pad * 3 / 2;
    canvas::Canvas canvas{width, height, std::vector<uint32_t>(static_cast<size_t>(width) * height, 0)};
    int radius = unit * 3 / 4;
    canvas.fill_round(0, 0, width, height, radius, accent);
    canvas.fill_round(border, border, width - border, height - border, radius - border, kToastBack);
    canvas.fill_round(border, border, width - border, height / 2, radius - border, kToastSheen);
    float cx = pad + coin / 2.0f;
    float cy = height / 2.0f;
    canvas.circle(cx, cy, coin * 0.5f + unit * 0.3f, (accent & 0x00FFFFFFu) | 0x30000000u);
    canvas.medal(cx, cy, static_cast<float>(coin), tier, true);
    canvas.sparkle(cx + coin * 0.44f, cy - coin * 0.4f, unit * 0.36f, kSparkle);
    canvas.sparkle(cx - coin * 0.47f, cy + coin * 0.3f, unit * 0.24f, kSparkle);
    int left = pad + coin + pad;
    int top = (height - content) / 2;
    canvas.text(kicker, accent, entry.lines[0], left, top, width - pad, top + kicker_height, canvas::Align::Left, true);
    canvas.text(kicker, accent, detail, left, top, width - pad, top + kicker_height, canvas::Align::Right, true);
    top += kicker_height;
    canvas.text(title, kToastTitle, entry.lines[1], left, top, width - pad, top + title_height, canvas::Align::Left, true);
    top += title_height;
    for (const std::string& line : lines) {
        canvas.text(text, kToastText, line, left, top, width - pad, top + text_height, canvas::Align::Left, true);
        top += text_height;
    }
    image.width = static_cast<uint32_t>(width);
    image.height = static_cast<uint32_t>(height);
    image.pixels = std::move(canvas.pixels);
    return image;
}

options::Image render(const Entry& entry, int client_height) {
    if (entry.motion == Motion::Toast) {
        return render_toast(entry, client_height);
    }
    if (entry.motion == Motion::Sign) {
        return coop_sign::render(client_height, (entry.variant & 1) != 0, (entry.variant & 2) != 0, entry.lines[0], entry.lines[1]);
    }
    options::Image image;
    if (!canvas::font_ok(canvas::FontId::Body) || entry.lines.empty()) {
        return image;
    }
    int text_height = std::max(10, client_height / 36);
    canvas::Face face = canvas::make_face(canvas::FontId::Body, text_height);
    int small_text = std::max(9, text_height * 4 / 5);
    canvas::Face small = canvas::make_face(canvas::FontId::Body, small_text);
    int line_height = text_height * 5 / 4;
    int small_height = small_text * 5 / 4;
    int padding = std::max(5, text_height * 3 / 5);
    int bar = std::max(3, text_height / 5);
    int gap = std::max(3, text_height / 3);
    int body = line_height + small_height * static_cast<int>(entry.lines.size() - 1);
    int width = 0;
    for (size_t i = 0; i < entry.lines.size(); i++) {
        width = std::max(width, static_cast<int>(std::ceil(canvas::text_width(i == 0 ? face : small, entry.lines[i]))));
    }
    width += padding * 2;
    int height = padding + body + gap + bar + padding;
    canvas::Canvas canvas{width, height, std::vector<uint32_t>(static_cast<size_t>(width) * height, 0)};
    canvas.fill_round(0, 0, width, height, std::max(3, line_height / 3), kBox);
    int top = padding;
    for (size_t i = 0; i < entry.lines.size(); i++) {
        int next = top + (i == 0 ? line_height : small_height);
        canvas.text(i == 0 ? face : small, i == 0 ? kWhite : kDim, entry.lines[i], padding, top, width - padding, next, canvas::Align::Left, false);
        top = next;
    }
    top += gap;
    canvas.fill_round(padding, top, width - padding, top + bar, bar / 2, kTrack);
    int span = width - padding * 2;
    if (entry.motion == Motion::Busy) {
        double head = static_cast<double>(entry.step) / entry.steps * (1.0 + kBusyWidth);
        int from = padding + static_cast<int>(span * std::clamp(head - kBusyWidth, 0.0, 1.0));
        int to = padding + static_cast<int>(span * std::clamp(head, 0.0, 1.0));
        if (to - from > bar) {
            canvas.fill_round(from, top, to, top + bar, bar / 2, kFill);
        }
    } else {
        int filled = padding + span * entry.step / entry.steps;
        if (filled > padding + bar) {
            canvas.fill_round(padding, top, filled, top + bar, bar / 2, kFill);
        }
    }
    image.width = static_cast<uint32_t>(width);
    image.height = static_cast<uint32_t>(height);
    image.pixels = std::move(canvas.pixels);
    return image;
}

const Entry& shown() {
    return g_hint.on ? g_hint : g_toast.on ? g_toast : g_sign.on ? g_sign : g_note;
}

void refresh(std::unique_lock<std::mutex>& lock) {
    while (true) {
        Entry wanted = shown();
        if (!wanted.on) {
            if (g_visible) {
                g_visible = false;
                g_drawn = Entry{};
                g_version++;
            }
            return;
        }
        int client_width = 0;
        int client_height = 0;
        lock.unlock();
        bool sized = video::client_size(client_width, client_height) && client_height > 0;
        lock.lock();
        if (!sized || (g_visible && wanted == g_drawn && client_height == g_drawn_height)) {
            return;
        }
        lock.unlock();
        options::Image image = render(wanted, client_height);
        lock.lock();
        if (!(wanted == shown())) {
            continue;
        }
        g_shown_width = static_cast<int>(image.width);
        g_shown_height = static_cast<int>(image.height);
        g_image = std::move(image);
        g_drawn = std::move(wanted);
        g_drawn_height = client_height;
        g_visible = true;
        g_version++;
        return;
    }
}

int step_of(double progress, int steps) {
    return std::clamp(static_cast<int>(progress * steps), 0, steps);
}

double age(const Entry& entry) {
    return std::chrono::duration<double>(std::chrono::steady_clock::now() - entry.started).count();
}

bool next_toast() {
    bool was = g_toast.on;
    if (g_toast.on && age(g_toast) < kToastSeconds) {
        return false;
    }
    g_toast = Entry{};
    if (!g_toasts.empty()) {
        g_toast.on = true;
        g_toast.motion = Motion::Toast;
        g_toast.lines = std::move(g_toasts.front());
        g_toast.started = std::chrono::steady_clock::now();
        g_toasts.pop_front();
        audio::chime();
    }
    return was || g_toast.on;
}

bool advance(Entry& entry) {
    if (!entry.on || entry.motion == Motion::Still || entry.motion == Motion::Toast) {
        return false;
    }
    double seconds = std::chrono::duration<double>(std::chrono::steady_clock::now() - entry.started).count();
    int step = entry.motion == Motion::Timed ? step_of(entry.seconds > 0.0 ? seconds / entry.seconds : 1.0, entry.steps)
                                             : static_cast<int>(std::fmod(seconds, kBusySeconds) / kBusySeconds * entry.steps);
    if (step == entry.step) {
        return false;
    }
    entry.step = step;
    return true;
}

void start(const char* label_key, Motion motion, double seconds, double elapsed) {
    std::unique_lock<std::mutex> lock(g_mutex);
    std::string label = ui::label(label_key);
    if (!(g_hint.on && g_hint.motion == motion && g_hint.lines.size() == 1 && g_hint.lines[0] == label && g_hint.seconds == seconds)) {
        g_hint = Entry{};
        g_hint.on = true;
        g_hint.lines.assign(1, label);
        g_hint.motion = motion;
        g_hint.steps = motion == Motion::Timed ? kTimedSteps : kBusySteps;
        g_hint.seconds = seconds;
        g_hint.started = std::chrono::steady_clock::now() - std::chrono::duration_cast<std::chrono::steady_clock::duration>(std::chrono::duration<double>(elapsed));
    }
    advance(g_hint);
    refresh(lock);
}

}

void show(const char* label_key, double progress) {
    std::unique_lock<std::mutex> lock(g_mutex);
    g_hint.on = true;
    g_hint.motion = Motion::Still;
    g_hint.lines.assign(1, ui::label(label_key));
    g_hint.step = step_of(progress, kSteps);
    g_hint.steps = kSteps;
    refresh(lock);
}

void hold(const char* label_key, double seconds, double elapsed) {
    start(label_key, Motion::Timed, seconds, elapsed);
}

void busy(const char* label_key) {
    start(label_key, Motion::Busy, kBusySeconds, 0.0);
}

void hide() {
    std::unique_lock<std::mutex> lock(g_mutex);
    if (!g_hint.on) {
        return;
    }
    g_hint = Entry{};
    refresh(lock);
}

void note(const std::vector<std::string>& lines, double progress) {
    std::unique_lock<std::mutex> lock(g_mutex);
    g_note.on = !lines.empty();
    g_note.lines = lines;
    g_note.step = step_of(progress, kNoteSteps);
    g_note.steps = kNoteSteps;
    refresh(lock);
}

void sign(const std::string& title, const std::string& action, bool pad) {
    std::unique_lock<std::mutex> lock(g_mutex);
    Entry entry;
    entry.on = true;
    entry.lines = {title, action};
    entry.motion = Motion::Sign;
    entry.variant = (g_sign.variant & 1) | (pad ? 2 : 0);
    bool back = g_sign_leaving;
    g_sign_leaving = false;
    if (entry == g_sign && !back) {
        return;
    }
    auto now = std::chrono::steady_clock::now();
    entry.started = !g_sign.on ? now : back ? now - std::chrono::duration_cast<std::chrono::steady_clock::duration>(std::chrono::duration<double>(kSignEnterSeconds * std::max(0.0, 1.0 - std::chrono::duration<double>(now - g_sign_left).count() / kSignLeaveSeconds))) : g_sign.started;
    g_sign = std::move(entry);
    refresh(lock);
}

void hover_sign(bool over) {
    std::unique_lock<std::mutex> lock(g_mutex);
    if (!g_sign.on || ((g_sign.variant & 1) != 0) == over) {
        return;
    }
    g_sign.variant = (g_sign.variant & ~1) | (over ? 1 : 0);
    refresh(lock);
}

void clear_sign() {
    std::unique_lock<std::mutex> lock(g_mutex);
    if (!g_sign.on || g_sign_leaving) {
        return;
    }
    g_sign_leaving = true;
    g_sign_left = std::chrono::steady_clock::now();
}

void clear_note() {
    std::unique_lock<std::mutex> lock(g_mutex);
    if (!g_note.on) {
        return;
    }
    g_note = Entry{};
    refresh(lock);
}

std::vector<std::string> toast_lines(const std::string& title, const std::string& text, int tier, int earned, int total) {
    std::string key = "achievements.tier." + std::to_string(std::clamp(tier, 0, 3));
    std::string detail = ui::label(key.c_str());
    for (char& c : detail) {
        c = static_cast<char>(std::toupper(static_cast<unsigned char>(c)));
    }
    detail += " \xC2\xB7 " +std::to_string(earned) + " / " + std::to_string(total);
    return {ui::label("achievements.unlocked"), title, text, detail, std::to_string(std::clamp(tier, 0, 3))};
}

options::Image toast_preview(const std::string& title, const std::string& text, int tier, int earned, int total, int client_height) {
    Entry entry;
    entry.on = true;
    entry.motion = Motion::Toast;
    entry.lines = toast_lines(title, text, tier, earned, total);
    return render_toast(entry, client_height);
}

void toast(const std::string& title, const std::string& text, int tier, int earned, int total) {
    std::vector<std::string> lines = toast_lines(title, text, tier, earned, total);
    std::unique_lock<std::mutex> lock(g_mutex);
    g_toasts.push_back(std::move(lines));
    if (next_toast()) {
        refresh(lock);
    }
}

bool take(uint64_t& version, options::Image& image, bool& visible) {
    std::unique_lock<std::mutex> lock(g_mutex);
    if (g_sign_leaving && std::chrono::duration<double>(std::chrono::steady_clock::now() - g_sign_left).count() >= kSignLeaveSeconds) {
        g_sign_leaving = false;
        g_sign = Entry{};
        refresh(lock);
    }
    if (advance(g_hint) || next_toast() || (!g_hint.on && !g_toast.on && !g_sign.on && advance(g_note))) {
        refresh(lock);
    }
    if (version == g_version) {
        return false;
    }
    version = g_version;
    visible = g_visible;
    image = std::move(g_image);
    g_image = options::Image{};
    return true;
}

bool hit(int x, int y, int client_width, int client_height) {
    int width = 0;
    int height = 0;
    {
        std::lock_guard<std::mutex> lock(g_mutex);
        if (!g_visible || (g_drawn.motion == Motion::Sign && g_sign_leaving)) {
            return false;
        }
        width = g_shown_width;
        height = g_shown_height;
    }
    options::Rect rect = place(client_width, client_height, width, height);
    return rect.width > 0 && x >= rect.x && x < rect.x + rect.width && y >= rect.y && y < rect.y + rect.height;
}

options::Rect place(int client_width, int client_height, int width, int height) {
    options::Rect result;
    if (client_width <= 0 || client_height <= 0 || width <= 0 || height <= 0) {
        return result;
    }
    int margin = static_cast<int>(std::lround(std::min(client_width, client_height) * kMargin));
    double scale = std::min({1.0, static_cast<double>(client_width - margin * 2) / width, static_cast<double>(client_height - margin * 2) / height});
    result.width = std::max(1, static_cast<int>(width * scale));
    result.height = std::max(1, static_cast<int>(height * scale));
    result.x = client_width - margin - result.width;
    result.y = client_height - margin - result.height;
    std::lock_guard<std::mutex> lock(g_mutex);
    if (g_visible && g_drawn.motion == Motion::Sign) {
        result.y = client_height - result.height * 4 / 5;
        double enter = std::clamp(age(g_sign) / kSignEnterSeconds, 0.0, 1.0) - 1.0;
        double shown = 1.0 + (kOvershoot + 1.0) * enter * enter * enter + kOvershoot * enter * enter;
        if (g_sign_leaving) {
            double leave = std::clamp(std::chrono::duration<double>(std::chrono::steady_clock::now() - g_sign_left).count() / kSignLeaveSeconds, 0.0, 1.0);
            shown = std::min(shown, 1.0 - leave * leave);
        }
        result.y += static_cast<int>(std::lround(result.height * (1.0 - shown)));
    }
    if (g_visible && g_drawn.motion == Motion::Toast) {
#ifdef __ANDROID__
        result.y = margin;
#endif
        double seconds = age(g_drawn);
        double enter = std::clamp(seconds / kEnterSeconds, 0.0, 1.0) - 1.0;
        double shown = 1.0 + (kOvershoot + 1.0) * enter * enter * enter + kOvershoot * enter * enter;
        double leave = std::clamp((seconds - kToastSeconds + kLeaveSeconds) / kLeaveSeconds, 0.0, 1.0);
        double hidden = std::max(1.0 - shown, leave * leave);
        result.x += static_cast<int>(std::lround((result.width + margin) * hidden));
    }
    return result;
}

}
