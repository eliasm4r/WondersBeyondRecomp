#include "wp/ghosts.h"

#include <algorithm>
#include <atomic>
#include <chrono>
#include <cmath>
#include <cstdio>
#include <mutex>
#include <utility>

#include "wp/canvas.h"
#include "wp/chat.h"
#include "wp/disc.h"
#include "wp/online.h"
#include "wp/touch.h"
#include "wp/ui_text.h"

namespace wp::ghosts {

namespace {

constexpr float kEfbWidth = 640.0f;
constexpr float kEfbHeight = 528.0f;
constexpr float kPictureHeight = 456.0f;
constexpr float kNearest = 0.1f;
constexpr uint32_t kBox = 0x9E080A0E;
constexpr uint32_t kWhite = 0xFFFFFF;
constexpr uint32_t kBubble = 0xFFFFFDF8;
constexpr uint32_t kBubbleDots = 0xFF3B3531;
constexpr uint32_t kChosen = 0xD8303A48;
constexpr uint32_t kChosenText = 0xFFE066;
constexpr uint32_t kHintText = 0xB8C0C8;
constexpr uint32_t kField = 0xC0222A36;
constexpr uint32_t kQuickBox = 0xE6101418;
constexpr auto kStale = std::chrono::milliseconds(500);
constexpr auto kToastTime = std::chrono::seconds(5);
constexpr auto kListEvery = std::chrono::milliseconds(250);
constexpr size_t kMostToasts = 5;
constexpr const char* kHeroLabels[] = {"online.hero.0", "online.hero.1", "online.hero.2", "online.hero.3"};

struct Label {
    int left = 0;
    int top = 0;
    int right = 0;
    int bottom = 0;
    int tip_x = 0;
    int tip_y = 0;
    std::string name;
    uint32_t color = kWhite;
    bool waiting = false;
};

struct Line {
    std::string text;
    uint32_t color = kWhite;
    bool operator==(const Line& other) const { return text == other.text && color == other.color; }
};

struct Toast {
    Line line;
    std::chrono::steady_clock::time_point until;
};

struct PanelBox {
    int left = 0;
    int top = 0;
    int right = 0;
    int bottom = 0;
    const std::vector<Line>* lines = nullptr;
};

struct Frozen {
    uint64_t serial = 0;
    View view{};
    std::vector<Marker> markers;
};

constexpr size_t kFrozenFrames = 6;

std::mutex g_mutex;
Frozen g_frozen[kFrozenFrames];
uint64_t g_frozen_serial = 0;
uint64_t g_showing_serial = 0;
float g_showing_fraction = 1.0f;
std::atomic<bool> g_active{false};
Projection g_projection;
bool g_have_projection = false;
View g_view{};
std::vector<Marker> g_markers;
std::chrono::steady_clock::time_point g_updated{};
options::Rect g_picture;
options::Rect g_placed;
bool g_dirty = false;
bool g_shown = false;
uint64_t g_version = 0;
bool g_markers_fresh = false;
std::atomic<bool> g_list_open{false};
std::vector<Toast> g_toasts;
std::vector<Line> g_toast_lines;
std::vector<Line> g_list_lines;
chat::View g_chat;
std::vector<options::Rect> g_chat_rows;
std::chrono::steady_clock::time_point g_list_built{};
online::Problem g_problem_shown = online::Problem::None;
bool g_reconnecting_shown = false;

const char* game_label(const char* key) {
    std::string language = disc::game_language();
    return language.empty() ? ui::label(key) : ui::label(key, ui::language_of(language));
}

std::string zone_text(uint32_t zone) {
    if (zone == 0) {
        return game_label("online.list.away");
    }
    std::string name = disc::field_name(zone);
    if (!name.empty()) {
        return name;
    }
    char digits[16];
    std::snprintf(digits, sizeof digits, "%04u", zone);
    return std::string(game_label("online.list.zone")) + " " + digits;
}

const char* hero_text(uint32_t character) {
    return character < std::size(kHeroLabels) ? game_label(kHeroLabels[character]) : "?";
}

void add_toast(std::string text, uint32_t color) {
    g_toasts.push_back({{std::move(text), color}, std::chrono::steady_clock::now() + kToastTime});
    if (g_toasts.size() > kMostToasts) {
        g_toasts.erase(g_toasts.begin());
    }
}

void read_notices() {
    std::vector<presence::Peer> peers = online::peers();
    auto color_of = [&](const std::string& name) {
        for (const presence::Peer& peer : peers) {
            if (peer.name == name) {
                return online::player_color(peer.id);
            }
        }
        return kWhite;
    };
    for (const online::Notice& notice : online::take_notices()) {
        switch (notice.kind) {
        case online::Notice::Kind::Joined:
            add_toast(notice.name + " " + game_label("online.notice.joined"), color_of(notice.name));
            break;
        case online::Notice::Kind::Left:
            add_toast(notice.name + " " + game_label("online.notice.left"), kWhite);
            break;
        case online::Notice::Kind::Zone:
            add_toast(notice.name + " : " + zone_text(notice.zone), color_of(notice.name));
            break;
        case online::Notice::Kind::Version:
            if (!notice.name.empty()) {
                add_toast(std::string(game_label("online.notice.version")) + " " + notice.name, kWhite);
            }
            break;
        }
    }
    online::Problem problem = online::state() == online::State::Failed ? online::problem() : online::Problem::None;
    if (problem != g_problem_shown) {
        g_problem_shown = problem;
        if (problem == online::Problem::HostLeft) {
            add_toast(game_label("online.state.host_left"), kWhite);
        } else if (problem == online::Problem::Lost) {
            add_toast(game_label("online.state.lost"), kWhite);
        } else if (problem == online::Problem::Version) {
            add_toast(std::string(game_label("online.state.version")) + " (" + online::other_version() + ")", kWhite);
        }
    }
    bool reconnecting = online::reconnecting();
    if (reconnecting != g_reconnecting_shown) {
        g_reconnecting_shown = reconnecting;
        if (reconnecting) {
            add_toast(game_label("online.state.reconnecting"), kWhite);
        }
    }
}

std::vector<Line> build_list() {
    std::vector<Line> lines;
    if (!online::running()) {
        return lines;
    }
    std::string name;
    uint32_t character = 0;
    uint32_t zone = 0;
    online::own_state(name, character, zone);
    lines.push_back({name + " (" + game_label("online.you") + ") - " + hero_text(character) + " - " + zone_text(zone), online::player_color(online::own_id())});
    for (const presence::Peer& peer : online::peers()) {
        std::string ping = peer.ping_ms >= 0 ? std::to_string(peer.ping_ms) + " ms" : "...";
        lines.push_back({peer.name + " - " + hero_text(peer.pose.character) + " - " + zone_text(peer.zone) + " - " + ping, online::player_color(peer.id)});
    }
    return lines;
}

void refresh_panels() {
    read_notices();
    auto now = std::chrono::steady_clock::now();
    g_toasts.erase(std::remove_if(g_toasts.begin(), g_toasts.end(), [&](const Toast& toast) { return toast.until <= now; }), g_toasts.end());
    std::vector<Line> toasts;
    for (const Toast& toast : g_toasts) {
        toasts.push_back(toast.line);
    }
    if (toasts != g_toast_lines) {
        g_toast_lines = std::move(toasts);
        g_dirty = true;
    }
    chat::View chat_view = chat::view();
    bool chat_changed = chat_view.mode != g_chat.mode || chat_view.selected != g_chat.selected || chat_view.typed != g_chat.typed ||
                        chat_view.opacity != g_chat.opacity || chat_view.choices != g_chat.choices || chat_view.placeholder != g_chat.placeholder || chat_view.history.size() != g_chat.history.size();
    for (size_t i = 0; !chat_changed && i < chat_view.history.size(); i++) {
        const chat::Line& a = chat_view.history[i];
        const chat::Line& b = g_chat.history[i];
        chat_changed = a.name != b.name || a.color != b.color || a.text != b.text;
    }
    if (chat_changed) {
        g_chat = std::move(chat_view);
        g_dirty = true;
    }
    if (!g_list_open.load()) {
        if (!g_list_lines.empty()) {
            g_list_lines.clear();
            g_dirty = true;
        }
    } else if (now - g_list_built >= kListEvery) {
        g_list_built = now;
        std::vector<Line> list = build_list();
        if (list != g_list_lines) {
            g_list_lines = std::move(list);
            g_dirty = true;
        }
    }
}

options::Image render(options::Rect& placed, bool show_markers) {
    options::Image image;
    if (g_picture.width <= 0 || g_picture.height <= 0 || !canvas::font_ok(canvas::FontId::Body)) {
        return image;
    }
    int text_height = std::max(10, g_picture.height / 40);
    canvas::Face face = canvas::make_face(canvas::FontId::Body, text_height);
    int padding = std::max(3, text_height / 2);
    int box_height = text_height * 5 / 4 + padding;
    int tip = std::max(3, text_height / 2);
    int bubble_width = text_height * 5 / 2;
    int bubble_height = text_height * 9 / 4;
    std::vector<Label> labels;
    int left = g_picture.x + g_picture.width;
    int top = g_picture.y + g_picture.height;
    int right = g_picture.x;
    int bottom = g_picture.y;
    static const std::vector<Marker> kNoMarkers;
    const Frozen* now = nullptr;
    const Frozen* before = nullptr;
    for (const Frozen& frozen : g_frozen) {
        if (g_showing_serial != 0 && frozen.serial == g_showing_serial) {
            now = &frozen;
        } else if (g_showing_serial > 1 && frozen.serial == g_showing_serial - 1) {
            before = &frozen;
        }
    }
    const View& view = now ? now->view : g_view;
    for (const Marker& marker : show_markers && g_have_projection ? (now ? now->markers : g_markers) : kNoMarkers) {
        float u = 0.0f;
        float v = 0.0f;
        if (!to_picture(g_projection, view, marker.position, u, v)) {
            continue;
        }
        if (before && g_showing_fraction < 1.0f) {
            auto earlier = std::find_if(before->markers.begin(), before->markers.end(), [&](const Marker& other) { return other.name == marker.name; });
            float earlier_u = 0.0f;
            float earlier_v = 0.0f;
            if (earlier != before->markers.end() && to_picture(g_projection, before->view, earlier->position, earlier_u, earlier_v)) {
                u = earlier_u + (u - earlier_u) * g_showing_fraction;
                v = earlier_v + (v - earlier_v) * g_showing_fraction;
            }
        }
        int width = std::min(g_picture.width, static_cast<int>(std::ceil(canvas::text_width(face, marker.name))) + padding * 2);
        int tip_x = g_picture.x + static_cast<int>(u * g_picture.width);
        int tip_y = g_picture.y + static_cast<int>(v * g_picture.height);
        tip_y = std::clamp(tip_y, g_picture.y + box_height + tip, std::max(g_picture.y + box_height + tip, g_picture.y + g_picture.height));
        Label label;
        label.left = std::clamp(tip_x - width / 2, g_picture.x, g_picture.x + g_picture.width - width);
        label.right = label.left + width;
        label.bottom = tip_y - tip;
        label.top = label.bottom - box_height;
        label.tip_x = tip_x;
        label.tip_y = tip_y;
        label.name = marker.name;
        label.color = marker.color;
        label.waiting = marker.waiting;
        left = std::min({left, label.left, label.tip_x - bubble_width / 2});
        top = std::min(top, label.top - (marker.waiting ? bubble_height : 0));
        right = std::max({right, label.right, label.tip_x + bubble_width / 2});
        bottom = std::max(bottom, tip_y);
        labels.push_back(std::move(label));
    }
    std::vector<PanelBox> panels;
    int margin = std::max(6, text_height);
    auto add_panel = [&](const std::vector<Line>& lines, bool centered) {
        if (lines.empty()) {
            return;
        }
        int widest = 0;
        for (const Line& line : lines) {
            widest = std::max(widest, static_cast<int>(std::ceil(canvas::text_width(face, line.text))));
        }
        int panel_width = std::min(g_picture.width, widest + padding * 2);
        PanelBox panel;
        panel.left = centered ? g_picture.x + (g_picture.width - panel_width) / 2 : g_picture.x + std::min(margin, g_picture.width - panel_width);
        panel.top = g_picture.y + margin;
        panel.right = panel.left + panel_width;
        panel.bottom = std::min(panel.top + box_height * static_cast<int>(lines.size()), g_picture.y + g_picture.height);
        panel.lines = &lines;
        left = std::min(left, panel.left);
        top = std::min(top, panel.top);
        right = std::max(right, panel.right);
        bottom = std::max(bottom, panel.bottom);
        panels.push_back(panel);
    };
    add_panel(g_toast_lines, false);
    add_panel(g_list_lines, true);
    struct ChatRow {
        std::string prefix;
        uint32_t prefix_color = kWhite;
        std::string text;
    };
    std::vector<ChatRow> chat_rows;
    bool chat_open = g_chat.mode != chat::Mode::Closed;
    bool chat_shown = g_chat.opacity > 0 && (!g_chat.history.empty() || chat_open);
    int chat_left = 0;
    int chat_top = 0;
    int chat_right = 0;
    int chat_bottom = 0;
    int quick_left = 0;
    int quick_top = 0;
    int quick_right = 0;
    int quick_bottom = 0;
    int chat_width = std::min(g_picture.width - margin * 2, std::max(text_height * 22, g_picture.width * 2 / 5));
    if (chat_shown && chat_width > padding * 4) {
        int inner = chat_width - padding * 2;
        for (const chat::Line& entry : g_chat.history) {
            std::string prefix = entry.name + " : ";
            std::vector<std::string> wrapped = canvas::wrap(face, prefix + entry.text, inner, 3);
            for (size_t i = 0; i < wrapped.size(); i++) {
                ChatRow row;
                if (i == 0 && wrapped[0].compare(0, prefix.size(), prefix) == 0) {
                    row.prefix = prefix;
                    row.prefix_color = entry.color;
                    row.text = wrapped[0].substr(prefix.size());
                } else {
                    row.text = wrapped[i];
                }
                chat_rows.push_back(std::move(row));
            }
        }
        int chat_height = box_height * static_cast<int>(chat_rows.size()) + padding + (chat_open ? box_height + padding / 2 : 0);
        bool on_top = chat_open && touch::in_use();
        chat_left = on_top ? g_picture.x + (g_picture.width - chat_width) / 2 : g_picture.x + margin;
        chat_right = chat_left + chat_width;
        chat_top = on_top ? g_picture.y + margin : std::max(g_picture.y, g_picture.y + g_picture.height - margin - chat_height);
        chat_bottom = std::min(g_picture.y + g_picture.height, chat_top + chat_height);
        left = std::min(left, chat_left);
        top = std::min(top, chat_top);
        right = std::max(right, chat_right);
        bottom = std::max(bottom, chat_bottom);
        if (!g_chat.choices.empty()) {
            int widest = 0;
            for (const std::string& choice : g_chat.choices) {
                widest = std::max(widest, static_cast<int>(std::ceil(canvas::text_width(face, choice))));
            }
            int quick_width = std::min(chat_width, widest + padding * 3);
            int quick_height = box_height * static_cast<int>(g_chat.choices.size()) + padding;
            quick_right = chat_right;
            quick_left = quick_right - quick_width;
            if (on_top) {
                quick_top = chat_bottom + padding / 2;
                quick_bottom = std::min(g_picture.y + g_picture.height, quick_top + quick_height);
            } else {
                quick_bottom = chat_top - padding / 2;
                quick_top = std::max(g_picture.y, quick_bottom - quick_height);
            }
            left = std::min(left, quick_left);
            top = std::min(top, quick_top);
            right = std::max(right, quick_right);
            bottom = std::max(bottom, quick_bottom);
        }
    } else {
        chat_shown = false;
    }
    g_chat_rows.clear();
    if ((labels.empty() && panels.empty() && !chat_shown) || right <= left || bottom <= top) {
        return image;
    }
    int width = right - left;
    int height = bottom - top;
    canvas::Canvas canvas{width, height, std::vector<uint32_t>(static_cast<size_t>(width) * height, 0)};
    for (const Label& label : labels) {
        int box_left = label.left - left;
        int box_right = label.right - left;
        int box_top = label.top - top;
        int box_bottom = label.bottom - top;
        if (label.waiting) {
            int middle = label.tip_x - left;
            int end = label.name.empty() ? label.tip_y - top : box_top;
            int low = end - tip;
            int high = end - bubble_height;
            canvas.fill_round(middle - bubble_width / 2, high, middle + bubble_width / 2, low, (low - high) / 2, kBubble);
            float point = static_cast<float>(middle);
            canvas.fill_polygon({{point - tip, static_cast<float>(low - 1)}, {point + tip, static_cast<float>(low - 1)}, {point, static_cast<float>(end)}}, kBubble);
            for (int i = -1; i <= 1; i++) {
                canvas.circle(point + i * text_height * 0.6f, (low + high) * 0.5f, text_height * 0.19f, kBubbleDots);
            }
        }
        if (label.name.empty()) {
            continue;
        }
        float x = static_cast<float>(std::clamp(label.tip_x - left, box_left + tip, std::max(box_left + tip, box_right - tip)));
        canvas.fill_round(box_left, box_top, box_right, box_bottom, std::max(3, box_height / 3), kBox);
        canvas.fill_polygon({{x - tip, static_cast<float>(box_bottom)}, {x + tip, static_cast<float>(box_bottom)}, {x, static_cast<float>(label.tip_y - top)}}, kBox);
        canvas.text(face, label.color, label.name, box_left + padding, box_top, box_right - padding, box_bottom, canvas::Align::Center, true);
    }
    for (const PanelBox& panel : panels) {
        canvas.fill_round(panel.left - left, panel.top - top, panel.right - left, panel.bottom - top, std::max(3, box_height / 3), kBox);
        int y = panel.top - top;
        for (const Line& line : *panel.lines) {
            if (y + box_height > panel.bottom - top) {
                break;
            }
            canvas.text(face, line.color, line.text, panel.left - left + padding, y, panel.right - left - padding, y + box_height, canvas::Align::Left, true);
            y += box_height;
        }
    }
    if (chat_shown) {
        auto keep_row = [&](int index, int row_left, int row_top, int row_right, int row_bottom) {
            if (g_chat_rows.size() <= static_cast<size_t>(index)) {
                g_chat_rows.resize(static_cast<size_t>(index) + 1);
            }
            g_chat_rows[static_cast<size_t>(index)] = options::Rect{row_left + left, row_top + top, row_right - row_left, row_bottom - row_top};
        };
        int x0 = chat_left - left;
        int x1 = chat_right - left;
        int y0 = chat_top - top;
        int y1 = chat_bottom - top;
        canvas.fill_round(x0, y0, x1, y1, std::max(3, box_height / 3), kBox);
        int y = y0 + padding / 2;
        for (const ChatRow& row : chat_rows) {
            if (y + box_height > y1) {
                break;
            }
            int x = x0 + padding;
            if (!row.prefix.empty()) {
                canvas.text(face, row.prefix_color, row.prefix, x, y, x1 - padding, y + box_height, canvas::Align::Left, true);
                x += static_cast<int>(std::ceil(canvas::text_width(face, row.prefix)));
            }
            canvas.text(face, kWhite, row.text, std::min(x, x1 - padding), y, x1 - padding, y + box_height, canvas::Align::Left, true);
            y += box_height;
        }
        if (chat_open) {
            int field_top = y1 - padding / 2 - box_height;
            int field_bottom = y1 - padding / 2;
            int button_right = x1 - padding / 2;
            int button_left = button_right - box_height * 3 / 2;
            int field_left = x0 + padding / 2;
            int field_right = button_left - padding / 2;
            int round = std::max(2, box_height / 4);
            canvas.fill_round(field_left, field_top, field_right, field_bottom, round, kField);
            bool quick = g_chat.mode == chat::Mode::Quick;
            canvas.fill_round(button_left, field_top, button_right, field_bottom, round, quick ? kChosen : kField);
            uint32_t dots = quick ? kChosenText : kWhite;
            int dot = std::max(2, text_height / 6);
            int middle = (button_left + button_right) / 2;
            int gap = dot * 3;
            for (int i = -1; i <= 1; i++) {
                canvas.circle(static_cast<float>(middle + i * gap), (field_top + field_bottom) * 0.5f, dot * 0.6f, (0xFFu << 24) | dots);
            }
            int text_left = field_left + padding / 2;
            int text_right = field_right - padding / 2;
            if (g_chat.typed.empty()) {
                canvas.text(face, kHintText, g_chat.placeholder, text_left, field_top, text_right, field_bottom, canvas::Align::Left, true);
            } else {
                std::string typed = g_chat.typed + "_";
                while (!typed.empty() && canvas::text_width(face, typed) > text_right - text_left) {
                    size_t cut = 1;
                    while (cut < typed.size() && (static_cast<unsigned char>(typed[cut]) & 0xC0) == 0x80) {
                        cut++;
                    }
                    typed.erase(0, cut);
                }
                canvas.text(face, kWhite, typed, text_left, field_top, text_right, field_bottom, canvas::Align::Left, true);
            }
            keep_row(chat::kInputRow, field_left, field_top, field_right, field_bottom);
            keep_row(chat::kButtonRow, button_left, field_top, button_right, field_bottom);
        }
        if (!g_chat.choices.empty() && quick_bottom > quick_top) {
            int q0 = quick_left - left;
            int q1 = quick_right - left;
            int qt = quick_top - top;
            int qb = quick_bottom - top;
            canvas.fill_round(q0, qt, q1, qb, std::max(3, box_height / 3), kQuickBox);
            int row_top = qt + padding / 2;
            for (size_t i = 0; i < g_chat.choices.size(); i++) {
                if (row_top + box_height > qb) {
                    break;
                }
                bool chosen = i == g_chat.selected;
                if (chosen) {
                    canvas.fill_round(q0 + padding / 2, row_top, q1 - padding / 2, row_top + box_height, std::max(2, box_height / 4), kChosen);
                }
                canvas.text(face, chosen ? kChosenText : kWhite, g_chat.choices[i], q0 + padding, row_top, q1 - padding, row_top + box_height, canvas::Align::Left, true);
                keep_row(static_cast<int>(i), q0, row_top, q1, row_top + box_height);
                row_top += box_height;
            }
        }
        if (g_chat.opacity < chat::kOpaque) {
            for (int py = std::max(0, y0); py < std::min(height, y1); py++) {
                for (int px = std::max(0, x0); px < std::min(width, x1); px++) {
                    uint32_t& pixel = canvas.pixels[static_cast<size_t>(py) * width + px];
                    uint32_t alpha = (pixel >> 24) * g_chat.opacity / chat::kOpaque;
                    pixel = (alpha << 24) | (pixel & 0xFFFFFF);
                }
            }
        }
    }
    image.width = static_cast<uint32_t>(width);
    image.height = static_cast<uint32_t>(height);
    image.pixels = std::move(canvas.pixels);
    placed = options::Rect{left, top, width, height};
    return image;
}

}

bool to_picture(const Projection& p, const View& view, const std::array<float, 3>& point, float& u, float& v) {
    float eye_x = view[0] * point[0] + view[1] * point[1] + view[2] * point[2] + view[3];
    float eye_y = view[4] * point[0] + view[5] * point[1] + view[6] * point[2] + view[7];
    float eye_z = view[8] * point[0] + view[9] * point[1] + view[10] * point[2] + view[11];
    if (eye_z > -kNearest) {
        return false;
    }
    float x = (p.a * eye_x + p.b * eye_z) / -eye_z * p.x_scale + p.x_offset;
    float y = (p.c * eye_y + p.d * eye_z) / -eye_z * p.y_scale + p.y_offset;
    float efb_x = (x + 1.0f) * 0.5f * kEfbWidth;
    float efb_y = (1.0f - y) * 0.5f * kEfbHeight;
    u = (efb_x + p.margin_x) / (kEfbWidth + 2.0f * p.margin_x);
    v = (efb_y + p.margin_y) / (kPictureHeight + 2.0f * p.margin_y);
    return std::isfinite(u) && std::isfinite(v) && u >= 0.0f && u <= 1.0f && v >= 0.0f && v <= 1.0f;
}

bool active() {
    return g_active.load(std::memory_order_relaxed);
}

void set_projection(const Projection& projection) {
    std::lock_guard<std::mutex> lock(g_mutex);
    g_projection = projection;
    g_have_projection = true;
}

void set_view(const View& view, std::vector<Marker> markers) {
    std::lock_guard<std::mutex> lock(g_mutex);
    g_view = view;
    g_markers = std::move(markers);
    g_updated = std::chrono::steady_clock::now();
    g_dirty = true;
    g_active.store(true, std::memory_order_relaxed);
}

void set_picture(const options::Rect& picture) {
    std::lock_guard<std::mutex> lock(g_mutex);
    if (picture.x != g_picture.x || picture.y != g_picture.y || picture.width != g_picture.width || picture.height != g_picture.height) {
        g_picture = picture;
        g_dirty = true;
    }
}

bool take(uint64_t& version, options::Image& image, bool& visible) {
    std::lock_guard<std::mutex> lock(g_mutex);
    refresh_panels();
    bool fresh = !g_markers.empty() && std::chrono::steady_clock::now() - g_updated < kStale;
    if (fresh != g_markers_fresh) {
        g_markers_fresh = fresh;
        g_dirty = true;
    }
    bool live = fresh || !g_toast_lines.empty() || !g_list_lines.empty() || (g_chat.opacity > 0 && (!g_chat.history.empty() || g_chat.mode != chat::Mode::Closed));
    if (!live) {
        g_dirty = false;
        if (g_shown) {
            g_shown = false;
            g_version++;
        }
    } else if (g_dirty) {
        g_dirty = false;
        options::Rect placed;
        options::Image drawn = render(placed, fresh);
        bool shown = !drawn.pixels.empty();
        if (shown || g_shown) {
            g_shown = shown;
            g_placed = placed;
            image = std::move(drawn);
            g_version++;
        }
    }
    if (version == g_version) {
        return false;
    }
    version = g_version;
    visible = g_shown;
    return true;
}

uint64_t freeze() {
    std::lock_guard<std::mutex> lock(g_mutex);
    Frozen& slot = g_frozen[++g_frozen_serial % kFrozenFrames];
    slot.serial = g_frozen_serial;
    slot.view = g_view;
    slot.markers = g_markers;
    return g_frozen_serial;
}

void showing(uint64_t serial, float fraction) {
    std::lock_guard<std::mutex> lock(g_mutex);
    if (serial == g_showing_serial && fraction == g_showing_fraction) {
        return;
    }
    g_showing_serial = serial;
    g_showing_fraction = fraction;
    if (!g_markers.empty()) {
        g_dirty = true;
    }
}

options::Rect place() {
    std::lock_guard<std::mutex> lock(g_mutex);
    return g_placed;
}

void toggle_list() {
    g_list_open.store(!g_list_open.load());
    std::lock_guard<std::mutex> lock(g_mutex);
    g_list_built = {};
}

bool list_open() {
    return g_list_open.load();
}

int chat_row_at(int x, int y) {
    std::lock_guard<std::mutex> lock(g_mutex);
    for (size_t i = 0; i < g_chat_rows.size(); i++) {
        const options::Rect& row = g_chat_rows[i];
        if (row.height > 0 && x >= row.x && x < row.x + row.width && y >= row.y && y < row.y + row.height) {
            return static_cast<int>(i);
        }
    }
    return -1;
}

}
