#include "wp/coop_sign.h"

#include <algorithm>
#include <cmath>
#include <functional>
#include <mutex>
#include <unordered_map>
#include <unordered_set>

#include "wp/canvas.h"
#include "wp/disc.h"
#include "wp/disc_textures.h"

namespace wp::coop_sign {

namespace {

using gx::disc_textures::Picture;

constexpr const char* kBoard = "tex1_770x480_7511b114a98c2a1f_ca51ac87a3689052_9";
constexpr const char* kRainbow = "tex1_327x186_eb9274a8f262c860_4bdeb31e4a9d47b1_9";
constexpr const char* kRibbon = "tex1_429x62_e8f1545534df459e_50a0778bb69e90a7_9";
constexpr const char* kGreen = "tex1_353x88_248328baad663875_e633328f06597c99_9";
constexpr const char* kOrange = "tex1_353x88_07fa11f77f408076_5ff75b0b22928af4_9";

struct Hero {
    const char* texture;
    float left, top, right, bottom;
    uint32_t back;
    uint32_t ring;
};

constexpr Hero kHeroes[] = {
    {"tex1_220x105_93b6e0cb1b600ce8_9e2fbf3b965e46ef_9", 78, 0, 183, 105, 0xFFFFB014, 0xFFFFD628},
    {"tex1_220x105_48ea69b541ddf3fa_7b9bfa5faccafb79_9", 92, 0, 184, 92, 0xFF46A0EB, 0xFF50AAFF},
    {"tex1_220x105_f06e7df3709f7448_5ba969e7cb552b7b_9", 72, 0, 172, 100, 0xFF46B946, 0xFF6EC83C},
    {"tex1_220x105_4084b2d9c414dbb8_65b6c177f543321e_9", 100, 0, 205, 105, 0xFFEB5F50, 0xFFFF8232},
};

constexpr uint32_t kOutline = 0xFF281406;
constexpr uint32_t kDark = 0xFF6B3918;
constexpr uint32_t kGold = 0xFFC69442;
constexpr uint32_t kWhite = 0xFFFFFFFF;

std::once_flag g_loaded;
std::unordered_map<std::string, Picture> g_pictures;

void load() {
    std::unordered_set<std::string> wanted{kBoard, kRainbow, kRibbon, kGreen, kOrange};
    for (const Hero& hero : kHeroes) {
        wanted.insert(hero.texture);
    }
    for (const char* file : {"/files/Archive/MenuStartMenu.dac", "/files/Archive/MenuAttractionMenu.dac"}) {
        for (auto& [name, picture] : gx::disc_textures::find(disc::root() + file, wanted)) {
            for (uint32_t& p : picture.pixels) {
                p = (p & 0xFF00FF00u) | (p & 0xFFu) << 16 | (p >> 16 & 0xFFu);
            }
            g_pictures[name] = std::move(picture);
        }
    }
}

const Picture* find(const char* name) {
    auto found = g_pictures.find(name);
    return found != g_pictures.end() && found->second.width > 0 ? &found->second : nullptr;
}

uint32_t sample(const Picture& picture, float x, float y) {
    x = std::clamp(x - 0.5f, 0.0f, static_cast<float>(picture.width - 1));
    y = std::clamp(y - 0.5f, 0.0f, static_cast<float>(picture.height - 1));
    int x0 = static_cast<int>(x);
    int y0 = static_cast<int>(y);
    int x1 = std::min(x0 + 1, static_cast<int>(picture.width) - 1);
    int y1 = std::min(y0 + 1, static_cast<int>(picture.height) - 1);
    float fx = x - x0;
    float fy = y - y0;
    float sums[4] = {};
    const int xs[2] = {x0, x1};
    const int ys[2] = {y0, y1};
    for (int j = 0; j < 2; j++) {
        for (int i = 0; i < 2; i++) {
            uint32_t p = picture.pixels[static_cast<size_t>(ys[j]) * picture.width + xs[i]];
            float weight = (i ? fx : 1 - fx) * (j ? fy : 1 - fy);
            float alpha = static_cast<float>(p >> 24) * weight;
            sums[3] += alpha;
            for (int c = 0; c < 3; c++) {
                sums[c] += static_cast<float>(p >> (c * 8) & 0xFF) * alpha;
            }
        }
    }
    if (sums[3] <= 0.0f) {
        return 0;
    }
    uint32_t out = static_cast<uint32_t>(std::lround(sums[3])) << 24;
    for (int c = 0; c < 3; c++) {
        out |= static_cast<uint32_t>(std::clamp(std::lround(sums[c] / sums[3]), 0L, 255L)) << (c * 8);
    }
    return out;
}

using Cover = std::function<float(float, float)>;

void draw(canvas::Canvas& canvas, const Picture* picture, float sx, float sy, float sw, float sh, float dx, float dy, float dw, float dh, const Cover& cover = {}) {
    if (!picture) {
        return;
    }
    float step = sw / dw;
    if (step > 1.5f) {
        step = 1.5f;
    }
    for (int y = std::max(0, static_cast<int>(dy)); y < std::min(canvas.height, static_cast<int>(std::ceil(dy + dh))); y++) {
        for (int x = std::max(0, static_cast<int>(dx)); x < std::min(canvas.width, static_cast<int>(std::ceil(dx + dw))); x++) {
            float px = x + 0.5f;
            float py = y + 0.5f;
            float coverage = cover ? cover(px, py) : 1.0f;
            if (coverage <= 0.0f) {
                continue;
            }
            float u = sx + (px - dx) / dw * sw;
            float v = sy + (py - dy) / dh * sh;
            uint32_t color = sample(*picture, u, v);
            if ((color >> 24) == 0) {
                continue;
            }
            canvas.blend(x, y, color, static_cast<unsigned>(coverage * 255.0f));
        }
    }
}

float rounded_distance(float x, float y, float left, float top, float right, float bottom, float radius) {
    float cx = std::clamp(x, left + radius, right - radius);
    float cy = std::clamp(y, top + radius, bottom - radius);
    return std::hypot(x - cx, y - cy) - radius;
}

void fill_cover(canvas::Canvas& canvas, float left, float top, float right, float bottom, uint32_t color, const Cover& cover) {
    for (int y = std::max(0, static_cast<int>(top)); y < std::min(canvas.height, static_cast<int>(std::ceil(bottom))); y++) {
        for (int x = std::max(0, static_cast<int>(left)); x < std::min(canvas.width, static_cast<int>(std::ceil(right))); x++) {
            float coverage = cover(x + 0.5f, y + 0.5f);
            if (coverage > 0.0f) {
                canvas.blend(x, y, color, static_cast<unsigned>(std::min(coverage, 1.0f) * 255.0f));
            }
        }
    }
}

void rounded(canvas::Canvas& canvas, float left, float top, float right, float bottom, float radius, uint32_t color) {
    fill_cover(canvas, left - 1, top - 1, right + 1, bottom + 1, color,
               [=](float x, float y) { return std::clamp(0.5f - rounded_distance(x, y, left, top, right, bottom, radius), 0.0f, 1.0f); });
}

void disc(canvas::Canvas& canvas, float cx, float cy, float radius, uint32_t color) {
    rounded(canvas, cx - radius, cy - radius, cx + radius, cy + radius, radius, color);
}

void outlined(canvas::Canvas& canvas, canvas::FontId font, float size, const std::string& text, float left, float top, float right, float bottom, uint32_t fill,
              uint32_t stroke, float width) {
    int height = std::max(6, static_cast<int>(size));
    canvas::Face face = canvas::make_face(font, height);
    while (height > 6 && canvas::text_width(face, text) > right - left) {
        face = canvas::make_face(font, --height);
    }
    int l = static_cast<int>(left);
    int t = static_cast<int>(top);
    int r = static_cast<int>(right);
    int b = static_cast<int>(bottom);
    for (float ring : {width, width * 0.5f}) {
        for (int i = 0; i < 16; i++) {
            float angle = static_cast<float>(i) * 0.3926991f;
            int ox = static_cast<int>(std::lround(std::cos(angle) * ring));
            int oy = static_cast<int>(std::lround(std::sin(angle) * ring));
            canvas.text(face, stroke, text, l + ox, t + oy, r + ox, b + oy, canvas::Align::Center, false);
        }
    }
    canvas.text(face, fill, text, l, t, r, b, canvas::Align::Center, false);
}

uint32_t lighter(uint32_t color, int amount) {
    uint32_t out = color & 0xFF000000u;
    for (int c = 0; c < 3; c++) {
        out |= static_cast<uint32_t>(std::min(255, static_cast<int>(color >> (c * 8) & 0xFF) + amount)) << (c * 8);
    }
    return out;
}

}

options::Image render(int client_height, bool selected, bool pad, const std::string& title, const std::string& action) {
    std::call_once(g_loaded, load);
    options::Image image;
    const Picture* board = find(kBoard);
    if (!board || client_height <= 0 || !canvas::font_ok(canvas::FontId::Heavy)) {
        return image;
    }
    float u = static_cast<float>(client_height) * 0.36f / 210.0f;
    canvas::Canvas canvas;
    canvas.width = static_cast<int>(200 * u);
    canvas.height = static_cast<int>(210 * u);
    canvas.pixels.assign(static_cast<size_t>(canvas.width) * canvas.height, 0);
    float W = 200 * u;
    float px = 12 * u;
    float py = 46 * u;
    float pw = 176 * u;
    float ph = 112 * u;

    for (float lx : {px + 44 * u, px + pw - 56 * u}) {
        canvas.fill(static_cast<int>(lx), static_cast<int>(py + ph - 12 * u), static_cast<int>(lx + 12 * u), canvas.height, kOutline);
        canvas.fill(static_cast<int>(lx + 2 * u), static_cast<int>(py + ph - 12 * u), static_cast<int>(lx + 10 * u), canvas.height, 0xFF96602C);
        canvas.fill(static_cast<int>(lx + 3 * u), static_cast<int>(py + ph - 12 * u), static_cast<int>(lx + 5 * u), canvas.height, 0xFFBC803E);
    }

    if (const Picture* rainbow = find(kRainbow)) {
        float rw = 120 * u;
        float rh = rw * static_cast<float>(rainbow->height) / static_cast<float>(rainbow->width);
        draw(canvas, rainbow, 0, 0, static_cast<float>(rainbow->width), static_cast<float>(rainbow->height), (W - rw) / 2, py - 30 * u, rw, rh);
    }

    float radius = 14 * u;
    if (selected) {
        float grow = 3 * u;
        float spread = 8 * u;
        fill_cover(canvas, px - grow - spread, py - grow - spread, px + pw + grow + spread, py + ph + grow + spread, 0xFFFFEC3C, [=](float x, float y) {
            float d = rounded_distance(x, y, px - grow, py - grow, px + pw + grow, py + ph + grow, radius + grow);
            return std::clamp(1.0f - d / spread, 0.0f, 1.0f);
        });
    }
    rounded(canvas, px - 3 * u, py - 3 * u, px + pw + 3 * u, py + ph + 3 * u, radius + 3 * u, kOutline);
    rounded(canvas, px - 1 * u, py - 1 * u, px + pw + 1 * u, py + ph + 1 * u, radius + 1 * u, kDark);
    rounded(canvas, px, py, px + pw, py + ph, radius, kGold);
    float inset = 4 * u;
    Cover wood = [=](float x, float y) {
        return std::clamp(0.5f - rounded_distance(x, y, px + inset, py + inset, px + pw - inset, py + ph - inset, radius - inset), 0.0f, 1.0f);
    };
    draw(canvas, board, 262, 132, 298, 213, px, py, pw, ph, wood);
    fill_cover(canvas, px, py, px + pw, py + inset + 10 * u, 0x46FFFFFF, wood);

    for (auto [cx, cy, r] : {std::array<float, 3>{-50, -20, 6}, {-40, -12, 4}, {46, -18, 5}, {55, -8, 6}}) {
        canvas.sparkle(W / 2 + cx * u, py + cy * u, r * u, kWhite);
    }

    if (const Picture* ribbon = find(kRibbon)) {
        draw(canvas, ribbon, 0, 0, static_cast<float>(ribbon->width), static_cast<float>(ribbon->height), 7 * u, py - 4 * u, 186 * u, 30 * u);
    }
    outlined(canvas, canvas::FontId::Heavy, 20 * u, title, 26 * u, py - 4 * u, W - 26 * u, py + 25 * u, kWhite, 0xFF0A328C, 2 * u);

    float hs = 34 * u;
    float gap = 5 * u;
    float x0 = (W - (4 * hs + 3 * gap)) / 2;
    for (int i = 0; i < 4; i++) {
        const Hero& hero = kHeroes[i];
        float cx = x0 + i * (hs + gap) + hs / 2;
        float cy = py + 30 * u + hs / 2;
        float r = hs / 2;
        disc(canvas, cx, cy, r, kOutline);
        disc(canvas, cx, cy, r - 1.2f * u, kWhite);
        disc(canvas, cx, cy, r - 2.4f * u, hero.ring);
        float inner = r - 3.2f * u;
        disc(canvas, cx, cy, inner, hero.back);
        for (float dy = -inner; dy < inner; dy += 5 * u) {
            for (float dx = -inner; dx < inner; dx += 5 * u) {
                int k = static_cast<int>((dx + inner) / (5 * u)) + static_cast<int>((dy + inner) / (5 * u));
                if (k % 2 == 0 && std::hypot(dx + 2 * u, dy + 2 * u) < inner - 1.5f * u) {
                    disc(canvas, cx + dx + 2 * u, cy + dy + 2 * u, 1.1f * u, lighter(hero.back, 24));
                }
            }
        }
        Cover inside = [=](float x, float y) { return std::clamp(inner + 0.5f - std::hypot(x - cx, y - cy), 0.0f, 1.0f); };
        draw(canvas, find(hero.texture), hero.left, hero.top, hero.right - hero.left, hero.bottom - hero.top, cx - inner, cy - inner, inner * 2, inner * 2, inside);
    }

    float bw = 128 * u;
    float bh = 28 * u;
    float bx = (W - bw) / 2 + 8 * u;
    float by = py + ph - 36 * u;
    if (const Picture* button = find(selected ? kOrange : kGreen)) {
        draw(canvas, button, 0, 0, static_cast<float>(button->width), static_cast<float>(button->height), bx, by, bw, bh);
    }
    outlined(canvas, canvas::FontId::Heavy, 14 * u, action, bx + 30 * u, by, bx + bw - 6 * u, by + bh, kWhite, selected ? 0xFF964600 : 0xFF286E14, 1.6f * u);

    if (pad) {
        float kw = 40 * u;
        float kh = 22 * u;
        float kx = bx - 18 * u;
        float ky = by + 3 * u;
        rounded(canvas, kx, ky, kx + kw, ky + kh, kh / 2, kOutline);
        rounded(canvas, kx + 2 * u, ky + 2 * u, kx + kw - 2 * u, ky + kh - 2 * u, kh / 2 - 2 * u, 0xFF3C4048);
        outlined(canvas, canvas::FontId::Heavy, 10 * u, "Select", kx + 3 * u, ky, kx + kw - 3 * u, ky + kh, kWhite, 0xFF3C4048, 0.5f * u);
    } else {
        float k = 26 * u;
        float kx = bx - 6 * u;
        float ky = by + 1 * u;
        rounded(canvas, kx, ky, kx + k, ky + k, 6 * u, kOutline);
        rounded(canvas, kx + 2 * u, ky + 2 * u, kx + k - 2 * u, ky + k - 4 * u, 5 * u, kWhite);
        outlined(canvas, canvas::FontId::Heavy, 17 * u, "M", kx, ky, kx + k, ky + k - 2 * u, 0xFF282830, kWhite, 0.0f);
    }

    image.width = static_cast<uint32_t>(canvas.width);
    image.height = static_cast<uint32_t>(canvas.height);
    image.pixels = std::move(canvas.pixels);
    return image;
}

options::Image render_lobby(int width, int height, const Lobby& lobby) {
    std::call_once(g_loaded, load);
    options::Image image;
    if (width <= 0 || height <= 0 || !canvas::font_ok(canvas::FontId::Heavy)) {
        return image;
    }
    canvas::Canvas canvas;
    canvas.width = width;
    canvas.height = height;
    canvas.pixels.assign(static_cast<size_t>(width) * height, 0);
    float u = std::min(static_cast<float>(height) / 720.0f, static_cast<float>(width) / 1280.0f);
    float W = static_cast<float>(width);
    float cx = W / 2;
    canvas.fill(0, 0, width, height, 0xC80D1B3E);

    float pw = 420 * u;
    float ph = 86 * u;
    float px = cx - pw / 2;
    float py = 70 * u;
    for (float lx : {px + 40 * u, px + pw - 52 * u}) {
        canvas.fill(static_cast<int>(lx), 0, static_cast<int>(lx + 12 * u), static_cast<int>(py + 10 * u), 0xFF9AA0AA);
        canvas.fill(static_cast<int>(lx + 3 * u), 0, static_cast<int>(lx + 9 * u), static_cast<int>(py + 10 * u), 0xFFD2D7DE);
    }
    rounded(canvas, px - 3 * u, py - 3 * u, px + pw + 3 * u, py + ph + 3 * u, 14 * u, kOutline);
    rounded(canvas, px, py, px + pw, py + ph, 12 * u, kGold);
    Cover plank = [=](float x, float y) { return std::clamp(0.5f - rounded_distance(x, y, px + 4 * u, py + 4 * u, px + pw - 4 * u, py + ph - 4 * u, 9 * u), 0.0f, 1.0f); };
    if (const Picture* board = find(kBoard)) {
        draw(canvas, board, 262, 132, 298, 100, px, py, pw, ph, plank);
    } else {
        fill_cover(canvas, px, py, px + pw, py + ph, 0xFFF2E3C4, plank);
    }
    outlined(canvas, canvas::FontId::Heavy, 38 * u, lobby.title, px + 16 * u, py + 8 * u, px + pw - 16 * u, py + ph - 8 * u, 0xFFF06414, 0xFFFFFFFF, 2 * u);

    float cw = 340 * u;
    float ch = 210 * u;
    float gap = 80 * u;
    for (size_t i = 0; i < 4; i++) {
        float x = cx + (i % 2 == 0 ? -gap / 2 - cw : gap / 2);
        float y = 175 * u + static_cast<float>(i / 2) * (ch + 32 * u);
        const Card* card = i < lobby.cards.size() ? &lobby.cards[i] : nullptr;
        bool own = card && card->own;
        if (own) {
            float spread = 14 * u;
            fill_cover(canvas, x - spread, y - spread, x + cw + spread, y + ch + spread, 0xFFFFE63C, [=](float qx, float qy) {
                return std::clamp(1.0f - rounded_distance(qx, qy, x, y, x + cw, y + ch, 10 * u) / spread, 0.0f, 1.0f);
            });
        }
        rounded(canvas, x + 4 * u, y + 6 * u, x + cw + 4 * u, y + ch + 6 * u, 10 * u, 0x60000000);
        rounded(canvas, x - 2 * u, y - 2 * u, x + cw + 2 * u, y + ch + 2 * u, 12 * u, kOutline);
        rounded(canvas, x, y, x + cw, y + ch, 10 * u, kWhite);
        float ax = x + 10 * u;
        float ay = y + 10 * u;
        float aw = cw - 20 * u;
        float ah = 150 * u;
        bool hero = card && card->hero >= 0 && card->hero < 4;
        uint32_t back = hero ? kHeroes[card->hero].back : 0xFFBEBEC8;
        canvas.fill(static_cast<int>(ax), static_cast<int>(ay), static_cast<int>(ax + aw), static_cast<int>(ay + ah), back);
        if (hero) {
            for (float dy = 6 * u; dy < ah; dy += 12 * u) {
                for (float dx = 6 * u; dx < aw; dx += 12 * u) {
                    if (static_cast<int>(dx / (12 * u) + dy / (12 * u)) % 2 == 0) {
                        canvas.circle(ax + dx, ay + dy, 2.5f * u, lighter(back, 22));
                    }
                }
            }
            const Hero& h = kHeroes[card->hero];
            float side = ah;
            float hx = ax + aw - side - 20 * u;
            Cover inside = [=](float qx, float qy) { return qx >= ax && qx < ax + aw && qy >= ay && qy < ay + ah ? 1.0f : 0.0f; };
            draw(canvas, find(h.texture), h.left, h.top, h.right - h.left, h.bottom - h.top, hx, ay, side, side, inside);
        } else {
            outlined(canvas, canvas::FontId::Heavy, 90 * u, "?", ax, ay, ax + aw, ay + ah, 0xFFA0A0AA, 0xFFFFFFFF, 2 * u);
        }
        for (float dx = 0; dx < aw; dx += 10 * u) {
            canvas.fill(static_cast<int>(ax + dx), static_cast<int>(ay + ah + 2 * u), static_cast<int>(ax + dx + 5 * u), static_cast<int>(ay + ah + 4 * u), 0xFF5A3C28);
        }
        float ty = ay + ah + 6 * u;
        canvas::Face name = canvas::make_face(canvas::FontId::Heavy, static_cast<int>(28 * u));
        canvas::Face small = canvas::make_face(canvas::FontId::Heavy, static_cast<int>(19 * u));
        if (card) {
            uint32_t ink = hero ? kHeroes[card->hero].ring : 0xFF505050;
            canvas.text(name, (ink & 0xFF000000u) | ((ink & 0xFEFEFEu) >> 1), card->name, static_cast<int>(ax + 6 * u), static_cast<int>(ty), static_cast<int>(ax + aw * 0.62f), static_cast<int>(y + ch - 4 * u), canvas::Align::Left, true);
            if (hero && static_cast<size_t>(card->hero) < lobby.heroes.size()) {
                canvas.text(small, 0xFF6E6458, lobby.heroes[static_cast<size_t>(card->hero)], static_cast<int>(ax + aw * 0.5f), static_cast<int>(ty + 4 * u), static_cast<int>(ax + aw - 6 * u), static_cast<int>(y + ch - 4 * u), canvas::Align::Right, true);
            }
            if (card->host) {
                canvas::Face tag = canvas::make_face(canvas::FontId::Heavy, static_cast<int>(16 * u));
                float tw = canvas::text_width(tag, lobby.host_tag) + 20 * u;
                rounded(canvas, ax + 8 * u, ay + 8 * u, ax + 8 * u + tw, ay + 34 * u, 13 * u, 0xFFF06414);
                rounded(canvas, ax + 10 * u, ay + 10 * u, ax + 6 * u + tw, ay + 32 * u, 11 * u, kWhite);
                canvas.text(tag, 0xFFF06414, lobby.host_tag, static_cast<int>(ax + 8 * u), static_cast<int>(ay + 8 * u), static_cast<int>(ax + 8 * u + tw), static_cast<int>(ay + 34 * u), canvas::Align::Center, false);
            }
            if (card->ready) {
                float rx = x + cw - 30 * u;
                float ry = y + 30 * u;
                disc(canvas, rx, ry, 25 * u, kWhite);
                disc(canvas, rx, ry, 21 * u, 0xFF3CB43C);
                canvas.fill_polygon({{rx - 12 * u, ry}, {rx - 6 * u, ry - 6 * u}, {rx - 2 * u, ry + 2 * u}, {rx + 9 * u, ry - 11 * u}, {rx + 14 * u, ry - 5 * u}, {rx - 2 * u, ry + 12 * u}}, kWhite);
            }
            if (own) {
                for (int side = -1; side <= 1; side += 2) {
                    float tx = side < 0 ? x - 20 * u : x + cw + 20 * u;
                    float ty2 = y + 85 * u;
                    float tip = tx + side * 16 * u;
                    canvas.fill_polygon({{tx - side * 4 * u, ty2 - 26 * u}, {tip + side * 4 * u, ty2}, {tx - side * 4 * u, ty2 + 26 * u}}, kOutline);
                    canvas.fill_polygon({{tx, ty2 - 20 * u}, {tip, ty2}, {tx, ty2 + 20 * u}}, 0xFFFFC814);
                }
            }
        } else {
            canvas.text(small, 0xFF9696A0, lobby.waiting, static_cast<int>(ax), static_cast<int>(ty + 4 * u), static_cast<int>(ax + aw), static_cast<int>(y + ch - 4 * u), canvas::Align::Center, false);
        }
    }

    float by = static_cast<float>(height) - 70 * u;
    canvas::Face key = canvas::make_face(canvas::FontId::Heavy, static_cast<int>(22 * u));
    float kx = 60 * u;
    for (const auto& [glyph, text] : lobby.keys) {
        float gw = std::max(34 * u, canvas::text_width(key, glyph) + 16 * u);
        rounded(canvas, kx, by - 17 * u, kx + gw, by + 17 * u, 17 * u, kOutline);
        rounded(canvas, kx + 2 * u, by - 15 * u, kx + gw - 2 * u, by + 15 * u, 15 * u, 0xFF3C4048);
        canvas.text(key, kWhite, glyph, static_cast<int>(kx), static_cast<int>(by - 17 * u), static_cast<int>(kx + gw), static_cast<int>(by + 17 * u), canvas::Align::Center, false);
        kx += gw + 8 * u;
        float tw = canvas::text_width(key, text);
        outlined(canvas, canvas::FontId::Heavy, 22 * u, text, kx, by - 17 * u, kx + tw + 4 * u, by + 17 * u, kWhite, kOutline, 1.5f * u);
        kx += tw + 34 * u;
    }
    float bw = 290 * u;
    float bh = 62 * u;
    float bx = W - bw - 40 * u;
    float sy = lobby.button.empty() ? by - 17 * u : by - bh / 2 - 34 * u;
    outlined(canvas, canvas::FontId::Heavy, 20 * u, lobby.status, bx, sy, bx + bw, sy + 30 * u, kWhite, kOutline, 1.5f * u);
    if (!lobby.button.empty()) {
        if (const Picture* button = find(lobby.button_on ? kOrange : kGreen)) {
            draw(canvas, button, 0, 0, static_cast<float>(button->width), static_cast<float>(button->height), bx, by - bh / 2, bw, bh);
        } else {
            rounded(canvas, bx, by - bh / 2, bx + bw, by + bh / 2, bh / 2, lobby.button_on ? 0xFFF08214 : 0xFF46A046);
        }
        outlined(canvas, canvas::FontId::Heavy, 26 * u, lobby.button, bx + 14 * u, by - bh / 2, bx + bw - 14 * u, by + bh / 2, lobby.button_on ? kWhite : 0xFFDCDCDC,
                 lobby.button_on ? 0xFF964600 : 0xFF286E14, 2 * u);
    }

    image.width = static_cast<uint32_t>(width);
    image.height = static_cast<uint32_t>(height);
    image.pixels = std::move(canvas.pixels);
    return image;
}

namespace {

void legend(canvas::Canvas& canvas, float u, float by, const std::vector<std::pair<std::string, std::string>>& keys) {
    canvas::Face key = canvas::make_face(canvas::FontId::Heavy, static_cast<int>(22 * u));
    float kx = 60 * u;
    for (const auto& [glyph, text] : keys) {
        float gw = std::max(34 * u, canvas::text_width(key, glyph) + 16 * u);
        rounded(canvas, kx, by - 17 * u, kx + gw, by + 17 * u, 17 * u, kOutline);
        rounded(canvas, kx + 2 * u, by - 15 * u, kx + gw - 2 * u, by + 15 * u, 15 * u, 0xFF3C4048);
        canvas.text(key, kWhite, glyph, static_cast<int>(kx), static_cast<int>(by - 17 * u), static_cast<int>(kx + gw), static_cast<int>(by + 17 * u), canvas::Align::Center, false);
        kx += gw + 8 * u;
        float tw = canvas::text_width(key, text);
        outlined(canvas, canvas::FontId::Heavy, 22 * u, text, kx, by - 17 * u, kx + tw + 4 * u, by + 17 * u, kWhite, kOutline, 1.5f * u);
        kx += tw + 34 * u;
    }
}

void plate(canvas::Canvas& canvas, float u, float x, float y, float w, float h, bool on, const std::string& number, const std::string& line, const std::string& sub) {
    if (on) {
        float spread = 10 * u;
        fill_cover(canvas, x - spread, y - spread, x + w + spread, y + h + spread, 0xFFFFE63C, [=](float qx, float qy) {
            return std::clamp(1.0f - rounded_distance(qx, qy, x, y, x + w, y + h, 12 * u) / spread, 0.0f, 1.0f);
        });
    }
    if (const Picture* back = find(on ? kOrange : kGreen)) {
        draw(canvas, back, 0, 0, static_cast<float>(back->width), static_cast<float>(back->height), x, y, w, h);
    } else {
        rounded(canvas, x, y, x + w, y + h, 12 * u, on ? 0xFFF08214 : 0xFF46A046);
    }
    rounded(canvas, x + 70 * u, y + 10 * u, x + w - 14 * u, y + h - 10 * u, 8 * u, 0xF0FFFFFF);
    outlined(canvas, canvas::FontId::Heavy, 54 * u, number, x + 8 * u, y, x + 66 * u, y + h, on ? 0xFFF06414 : 0xFF3CA03C, kWhite, 3 * u);
    if (sub.empty()) {
        outlined(canvas, canvas::FontId::Heavy, 30 * u, line, x + 76 * u, y + 10 * u, x + w - 20 * u, y + h - 10 * u, 0xFF4A3420, 0x00000000, 0.0f);
    } else {
        outlined(canvas, canvas::FontId::Heavy, 30 * u, line, x + 76 * u, y + 12 * u, x + w - 20 * u, y + h * 0.6f, 0xFF4A3420, 0x00000000, 0.0f);
        outlined(canvas, canvas::FontId::Heavy, 17 * u, sub, x + 76 * u, y + h * 0.58f, x + w - 20 * u, y + h - 12 * u, 0xFF8C6E50, 0x00000000, 0.0f);
    }
}

}

options::Image render_home(int width, int height, const Home& home) {
    std::call_once(g_loaded, load);
    options::Image image;
    if (width <= 0 || height <= 0 || !canvas::font_ok(canvas::FontId::Heavy)) {
        return image;
    }
    canvas::Canvas canvas;
    canvas.width = width;
    canvas.height = height;
    canvas.pixels.assign(static_cast<size_t>(width) * height, 0);
    float u = std::min(static_cast<float>(height) / 720.0f, static_cast<float>(width) / 1280.0f);
    float cx = static_cast<float>(width) / 2;
    canvas.fill(0, 0, width, height, 0xC80D1B3E);
    float bw = 1000 * u;
    float bh = 623 * u;
    float bx = cx - bw / 2;
    float by = 30 * u;
    if (const Picture* board = find(kBoard)) {
        draw(canvas, board, 0, 0, static_cast<float>(board->width), static_cast<float>(board->height), bx, by, bw, bh);
    } else {
        rounded(canvas, bx + 150 * u, by + 100 * u, bx + bw - 150 * u, by + bh - 60 * u, 30 * u, 0xFFF2E3C4);
    }
    float rx = cx - 280 * u;
    if (const Picture* ribbon = find(kRibbon)) {
        draw(canvas, ribbon, 0, 0, static_cast<float>(ribbon->width), static_cast<float>(ribbon->height), rx, 112 * u, 560 * u, 80 * u);
    }
    outlined(canvas, canvas::FontId::Heavy, 36 * u, home.title, rx + 60 * u, 118 * u, rx + 500 * u, 182 * u, kWhite, 0xFF0A328C, 2.5f * u);
    float pw = 450 * u;
    float px = cx - pw / 2;
    if (!home.join) {
        for (int i = 0; i < 2; i++) {
            plate(canvas, u, px, (215 + i * 128) * u, pw, 96 * u, home.selected == i, std::to_string(i + 1), home.items[i][0], home.items[i][1]);
        }
        float nx = cx - 170 * u;
        float ny = 470 * u;
        bool on = home.selected == 2;
        rounded(canvas, nx - 3 * u, ny - 3 * u, nx + 343 * u, ny + 63 * u, 14 * u, on ? 0xFFFFC814 : 0xFF96602C);
        rounded(canvas, nx, ny, nx + 340 * u, ny + 60 * u, 12 * u, 0xFFFFF8EA);
        canvas::Face small = canvas::make_face(canvas::FontId::Heavy, static_cast<int>(22 * u));
        canvas::Face big = canvas::make_face(canvas::FontId::Heavy, static_cast<int>(30 * u));
        canvas.text(small, 0xFF8C6E50, home.name_label, static_cast<int>(nx + 18 * u), static_cast<int>(ny), static_cast<int>(nx + 120 * u), static_cast<int>(ny + 60 * u), canvas::Align::Left, false);
        float lw = canvas::text_width(small, home.name_label);
        canvas.text(big, 0xFF4A3420, home.name, static_cast<int>(nx + 30 * u + lw), static_cast<int>(ny), static_cast<int>(nx + 250 * u), static_cast<int>(ny + 60 * u), canvas::Align::Left, true);
        if (!home.editing_name) {
            canvas.text(small, 0xFFF06414, home.modify, static_cast<int>(nx + 230 * u), static_cast<int>(ny), static_cast<int>(nx + 328 * u), static_cast<int>(ny + 60 * u), canvas::Align::Right, false);
        }
        outlined(canvas, canvas::FontId::Heavy, 20 * u, home.status, cx - 300 * u, 545 * u, cx + 300 * u, 575 * u, 0xFF4A3420, 0x00000000, 0.0f);
    } else {
        outlined(canvas, canvas::FontId::Heavy, 26 * u, home.code_label, cx - 300 * u, 205 * u, cx + 300 * u, 250 * u, 0xFF6E4A28, 0x00000000, 0.0f);
        bool boxes = home.code.size() <= 6 && home.code.find('.') == std::string::npos;
        if (boxes) {
            float s = 62 * u;
            float g = 14 * u;
            float total = 6 * s + 5 * g + 30 * u;
            float x = cx - total / 2;
            for (size_t i = 0; i < 6; i++) {
                float qx = x + static_cast<float>(i) * (s + g) + (i >= 3 ? 30 * u : 0);
                bool next = i == home.code.size();
                rounded(canvas, qx - 3 * u, 262 * u - 3 * u, qx + s + 3 * u, 262 * u + 82 * u + 3 * u, 12 * u, next ? 0xFFF06414 : 0xFFC88C46);
                rounded(canvas, qx, 262 * u, qx + s, 262 * u + 82 * u, 10 * u, 0xFFFFFCF2);
                if (i < home.code.size()) {
                    outlined(canvas, canvas::FontId::Heavy, 52 * u, std::string(1, home.code[i]), qx, 262 * u, qx + s, 344 * u, 0xFF4A3420, 0x00000000, 0.0f);
                }
            }
            canvas.fill(static_cast<int>(x + 3 * (s + g) + 4 * u), static_cast<int>(300 * u), static_cast<int>(x + 3 * (s + g) + 18 * u), static_cast<int>(305 * u), 0xFFC88C46);
        } else {
            rounded(canvas, cx - 250 * u, 262 * u, cx + 250 * u, 344 * u, 12 * u, 0xFFFFFCF2);
            outlined(canvas, canvas::FontId::Heavy, 40 * u, home.code, cx - 240 * u, 262 * u, cx + 240 * u, 344 * u, 0xFF4A3420, 0x00000000, 0.0f);
        }
        float jw = 290 * u;
        if (const Picture* button = find(kOrange)) {
            draw(canvas, button, 0, 0, static_cast<float>(button->width), static_cast<float>(button->height), cx - jw / 2, 385 * u, jw, 70 * u);
        }
        outlined(canvas, canvas::FontId::Heavy, 32 * u, home.join_button, cx - jw / 2 + 20 * u, 385 * u, cx + jw / 2 - 20 * u, 455 * u, kWhite, 0xFF964600, 2 * u);
        outlined(canvas, canvas::FontId::Heavy, 20 * u, home.status.empty() ? home.hint : home.status, cx - 300 * u, 468 * u, cx + 300 * u, 500 * u, 0xFF6E4A28, 0x00000000, 0.0f);
    }
    legend(canvas, u, static_cast<float>(height) - 34 * u, home.keys);
    image.width = static_cast<uint32_t>(width);
    image.height = static_cast<uint32_t>(height);
    image.pixels = std::move(canvas.pixels);
    return image;
}

}
