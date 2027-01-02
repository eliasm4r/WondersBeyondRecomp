#include "wp/menu_art.h"

#include <algorithm>
#include <array>
#include <atomic>
#include <cmath>
#include <filesystem>
#include <map>
#include <mutex>
#include <thread>
#include <tuple>
#include <unordered_map>
#include <unordered_set>
#include <vector>

#include "wp/custom_textures.h"
#include "wp/disc.h"
#include "wp/disc_textures.h"
#include "wp/game.h"
#include "wp/settings.h"

namespace wp::menu_art {

namespace {

using canvas::Canvas;
using gx::disc_textures::Picture;

struct Source {
    Art art;
    const char* file;
    const char* name;
};

// The sign carries a text, so each language of the disc has its own.
constexpr Source kSources[] = {
    {Art::Sign, "MenuRichBattle.dac", "tex1_332x128_42b6183f390182fc_6f7dab77c0c613e5_9"},
    {Art::Sign, "MenuRichBattle_Fr.dac", "tex1_332x128_7b4446b20112c21d_5fdc68ae64de5555_9"},
    {Art::Sign, "MenuRichBattle_Ge.dac", "tex1_332x128_77de3fc99b198d42_fffa8bda4b3f5259_9"},
    {Art::Sign, "MenuRichBattle_It.dac", "tex1_332x128_85508701ff549601_aafcd4666cb72f03_9"},
    {Art::Sign, "MenuRichBattle_Sp.dac", "tex1_332x128_ea672d30b09b0ee5_1730e307c37af4fc_9"},
    {Art::Portrait, "PokemonIcon.dac", "tex1_64x64_f5b9349241b886f1_fbb07977ae6258b5_9"},
    {Art::Star, "MenuAchievement.dac", "tex1_32x39_e468fe37f9cf302a_36b5e74f6621567d_9"},
    {Art::Pikachu, "MenuAttraction.dac", "tex1_34x34_039155d43555f597_6a037ced48d0ef18_9"},
    {Art::Oshawott, "MenuAttraction.dac", "tex1_34x34_e6dc974d68ee550b_94e6e03b024f75f9_9"},
    {Art::Snivy, "MenuAttraction.dac", "tex1_34x34_9977830f13c26a3e_9f957339c0099dc5_9"},
    {Art::Tepig, "MenuAttraction.dac", "tex1_34x34_7a5e6bc115982b87_812c1e5f184362cb_9"},
};

constexpr int kPlain = -1;
constexpr int kBlocky = -2;

std::mutex g_mutex;
std::array<Picture, static_cast<size_t>(Art::Count)> g_pictures;
std::map<std::tuple<int, int, int, int>, Picture> g_scaled;
std::atomic<uint32_t> g_version{0};

uint32_t pack(float r, float g, float b, float a) {
    auto byte = [](float value) { return static_cast<uint32_t>(std::clamp(std::lround(value), 0L, 255L)); };
    return byte(a) << 24 | byte(r) << 16 | byte(g) << 8 | byte(b);
}

// Wipes the text of the sign by drawing its paper again from one side to the other.
void wipe_sign(Picture& sign) {
    uint32_t left = sign.width * 59 / 332;
    uint32_t right = sign.width * 270 / 332;
    for (uint32_t y = sign.height * 76 / 128; y < sign.height * 111 / 128; y++) {
        uint32_t* row = &sign.pixels[static_cast<size_t>(y) * sign.width];
        uint32_t from = row[left];
        uint32_t to = row[right];
        for (uint32_t x = left; x <= right; x++) {
            float t = static_cast<float>(x - left) / static_cast<float>(right - left);
            uint32_t mixed = 0;
            for (int shift = 0; shift < 32; shift += 8) {
                float a = static_cast<float>(from >> shift & 0xFF);
                float b = static_cast<float>(to >> shift & 0xFF);
                mixed |= static_cast<uint32_t>(a + (b - a) * t + 0.5f) << shift;
            }
            row[x] = mixed;
        }
    }
}

void load() {
    std::filesystem::path larger = std::filesystem::path(game::description().textures_directory) / "load" / "hd";
    bool custom = settings::flag("video.custom_textures", nullptr);
    std::array<Picture, static_cast<size_t>(Art::Count)> pictures;
    std::map<std::string, std::unordered_set<std::string>> wanted;
    for (const Source& source : kSources) {
        Picture& picture = pictures[static_cast<size_t>(source.art)];
        std::error_code error;
        std::filesystem::path file = larger / (std::string(source.name) + ".png");
        if (picture.pixels.empty() && !(custom && std::filesystem::exists(file, error) && gx::custom_textures::decode_png(file, picture.pixels, picture.width, picture.height))) {
            picture = {};
            wanted[source.file].insert(source.name);
        }
    }
    for (const auto& [file, names] : wanted) {
        if (file.rfind("MenuRichBattle", 0) == 0 && !pictures[static_cast<size_t>(Art::Sign)].pixels.empty()) {
            continue;
        }
        std::unordered_map<std::string, Picture> found = gx::disc_textures::find(disc::root() + "/files/Archive/" + file, names);
        for (const Source& source : kSources) {
            auto picture = found.find(source.name);
            if (file == source.file && picture != found.end()) {
                pictures[static_cast<size_t>(source.art)] = std::move(picture->second);
            }
        }
    }
    for (Picture& picture : pictures) {
        if (picture.pixels.size() != static_cast<size_t>(picture.width) * picture.height) {
            picture = {};
        }
        for (uint32_t& p : picture.pixels) {
            p = (p & 0xFF00FF00u) | (p & 0xFFu) << 16 | (p >> 16 & 0xFFu);
        }
    }
    if (!pictures[0].pixels.empty()) {
        wipe_sign(pictures[0]);
    }
    std::lock_guard<std::mutex> lock(g_mutex);
    g_pictures = std::move(pictures);
    g_scaled.clear();
    g_version++;
}

Picture scaled(const Picture& source, int width, int height) {
    Picture result;
    result.width = static_cast<uint32_t>(width);
    result.height = static_cast<uint32_t>(height);
    result.pixels.resize(static_cast<size_t>(width) * height);
    float step_x = static_cast<float>(source.width) / static_cast<float>(width);
    float step_y = static_cast<float>(source.height) / static_cast<float>(height);
    float reach_x = std::max(1.0f, step_x);
    float reach_y = std::max(1.0f, step_y);
    for (int y = 0; y < height; y++) {
        float from_y = (y + 0.5f) * step_y - reach_y / 2;
        for (int x = 0; x < width; x++) {
            float from_x = (x + 0.5f) * step_x - reach_x / 2;
            float sum[4] = {};
            float weights = 0.0f;
            for (int sy = static_cast<int>(std::floor(from_y)); sy < from_y + reach_y; sy++) {
                float wy = std::min(from_y + reach_y, sy + 1.0f) - std::max(from_y, static_cast<float>(sy));
                if (wy <= 0.0f) {
                    continue;
                }
                for (int sx = static_cast<int>(std::floor(from_x)); sx < from_x + reach_x; sx++) {
                    float weight = wy * (std::min(from_x + reach_x, sx + 1.0f) - std::max(from_x, static_cast<float>(sx)));
                    if (weight <= 0.0f) {
                        continue;
                    }
                    weights += weight;
                    if (sx < 0 || sy < 0 || sx >= static_cast<int>(source.width) || sy >= static_cast<int>(source.height)) {
                        continue;
                    }
                    uint32_t p = source.pixels[static_cast<size_t>(sy) * source.width + sx];
                    float alpha = static_cast<float>(p >> 24) * weight;
                    sum[0] += static_cast<float>(p >> 16 & 0xFF) * alpha;
                    sum[1] += static_cast<float>(p >> 8 & 0xFF) * alpha;
                    sum[2] += static_cast<float>(p & 0xFF) * alpha;
                    sum[3] += alpha;
                }
            }
            if (sum[3] > 0.0f) {
                result.pixels[static_cast<size_t>(y) * width + x] = pack(sum[0] / sum[3], sum[1] / sum[3], sum[2] / sum[3], sum[3] / weights);
            }
        }
    }
    return result;
}

// Turns the yellow of the star into bronze, silver or diamond.
void tint(Picture& star, int tier) {
    constexpr float kTints[4][3] = {{224, 148, 92}, {214, 222, 230}, {0, 0, 0}, {120, 214, 250}};
    if (tier == 2) {
        return;
    }
    const float* wanted = kTints[std::clamp(tier, 0, 3)];
    for (uint32_t& p : star.pixels) {
        float r = static_cast<float>(p >> 16 & 0xFF);
        float g = static_cast<float>(p >> 8 & 0xFF);
        float b = static_cast<float>(p & 0xFF);
        float high = std::max({r, g, b});
        float low = std::min({r, g, b});
        if (high < 1.0f || (high - low) / high < 0.2f || g < b || g < r * 0.5f) {
            continue;
        }
        float light = high / 255.0f;
        float pale = low / high;
        auto shade = [&](float value) { return std::min(255.0f, (value + (255.0f - value) * pale * 0.8f) * (0.35f + 0.65f * light)); };
        p = (p & 0xFF000000u) | (pack(shade(wanted[0]), shade(wanted[1]), shade(wanted[2]), 0) & 0xFFFFFFu);
    }
}

const Picture* sized(Art art, int width, int height, int look) {
    const Picture& source = g_pictures[static_cast<size_t>(art)];
    if (source.pixels.empty() || width <= 0 || height <= 0) {
        return nullptr;
    }
    auto key = std::make_tuple(static_cast<int>(art), width, height, look);
    auto found = g_scaled.find(key);
    if (found == g_scaled.end()) {
        if (g_scaled.size() > 64) {
            g_scaled.clear();
        }
        Picture made;
        if (look == kBlocky) {
            constexpr int kBlocks = 16;
            Picture small = scaled(source, kBlocks, kBlocks);
            made.width = static_cast<uint32_t>(width);
            made.height = static_cast<uint32_t>(height);
            for (int y = 0; y < height; y++) {
                for (int x = 0; x < width; x++) {
                    made.pixels.push_back(small.pixels[static_cast<size_t>(y * kBlocks / height) * kBlocks + x * kBlocks / width]);
                }
            }
        } else {
            made = scaled(source, width, height);
            if (look >= 0) {
                tint(made, look);
            }
        }
        found = g_scaled.emplace(key, std::move(made)).first;
    }
    return &found->second;
}

bool blit(Canvas& canvas, const Picture* picture, int left, int top, int from, int to, unsigned opacity) {
    if (!picture) {
        return false;
    }
    for (int y = 0; y < static_cast<int>(picture->height); y++) {
        for (int x = from; x < to; x++) {
            uint32_t color = picture->pixels[static_cast<size_t>(y) * picture->width + x];
            if (color >> 24) {
                canvas.blend(left + x, top + y, color, opacity);
            }
        }
    }
    return true;
}

using Points = std::vector<std::array<float, 2>>;

// The game's own button, with corners that keep their shape at every length.
Points ticket_shape(float left, float top, float width, float height, float inset) {
    float h = height;
    float right = left + width;
    return {{left + h * 0.12f + inset * 0.8f, top + h * 0.05f + inset}, {right - h * 0.14f - inset * 0.8f, top + h * 0.07f + inset},
            {right - h * 0.02f - inset * 1.1f, top + h * 0.47f},         {right - h * 0.12f - inset * 0.8f, top + h * 0.95f - inset},
            {left + h * 0.15f + inset * 0.8f, top + h * 0.93f - inset},  {left + h * 0.01f + inset * 1.1f, top + h * 0.57f}};
}

}

void prepare() {
    static std::once_flag once;
    std::call_once(once, [] { std::thread(load).detach(); });
}

uint32_t version() {
    return g_version.load();
}

bool draw(Canvas& canvas, Art art, int left, int top, int width, int height, unsigned opacity) {
    std::lock_guard<std::mutex> lock(g_mutex);
    return blit(canvas, sized(art, width, height, kPlain), left, top, 0, width, opacity);
}

bool draw_star(Canvas& canvas, int tier, int left, int top, int width, int height) {
    std::lock_guard<std::mutex> lock(g_mutex);
    return blit(canvas, sized(Art::Star, width, height, std::clamp(tier, 0, 3)), left, top, 0, width, 255);
}

bool draw_portrait(Canvas& canvas, int left, int top, int size, double sharp) {
    std::lock_guard<std::mutex> lock(g_mutex);
    int edge = static_cast<int>(std::lround(size * std::clamp(sharp, 0.0, 1.0)));
    return blit(canvas, sized(Art::Portrait, size, size, kPlain), left, top, 0, edge, 255) &&
           blit(canvas, sized(Art::Portrait, size, size, kBlocky), left, top, edge, size, 255);
}

void orange_ticket(Canvas& canvas, int left, int top, int width, int height) {
    float x = static_cast<float>(left);
    float y = static_cast<float>(top);
    float w = static_cast<float>(width);
    float h = static_cast<float>(height);
    canvas.fill_polygon(ticket_shape(x, y, w, h, 0.0f), 0xFFFF9500);
    canvas.fill_polygon(ticket_shape(x, y, w, h, h * 0.035f), 0xFFFFE81E);
    Points inside = ticket_shape(x, y, w, h, h * 0.105f);
    canvas.fill_polygon(inside, 0xFFFF7D20);
    float middle = y + h * 0.5f;
    canvas.fill_polygon({inside[0], inside[1], {inside[2][0], middle}, {inside[5][0], middle}}, 0x24FFFFFF);
}

void paper_ticket(Canvas& canvas, int left, int top, int width, int height) {
    constexpr int kTeeth = 7;
    float h = static_cast<float>(height);
    float tooth = h / (kTeeth * 2);
    auto shape = [&](float x, float y, float right) {
        Points points;
        for (int i = 0; i <= kTeeth * 2; i++) {
            points.push_back({right - (i % 2 ? tooth : 0.0f), y + tooth * static_cast<float>(i)});
        }
        for (int i = kTeeth * 2; i >= 0; i--) {
            points.push_back({x + (i % 2 ? tooth : 0.0f), y + tooth * static_cast<float>(i)});
        }
        return points;
    };
    float x = static_cast<float>(left);
    float y = static_cast<float>(top);
    float right = x + static_cast<float>(width);
    float drop = h * 0.03f;
    canvas.fill_polygon(shape(x - drop, y + drop * 2, right + drop), 0x28000000);
    canvas.fill_polygon(shape(x - drop / 2, y + drop, right + drop / 2), 0x40000000);
    canvas.fill_polygon(shape(x, y, right), 0xFFFFFFFF);
    float fold = h * 0.26f;
    canvas.fill_polygon({{right - fold - h * 1.35f, y + h}, {right - fold - h * 0.35f, y}, {right - fold, y}, {right - fold, y + h}}, 0xFFF1F0F4);
    int line = std::max(1, height / 90);
    for (int edge : {static_cast<int>(x + fold * 0.8f), static_cast<int>(right - fold * 0.8f)}) {
        for (int at = top + height / 20; at < top + height - height / 20; at += height / 14) {
            canvas.fill(edge, at, edge + line, at + height / 28, 0xFFC9C6CF);
        }
    }
}

void shadow(Canvas& canvas, int left, int top, int right, int bottom, int radius, int blur, unsigned strength) {
    for (int y = std::max(0, top - blur); y < std::min(canvas.height, bottom + blur); y++) {
        bool middle = y >= top + radius && y < bottom - radius;
        for (int x = std::max(0, left - blur); x < std::min(canvas.width, right + blur); x++) {
            if (middle && x >= left && x < right) {
                x = right - 1;
                continue;
            }
            float cx = std::clamp(x + 0.5f, static_cast<float>(left + radius), static_cast<float>(right - radius));
            float cy = std::clamp(y + 0.5f, static_cast<float>(top + radius), static_cast<float>(bottom - radius));
            float away = std::clamp(1.0f - (std::hypot(x + 0.5f - cx, y + 0.5f - cy) - static_cast<float>(radius)) / static_cast<float>(blur), 0.0f, 1.0f);
            canvas.blend(x, y, 0xFF000000, static_cast<unsigned>(away * away * static_cast<float>(strength)));
        }
    }
}

void panel(Canvas& canvas, int left, int top, int right, int bottom, int radius, int border, uint32_t edge) {
    shadow(canvas, left, top + border, right, bottom + border, radius, std::max(4, border * 3), 90);
    canvas.fill_round(left, top, right, bottom, radius, edge);
    canvas.fill_round(left + border, top + border, right - border, bottom - border, std::max(0, radius - border), kPaper);
}

void outlined(Canvas& canvas, const canvas::Face& face, uint32_t color, uint32_t edge, float width, const std::string& text, int left, int top, int right, int bottom,
              canvas::Align align, bool ellipsis) {
    constexpr int kAround = 12;
    int last_x = 0;
    int last_y = 0;
    for (int i = 0; i < kAround; i++) {
        double angle = 6.283185307179586 * i / kAround;
        int dx = static_cast<int>(std::lround(std::cos(angle) * width));
        int dy = static_cast<int>(std::lround(std::sin(angle) * width));
        if (i > 0 && dx == last_x && dy == last_y) {
            continue;
        }
        last_x = dx;
        last_y = dy;
        canvas.text(face, edge, text, left + dx, top + dy, right + dx, bottom + dy, align, ellipsis);
    }
    canvas.text(face, color, text, left, top, right, bottom, align, ellipsis);
}

canvas::Face fitted(canvas::FontId font, int pixel_height, const std::string& text, int width) {
    canvas::Face face = canvas::make_face(font, pixel_height);
    while (pixel_height > 8 && canvas::text_width(face, text) > static_cast<float>(width)) {
        face = canvas::make_face(font, --pixel_height);
    }
    return face;
}

}
