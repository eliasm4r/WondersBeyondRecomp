#include "control_pictures.h"

#include <algorithm>
#include <cmath>
#include <iterator>
#include <map>

#include "wp/canvas.h"

namespace wp::game {

namespace {

struct KnownPicture {
    uint32_t fingerprint;
    ControlStep step;
};

constexpr KnownPicture kKnownPictures[] = {
    {0x42a62b7a, {ControlScene::Aim, -1.00f, 0.00f, false}},
    {0x4899e30a, {ControlScene::Aim, -0.75f, 0.00f, false}},
    {0xc710e594, {ControlScene::Aim, -0.50f, 0.00f, false}},
    {0x6a15f3f4, {ControlScene::Aim, -0.25f, 0.00f, false}},
    {0xb8815e22, {ControlScene::Aim, 0.00f, 0.00f, false}},
    {0x111ed03a, {ControlScene::Aim, 0.25f, 0.00f, false}},
    {0xa7577ad2, {ControlScene::Aim, 0.50f, 0.00f, false}},
    {0x579f1942, {ControlScene::Aim, 0.75f, 0.00f, false}},
    {0x290ee5df, {ControlScene::Aim, 1.00f, 0.00f, false}},
    {0x1fba98a7, {ControlScene::Press, 0.00f, 0.00f, false}},
    {0x838c8778, {ControlScene::Press, 0.00f, 0.00f, true}},
    {0xb3f1bfc3, {ControlScene::Shake, 0.00f, 0.00f, true}},
    {0xe3ab94c4, {ControlScene::Shake, 0.00f, 0.00f, true}},
    {0x689079aa, {ControlScene::Shake, 0.00f, 0.00f, true}},
    {0xd182c9b2, {ControlScene::Shake, 0.00f, 0.00f, true}},
    {0x765d5fe9, {ControlScene::Shake, 0.00f, 0.00f, true}},
    {0xc935faa7, {ControlScene::Shake, 0.00f, 0.00f, true}},
    {0xa27fbae2, {ControlScene::Shake, 0.00f, 0.00f, true}},
    {0xf269b489, {ControlScene::Shake, 0.00f, 0.00f, true}},
    {0x1c0f517f, {ControlScene::Shake, 0.00f, 0.00f, true}},
    {0xe1adceab, {ControlScene::Shake, 0.00f, 0.00f, false}},
    {0x8c851d9c, {ControlScene::Pose, 0.00f, 0.00f, false}},
    {0x7f14633f, {ControlScene::Pose, 0.00f, 0.00f, false}},
    {0x09b3e776, {ControlScene::Dance, 0.00f, 0.00f, false}},
    {0xcd2acf24, {ControlScene::Dance, -1.00f, 0.00f, false}},
    {0x342b5038, {ControlScene::Dance, 0.00f, -1.00f, false}},
    {0x02093039, {ControlScene::Dance, 1.00f, 0.00f, false}},
    {0xa2616956, {ControlScene::Dance, 0.00f, 1.00f, false}},
    {0x64f78bd1, {ControlScene::Dance, 0.00f, 1.00f, false}},
    {0x87622d41, {ControlScene::Pose, 0.00f, 0.00f, true}},
    {0x847f90e7, {ControlScene::Fly, 0.00f, 0.00f, false}},
    {0x06987846, {ControlScene::Fly, 0.00f, 0.00f, false}},
    {0x11bb388e, {ControlScene::Fly, 0.00f, -0.64f, false}},
    {0x47c31886, {ControlScene::Fly, 0.00f, -0.98f, false}},
    {0x2195d8e8, {ControlScene::Fly, 0.00f, -0.87f, false}},
    {0xb27be8eb, {ControlScene::Fly, 0.00f, -0.34f, false}},
    {0x82dbe5ec, {ControlScene::Fly, 0.00f, 0.34f, false}},
    {0x54066e3d, {ControlScene::Fly, 0.00f, 0.87f, false}},
    {0xef3e2520, {ControlScene::Fly, 0.00f, 0.98f, false}},
    {0xd10d24f2, {ControlScene::Fly, 0.00f, 0.64f, false}},
    {0xca28260c, {ControlScene::Fly, 0.00f, 0.00f, false}},
    {0x52f3e80f, {ControlScene::Fly, -0.60f, 0.00f, false}},
    {0x1d7acf9c, {ControlScene::Fly, -1.00f, 0.00f, false}},
    {0xcc270819, {ControlScene::Fly, -1.00f, 0.00f, false}},
    {0x17d979ab, {ControlScene::Fly, -1.00f, 0.00f, false}},
    {0xc1669e10, {ControlScene::Fly, -0.60f, 0.00f, false}},
    {0x9c83da72, {ControlScene::Fly, 0.00f, 0.00f, false}},
    {0x440a77e6, {ControlScene::Fly, 0.70f, 0.00f, false}},
    {0x839f4ce3, {ControlScene::Fly, 1.00f, 0.00f, false}},
    {0xe9cb9f0b, {ControlScene::Press, 0.00f, 0.00f, false}},
    {0x8f6d48ce, {ControlScene::Press, 0.00f, 0.00f, false}},
    {0x11f8cc8a, {ControlScene::Press, 0.00f, 0.00f, false}},
    {0xb536a3f9, {ControlScene::Press, 0.00f, 0.00f, false}},
    {0x20190a2d, {ControlScene::Press, 0.00f, 0.00f, false}},
    {0x9933bf13, {ControlScene::Press, 0.00f, 0.00f, true}},
    {0xaf044a29, {ControlScene::Field, 0.00f, 0.00f, true}},
    {0x323e109d, {ControlScene::Bomb, 0.00f, 0.00f, false}},
    {0x71d55ecd, {ControlScene::Card, 0.00f, 0.00f, false}},
    {0x2de8bdbb, {ControlScene::CardOne, 0.00f, 0.00f, false}},
    {0x04ba6fea, {ControlScene::CardTwo, 0.00f, 0.00f, false}},
    {0x557efe4d, {ControlScene::Badge, 0.00f, 0.00f, false}},
    {0x71a46816, {ControlScene::Badge, 1.00f, 0.00f, false}},
    {0x87ce1587, {ControlScene::Badge, 2.00f, 0.00f, false}},
    {0x3ddd7213, {ControlScene::Badge, 3.00f, 0.00f, false}},
    {0xe9091095, {ControlScene::AddLabel, 0.00f, 0.00f, false}},
    {0xf196334c, {ControlScene::AddLabel, 1.00f, 0.00f, false}},
    {0x5e7454bc, {ControlScene::AddLabel, 2.00f, 0.00f, false}},
    {0x4dfb6915, {ControlScene::AddLabel, 3.00f, 0.00f, false}},
    {0x18491352, {ControlScene::AddLabel, 4.00f, 0.00f, false}},
};

constexpr int kControlSize = 150;
constexpr int kFieldWidth = 128;
constexpr int kFieldHeight = 45;
constexpr int kBombWidth = 274;
constexpr int kBombHeight = 150;
constexpr int kCardWidth = 74;
constexpr int kCardHeight = 218;
constexpr int kCardButton = 22;
constexpr int kOverlaySize = 30;
constexpr int kBadgeWidth = 23;
constexpr int kBadgeHeight = 58;
constexpr int kLabelWidth = 290;
constexpr int kLabelHeight = 28;

constexpr size_t ci8_bytes(int width, int height) {
    return static_cast<size_t>((width + 7) / 8) * ((height + 3) / 4) * 32;
}

constexpr ControlKind kControlKinds[] = {{kControlCmpr, kControlSize, kControlSize, 152 * 152 / 2},
                                         {kControlRgba8, kBombWidth, kBombHeight, 21280},
                                         {kControlCi8, kFieldWidth, kFieldHeight, ci8_bytes(kFieldWidth, kFieldHeight)},
                                         {kControlCi8, kCardWidth, kCardHeight, ci8_bytes(kCardWidth, kCardHeight)},
                                         {kControlCi8, kOverlaySize, kOverlaySize, ci8_bytes(kOverlaySize, kOverlaySize)},
                                         {kControlCi8, kBadgeWidth, kBadgeHeight, ci8_bytes(kBadgeWidth, kBadgeHeight)},
                                         {kControlCi8, kLabelWidth, kLabelHeight, ci8_bytes(kLabelWidth, kLabelHeight)}};

constexpr uint32_t kPaper = 0xffffffffu;
constexpr uint32_t kInk = 0xff4a5462u;
constexpr uint32_t kLine = 0xff96a2b0u;
constexpr uint32_t kBody = 0xffeef1f5u;
constexpr uint32_t kHot = 0xffec4084u;
constexpr uint32_t kHotBody = 0xffffc4dcu;
constexpr uint32_t kYellow = 0xffffee00u;
constexpr uint32_t kGrey = 0xff808080u;
constexpr uint32_t kCyan = 0xff00e5ffu;
constexpr int kShootAttraction = 0;
constexpr int kShakeAttraction = 2;
constexpr float kLit = 0.3f;

uint32_t mix(uint32_t below, uint32_t color, float coverage) {
    uint32_t result = 0;
    const float alpha = (color >> 24) / 255.0f * coverage;
    const float under = (below >> 24) / 255.0f;
    const float total = alpha + under * (1.0f - alpha);
    if (total <= 0.0f) {
        return 0;
    }
    for (int shift = 0; shift < 24; shift += 8) {
        const float value = ((color >> shift & 255) * alpha + (below >> shift & 255) * under * (1.0f - alpha)) / total;
        result |= static_cast<uint32_t>(std::lround(value)) << shift;
    }
    return result | static_cast<uint32_t>(std::lround(total * 255.0f)) << 24;
}

void blend(ControlImage& image, const Coverage& shape, uint32_t color, int left, int top) {
    for (int y = 0; y < shape.size(); y++) {
        for (int x = 0; x < shape.size(); x++) {
            const float coverage = shape.at(x, y);
            const int to_x = left + x;
            const int to_y = top + y;
            if (coverage > 0.0f && to_x >= 0 && to_y >= 0 && to_x < image.width && to_y < image.height) {
                uint32_t& pixel = image.pixels[static_cast<size_t>(to_y) * image.width + to_x];
                pixel = mix(pixel, color, coverage);
            }
        }
    }
}

void fill_look(Coverage& target, Look look) {
    const float s = static_cast<float>(target.size());
    const float inset = std::max(1.6f, s / 15.0f) / 2.0f + 0.5f;
    if (look == Look::Mouse) {
        target.box(s * 0.2f, inset, s * 0.8f, s - inset, s * 0.288f, 0.0f);
    } else if (look == Look::Pill) {
        target.box(inset, s * 0.18f, s - inset, s * 0.82f, s * 0.2f, 0.0f);
    } else if (look == Look::Key || look == Look::Arrow || look == Look::Space) {
        target.box(inset, inset, s - inset, s - inset, s * 0.18f, 0.0f);
    } else {
        target.ring(s / 2.0f, s / 2.0f, s / 2.0f - inset, 0.0f);
    }
}

void draw_button(ControlImage& image, const Prompt& prompt, bool pressed, float cx, float cy, int size, uint32_t released = kBody) {
    const int left = static_cast<int>(std::lround(cx)) - size / 2;
    const int top = static_cast<int>(std::lround(cy)) - size / 2;
    const int depth = std::max(2, size / 18);
    Coverage body(size);
    fill_look(body, prompt.look);
    Coverage label(size);
    draw_prompt(label, prompt);
    if (!pressed) {
        blend(image, body, kInk, left, top + depth);
    }
    const int sunk = pressed ? depth : 0;
    blend(image, body, pressed ? kHotBody : released, left, top + sunk);
    blend(image, label, pressed ? kHot : kInk, left, top + sunk);
}

void draw_side_arrows(ControlImage& image, float x, float y, float reach, float length) {
    const float s = static_cast<float>(image.width);
    const float mid = s / 2.0f;
    const bool upright = std::fabs(y) > 0.0f;
    for (int way = -1; way <= 1; way += 2) {
        Coverage side(image.width);
        const float cx = upright ? mid : mid + way * reach;
        const float cy = upright ? mid + way * reach : mid;
        arrow(side, cx, cy, length, upright ? (way < 0 ? 0 : 1) : (way < 0 ? 2 : 3), 5.0f);
        blend(image, side, (upright ? y : x) * way > kLit ? kHot : kLine, 0, 0);
    }
}

void draw_stick(ControlImage& image, float x, float y) {
    constexpr float kRing = 42.0f;
    constexpr float kTravel = 20.0f;
    const float mid = image.width / 2.0f;
    const bool moved = std::hypot(x, y) > kLit;
    Coverage base(image.width);
    base.ring(mid, mid, kRing, 0.0f);
    blend(image, base, kBody, 0, 0);
    Coverage rim(image.width);
    rim.ring(mid, mid, kRing, 5.0f);
    blend(image, rim, kInk, 0, 0);
    Coverage knob(image.width);
    knob.ring(mid + x * kTravel, mid + y * kTravel, 26.0f, 0.0f);
    blend(image, knob, moved ? kHot : kInk, 0, 0);
    Coverage top(image.width);
    top.ring(mid + x * kTravel, mid + y * kTravel, 19.0f, 0.0f);
    blend(image, top, moved ? kHotBody : kLine, 0, 0);
}

int lit_direction(float x, float y) {
    return y < -kLit ? 0 : y > kLit ? 1 : x < -kLit ? 2 : x > kLit ? 3 : -1;
}

void draw_cross(ControlImage& image, int lit) {
    constexpr float kArm = 54.0f;
    constexpr float kHalf = 19.0f;
    constexpr float kDx[4] = {0.0f, 0.0f, -1.0f, 1.0f};
    constexpr float kDy[4] = {-1.0f, 1.0f, 0.0f, 0.0f};
    const float mid = image.width / 2.0f;
    Coverage cross(image.width);
    cross.box(mid - kArm, mid - kHalf, mid + kArm, mid + kHalf, 7.0f, 0.0f);
    cross.box(mid - kHalf, mid - kArm, mid + kHalf, mid + kArm, 7.0f, 0.0f);
    blend(image, cross, kInk, 0, 0);
    for (int i = 0; i < 4; i++) {
        const float cx = mid + kDx[i] * (kArm - kHalf);
        const float cy = mid + kDy[i] * (kArm - kHalf);
        if (i == lit) {
            Coverage arm(image.width);
            arm.box(cx - kHalf, cy - kHalf, cx + kHalf, cy + kHalf, 7.0f, 0.0f);
            blend(image, arm, kHot, 0, 0);
        }
        Coverage mark(image.width);
        arrow(mark, cx, cy, 8.0f, i, 4.0f);
        blend(image, mark, kPaper, 0, 0);
    }
}

void draw_keys(ControlImage& image, const Prompt& move, int lit) {
    constexpr int kKey = 44;
    constexpr float kStep = 47.0f;
    constexpr float kColumn[4] = {0.0f, 0.0f, -1.0f, 1.0f};
    constexpr float kRow[4] = {-0.5f, 0.5f, 0.5f, 0.5f};
    for (int i = 0; i < 4; i++) {
        Prompt key;
        key.look = move.look == Look::Arrows || move.arrows[i] >= 0 ? Look::Arrow : Look::Key;
        key.detail = move.look == Look::Arrows ? i : move.arrows[i];
        key.text = move.keys[i];
        draw_button(image, key, i == lit, image.width / 2.0f + kColumn[i] * kStep, image.height / 2.0f + kRow[i] * kStep, kKey);
    }
}

ControlImage empty_image(int width, int height, uint32_t color) {
    return {width, height, std::vector<uint32_t>(static_cast<size_t>(width) * height, color)};
}

void draw_box(ControlImage& image, float left, float top, float right, float bottom, float radius, uint32_t color) {
    Coverage box(std::max(image.width, image.height));
    box.box(left, top, right, bottom, radius, 0.0f);
    blend(image, box, color, 0, 0);
}

void draw_card(ControlImage& image, float border) {
    const float right = static_cast<float>(image.width);
    const float bottom = static_cast<float>(image.height);
    const float radius = right * 0.2f;
    draw_box(image, 0.5f, 0.5f, right - 0.5f, bottom - 0.5f, radius, kInk);
    draw_box(image, border, border, right - border, bottom - border, radius - border, kPaper);
}

void draw_gamepad(ControlImage& image, float cx, float cy, float width) {
    auto body = [&](float grow, uint32_t color) {
        Coverage shape(std::max(image.width, image.height));
        shape.box(cx - width * 0.5f - grow, cy - width * 0.3f - grow, cx + width * 0.5f + grow, cy + width * 0.15f + grow, width * 0.2f + grow, 0.0f);
        for (int side = -1; side <= 1; side += 2) {
            shape.ring(cx + side * width * 0.36f, cy + width * 0.2f, width * 0.14f + grow, 0.0f);
        }
        blend(image, shape, color, 0, 0);
    };
    body(std::max(1.0f, width * 0.05f), kInk);
    body(0.0f, kBody);
    const float arm = width * 0.11f;
    const float half = width * 0.04f;
    draw_box(image, cx - width * 0.27f - arm, cy - width * 0.07f - half, cx - width * 0.27f + arm, cy - width * 0.07f + half, 0.0f, kInk);
    draw_box(image, cx - width * 0.27f - half, cy - width * 0.07f - arm, cx - width * 0.27f + half, cy - width * 0.07f + arm, 0.0f, kInk);
    Coverage buttons(std::max(image.width, image.height));
    buttons.ring(cx + width * 0.2f, cy - width * 0.01f, width * 0.06f, 0.0f);
    buttons.ring(cx + width * 0.34f, cy - width * 0.13f, width * 0.06f, 0.0f);
    blend(image, buttons, kInk, 0, 0);
}

ControlImage draw_player_card(const ControlPrompts& prompts) {
    ControlImage image = empty_image(kCardWidth, kCardHeight, 0);
    draw_card(image, 3.0f);
    draw_gamepad(image, 37.0f, 72.0f, 52.0f);
    draw_button(image, prompts.one, false, 37.0f, 155.0f, kCardButton);
    draw_button(image, prompts.two, false, 37.0f, 177.0f, kCardButton);
    for (int i = 0; i < 4; i++) {
        const float left = 6.0f + 16.0f * static_cast<float>(i);
        draw_box(image, left, 190.0f, left + 14.0f, 204.0f, 0.0f, kInk);
        draw_box(image, left + 2.0f, 192.0f, left + 12.0f, 202.0f, 0.0f, kGrey);
    }
    return image;
}

ControlImage draw_lit_button(const Prompt& prompt) {
    ControlImage image = empty_image(kOverlaySize, kOverlaySize, 0);
    draw_button(image, prompt, false, 15.0f, 15.0f, kCardButton, kYellow);
    return image;
}

ControlImage draw_badge_card(int player) {
    ControlImage image = empty_image(kBadgeWidth, kBadgeHeight, 0);
    draw_card(image, 1.5f);
    draw_gamepad(image, 11.5f, 22.0f, 15.0f);
    for (int i = 0; i < 4; i++) {
        const float left = 3.5f + 4.0f * static_cast<float>(i);
        draw_box(image, left, 47.0f, left + 4.0f, 52.0f, 0.0f, kInk);
        draw_box(image, left + 0.5f, 48.0f, left + 3.5f, 51.0f, 0.0f, i == player ? kCyan : kGrey);
    }
    return image;
}

ControlImage draw_add_label(int language) {
    static constexpr const char* kLabels[] = {"Add Controllers", "Ajout de manettes", "Weitere Controller", "Aggiungi controller", "A\u00f1adir mandos"};
    constexpr int kLetters = 24;
    constexpr int kLeft = 3;
    constexpr int kReach = 3;
    constexpr float kOutline = 2.5f;
    constexpr float kLevels = 7.0f;
    ControlImage image = empty_image(kLabelWidth, kLabelHeight, 0);
    if (!canvas::font_ok(canvas::FontId::Heavy)) {
        return image;
    }
    canvas::Canvas letters{kLabelWidth, kLabelHeight, image.pixels};
    letters.text(canvas::make_face(canvas::FontId::Heavy, kLetters), 0xffffff, kLabels[language], kLeft, 0, kLabelWidth, kLabelHeight, canvas::Align::Left, false);
    auto ink = [&](int x, int y) {
        return x < 0 || y < 0 || x >= kLabelWidth || y >= kLabelHeight ? 0.0f : static_cast<float>(letters.pixels[static_cast<size_t>(y) * kLabelWidth + x] >> 24) / 255.0f;
    };
    for (int y = 0; y < kLabelHeight; y++) {
        for (int x = 0; x < kLabelWidth; x++) {
            float near = 0.0f;
            for (int dy = -kReach; dy <= kReach; dy++) {
                for (int dx = -kReach; dx <= kReach; dx++) {
                    near = std::max(near, ink(x + dx, y + dy) * std::clamp(kOutline + 0.5f - std::hypot(static_cast<float>(dx), static_cast<float>(dy)), 0.0f, 1.0f));
                }
            }
            const uint32_t alpha = static_cast<uint32_t>(std::lround(std::lround(near * kLevels) * 255.0f / kLevels));
            const uint32_t white = static_cast<uint32_t>(std::lround(std::lround(ink(x, y) * kLevels) * 255.0f / kLevels));
            image.pixels[static_cast<size_t>(y) * kLabelWidth + x] = alpha == 0 ? 0 : alpha << 24 | white << 16 | white << 8 | white;
        }
    }
    return image;
}

uint16_t rgb565(uint32_t color) {
    return static_cast<uint16_t>((color >> 19 & 31) << 11 | (color >> 10 & 63) << 5 | (color >> 3 & 31));
}

int distance(uint32_t a, uint32_t b) {
    int sum = 0;
    for (int shift = 0; shift < 24; shift += 8) {
        const int d = static_cast<int>(a >> shift & 255) - static_cast<int>(b >> shift & 255);
        sum += d * d;
    }
    return sum;
}

uint32_t between(uint32_t a, uint32_t b) {
    uint32_t result = 0;
    for (int shift = 0; shift < 24; shift += 8) {
        result |= (2 * (a >> shift & 255) + (b >> shift & 255)) / 3 << shift;
    }
    return result;
}

void encode_block(const uint32_t* block, uint8_t* out) {
    uint32_t first = block[0];
    uint32_t second = block[0];
    int widest = 0;
    for (int i = 0; i < 16; i++) {
        for (int j = i + 1; j < 16; j++) {
            const int apart = distance(block[i], block[j]);
            if (apart > widest) {
                widest = apart;
                first = block[i];
                second = block[j];
            }
        }
    }
    if (rgb565(first) < rgb565(second)) {
        std::swap(first, second);
    }
    const uint16_t high = rgb565(first);
    const uint16_t low = rgb565(second);
    out[0] = static_cast<uint8_t>(high >> 8);
    out[1] = static_cast<uint8_t>(high);
    out[2] = static_cast<uint8_t>(low >> 8);
    out[3] = static_cast<uint8_t>(low);
    const uint32_t colours[4] = {first, second, between(first, second), between(second, first)};
    for (int y = 0; y < 4; y++) {
        uint8_t row = 0;
        for (int x = 0; x < 4; x++) {
            int best = 0;
            for (int i = 1; i < 4 && high != low; i++) {
                best = distance(block[y * 4 + x], colours[i]) < distance(block[y * 4 + x], colours[best]) ? i : best;
            }
            row = static_cast<uint8_t>(row << 2 | best);
        }
        out[4 + y] = row;
    }
}

uint16_t rgb5a3(uint32_t color) {
    const uint32_t alpha = color >> 24;
    if (alpha >= 0xf0) {
        return static_cast<uint16_t>(0x8000 | (color >> 19 & 31) << 10 | (color >> 11 & 31) << 5 | (color >> 3 & 31));
    }
    return alpha < 0x10 ? 0 : static_cast<uint16_t>((alpha >> 5) << 12 | (color >> 20 & 15) << 8 | (color >> 12 & 15) << 4 | (color >> 4 & 15));
}

}

uint32_t control_fingerprint(const uint8_t* data, size_t size) {
    constexpr size_t kStep = 13;
    uint32_t hash = 0x811c9dc5;
    for (size_t i = 0; i < size; i += kStep) {
        hash = (hash ^ data[i]) * 0x01000193;
    }
    return hash;
}

const ControlStep* find_control_step(uint32_t fingerprint) {
    const auto known = std::find_if(std::begin(kKnownPictures), std::end(kKnownPictures), [fingerprint](const KnownPicture& picture) { return picture.fingerprint == fingerprint; });
    return known == std::end(kKnownPictures) ? nullptr : &known->step;
}

const ControlKind* find_control_kind(uint32_t format, int width, int height) {
    const auto known = std::find_if(std::begin(kControlKinds), std::end(kControlKinds),
                                    [&](const ControlKind& kind) { return kind.format == format && kind.width == width && kind.height == height; });
    return known == std::end(kControlKinds) ? nullptr : known;
}

ControlStep step_in_attraction(ControlStep step, int attraction) {
    return step.scene == ControlScene::Aim && attraction == kShakeAttraction ? ControlStep{ControlScene::Shake, 0.0f, 0.0f, true} : step;
}

ControlImage draw_control_picture(const ControlStep& step, const ControlPrompts& prompts, int attraction) {
    constexpr int kButton = 92;
    constexpr int kWideButton = 116;
    constexpr int kFieldButton = 42;
    constexpr int kFieldWideButton = 62;
    ControlImage image = empty_image(kControlSize, kControlSize, kPaper);
    const float mid = kControlSize / 2.0f;
    auto big = [&](const Prompt& prompt) { draw_button(image, prompt, step.pressed, mid, mid, prompt.look == Look::Pill ? kWideButton : kButton); };
    const int lit = lit_direction(step.x, step.y);
    switch (step.scene) {
    case ControlScene::Aim:
        draw_side_arrows(image, step.x, 0.0f, 60.0f, 9.0f);
        if (prompts.pad) {
            draw_stick(image, step.x, 0.0f);
        } else {
            Prompt mouse;
            mouse.look = Look::Mouse;
            mouse.detail = 2;
            draw_button(image, mouse, false, mid + step.x * 14.0f, mid, 78);
        }
        break;
    case ControlScene::Press:
        big(attraction == kShootAttraction ? prompts.a : prompts.two);
        break;
    case ControlScene::Pose:
        big(prompts.two);
        break;
    case ControlScene::Shake:
        big(prompts.shake);
        break;
    case ControlScene::Dance:
        if (prompts.pad) {
            draw_cross(image, lit);
        } else {
            draw_keys(image, prompts.move, lit);
        }
        break;
    case ControlScene::Fly:
        if (prompts.pad) {
            draw_side_arrows(image, step.x, step.y, 60.0f, 9.0f);
            draw_stick(image, step.x, step.y);
        } else {
            draw_keys(image, prompts.move, lit);
        }
        break;
    case ControlScene::Field:
        image = empty_image(kFieldWidth, kFieldHeight, 0);
        draw_button(image, prompts.shake, step.pressed, kFieldWidth / 2.0f, kFieldHeight / 2.0f - 1.0f, prompts.shake.look == Look::Pill ? kFieldWideButton : kFieldButton);
        break;
    case ControlScene::Bomb:
        break;
    case ControlScene::Card:
        return draw_player_card(prompts);
    case ControlScene::CardOne:
        return draw_lit_button(prompts.one);
    case ControlScene::CardTwo:
        return draw_lit_button(prompts.two);
    case ControlScene::Badge:
        return draw_badge_card(static_cast<int>(step.x));
    case ControlScene::AddLabel:
        return draw_add_label(static_cast<int>(step.x));
    }
    return image;
}

void draw_bomb_label(const Prompt& prompt, uint8_t* rgba8) {
    constexpr int kCentreX = 137;
    constexpr int kCentreY = 92;
    constexpr int kLabel = 28;
    constexpr uint32_t kDisc = 0xffd8dce0u;
    ControlImage disc = empty_image(kLabel, kLabel, kDisc);
    Coverage label(kLabel);
    draw_prompt(label, prompt);
    blend(disc, label, kInk, 0, 0);
    for (int y = 0; y < kLabel; y++) {
        for (int x = 0; x < kLabel; x++) {
            if (std::hypot(x + 0.5f - kLabel / 2.0f, y + 0.5f - kLabel / 2.0f) > kLabel / 2.0f) {
                continue;
            }
            const uint32_t pixel = disc.pixels[static_cast<size_t>(y) * kLabel + x];
            const int to_x = kCentreX - kLabel / 2 + x;
            const int to_y = kCentreY - kLabel / 2 + y;
            uint8_t* tile = rgba8 + static_cast<size_t>(to_y / 4 * ((kBombWidth + 3) / 4) + to_x / 4) * 64;
            const int at = (to_y % 4 * 4 + to_x % 4) * 2;
            tile[at] = 255;
            tile[at + 1] = static_cast<uint8_t>(pixel >> 16);
            tile[at + 32] = static_cast<uint8_t>(pixel >> 8);
            tile[at + 33] = static_cast<uint8_t>(pixel);
        }
    }
}

std::vector<uint8_t> encode_cmpr(const ControlImage& image) {
    const int across = (image.width + 7) / 8;
    const int down = (image.height + 7) / 8;
    std::vector<uint8_t> out(static_cast<size_t>(across) * down * 32);
    uint8_t* to = out.data();
    for (int tile = 0; tile < across * down; tile++) {
        for (int part = 0; part < 4; part++, to += 8) {
            const int left = tile % across * 8 + part % 2 * 4;
            const int top = tile / across * 8 + part / 2 * 4;
            uint32_t block[16];
            for (int i = 0; i < 16; i++) {
                const int x = std::min(left + i % 4, image.width - 1);
                const int y = std::min(top + i / 4, image.height - 1);
                block[i] = image.pixels[static_cast<size_t>(y) * image.width + x];
            }
            encode_block(block, to);
        }
    }
    return out;
}

std::vector<uint8_t> encode_ci8(const ControlImage& image, size_t colours, std::vector<uint16_t>& palette) {
    const int across = (image.width + 7) / 8;
    const int down = (image.height + 3) / 4;
    std::map<uint16_t, uint8_t> known{{uint16_t{0}, uint8_t{0}}};
    palette.assign(1, 0);
    std::vector<uint8_t> out(static_cast<size_t>(across) * down * 32);
    for (int y = 0; y < image.height; y++) {
        for (int x = 0; x < image.width; x++) {
            const uint16_t colour = rgb5a3(image.pixels[static_cast<size_t>(y) * image.width + x]);
            auto found = known.find(colour);
            if (found == known.end() && palette.size() < std::min<size_t>(colours, 256)) {
                found = known.emplace(colour, static_cast<uint8_t>(palette.size())).first;
                palette.push_back(colour);
            }
            const size_t at = static_cast<size_t>((y / 4 * across + x / 8) * 32 + y % 4 * 8 + x % 8);
            out[at] = found != known.end() ? found->second : x > 0 ? out[at - (x % 8 ? 1 : 25)] : 0;
        }
    }
    return out;
}

}
