#include "prompts.h"

#include "attractions.h"
#include "control_pictures.h"
#include "control_texts.h"
#include "prompt_art.h"

#include <algorithm>
#include <array>
#include <cmath>
#include <cstring>
#include <string>
#include <vector>

#include "wp/canvas.h"
#include "wp/control_names.h"
#include "wp/gamepad.h"
#include "wp/input.h"
#include "wp/keymap.h"
#include "wp/log.h"
#include "wp/memory.h"
#include "wp/padmap.h"
#include "wp/real_wiimote.h"
#include "wp/settings.h"
#include "wp/touch.h"

namespace wp::game {

namespace {

constexpr uint32_t kFontPacked = 0x52464e54;
constexpr uint32_t kFontReady = 0x52464e55;
constexpr uint32_t kGlyphBlock = 0x54474c50;
constexpr uint32_t kMapBlock = 0x434d4150;
constexpr uint32_t kWidthBlock = 0x43574448;
constexpr uint16_t kFirstButton = 0xe041;
constexpr int kButtons = 8;
constexpr int kMaxFonts = 4;
constexpr int kMaxCell = 64 * 64;
constexpr int kFormatI4 = 0;
constexpr int kLevels = 15;

enum Button { kMove, kA, kB, kShake, kPlus, kMinus, kOne, kTwo };

constexpr keymap::Action kKeyActions[kButtons] = {keymap::Action::Up,   keymap::Action::A,     keymap::Action::B,   keymap::Action::Shake,
                                                  keymap::Action::Plus, keymap::Action::Minus, keymap::Action::One, keymap::Action::Two};
constexpr int kPadActions[kButtons] = {-1, 0, 1, 7, 4, 5, 2, 3};

struct Font {
    uint32_t address = 0;
    uint32_t glyph_block = 0;
    uint32_t sheets = 0;
    int cell_width = 0;
    int cell_height = 0;
    int baseline = 0;
    int per_row = 0;
    int per_sheet = 0;
    uint32_t sheet_size = 0;
    int sheet_width = 0;
    std::array<int, kButtons> glyph{};
    std::array<int, kButtons> width{};
    std::array<std::vector<uint8_t>, kButtons> original;
};

std::vector<Font> g_fonts;
std::string g_drawn;

int glyph_of(uint32_t font, uint16_t code) {
    uint32_t end = font + rd32(font + 8);
    for (uint32_t block = font + rd16(font + 0xc); block + 8 <= end;) {
        uint32_t size = rd32(block + 4);
        if (rd32(block) == kMapBlock) {
            uint16_t low = rd16(block + 8);
            uint16_t high = rd16(block + 10);
            uint16_t method = rd16(block + 12);
            if (code >= low && code <= high) {
                if (method == 0) {
                    return rd16(block + 0x14) + (code - low);
                }
                if (method == 1) {
                    uint16_t glyph = rd16(block + 0x14 + 2 * (code - low));
                    return glyph == 0xffff ? -1 : glyph;
                }
                if (method == 2) {
                    int count = rd16(block + 0x14);
                    for (int i = 0; i < count; i++) {
                        if (rd16(block + 0x16 + 4 * i) == code) {
                            return rd16(block + 0x18 + 4 * i);
                        }
                    }
                }
            }
        }
        if (size < 8) {
            break;
        }
        block += size;
    }
    return -1;
}

int glyph_width(uint32_t font, int glyph, uint32_t part) {
    uint32_t end = font + rd32(font + 8);
    for (uint32_t block = font + rd16(font + 0xc); block + 8 <= end;) {
        uint32_t size = rd32(block + 4);
        if (size < 8) {
            break;
        }
        if (rd32(block) == kWidthBlock) {
            int first = rd16(block + 8);
            int last = rd16(block + 10);
            if (glyph >= first && glyph <= last) {
                return rd8(block + 0x10 + 3 * static_cast<uint32_t>(glyph - first) + part);
            }
        }
        block += size;
    }
    return 0;
}

uint32_t i4_byte(const Font& font, int sheet, int x, int y) {
    int tiles = font.sheet_width / 8;
    return font.sheets + static_cast<uint32_t>(sheet) * font.sheet_size + static_cast<uint32_t>(((y / 8) * tiles + x / 8) * 32 + (y % 8) * 4 + (x % 8) / 2);
}

int get_pixel(const Font& font, int sheet, int x, int y) {
    uint8_t value = rd8(i4_byte(font, sheet, x, y));
    return x % 2 ? value & 15 : value >> 4;
}

void set_pixel(const Font& font, int sheet, int x, int y, int level) {
    uint32_t address = i4_byte(font, sheet, x, y);
    uint8_t value = rd8(address);
    wr8(address, static_cast<uint8_t>(x % 2 ? (value & 0xf0) | level : (value & 0x0f) | (level << 4)));
}

bool still_loaded(const Font& font) {
    return rd32(font.address) == kFontReady && rd32(font.glyph_block) == kGlyphBlock && rd8(font.glyph_block + 8) == font.cell_width &&
           rd8(font.glyph_block + 9) == font.cell_height;
}

int arrow_of(const std::string& name) {
    return name == "Up" ? 0 : name == "Down" ? 1 : name == "Left" ? 2 : name == "Right" ? 3 : -1;
}

Prompt key_prompt(int button) {
    Prompt prompt;
    const keymap::Bindings& bindings = input::bindings();
    if (button == kMove) {
        constexpr keymap::Action kDirections[4] = {keymap::Action::Up, keymap::Action::Down, keymap::Action::Left, keymap::Action::Right};
        for (int i = 0; i < 4; i++) {
            const std::vector<int>& codes = bindings.of(kDirections[i]);
            if (codes.empty()) {
                return prompt;
            }
            prompt.arrows[i] = arrow_of(keymap::key_name(codes.front()));
            prompt.keys[i] = control_names::key(codes.front());
        }
        bool arrows = prompt.arrows[0] == 0 && prompt.arrows[1] == 1 && prompt.arrows[2] == 2 && prompt.arrows[3] == 3;
        prompt.look = arrows ? Look::Arrows : Look::KeyCluster;
        return prompt;
    }
    const std::vector<int>& codes = bindings.of(kKeyActions[button]);
    if (codes.empty()) {
        return prompt;
    }
    std::string name = keymap::key_name(codes.front());
    if (name == "MouseLeft" || name == "MouseRight" || name == "MouseMiddle") {
        prompt.look = Look::Mouse;
        prompt.detail = name == "MouseLeft" ? 0 : name == "MouseRight" ? 1 : 2;
    } else if (name == "Space") {
        prompt.look = Look::Space;
    } else if (arrow_of(name) >= 0) {
        prompt.look = Look::Arrow;
        prompt.detail = arrow_of(name);
    } else {
        prompt.look = Look::Key;
        prompt.text = control_names::key(codes.front());
    }
    return prompt;
}

Prompt pad_prompt(int button) {
    Prompt prompt;
    padmap::Family family = gamepad::shown_family();
    if (button == kMove) {
        prompt.look = Look::Stick;
        prompt.text = "L";
        return prompt;
    }
    padmap::Binding binding = padmap::current_mapping()[static_cast<size_t>(kPadActions[button])];
    if (binding.empty()) {
        return prompt;
    }
    padmap::Combo combo = binding.front();
    int physical = -1;
    for (int i = 0; i < padmap::kPhysicalCount; i++) {
        if (combo == (padmap::Combo{1} << i)) {
            physical = i;
        }
    }
    bool playstation = family == padmap::Family::PlayStation3 || family == padmap::Family::PlayStation4 || family == padmap::Family::PlayStation5;
    if (physical >= padmap::kSouth && physical <= padmap::kNorth) {
        if (playstation) {
            prompt.look = Look::Shape;
            prompt.detail = physical - padmap::kSouth;
        } else {
            prompt.look = Look::Face;
            prompt.text = control_names::pad_button(physical, family);
        }
    } else if (family == padmap::Family::Switch && (physical == padmap::kStart || physical == padmap::kBack)) {
        prompt.look = Look::Face;
        prompt.text = control_names::pad_button(physical, family);
    } else if (family == padmap::Family::Switch && physical == padmap::kGuide) {
        prompt.look = Look::House;
    } else if (physical == padmap::kStart && family != padmap::Family::Xbox360 && family != padmap::Family::PlayStation3) {
        prompt.look = Look::Menu;
    } else if (physical == padmap::kBack && family == padmap::Family::Xbox) {
        prompt.look = Look::View;
    } else if (physical >= padmap::kDpadUp && physical <= padmap::kDpadRight) {
        prompt.look = Look::Arrow;
        prompt.detail = physical - padmap::kDpadUp;
    } else {
        prompt.look = Look::Pill;
        prompt.text = physical >= 0 ? control_names::pad_button(physical, family) : control_names::pad_binding({combo}, family);
    }
    return prompt;
}

std::string describe(const Prompt& prompt) {
    std::string result = std::to_string(static_cast<int>(prompt.look)) + ":" + std::to_string(prompt.detail) + ":" + prompt.text;
    for (int i = 0; i < 4; i++) {
        result += ":" + prompt.keys[i] + std::to_string(prompt.arrows[i]);
    }
    return result + "\n";
}

void draw_font(Font& font, const std::array<Prompt, kButtons>& prompts) {
    for (int i = 0; i < kButtons; i++) {
        if (font.glyph[i] < 0) {
            continue;
        }
        int sheet = font.glyph[i] / font.per_sheet;
        int slot = font.glyph[i] % font.per_sheet;
        int x0 = (slot % font.per_row) * (font.cell_width + 1);
        int y0 = (slot / font.per_row) * (font.cell_height + 1);
        std::vector<uint8_t>& original = font.original[i];
        if (original.empty()) {
            original.resize(static_cast<size_t>(font.cell_width) * font.cell_height);
            for (int y = 0; y < font.cell_height; y++) {
                for (int x = 0; x < font.cell_width; x++) {
                    original[static_cast<size_t>(y) * font.cell_width + x] = static_cast<uint8_t>(get_pixel(font, sheet, x0 + x, y0 + y));
                }
            }
        }
        int size = std::min(font.baseline, font.width[i]) - 2;
        bool redraw = prompts[i].look != Look::Original && size > 4;
        Coverage icon(std::max(size, 1));
        if (redraw) {
            draw_prompt(icon, prompts[i]);
        }
        int left = (font.width[i] - size) / 2;
        int top = std::max(0, font.baseline - size - 1);
        for (int y = 0; y < font.cell_height; y++) {
            for (int x = 0; x < font.cell_width; x++) {
                int level = original[static_cast<size_t>(y) * font.cell_width + x];
                if (redraw) {
                    int ix = x - left;
                    int iy = y - top;
                    level = ix >= 0 && iy >= 0 && ix < size && iy < size ? static_cast<int>(std::lround(icon.at(ix, iy) * kLevels)) : 0;
                }
                set_pixel(font, sheet, x0 + x, y0 + y, level);
            }
        }
    }
}

constexpr uint32_t kTplMagic = 0x0020af30;
constexpr uint32_t kFormatCi8 = 9;
constexpr uint32_t kPaletteRgb5a3 = 2;
constexpr int kMaxPictures = 12;

enum class Spot { Bubble, Title, Key };

struct PictureKind {
    Spot spot;
    int width;
    int height;
    int colours;
};

constexpr PictureKind kPictureKinds[] = {{Spot::Bubble, 110, 71, 80}, {Spot::Title, 290, 34, 64}, {Spot::Key, 32, 32, 32}, {Spot::Key, 32, 32, 16}};

struct KeyPicture {
    uint32_t hash;
    int button;
};

constexpr KeyPicture kKeyPictures[] = {{0x655c46a8, kB},   {0xd6243997, kOne},  {0xcefa5504, kTwo},
                                       {0x6986a145, kPlus}, {0x8f1f1dab, kMinus}, {0x3cf3172d, kMove}};

struct Picture {
    const PictureKind* kind = nullptr;
    uint32_t tpl = 0;
    uint32_t header = 0;
    uint32_t image = 0;
    std::vector<std::array<int, 4>> colours;
    std::vector<uint8_t> original;
    float cx = 0.0f;
    float cy = 0.0f;
    float ring = 0.0f;
    std::array<int, 3> ink{};
    int button = kTwo;
};

std::vector<Picture> g_pictures;
std::array<Prompt, kButtons> g_prompts;
bool g_prompts_ready = false;

uint32_t ci8_byte(const Picture& picture, int x, int y) {
    int tiles = (picture.kind->width + 7) / 8;
    return picture.image + static_cast<uint32_t>(((y / 4) * tiles + x / 8) * 32 + (y % 4) * 8 + x % 8);
}

const std::array<int, 4>& colour_at(const Picture& picture, int x, int y) {
    return picture.colours[picture.original[static_cast<size_t>(y) * picture.kind->width + x]];
}

bool picture_here(const Picture& picture) {
    return rd32(picture.tpl) == kTplMagic && rd32(picture.tpl + 4) == 1 && rd32(rd32(picture.tpl + 8)) == picture.header && rd32(picture.header + 8) == picture.image;
}

uint8_t nearest(const Picture& picture, int r, int g, int b, int a) {
    int best = 0;
    long best_distance = -1;
    for (size_t i = 0; i < picture.colours.size(); i++) {
        const std::array<int, 4>& c = picture.colours[i];
        long dr = c[0] - r;
        long dg = c[1] - g;
        long db = c[2] - b;
        long da = c[3] - a;
        long distance = (dr * dr + dg * dg + db * db) * (c[3] + a) / 510 + 4 * da * da;
        if (best_distance < 0 || distance < best_distance) {
            best_distance = distance;
            best = static_cast<int>(i);
        }
    }
    return static_cast<uint8_t>(best);
}

bool find_spot(Picture& picture) {
    int width = picture.kind->width;
    int height = picture.kind->height;
    if (picture.kind->spot == Spot::Key) {
        int darkest = 255;
        for (const std::array<int, 4>& c : picture.colours) {
            int high = std::max({c[0], c[1], c[2]});
            if (c[3] >= 250 && high < darkest) {
                darkest = high;
                picture.ink = {c[0], c[1], c[2]};
            }
        }
        picture.cx = width / 2.0f;
        picture.cy = height / 2.0f;
        picture.ring = width / 2.0f - 1.0f;
        return darkest < 160;
    }
    if (picture.kind->spot == Spot::Title) {
        int right = -1;
        for (int x = width - 1; x >= 0 && right < 0; x--) {
            for (int y = 0; y < height; y++) {
                if (colour_at(picture, x, y)[3] >= 128) {
                    right = x;
                    break;
                }
            }
        }
        picture.ring = height / 2.0f;
        picture.cx = right + 1.0f - picture.ring;
        picture.cy = height / 2.0f;
        return right > height;
    }
    int left = width;
    int top = height;
    int right = -1;
    int bottom = -1;
    int darkest = 255;
    for (int y = 0; y < height; y++) {
        for (int x = 0; x < width; x++) {
            const std::array<int, 4>& c = colour_at(picture, x, y);
            int high = std::max({c[0], c[1], c[2]});
            int low = std::min({c[0], c[1], c[2]});
            if (c[3] >= 250 && high - low < 16 && high < 160) {
                left = std::min(left, x);
                right = std::max(right, x);
                top = std::min(top, y);
                bottom = std::max(bottom, y);
                if (high < darkest) {
                    darkest = high;
                    picture.ink = {c[0], c[1], c[2]};
                }
            }
        }
    }
    if (right < left || bottom < top) {
        return false;
    }
    picture.cx = (left + right + 1) / 2.0f;
    picture.cy = (top + bottom + 1) / 2.0f;
    picture.ring = std::max(right - left + 1, bottom - top + 1) / 2.0f;
    return picture.ring >= 5.0f;
}

void restore_picture(const Picture& picture) {
    for (int y = 0; y < picture.kind->height; y++) {
        for (int x = 0; x < picture.kind->width; x++) {
            wr8(ci8_byte(picture, x, y), picture.original[static_cast<size_t>(y) * picture.kind->width + x]);
        }
    }
}

float spread(const Coverage& icon, int x, int y, int reach) {
    float best = 0.0f;
    for (int dy = -reach; dy <= reach; dy++) {
        for (int dx = -reach; dx <= reach; dx++) {
            int ix = x + dx;
            int iy = y + dy;
            if (dx * dx + dy * dy > reach * reach || ix < 0 || iy < 0 || ix >= icon.size() || iy >= icon.size()) {
                continue;
            }
            best = std::max(best, icon.at(ix, iy));
        }
    }
    return best;
}

void draw_picture(const Picture& picture, const Prompt& prompt) {
    restore_picture(picture);
    if (prompt.look == Look::Original) {
        return;
    }
    if (picture.kind->spot == Spot::Key) {
        int size = static_cast<int>(picture.ring * 0.75f) * 2;
        Coverage icon(size);
        draw_prompt(icon, prompt);
        float left = picture.cx - size / 2.0f;
        float top = picture.cy - size / 2.0f;
        for (int y = 0; y < picture.kind->height; y++) {
            for (int x = 0; x < picture.kind->width; x++) {
                float distance = std::hypot(x + 0.5f - picture.cx, y + 0.5f - picture.cy);
                uint8_t index;
                if (distance > picture.ring + 0.5f) {
                    index = nearest(picture, 0, 0, 0, 0);
                } else if (distance > picture.ring - 1.0f) {
                    index = nearest(picture, picture.ink[0], picture.ink[1], picture.ink[2], 255);
                } else {
                    int ix = static_cast<int>(std::floor(x - left));
                    int iy = static_cast<int>(std::floor(y - top));
                    float a = ix >= 0 && iy >= 0 && ix < size && iy < size ? icon.at(ix, iy) : 0.0f;
                    auto mix = [a](int ink) { return static_cast<int>(std::lround(255.0f + (ink - 255.0f) * a)); };
                    index = nearest(picture, mix(picture.ink[0]), mix(picture.ink[1]), mix(picture.ink[2]), 255);
                }
                wr8(ci8_byte(picture, x, y), index);
            }
        }
        return;
    }
    bool title = picture.kind->spot == Spot::Title;
    int size = static_cast<int>(std::lround(picture.ring * 2.0f)) + (title ? -4 : 2);
    Coverage icon(size);
    draw_prompt(icon, prompt);
    float wipe = picture.ring + 1.5f;
    float left = picture.cx - size / 2.0f;
    float top = picture.cy - size / 2.0f;
    for (int y = 0; y < picture.kind->height; y++) {
        for (int x = 0; x < picture.kind->width; x++) {
            int ix = static_cast<int>(std::floor(x - left));
            int iy = static_cast<int>(std::floor(y - top));
            bool wiped = std::hypot(x + 0.5f - picture.cx, y + 0.5f - picture.cy) <= wipe;
            if (!wiped) {
                float a = !title && ix >= 0 && iy >= 0 && ix < size && iy < size ? icon.at(ix, iy) : 0.0f;
                if (a <= 0.0f) {
                    continue;
                }
                const std::array<int, 4>& under = colour_at(picture, x, y);
                auto blend = [a](int base, int ink) { return static_cast<int>(std::lround(base + (ink - base) * a)); };
                wr8(ci8_byte(picture, x, y), nearest(picture, blend(under[0], picture.ink[0]), blend(under[1], picture.ink[1]), blend(under[2], picture.ink[2]), under[3]));
                continue;
            }
            uint8_t index;
            if (title) {
                float core = ix >= 0 && iy >= 0 && ix < size && iy < size ? icon.at(ix, iy) : 0.0f;
                float edge = std::min(1.0f, spread(icon, ix, iy, 1) * 1.5f);
                int grey = static_cast<int>(0x66 + (255 - 0x66) * std::min(1.0f, core * 2.0f));
                index = nearest(picture, grey, grey, grey, static_cast<int>(edge * 255.0f));
            } else {
                float a = ix >= 0 && iy >= 0 && ix < size && iy < size ? icon.at(ix, iy) : 0.0f;
                auto mix = [a](int ink) { return static_cast<int>(std::lround(255.0f + (ink - 255.0f) * a)); };
                index = nearest(picture, mix(picture.ink[0]), mix(picture.ink[1]), mix(picture.ink[2]), 255);
            }
            wr8(ci8_byte(picture, x, y), index);
        }
    }
}

}

namespace {

struct ControlPicture {
    uint32_t tpl = 0;
    uint32_t image = 0;
    uint32_t palette = 0;
    uint32_t content = 0;
    uint32_t drawn = 0;
    ControlStep step;
};

struct GuestPicture {
    uint32_t image = 0;
    uint32_t palette = 0;
    size_t bytes = 0;
};

std::vector<ControlPicture> g_control_pictures;
ControlPrompts g_controls;
std::string g_controls_drawn;
uint32_t g_controls_version = 1;

GuestPicture control_picture_at(uint32_t tpl) {
    GuestPicture result;
    if (rd32(tpl) != kTplMagic || rd32(tpl + 4) != 1) {
        return result;
    }
    const uint32_t header = rd32(rd32(tpl + 8));
    if (!header) {
        return result;
    }
    const ControlKind* kind = find_control_kind(rd32(header + 4), rd16(header + 2), rd16(header));
    const uint32_t palette = rd32(rd32(tpl + 8) + 4);
    if (kind && (kind->format != kControlCi8 || (palette && rd32(palette + 4) == kPaletteRgb5a3))) {
        result = {rd32(header + 8), kind->format == kControlCi8 ? palette : 0, kind->bytes};
    }
    return result;
}

void note_control_picture(uint32_t tpl) {
    const GuestPicture picture = control_picture_at(tpl);
    if (!picture.image || real_wiimote::present(0)) {
        return;
    }
    const uint32_t content = control_fingerprint(host(picture.image), picture.bytes);
    const auto same = std::find_if(g_control_pictures.begin(), g_control_pictures.end(), [&](const ControlPicture& entry) { return entry.image == picture.image; });
    if (same != g_control_pictures.end()) {
        if (same->tpl == tpl && same->content == content) {
            return;
        }
        g_control_pictures.erase(same);
    }
    if (const ControlStep* step = find_control_step(content)) {
        g_control_pictures.erase(std::remove_if(g_control_pictures.begin(), g_control_pictures.end(),
                                                [](const ControlPicture& entry) { return control_picture_at(entry.tpl).image != entry.image; }),
                                 g_control_pictures.end());
        g_control_pictures.push_back({tpl, picture.image, picture.palette, content, 0, *step});
    }
}

void draw_control_pictures() {
    constexpr int kEachFrame = 1;
    int left = kEachFrame;
    for (size_t i = 0; i < g_control_pictures.size() && left > 0; i++) {
        ControlPicture& entry = g_control_pictures[i];
        if (entry.drawn == g_controls_version) {
            continue;
        }
        const GuestPicture now = control_picture_at(entry.tpl);
        if (now.image != entry.image || control_fingerprint(host(now.image), now.bytes) != entry.content) {
            g_control_pictures.erase(g_control_pictures.begin() + static_cast<std::ptrdiff_t>(i--));
            continue;
        }
        const int attraction = chosen_attraction();
        if (entry.step.scene == ControlScene::Bomb) {
            draw_bomb_label(g_controls.two, host(entry.image));
        } else {
            const ControlImage image = draw_control_picture(step_in_attraction(entry.step, attraction), g_controls, attraction);
            std::vector<uint16_t> palette;
            const std::vector<uint8_t> data = entry.palette ? encode_ci8(image, rd16(entry.palette), palette) : encode_cmpr(image);
            for (size_t colour = 0; colour < palette.size(); colour++) {
                wr16(rd32(entry.palette + 8) + 2 * static_cast<uint32_t>(colour), palette[colour]);
            }
            std::memcpy(host(entry.image), data.data(), std::min(data.size(), now.bytes));
        }
        entry.content = control_fingerprint(host(entry.image), now.bytes);
        entry.drawn = g_controls_version;
        left--;
    }
}

Prompt shown_prompt(int button, Look look, const char* text) {
    Prompt prompt;
    if (!touch::in_use()) {
        prompt = input::gamepad_in_use() ? pad_prompt(button) : key_prompt(button);
    }
    if (prompt.look == Look::Original) {
        prompt.look = look;
        prompt.text = text;
    }
    return prompt;
}

void update_controls() {
    ControlPrompts controls;
    controls.pad = touch::in_use() || input::gamepad_in_use();
    controls.a = shown_prompt(kA, Look::Face, "A");
    controls.one = shown_prompt(kOne, Look::Face, "1");
    controls.two = shown_prompt(kTwo, Look::Face, "2");
    controls.shake = shown_prompt(kShake, Look::Shake, "");
    controls.move = shown_prompt(kMove, Look::Arrows, "");
    const std::string key = std::to_string(chosen_attraction()) + (controls.pad ? "pad" : "keys") + describe(controls.a) + describe(controls.one) + describe(controls.two) + describe(controls.shake) + describe(controls.move);
    if (key != g_controls_drawn) {
        g_controls_drawn = key;
        g_controls = controls;
        g_controls_version++;
    }
}

}

void update_prompts() {
    draw_control_pictures();
    if (g_fonts.empty() && g_pictures.empty() && g_control_pictures.empty()) {
        return;
    }
#ifdef WP_3DS
    constexpr uint32_t kCheckEvery = 30;
    static uint32_t calls = 0;
    if (!g_drawn.empty() && ++calls % kCheckEvery != 0) {
        return;
    }
#endif
    g_fonts.erase(std::remove_if(g_fonts.begin(), g_fonts.end(), [](const Font& font) { return !still_loaded(font); }), g_fonts.end());
    g_pictures.erase(std::remove_if(g_pictures.begin(), g_pictures.end(), [](const Picture& picture) { return !picture_here(picture); }), g_pictures.end());
    update_controls();
    std::array<Prompt, kButtons> prompts;
    static const settings::LiveFlag icons("game.button_icons", "WP_BUTTON_ICONS");
    bool original = real_wiimote::present(0) || !icons() || touch::in_use();
    bool pad = input::gamepad_in_use();
    std::string key = original ? "wii" : pad ? "pad" : "keys";
    for (int i = 0; i < kButtons && !original; i++) {
        prompts[i] = pad ? pad_prompt(i) : key_prompt(i);
        key += describe(prompts[i]);
    }
    if (prompts[kShake].look == Look::Original) {
        prompts[kShake].look = Look::Shake;
    }
    if (key == g_drawn) {
        return;
    }
    g_drawn = key;
    g_prompts = prompts;
    g_prompts_ready = true;
    for (Font& font : g_fonts) {
        draw_font(font, prompts);
    }
    for (const Picture& picture : g_pictures) {
        draw_picture(picture, prompts[picture.button]);
    }
}

void message_file_init(Cpu& c, HleFunction original) {
    constexpr uint32_t kFileSize = 0x12;
    constexpr uint32_t kLargestFile = 0x200000;
    const uint32_t file = c.r[3];
    if (file && !real_wiimote::present(0)) {
        const uint32_t size = rd16(file + kFileSize) << 16 | rd16(file + kFileSize + 2);
        const int changed = size <= kLargestFile ? correct_control_texts(host(file), size) : 0;
        if (changed > 0) {
            log::write("game", "message file %08x: %d texts name the player's own controls", file, changed);
        }
    }
    original(c);
}

void texture_bind(Cpu& c, HleFunction original) {
    uint32_t tpl = c.r[3];
    original(c);
    if (!tpl || rd32(tpl) != kTplMagic || rd32(tpl + 4) != 1) {
        return;
    }
    note_control_picture(tpl);
    uint32_t header = rd32(rd32(tpl + 8));
    uint32_t palette = rd32(rd32(tpl + 8) + 4);
    if (!header || !palette || rd32(header + 4) != kFormatCi8 || rd32(palette + 4) != kPaletteRgb5a3) {
        return;
    }
    const PictureKind* kind = nullptr;
    for (const PictureKind& candidate : kPictureKinds) {
        if (rd16(header + 2) == candidate.width && rd16(header) == candidate.height && rd16(palette) == candidate.colours) {
            kind = &candidate;
        }
    }
    if (!kind) {
        return;
    }
    int button = kTwo;
    if (kind->spot == Spot::Key) {
        uint32_t hash = 0x811c9dc5;
        for (uint32_t i = 0; i < static_cast<uint32_t>(kind->width * kind->height); i++) {
            hash = (hash ^ rd8(rd32(header + 8) + i)) * 0x01000193;
        }
        auto known = std::find_if(std::begin(kKeyPictures), std::end(kKeyPictures), [hash](const KeyPicture& entry) { return entry.hash == hash; });
        if (known == std::end(kKeyPictures)) {
            return;
        }
        button = known->button;
    }
    g_pictures.erase(std::remove_if(g_pictures.begin(), g_pictures.end(), [tpl](const Picture& picture) { return picture.tpl == tpl || !picture_here(picture); }),
                     g_pictures.end());
    if (static_cast<int>(g_pictures.size()) >= kMaxPictures) {
        return;
    }
    Picture picture;
    picture.kind = kind;
    picture.tpl = tpl;
    picture.button = button;
    picture.header = header;
    picture.image = rd32(header + 8);
    uint32_t data = rd32(palette + 8);
    for (int i = 0; i < kind->colours; i++) {
        uint16_t value = rd16(data + 2 * static_cast<uint32_t>(i));
        if (value & 0x8000) {
            picture.colours.push_back({(value >> 10 & 31) * 255 / 31, (value >> 5 & 31) * 255 / 31, (value & 31) * 255 / 31, 255});
        } else {
            picture.colours.push_back({(value >> 8 & 15) * 17, (value >> 4 & 15) * 17, (value & 15) * 17, (value >> 12 & 7) * 255 / 7});
        }
    }
    picture.original.resize(static_cast<size_t>(kind->width) * kind->height);
    for (int y = 0; y < kind->height; y++) {
        for (int x = 0; x < kind->width; x++) {
            uint8_t index = rd8(ci8_byte(picture, x, y));
            picture.original[static_cast<size_t>(y) * kind->width + x] = index < kind->colours ? index : 0;
        }
    }
    if (!find_spot(picture)) {
        return;
    }
    log::write("game", "button picture %08x (%dx%d): disc at %.1f, %.1f, radius %.1f", tpl, kind->width, kind->height, picture.cx, picture.cy, picture.ring);
    if (g_prompts_ready) {
        draw_picture(picture, g_prompts[picture.button]);
    }
    g_pictures.push_back(std::move(picture));
    if (!g_prompts_ready) {
        g_drawn.clear();
        update_prompts();
    }
}

float text_width(uint32_t text, uint32_t length, float scale, float spacing) {
    constexpr uint16_t kTag = 0x0E;
    constexpr uint16_t kIconTags = 2;
    if (g_fonts.empty()) {
        return 0.0f;
    }
    const Font& font = g_fonts.front();
    float widest = 0.0f;
    float width = 0.0f;
    for (uint32_t i = 0; i < length; i++) {
        const uint16_t code = rd16(text + 2 * i);
        if (code == 0) {
            break;
        }
        int glyph_wide = -1;
        if (code == kTag) {
            glyph_wide = rd16(text + 2 * i + 2) == kIconTags ? font.cell_width : -1;
            i += 3 + rd16(text + 2 * i + 6) / 2;
        } else if (const int glyph = glyph_of(font.address, code); glyph >= 0) {
            glyph_wide = glyph_width(font.address, glyph, 2);
        }
        if (code == '\n') {
            width = 0.0f;
        } else if (glyph_wide >= 0) {
            width += static_cast<float>(glyph_wide) * scale + spacing;
        }
        widest = std::max(widest, width);
    }
    return widest;
}

void font_resource(Cpu& c, HleFunction original) {
    uint32_t address = c.r[4];
    original(c);
    if (!address || (rd32(address) != kFontPacked && rd32(address) != kFontReady)) {
        return;
    }
    for (const Font& font : g_fonts) {
        if (font.address == address) {
            return;
        }
    }
    if (static_cast<int>(g_fonts.size()) >= kMaxFonts) {
        return;
    }
    uint32_t end = address + rd32(address + 8);
    uint32_t block = address + rd16(address + 0xc);
    while (block + 8 <= end && rd32(block) != kGlyphBlock) {
        if (rd32(block + 4) < 8) {
            return;
        }
        block += rd32(block + 4);
    }
    if (block + 0x20 > end) {
        return;
    }
    Font font;
    font.address = address;
    font.glyph_block = block;
    font.cell_width = rd8(block + 8);
    font.cell_height = rd8(block + 9);
    font.baseline = static_cast<int8_t>(rd8(block + 10));
    font.sheet_size = rd32(block + 12);
    font.per_row = rd16(block + 20);
    font.per_sheet = rd16(block + 20) * rd16(block + 22);
    font.sheet_width = rd16(block + 24);
    uint32_t sheets = rd32(block + 28);
    font.sheets = sheets >= 0x80000000u ? sheets : address + sheets;
    if (rd16(block + 18) != kFormatI4 || font.cell_width * font.cell_height > kMaxCell || font.per_sheet == 0 || font.sheet_width < 8) {
        return;
    }
    bool any = false;
    for (int i = 0; i < kButtons; i++) {
        font.glyph[i] = glyph_of(address, static_cast<uint16_t>(kFirstButton + i));
        font.width[i] = font.cell_width;
        if (font.glyph[i] >= 0) {
            any = true;
            int width = glyph_width(address, font.glyph[i], 1);
            if (width > 0 && width < font.cell_width) {
                font.width[i] = width;
            }
        }
    }
    if (!any) {
        return;
    }
    log::write("game", "font %08x: cells %dx%d, baseline %d, button glyphs from %d, %d wide", address, font.cell_width, font.cell_height, font.baseline, font.glyph[0],
               font.width[1]);
    g_fonts.push_back(std::move(font));
    g_drawn.clear();
    update_prompts();
}

}
