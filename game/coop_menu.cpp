#include "coop_menu.h"
#include "attractions.h"

#include <cmath>
#include <cstdlib>
#include <vector>
#include <map>
#include <string>

#include <algorithm>
#include <array>

#include "wp/boot.h"
#include "wp/canvas.h"
#include "wp/gamepad.h"
#include "wp/input.h"
#include "wp/online.h"
#include "wp/options.h"
#include "wp/presence.h"
#include "wp/settings.h"
#include "wp/text_entry.h"
#include "wp/ui_text.h"
#include "wp/log.h"
#include "wp/memory.h"
#include "wp/nand.h"

namespace wp::game {

namespace {

std::string label_of(uint32_t message, uint32_t index) {
    int32_t block = static_cast<int32_t>(rd32(message + 0x10));
    if (block < 0) {
        return "";
    }
    uint32_t data = rd32(rd32(message + 0xC) + static_cast<uint32_t>(block) * 16);
    uint32_t size = rd32(rd32(message + 0xC) + static_cast<uint32_t>(block) * 16 + 8);
    for (uint32_t at = rd32(data) * 8 + 4; at + 5 <= size; at += rd8(data + at) + 5) {
        uint32_t length = rd8(data + at);
        if (rd32(data + at + 1 + length) == index) {
            std::string label;
            for (uint32_t i = 0; i < length; i++) {
                label += static_cast<char>(rd8(data + at + 1 + i));
            }
            return label;
        }
    }
    return "";
}

constexpr uint32_t kTplMagic = 0x0020af30;
constexpr uint32_t kTextSlot = 0x200;
constexpr int kLabelWidth = 253;
constexpr int kLabelHeight = 28;
constexpr uint32_t kFormatCi8 = 9;

std::map<std::string, std::string> g_texts;
std::map<std::string, uint32_t> g_slots;

struct Label {
    uint32_t data = 0;
    uint32_t palette = 0;
    uint32_t palette_format = 0;
    uint32_t entries = 0;
    std::vector<uint8_t> original;
};

std::vector<Label> g_labels;
std::vector<Label> g_icons;

uint32_t absolute(uint32_t value, uint32_t base) {
    return value != 0 && value < 0x80000000u ? value + base : value;
}

std::vector<Label> find_labels() {
    std::vector<Label> found;
    for (uint32_t a = 0x90000000u; a < 0x93600000u; a += 32) {
        if (rd32(a) != kTplMagic || rd32(a + 4) != 1) {
            continue;
        }
        uint32_t table = absolute(rd32(a + 8), a);
        uint32_t header = absolute(rd32(table), a);
        uint32_t palette = absolute(rd32(table + 4), a);
        if (rd16(header) != kLabelHeight || rd16(header + 2) != kLabelWidth || rd32(header + 4) != kFormatCi8 || !palette) {
            continue;
        }
        Label label;
        label.data = absolute(rd32(header + 8), a);
        label.entries = rd16(palette);
        label.palette_format = rd32(palette + 4);
        label.palette = absolute(rd32(palette + 8), a);
        found.push_back(label);
    }
    for (size_t i = 0; i + 2 < found.size(); i++) {
        if (found[i + 1].data - found[i].data == found[i + 2].data - found[i + 1].data) {
            return {found[i], found[i + 1], found[i + 2]};
        }
    }
    return {};
}

constexpr int kIconSize = 64;
constexpr uint32_t kIconHashes[] = {0x5e6d0a76, 0x269d87d2, 0xcb5690fe};

uint32_t icon_hash(uint32_t data) {
    uint32_t hash = 2166136261u;
    for (uint32_t i = 0; i < kIconSize * kIconSize; i++) {
        hash = (hash ^ rd8(data + i)) * 16777619u;
    }
    return hash;
}

std::vector<Label> find_icons() {
    std::array<Label, 3> found{};
    size_t count = 0;
    for (uint32_t a = 0x90000000u; a < 0x93600000u; a += 32) {
        if (rd32(a) != kTplMagic || rd32(a + 4) != 1) {
            continue;
        }
        uint32_t table = absolute(rd32(a + 8), a);
        uint32_t header = absolute(rd32(table), a);
        uint32_t palette = absolute(rd32(table + 4), a);
        if (rd16(header) != kIconSize || rd16(header + 2) != kIconSize || rd32(header + 4) != kFormatCi8 || !palette) {
            continue;
        }
        uint32_t data = absolute(rd32(header + 8), a);
        uint32_t hash = icon_hash(data);
        for (size_t i = 0; i < 3; i++) {
            if (hash == kIconHashes[i] && found[i].data == 0) {
                found[i].data = data;
                found[i].entries = rd16(palette);
                found[i].palette_format = rd32(palette + 4);
                found[i].palette = absolute(rd32(palette + 8), a);
                count++;
            }
        }
    }
    return count == 3 ? std::vector<Label>(found.begin(), found.end()) : std::vector<Label>{};
}

constexpr int kParkWidth = 64;
constexpr int kParkHeight = 36;
constexpr uint32_t kParkColours[kParkWidth * kParkHeight] = {
#include "park_backdrop.inc"
};

std::array<float, 4> spline_weights(float t) {
    float u = 1.0f - t;
    return {u * u * u / 6.0f, (3.0f * t * t * t - 6.0f * t * t + 4.0f) / 6.0f, (3.0f * u * u * u - 6.0f * u * u + 4.0f) / 6.0f, t * t * t / 6.0f};
}

uint32_t park_colour(float x, float y) {
    int left = static_cast<int>(std::floor(x));
    int top = static_cast<int>(std::floor(y));
    std::array<float, 4> across = spline_weights(x - static_cast<float>(left));
    std::array<float, 4> down = spline_weights(y - static_cast<float>(top));
    float sum[3] = {};
    for (int j = 0; j < 4; j++) {
        for (int i = 0; i < 4; i++) {
            uint32_t colour = kParkColours[std::clamp(top + j - 1, 0, kParkHeight - 1) * kParkWidth + std::clamp(left + i - 1, 0, kParkWidth - 1)];
            for (int k = 0; k < 3; k++) {
                sum[k] += across[i] * down[j] * static_cast<float>((colour >> (16 - 8 * k)) & 0xff);
            }
        }
    }
    return static_cast<uint32_t>(sum[0] + 0.5f) << 16 | static_cast<uint32_t>(sum[1] + 0.5f) << 8 | static_cast<uint32_t>(sum[2] + 0.5f);
}

void draw_park(uint32_t data, int width, int height) {
    for (int y = 0; y < height; y++) {
        for (int x = 0; x < width; x++) {
            uint32_t colour = park_colour((static_cast<float>(x) + 0.5f) * kParkWidth / static_cast<float>(width) - 0.5f, (static_cast<float>(y) + 0.5f) * kParkHeight / static_cast<float>(height) - 0.5f);
            uint32_t at = data + static_cast<uint32_t>(((y / 4) * (width / 4) + x / 4) * 64 + ((y % 4) * 4 + x % 4) * 2);
            wr16(at, static_cast<uint16_t>(0xff00 | colour >> 16));
            wr16(at + 32, static_cast<uint16_t>(colour));
        }
    }
}

float segment_distance(float x, float y, float ax, float ay, float bx, float by) {
    float dx = bx - ax;
    float dy = by - ay;
    float t = std::clamp(((x - ax) * dx + (y - ay) * dy) / (dx * dx + dy * dy), 0.0f, 1.0f);
    return std::hypot(x - ax - t * dx, y - ay - t * dy);
}

float triangle_distance(float x, float y, const std::array<std::array<float, 2>, 3>& points) {
    float distance = 1e9f;
    bool inside = true;
    for (size_t i = 0; i < 3; i++) {
        const auto& a = points[i];
        const auto& b = points[(i + 1) % 3];
        distance = std::min(distance, segment_distance(x, y, a[0], a[1], b[0], b[1]));
        inside = inside && (b[0] - a[0]) * (y - a[1]) - (b[1] - a[1]) * (x - a[0]) <= 0.0f;
    }
    return inside ? -distance : distance;
}

float box_distance(float x, float y, float cx, float cy, float hx, float hy, float r) {
    float qx = std::fabs(x - cx) - hx + r;
    float qy = std::fabs(y - cy) - hy + r;
    return std::hypot(std::max(qx, 0.0f), std::max(qy, 0.0f)) + std::min(std::max(qx, qy), 0.0f) - r;
}

float bust_distance(float x, float y, float cx, float base, float rx, float ry) {
    return std::max((std::hypot((x - cx) / rx, (y - base) / ry) - 1.0f) * std::min(rx, ry), y - base);
}

float icon_shape(int icon, int part, float x, float y) {
    if (icon == 1) {
        if (part == 0) {
            return std::min(std::hypot(x - 44.0f, y - 22.0f) - 8.0f, bust_distance(x, y, 45.0f, 51.0f, 14.0f, 17.0f));
        }
        return std::min(std::hypot(x - 22.0f, y - 20.0f) - 9.0f, bust_distance(x, y, 22.0f, 51.0f, 16.0f, 19.0f));
    }
    if (part == 1) {
        return 1e9f;
    }
    if (icon == 0) {
        return std::min(triangle_distance(x, y, {{{32.0f, 8.0f}, {6.0f, 32.0f}, {58.0f, 32.0f}}}), box_distance(x, y, 32.0f, 42.0f, 19.0f, 13.0f, 4.0f));
    }
    return box_distance(x, y, 32.0f, 33.0f, 26.0f, 17.0f, 6.0f);
}

bool icon_dark(int icon, float x, float y) {
    if (icon == 0) {
        return box_distance(x, y, 32.0f, 46.0f, 6.0f, 9.0f, 3.0f) < 0.0f;
    }
    if (icon == 2) {
        return std::hypot(x - 19.0f, y - 28.0f) < 5.5f || bust_distance(x, y, 19.0f, 44.0f, 9.0f, 9.0f) < 0.0f || box_distance(x, y, 42.5f, 27.0f, 9.5f, 2.0f, 2.0f) < 0.0f || box_distance(x, y, 40.0f, 37.0f, 7.0f, 2.0f, 2.0f) < 0.0f;
    }
    return false;
}

std::array<int, 4> palette_colour(const Label& label, uint32_t index);

void draw_icon(const Label& target, int icon) {
    constexpr std::array<int, 3> kFill = {255, 230, 0};
    constexpr std::array<int, 3> kLine = {16, 74, 205};
    constexpr float kOutline = 1.3f;
    constexpr float kShadow = 2.5f;
    constexpr int kSamples = 4;
    std::vector<std::array<int, 4>> colours;
    for (uint32_t i = 0; i < target.entries; i++) {
        colours.push_back(palette_colour(target, i));
    }
    for (int py = 0; py < kIconSize; py++) {
        for (int px = 0; px < kIconSize; px++) {
            int sum[3] = {};
            int covered = 0;
            for (int sy = 0; sy < kSamples; sy++) {
                for (int sx = 0; sx < kSamples; sx++) {
                    float x = static_cast<float>(px) + (static_cast<float>(sx) + 0.5f) / kSamples;
                    float y = static_cast<float>(py) + (static_cast<float>(sy) + 0.5f) / kSamples;
                    const std::array<int, 3>* colour = nullptr;
                    for (int part = 0; part < 2; part++) {
                        if (icon_shape(icon, part, x - kShadow, y - kShadow) < kOutline || icon_shape(icon, part, x, y) < kOutline) {
                            colour = &kLine;
                        }
                        if (icon_shape(icon, part, x, y) < 0.0f) {
                            colour = part == 0 && icon_dark(icon, x, y) ? &kLine : &kFill;
                        }
                    }
                    if (colour) {
                        for (int k = 0; k < 3; k++) {
                            sum[k] += (*colour)[k];
                        }
                        covered++;
                    }
                }
            }
            int a = covered * 255 / (kSamples * kSamples);
            int r = covered ? sum[0] / covered : 0;
            int g = covered ? sum[1] / covered : 0;
            int b = covered ? sum[2] / covered : 0;
            int best = 0;
            int best_distance = 1 << 30;
            for (size_t i = 0; i < colours.size(); i++) {
                const auto& c = colours[i];
                int distance = (c[3] - a) * (c[3] - a) * 4 + (a > 0 ? (c[0] - r) * (c[0] - r) + (c[1] - g) * (c[1] - g) + (c[2] - b) * (c[2] - b) : 0);
                if (distance < best_distance) {
                    best_distance = distance;
                    best = static_cast<int>(i);
                }
            }
            uint32_t at = static_cast<uint32_t>(((py / 4) * (kIconSize / 8) + px / 8) * 32 + (py % 4) * 8 + px % 8);
            wr8(target.data + at, static_cast<uint8_t>(best));
        }
    }
}

void draw_icons() {
    if (!g_icons.empty()) {
        return;
    }
    g_icons = find_icons();
    if (g_icons.empty()) {
        log::write("coop", "the file menu's icons were not found");
        return;
    }
    for (size_t i = 0; i < g_icons.size(); i++) {
        Label& icon = g_icons[i];
        icon.original.resize(kIconSize * kIconSize);
        for (size_t k = 0; k < icon.original.size(); k++) {
            icon.original[k] = rd8(icon.data + static_cast<uint32_t>(k));
        }
        draw_icon(icon, static_cast<int>(i));
    }
}

std::array<int, 4> palette_colour(const Label& label, uint32_t index) {
    uint16_t v = rd16(label.palette + 2 * index);
    if (label.palette_format == 0) {
        return {v & 0xff, v & 0xff, v & 0xff, v >> 8};
    }
    if (v & 0x8000) {
        return {((v >> 10) & 31) * 255 / 31, ((v >> 5) & 31) * 255 / 31, (v & 31) * 255 / 31, 255};
    }
    return {((v >> 8) & 15) * 17, ((v >> 4) & 15) * 17, (v & 15) * 17, ((v >> 12) & 7) * 255 / 7};
}

uint32_t texel(int x, int y) {
    constexpr int kBlocksAcross = (kLabelWidth + 7) / 8;
    return static_cast<uint32_t>(((y / 4) * kBlocksAcross + x / 8) * 32 + (y % 4) * 8 + x % 8);
}

void draw_label(const Label& label, const std::string& text) {
    canvas::Canvas canvas;
    canvas.width = kLabelWidth;
    canvas.height = kLabelHeight;
    canvas.pixels.assign(static_cast<size_t>(kLabelWidth * kLabelHeight), 0);
    int size = 22;
    canvas::Face face = canvas::make_face(canvas::FontId::Heavy, size);
    while (size > 10 && canvas::text_width(face, text) > kLabelWidth - 6) {
        face = canvas::make_face(canvas::FontId::Heavy, --size);
    }
    constexpr uint32_t kStroke = 0xFF313131;
    for (int ring : {2, 1}) {
        for (int i = 0; i < 16; i++) {
            float angle = static_cast<float>(i) * 0.3926991f;
            int ox = static_cast<int>(std::lround(std::cos(angle) * ring));
            int oy = static_cast<int>(std::lround(std::sin(angle) * ring));
            canvas.text(face, kStroke, text, 3 + ox, 1 + oy, kLabelWidth + ox, kLabelHeight - 1 + oy, canvas::Align::Left, false);
        }
    }
    canvas.text(face, 0xFFFFFFFF, text, 3, 1, kLabelWidth, kLabelHeight - 1, canvas::Align::Left, false);
    std::vector<std::array<int, 4>> colours;
    for (uint32_t i = 0; i < label.entries; i++) {
        colours.push_back(palette_colour(label, i));
    }
    for (int y = 0; y < kLabelHeight; y++) {
        for (int x = 0; x < kLabelWidth; x++) {
            uint32_t p = canvas.pixels[static_cast<size_t>(y * kLabelWidth + x)];
            int a = static_cast<int>(p >> 24);
            int r = static_cast<int>((p >> 16) & 0xff);
            int g = static_cast<int>((p >> 8) & 0xff);
            int b = static_cast<int>(p & 0xff);
            int best = 0;
            int best_distance = 1 << 30;
            for (size_t i = 0; i < colours.size(); i++) {
                const auto& c = colours[i];
                int distance = (c[3] - a) * (c[3] - a) * 4 + (a > 0 ? (c[0] - r) * (c[0] - r) + (c[1] - g) * (c[1] - g) + (c[2] - b) * (c[2] - b) : 0);
                if (distance < best_distance) {
                    best_distance = distance;
                    best = static_cast<int>(i);
                }
            }
            wr8(label.data + texel(x, y), static_cast<uint8_t>(best));
        }
    }
}

uint32_t utf16_into(uint32_t at, const std::string& text) {
    std::u32string units = canvas::decode(text);
    uint32_t end = at + kTextSlot - 2;
    for (char32_t unit : units) {
        if (at + 2 > end) {
            break;
        }
        wr16(at, static_cast<uint16_t>(unit < 0x10000 ? unit : '?'));
        at += 2;
    }
    wr16(at, 0);
    return at;
}

}

void coop_menu_set_text(const std::string& label, const std::string& text) {
    if (text.empty()) {
        g_texts.erase(label);
    } else {
        g_texts[label] = text;
    }
}

void coop_menu_clear_texts() {
    g_texts.clear();
}

bool coop_menu_relabel(const std::array<std::string, 3>& texts) {
    if (g_labels.empty()) {
        g_labels = find_labels();
        for (Label& label : g_labels) {
            label.original.resize(static_cast<size_t>(texel(kLabelWidth - 1, kLabelHeight - 1) + 1));
            for (size_t i = 0; i < label.original.size(); i++) {
                label.original[i] = rd8(label.data + static_cast<uint32_t>(i));
            }
        }
    }
    if (g_labels.size() != 3) {
        log::write("coop", "the file menu's button pictures were not found");
        return false;
    }
    for (size_t i = 0; i < 3; i++) {
        draw_label(g_labels[i], texts[i]);
    }
    draw_icons();
    return true;
}

void coop_menu_restore_labels() {
    for (const Label& icon : g_icons) {
        for (size_t i = 0; i < icon.original.size(); i++) {
            wr8(icon.data + static_cast<uint32_t>(i), icon.original[i]);
        }
    }
    g_icons.clear();
    for (const Label& label : g_labels) {
        for (size_t i = 0; i < label.original.size(); i++) {
            wr8(label.data + static_cast<uint32_t>(i), label.original[i]);
        }
    }
    g_labels.clear();
}

void message_text_by_index(Cpu& c, HleFunction original) {
    uint32_t message = c.r[3];
    uint32_t index = c.r[4];
    original(c);
    if (c.r[3] != 0) {
        coop_dialogue_label(label_of(message, index));
    }
    if (!g_texts.empty() && c.r[3] != 0 && host_block() != 0) {
        std::string label = label_of(message, index);
        auto text = g_texts.find(label);
        if (text != g_texts.end()) {
            auto slot = g_slots.find(label);
            if (slot == g_slots.end()) {
                if (g_slots.size() >= kHostBlockSize / kTextSlot) {
                    return;
                }
                slot = g_slots.emplace(label, host_block() + static_cast<uint32_t>(g_slots.size()) * kTextSlot).first;
            }
            utf16_into(slot->second, text->second);
            c.r[3] = slot->second;
        }
    }
}

namespace {

enum class Step { Off, Opening, Menu, Typing, Launching };

constexpr uint32_t kPageVtable = 0x80458614;
constexpr uint32_t kPageLayout = 0x1C;
constexpr uint32_t kPageCursor = 0x40;
constexpr uint32_t kPageState = 0x04;
constexpr uint32_t kPageFile = 0x10;
constexpr uint32_t kPageStart = 0x44;
constexpr uint32_t kPageJoinUsable = 0x64;
constexpr uint32_t kFileIndex = 0x48;
constexpr uint32_t kPageWaiting = 2;
constexpr uint32_t kPagePicked = 3;
constexpr uint32_t kPageStarting = 4;
constexpr uint32_t kConfirmMaskOffset = 0x6ab0;
constexpr uint32_t kStartFile = 0x801840e0;
constexpr uint32_t kBackMaskOffset = 0x6aac;
constexpr uint32_t kPageResult = 0x0C;
constexpr uint32_t kResultBack = 2;
constexpr uint32_t kPageGone = 0;
constexpr uint32_t kListLeaving = 4;
constexpr uint32_t kListInput = 0x80157630;
constexpr uint32_t kListOpen = 0x80157ff0;
constexpr uint32_t kTitleLoader = 0x4C;
constexpr uint32_t kLoaderStart = 0x80184300;
constexpr uint32_t kLoaderStep = 0x80184370;
constexpr uint32_t kLoaderBusy = 0;
constexpr uint32_t kLoaderDone = 1;
constexpr uint32_t kSoundConfirm = 0xd2;
constexpr uint32_t kSoundBack = 0xd4;
constexpr uint64_t kRushLongest = 1800;
constexpr uint32_t kMenuOpening = 1;
constexpr uint32_t kTwo = 0x100;
constexpr uint32_t kOne = 0x200;
constexpr uint32_t kA = 0x800;
constexpr uint32_t kB = 0x400;
constexpr uint32_t kPickLeft = 0x8;
constexpr uint32_t kPickRight = 0x4;
constexpr uint32_t kPlus = 0x10;
constexpr uint32_t kConfirm = kTwo | kA;
constexpr uint32_t kBack = kOne | kB;
constexpr size_t kNameLimit = 16;
constexpr size_t kCodeLimit = 21;

Step g_step = Step::Off;
uint64_t g_frame = 0;
uint64_t g_list_step = 0;
bool g_host_found = false;
uint64_t g_step_from = 0;
uint32_t g_menu_layout = 0;
uint32_t g_menu_state = 0;
uint64_t g_menu_step = 0;
uint64_t g_menu_opened = 0;
uint32_t g_page = 0;
uint32_t g_previous = 0;
int g_typing_row = -1;
std::array<std::string, 3> g_drawn;
std::vector<uint32_t> g_seat_ids;
uint32_t g_own_seat = 0;
bool g_lobby_started = false;
bool g_lobby_entered = false;
std::array<uint64_t, 4> g_absent_frames{};
constexpr uint64_t kAbsentFrames = 180;
std::string g_flash;
uint64_t g_flash_until = 0;
bool g_lobby_back = false;
uint32_t g_lobby_previous = 0;
uint64_t g_back_linger = 0;
bool g_reopen = false;
enum class SavesPage { Usual, ToCoop, Coop };
SavesPage g_saves_page = SavesPage::Usual;
uint64_t g_saves_page_from = 0;
uint64_t g_list_seen = 0;
bool g_list_reading = false;
bool g_list_confirming = false;
constexpr uint64_t kBackLinger = 90;

bool list_on() {
    return g_frame - g_list_step <= 4;
}

bool menu_on() {
    return g_frame - g_menu_step <= 4;
}

uint32_t find_page(uint32_t layout) {
    for (uint32_t a = 0x80000000u; a < 0x81800000u; a += 4) {
        if (rd32(a) == kPageVtable && rd32(a + kPageLayout) == layout) {
            return a;
        }
    }
    return 0;
}

const char* game_label(const char* key) {
    return ui::label(key, ui::language_of(nand::language_code()));
}

std::string with(const char* label, const std::string& value) {
    std::string text = game_label(label);
    size_t at = text.find("%s");
    return at == std::string::npos ? text + " " + value : text.replace(at, 2, value);
}

std::string players_text() {
    std::string names;
    uint32_t character = 0;
    uint32_t zone = 0;
    online::own_state(names, character, zone);
    std::vector<presence::Peer> peers = online::peers();
    for (const presence::Peer& peer : peers) {
        names += ", " + peer.name;
    }
    return with("coop.players", std::to_string(peers.size() + 1) + "/4 : " + names);
}

std::string failure_text() {
    switch (online::problem()) {
    case online::Problem::NoInternet:
        return game_label("online.state.no_internet");
    case online::Problem::Full:
        return game_label("online.state.full");
    case online::Problem::Version:
        return game_label("online.state.version");
    case online::Problem::Server:
        return game_label("online.state.failed");
    default:
        return game_label(g_typing_row == 1 && !g_host_found ? "coop.no_host" : "online.state.failed");
    }
}

bool host_seen() {
    std::vector<presence::Peer> peers = online::peers();
    return std::any_of(peers.begin(), peers.end(), [](const presence::Peer& peer) { return peer.hosting; });
}

bool host_playing() {
    std::vector<presence::Peer> peers = online::peers();
    return std::any_of(peers.begin(), peers.end(), [](const presence::Peer& peer) { return peer.hosting && peer.zone != 0 && !peer.pose.ready; });
}

std::array<std::string, 3> wanted_labels() {
    online::State state = online::state();
    bool hosting = state == online::State::Hosting;
    bool room = hosting || state == online::State::Joined;
    std::string name = settings::text("online.name", nullptr);
    std::array<std::string, 3> labels;
    if (room && !hosting && !host_seen()) {
        labels[0] = with("coop.code", settings::text("online.address", nullptr));
        labels[1] = game_label("coop.searching");
        labels[2] = with("coop.name", name);
        return labels;
    }
    if (room) {
        std::string code = hosting ? online::room_code() : settings::text("online.address", nullptr);
        labels[0] = g_frame < g_flash_until ? g_flash : with("coop.room", code.empty() ? online::local_address() : code);
        labels[1] = players_text();
        labels[2] = game_label(hosting ? "coop.choose" : host_playing() ? "coop.join_game" : "coop.wait_host");
        return labels;
    }
    labels[0] = game_label("home.create");
    labels[1] = game_label("home.join");
    labels[2] = with("coop.name", name);
    if (g_step == Step::Typing && g_typing_row == 1) {
        labels[1] = with("coop.code", entry::shown());
    } else if (g_step == Step::Typing && g_typing_row == 2) {
        labels[2] = with("coop.name", entry::shown());
    }
    if (g_step == Step::Typing && (gamepad::pad_last() || std::getenv("WP_COOP_PAD_KEYS"))) {
        labels[0] = game_label("coop.pad_keys");
    }
    if (state == online::State::Connecting) {
        labels[g_typing_row == 1 ? 1 : 0] = game_label("online.state.connecting");
    } else if (g_frame < g_flash_until) {
        labels[g_typing_row == 1 ? 1 : 0] = g_flash;
    }
    return labels;
}

void flash(const std::string& text) {
    g_flash = text;
    g_flash_until = g_frame + 300;
}

void finish() {
    if (g_step == Step::Off) {
        return;
    }
    log::write("coop", "left the synced co-op menu");
    if (menu_on()) {
        coop_menu_restore_labels();
    } else {
        g_labels.clear();
        g_icons.clear();
    }
    coop_menu_clear_texts();
    entry::cancel();
    input::set_injected_buttons(0);
    g_step = Step::Off;
    g_page = 0;
    g_typing_row = -1;
    g_drawn = {};
}

void go(Step step) {
    g_step = step;
    g_step_from = g_frame;
}

void coop_page_texts() {
    coop_menu_set_text("TITLE_00_010", game_label("title.coop_files"));
    coop_menu_set_text("TITLE_00_040", game_label("title.coop"));
    coop_menu_set_text("TITLE_00_041", game_label("title.coop"));
}

void saves_page(SavesPage page) {
    g_saves_page = page;
    g_saves_page_from = g_frame;
    if (page == SavesPage::Usual) {
        coop_menu_clear_texts();
        input::set_injected_buttons(0);
    } else {
        coop_page_texts();
    }
}

void leave_coop_files() {
    log::write("coop", "left the co-op files");
    if (online::running()) {
        online::leave();
    }
    saves_page(SavesPage::Usual);
}

void saves_page_frame() {
    uint64_t since = g_frame - g_saves_page_from;
    if (g_saves_page == SavesPage::ToCoop) {
        if (since > 900) {
            log::write("coop", "the co-op files did not show");
            saves_page(SavesPage::Usual);
        }
        return;
    }
    if (g_saves_page != SavesPage::Coop || g_step != Step::Off) {
        return;
    }
    if (std::getenv("WP_COOP_HOST") || std::getenv("WP_COOP_JOIN")) {
        input::set_injected_buttons(list_on() && since % 60 >= 25 && since % 60 < 31 ? kTwo : 0);
    }
    if (menu_on() && g_menu_opened > g_saves_page_from && (g_menu_state & 0xff) != 2) {
        log::write("coop", "a co-op file was picked, opening the synced co-op menu");
        coop_page_texts();
        go(Step::Menu);
        return;
    }
    if (g_frame - g_list_seen > 60 && since > 60 && !g_reopen && !g_list_reading) {
        leave_coop_files();
    }
}

void take_seats(const std::vector<uint32_t>* only = nullptr) {
    g_seat_ids.clear();
    std::vector<presence::Peer> peers = online::peers();
    uint32_t own = online::own_id();
    bool hosting = online::state() == online::State::Hosting;
    uint32_t host = own;
    std::vector<uint32_t> guests;
    for (const presence::Peer& peer : peers) {
        if (only && std::find(only->begin(), only->end(), peer.id) == only->end()) {
            if (peer.hosting) {
                host = 0;
            }
            continue;
        }
        if (peer.hosting) {
            host = peer.id;
        } else {
            guests.push_back(peer.id);
        }
    }
    if (!hosting) {
        guests.push_back(own);
    }
    std::sort(guests.begin(), guests.end());
    if (host != 0) {
        g_seat_ids.push_back(host);
    }
    for (uint32_t id : guests) {
        if (g_seat_ids.size() < 4) {
            g_seat_ids.push_back(id);
        }
    }
    g_own_seat = static_cast<uint32_t>(std::find(g_seat_ids.begin(), g_seat_ids.end(), own) - g_seat_ids.begin());
    g_lobby_started = false;
    g_lobby_entered = false;
    g_absent_frames = {};
    input::set_seats(0, kKeptRemotes);
    log::write("coop", "seat %u of %u in the Pokémon choice", g_own_seat + 1, static_cast<unsigned>(g_seat_ids.size()));
}

void confirm(int row) {
    online::State state = online::state();
    bool hosting = state == online::State::Hosting;
    bool room = hosting || state == online::State::Joined;
    if (room) {
        if (row == 2 && hosting) {
            online::set_lobby(true, true);
            log::write("coop", "the host starts the adventure");
            take_seats();
            go(Step::Launching);
        } else if (row == 2 && host_playing()) {
            log::write("coop", "joining the adventure under way");
            g_seat_ids.clear();
            go(Step::Launching);
        }
        return;
    }
    if (state == online::State::Connecting) {
        return;
    }
    if (row == 0) {
        g_typing_row = 0;
        online::set_synced(true);
        online::host(settings::text("online.name", nullptr));
        log::write("coop", "creating a room");
    } else if (row == 1) {
        g_typing_row = 1;
        entry::begin(std::getenv("WP_COOP_JOIN") ? std::getenv("WP_COOP_JOIN") : "", kCodeLimit, true);
        go(Step::Typing);
        if (std::getenv("WP_COOP_JOIN")) {
            entry::finish();
        }
    } else {
        g_typing_row = 2;
        entry::begin(settings::text("online.name", nullptr), kNameLimit, false);
        go(Step::Typing);
    }
}

void typing(uint32_t pressed) {
    if (gamepad::pad_last()) {
        if (pressed & kPickLeft) {
            entry::pick(-1);
        } else if (pressed & kPickRight) {
            entry::pick(1);
        } else if (pressed & kConfirm) {
            entry::add_picked();
        } else if (pressed & kBack) {
            entry::erase();
        } else if (pressed & kPlus) {
            entry::finish();
        }
    }
    std::string text;
    entry::Result result = entry::take(text);
    if (result == entry::Result::Cancelled) {
        go(Step::Menu);
    } else if (result == entry::Result::Done) {
        go(Step::Menu);
        if (g_typing_row == 2) {
            if (!text.empty()) {
                settings::store("online.name", text);
            }
        } else if (!text.empty()) {
            settings::store("online.address", text);
            online::set_synced(true);
            online::join(text, settings::text("online.name", nullptr));
            log::write("coop", "joining a room");
            g_host_found = false;
        }
    }
}

}

bool coop_menu_active() {
    return g_step != Step::Off || g_saves_page != SavesPage::Usual;
}

void story_stage(Cpu& c, HleFunction original) {
    constexpr uint32_t kFileMenuOpenReturn = 0x8015723c;
    uint32_t from = c.lr;
    original(c);
    if (from == kFileMenuOpenReturn && (g_step != Step::Off || g_saves_page == SavesPage::Coop) && c.r[3] == 0) {
        c.r[3] = 1;
    }
}

uint32_t coop_menu_sound(uint32_t sound) {
    return g_list_confirming && sound == kSoundBack ? kSoundConfirm : sound;
}

void file_list_step(Cpu& c, HleFunction original) {
    uint32_t page = c.r[3];
    uint32_t loader = rd32(page + kPageFile) + kTitleLoader;
    if (g_list_reading) {
        Cpu kept = c;
        c.r[3] = loader;
        call(c, kLoaderStep);
        uint32_t result = c.r[3];
        if (result == kLoaderDone) {
            c.r[3] = page;
            call(c, kListOpen);
        } else if (result != kLoaderBusy) {
            log::write("coop", "the files could not be read again");
            wr16(page + kPageState, kPageGone);
        }
        c = kept;
        if (result == kLoaderBusy) {
            return;
        }
        g_list_reading = false;
        if (g_saves_page == SavesPage::ToCoop) {
            saves_page(result == kLoaderDone ? SavesPage::Coop : SavesPage::Usual);
        }
        log::write("coop", g_saves_page == SavesPage::Coop ? "the file list shows the co-op files" : "the file list shows the usual files");
        return;
    }
    if (g_saves_page == SavesPage::ToCoop && rd16(page + kPageState) == kPageWaiting) {
        Cpu kept = c;
        c.r[4] = rd32(c.r[2] - kBackMaskOffset);
        c.r[5] = 0;
        c.r[6] = 0;
        g_list_confirming = true;
        call(c, kListInput);
        g_list_confirming = false;
        c = kept;
    }
    original(c);
    bool to_usual = g_saves_page == SavesPage::Coop && g_step == Step::Off && !g_reopen;
    if (rd16(page + kPageState) != kPageGone || rd32(page + kPageResult) != kResultBack || (g_saves_page != SavesPage::ToCoop && !to_usual)) {
        return;
    }
    if (to_usual) {
        leave_coop_files();
    }
    nand::set_coop_saves(online::synced() || coop_menu_active());
    Cpu kept = c;
    c.r[3] = loader;
    call(c, kLoaderStart);
    c = kept;
    wr16(page + kPageState, kListLeaving);
    g_list_reading = true;
}

void file_menu_input(Cpu& c, HleFunction original) {
    uint32_t page = c.r[3];
    if (g_step != Step::Launching || rd16(page + kPageState) != kPageWaiting) {
        original(c);
        return;
    }
    wr8(page + kPageJoinUsable, 1);
    c.r[4] = rd32(c.r[2] - kConfirmMaskOffset);
    c.r[6] = 0;
    original(c);
    if (rd16(page + kPageState) != kPagePicked) {
        return;
    }
    Cpu kept = c;
    wr32(page + kPageCursor, 0);
    c.r[3] = page + kPageStart;
    c.r[4] = rd32(rd32(page + kPageFile) + kFileIndex);
    call(c, kStartFile);
    wr16(page + kPageState, kPageStarting);
    c = kept;
}

bool coop_menu_rushing() {
    bool wanted = g_step == Step::Opening || g_reopen;
    static uint64_t from = 0;
    if (!wanted) {
        from = g_frame;
    }
    return wanted && g_frame - from < kRushLongest;
}

uint32_t coop_menu_mask() {
    if (g_step == Step::Off) {
        return coop_lobby_waiting() ? 0xFFFFFFFFu : g_seat_ids.empty() ? 0 : kBack;
    }
    if (g_step == Step::Opening || g_step == Step::Launching) {
        return 0xFFFFFFFFu;
    }
    online::State state = online::state();
    bool busy = g_step == Step::Typing || state == online::State::Hosting || state == online::State::Joined || state == online::State::Connecting;
    return kConfirm | (busy ? kBack : 0) | (g_step == Step::Typing ? 0xFFFFFFFFu : 0);
}

uint32_t coop_lobby_players() {
    return static_cast<uint32_t>(g_seat_ids.size());
}

uint32_t coop_lobby_seat() {
    return g_own_seat;
}

uint32_t coop_lobby_seat_id(uint32_t seat) {
    return seat < g_seat_ids.size() ? g_seat_ids[seat] : 0;
}

bool coop_lobby_back() {
    return g_lobby_back;
}

void coop_lobby_left() {
    log::write("coop", "back from the Pokémon choice to the co-op menu");
    g_seat_ids.clear();
    g_lobby_back = false;
    g_lobby_started = false;
    coop_menu_clear_texts();
    input::set_seats(0, online::running() ? kKeptRemotes : 0);
    for (uint32_t seat = 0; seat < kKeptRemotes; seat++) {
        input::set_seat_buttons(seat, 0);
    }
    g_back_linger = kBackLinger;
    g_reopen = online::running();
}

void coop_lobby_done() {
    if (!g_seat_ids.empty()) {
        log::write("coop", "Pokémon chosen, the adventure starts");
    }
    g_seat_ids.clear();
    coop_menu_clear_texts();
    input::set_seats(0, online::running() ? kKeptRemotes : 0);
    for (uint32_t seat = 0; seat < kKeptRemotes; seat++) {
        input::set_seat_buttons(seat, 0);
    }
    online::set_buttons(0);
    online::set_lobby(false, false);
}

bool coop_lobby_waiting() {
    if (g_seat_ids.empty() || g_lobby_started) {
        return false;
    }
    std::vector<presence::Peer> peers = online::peers();
    size_t ready = 0;
    for (const presence::Peer& peer : peers) {
        ready += peer.pose.ready && !peer.pose.launch ? 1 : 0;
    }
    return ready + 1 < g_seat_ids.size();
}

uint32_t coop_attraction_seats(const std::vector<uint32_t>& players) {
    take_seats(&players);
    if (g_seat_ids.size() < 2) {
        g_seat_ids.clear();
    }
    return coop_lobby_players();
}

presence::Input coop_lobby_stand_in(uint32_t seat, int64_t poll) {
    int64_t phase = poll / 20 % 4;
    presence::Input input;
    input.buttons = static_cast<uint16_t>(phase == 0 ? kTwo : phase == 2 ? (seat == 0 ? kPickLeft : kPickRight) : 0);
    return input;
}

bool coop_lobby_leaving() {
    return g_lobby_started && !g_lobby_back;
}

void coop_lobby_frame(bool adventure) {
    if (g_seat_ids.empty()) {
        return;
    }
    if (!g_lobby_entered) {
        g_lobby_entered = true;
        online::set_input(0, {});
    }
    online::set_lobby(true, false);
    if (adventure) {
        coop_menu_set_text("AT_50_020", game_label("coop.start_question"));
    }
    std::vector<presence::Peer> peers = online::peers();
    bool waiting = coop_lobby_waiting();
    if (!waiting && !g_lobby_started) {
        g_lobby_started = true;
        log::write("coop", "every player is at the Pokémon choice");
    }
    uint32_t held = input::held(0);
    uint32_t pressed = held & ~g_lobby_previous;
    g_lobby_previous = held;
    if (g_lobby_started && !g_lobby_back && (pressed & kBack)) {
        g_lobby_back = true;
        log::write("coop", "this player leaves the Pokémon choice");
    }
    for (const presence::Peer& peer : peers) {
        bool seated = std::find(g_seat_ids.begin(), g_seat_ids.end(), peer.id) != g_seat_ids.end();
        if (seated && g_lobby_started && !g_lobby_back && !peer.pose.launch && (peer.pose.buttons & kOne)) {
            g_lobby_back = true;
            log::write("coop", "%s leaves the Pokémon choice, everyone goes back", peer.name.c_str());
        }
    }
    online::set_buttons(g_lobby_back ? kOne : waiting ? 0 : held & ~kBack);
    for (uint32_t seat = 0; seat < g_seat_ids.size(); seat++) {
        if (seat == g_own_seat) {
            continue;
        }
        uint32_t buttons = 0;
        bool present = false;
        for (const presence::Peer& peer : peers) {
            if (peer.id == g_seat_ids[seat]) {
                present = true;
                buttons = peer.pose.ready && !peer.pose.launch ? peer.pose.buttons : 0;
            }
        }
        g_absent_frames[seat] = present || waiting ? 0 : g_absent_frames[seat] + 1;
        if (g_absent_frames[seat] == kAbsentFrames) {
            log::write("coop", "player %u left the Pokémon choice, the others choose for that seat", seat + 1);
        }
        if (g_absent_frames[seat] >= kAbsentFrames) {
            uint32_t phase = static_cast<uint32_t>(g_absent_frames[seat] / 20 % 4);
            buttons = phase == 0 ? kTwo : phase == 2 ? (seat == 0 ? kPickLeft : kPickRight) : 0;
        }
        input::set_seat_buttons(seat, waiting ? 0 : buttons & ~kBack);
    }
}

void coop_menu_frame(bool title) {
    if (g_seat_ids.empty() && !online::running()) {
        input::set_seats(0, 0);
    }
    g_frame++;
    if (g_back_linger > 0 && --g_back_linger == 0) {
        online::set_buttons(0);
        online::set_lobby(false, false);
    } else if (g_back_linger > 0) {
        online::set_buttons(kOne);
        online::set_lobby(true, false);
    }
    if (!title) {
        g_list_reading = false;
        if (g_step != Step::Off) {
            g_labels.clear();
            g_icons.clear();
            coop_menu_clear_texts();
            input::set_injected_buttons(0);
            entry::cancel();
            g_step = Step::Off;
            g_page = 0;
            g_drawn = {};
        }
        if (g_saves_page != SavesPage::Usual) {
            g_saves_page = SavesPage::Usual;
        }
        return;
    }
    if (g_reopen && !online::running()) {
        g_reopen = false;
    }
    bool reopen = g_reopen && g_step == Step::Off && list_on();
    if (reopen) {
        g_reopen = false;
        input::set_injected_buttons(0);
    } else if (g_reopen && g_step == Step::Off) {
        input::set_injected_buttons(g_frame % 40 < 4 ? kTwo : 0);
    }
    bool asked = options::take_coop_asked();
    if (reopen) {
        log::write("coop", "opening the synced co-op menu");
        saves_page(SavesPage::Coop);
        go(Step::Opening);
    } else if (asked && g_step == Step::Off && list_on() && g_saves_page == SavesPage::Usual) {
        log::write("coop", "showing the co-op files");
        saves_page(SavesPage::ToCoop);
    }
    saves_page_frame();
    if (g_step == Step::Off) {
        return;
    }
    uint32_t held = input::held(0);
    uint32_t pressed = held & ~g_previous;
    g_previous = held;
    if (g_step == Step::Opening) {
        uint64_t since = g_frame - g_step_from;
        input::set_injected_buttons(list_on() && since % 60 >= 25 && since % 60 < 31 ? kTwo : 0);
        if (menu_on() && g_menu_opened > g_step_from && (g_menu_state & 0xff) != 2) {
            input::set_injected_buttons(0);
            go(Step::Menu);
        } else if (since > 600) {
            log::write("coop", "the co-op file menu did not open");
            finish();
        }
        return;
    }
    if (g_step == Step::Launching) {
        return;
    }
    if (list_on() && g_frame - g_step_from > 30) {
        finish();
        if (g_saves_page == SavesPage::Coop) {
            saves_page(SavesPage::Coop);
        }
        return;
    }
    if (!menu_on()) {
        return;
    }
    if (!g_page) {
        g_page = find_page(g_menu_layout);
        log::write("coop", "file menu page %08x", g_page);
    }
    std::array<std::string, 3> labels = wanted_labels();
    if (labels != g_drawn && coop_menu_relabel(labels)) {
        g_drawn = labels;
    }
    online::State state = online::state();
    if (state == online::State::Failed && g_typing_row >= 0 && g_typing_row != 2) {
        flash(failure_text());
        online::leave();
    }
    if (state == online::State::Joined && host_seen()) {
        g_host_found = true;
    }
    if (state == online::State::Joined) {
        for (const presence::Peer& peer : online::peers()) {
            if (peer.hosting && peer.pose.launch) {
                log::write("coop", "the host started the adventure");
                take_seats();
                go(Step::Launching);
                return;
            }
        }
    }
    if (g_step == Step::Typing) {
        typing(pressed);
        return;
    }
    if ((g_menu_state & 0xff) != 4 && (g_menu_state & 0xff) != 6) {
        return;
    }
    bool room = state == online::State::Hosting || state == online::State::Joined || state == online::State::Connecting;
    if ((pressed & kBack) && room) {
        online::leave();
        g_typing_row = -1;
        return;
    }
    static bool auto_joined = false;
    if (std::getenv("WP_COOP_JOIN") && !auto_joined && !room) {
        auto_joined = true;
        confirm(1);
        return;
    }
    if (const char* players = std::getenv("WP_COOP_HOST")) {
        static bool auto_hosted = false;
        if (!auto_hosted && !room) {
            auto_hosted = true;
            confirm(0);
            return;
        }
        if (state == online::State::Hosting && online::peers().size() + 1 >= static_cast<size_t>(std::atoi(players)) && g_frame - g_step_from > 120) {
            confirm(2);
            return;
        }
    }
    if ((pressed & kConfirm) && g_page) {
        confirm(static_cast<int>(rd32(g_page + kPageCursor)));
    }
}

bool coop_lobby_backdrop(uint32_t layout) {
    constexpr uint32_t kLayoutRoot = 0x40;
    constexpr uint32_t kPaneChildren = 0x14;
    constexpr uint32_t kPaneMaterial = 0x28;
    constexpr uint32_t kPaneMove = 0x2C;
    constexpr uint32_t kPaneScale = 0x44;
    constexpr uint32_t kPaneSize = 0x4C;
    constexpr uint32_t kPaneFlags = 0xBB;
    constexpr uint32_t kPaneName = 0xBC;
    constexpr uint32_t kCentreName = 0x43656e74;
    constexpr uint32_t kMaterialPictures = 0x40;
    constexpr uint32_t kPictureSize = 0x08;
    constexpr uint32_t kPictureFormat = 0x18;
    constexpr uint32_t kFormatMask = 0xf0000000;
    constexpr uint32_t kFormatCmpr = 0xe0000000;
    constexpr uint32_t kFormatRgba8 = 0x60000000;
    constexpr uint32_t kCastleSize = 728 << 16 | 450;
    constexpr int kWidth = 256;
    constexpr int kHeight = 144;
    auto children = [](uint32_t pane) {
        std::vector<uint32_t> found;
        for (uint32_t node = rd32(pane + kPaneChildren); node >= 0x80000000u && node != pane + kPaneChildren && found.size() < 16; node = rd32(node)) {
            found.push_back(node - 4);
        }
        return found;
    };
    std::vector<uint32_t> pictures = {rd32(layout + kLayoutRoot)};
    for (int depth = 0; depth < 3; depth++) {
        if (pictures.empty() || pictures[0] < 0x80000000u) {
            return false;
        }
        pictures = children(pictures[0]);
    }
    auto centre = std::find_if(pictures.begin(), pictures.end(), [](uint32_t pane) { return rd32(pane + kPaneName) == kCentreName; });
    if (centre == pictures.end()) {
        return false;
    }
    uint32_t picture = rd32(rd32(*centre + kPaneMaterial) + kMaterialPictures);
    uint32_t format = rd32(picture + kPictureFormat);
    if ((format & kFormatMask) != kFormatRgba8) {
        if ((format & kFormatMask) != kFormatCmpr || rd32(picture + kPictureSize) != kCastleSize) {
            return false;
        }
        draw_park(rd32(picture), kWidth, kHeight);
        wr32(picture + kPictureSize, kWidth << 16 | kHeight);
        wr32(picture + kPictureFormat, (format & ~kFormatMask) | kFormatRgba8);
    }
    for (uint32_t pane : pictures) {
        uint8_t flags = rd8(pane + kPaneFlags);
        wr8(pane + kPaneFlags, static_cast<uint8_t>(pane == *centre ? flags | 1 : flags & ~1));
    }
    for (uint32_t axis = 0; axis < 8; axis += 4) {
        wrf32(*centre + kPaneMove + axis, 0.0f);
        wrf32(*centre + kPaneScale + axis, 1.0f);
        wrf32(*centre + kPaneSize + axis, axis == 0 ? 878.0f : 480.0f);
    }
    return true;
}

void coop_menu_layout(Cpu& c) {
    uint32_t layout = c.r[3];
    uint32_t state = rd8(layout + 0x2C) << 8 | rd8(layout + 0x35D);
    std::string name;
    for (uint32_t i = 0; i < 32 && rd8(layout + 0xC + i) != 0; i++) {
        name += static_cast<char>(rd8(layout + 0xC + i));
    }
    if ((state >> 8) == 0) {
        return;
    }
    if (name == "MnStStartSave" && (state & 0x04) != 0) {
        g_list_step = g_frame;
    }
    if (name == "MnStStartSave" && (state & 0xff) != 0 && (state & 0xff) != 8) {
        g_list_seen = g_frame;
    }
    if (name == "MnStStartPlay" && (state & 0xff) != 8 && (state & 0xff) != 0) {
        if (g_menu_layout != layout) {
            g_page = 0;
        }
        g_menu_layout = layout;
        if ((state & 0xff) == kMenuOpening) {
            g_menu_opened = g_frame;
        }
        g_menu_state = state;
        g_menu_step = g_frame;
    }
}

}
