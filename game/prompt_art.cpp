#include "prompt_art.h"

#include "wp/canvas.h"

namespace wp::game {

void Coverage::text(const std::string& value, float left, float top, float right, float bottom, int largest) {
    if (value.empty() || !canvas::font_ok(canvas::FontId::Heavy)) {
        return;
    }
    constexpr int kFine = 4;
    int height = largest;
    canvas::Face face = canvas::make_face(canvas::FontId::Heavy, height * kFine);
    while (height > 6 && canvas::text_width(face, value) > (right - left) * kFine) {
        face = canvas::make_face(canvas::FontId::Heavy, --height * kFine);
    }
    int wide = static_cast<int>(std::ceil(canvas::text_width(face, value))) + size_ * kFine;
    int tall = size_ * kFine * 2;
    canvas::Canvas target{wide, tall, std::vector<uint32_t>(static_cast<size_t>(wide) * tall, 0)};
    target.text(face, 0xffffff, value, 0, 0, wide, tall, canvas::Align::Center, false);
    auto ink = [&](int x, int y) { return x >= 0 && y >= 0 && x < wide && y < tall ? target.pixels[static_cast<size_t>(y) * wide + x] >> 24 : 0u; };
    int first_x = wide;
    int last_x = -1;
    int first_y = tall;
    int last_y = -1;
    for (int y = 0; y < tall; y++) {
        for (int x = 0; x < wide; x++) {
            if (ink(x, y) >= 128) {
                first_x = std::min(first_x, x);
                last_x = std::max(last_x, x);
                first_y = std::min(first_y, y);
                last_y = std::max(last_y, y);
            }
        }
    }
    if (last_x < 0) {
        return;
    }
    int shift_x = static_cast<int>(std::lround((first_x + last_x + 1 - (left + right) * kFine) / 2.0f));
    int shift_y = static_cast<int>(std::lround((first_y + last_y + 1 - (top + bottom) * kFine) / 2.0f));
    for (int y = 0; y < size_; y++) {
        for (int x = 0; x < size_; x++) {
            uint32_t sum = 0;
            for (int part = 0; part < kFine * kFine; part++) {
                sum += ink(x * kFine + part % kFine + shift_x, y * kFine + part / kFine + shift_y);
            }
            put(x, y, static_cast<float>(sum) / (255.0f * kFine * kFine));
        }
    }
}

void arrow(Coverage& target, float cx, float cy, float half, int direction, float stroke) {
    float dx[4] = {0.0f, 0.0f, -1.0f, 1.0f};
    float dy[4] = {-1.0f, 1.0f, 0.0f, 0.0f};
    float ux = dx[direction];
    float uy = dy[direction];
    float tip_x = cx + ux * half;
    float tip_y = cy + uy * half;
    target.line(cx - ux * half, cy - uy * half, tip_x, tip_y, stroke);
    float head = half * 0.65f;
    target.line(tip_x, tip_y, tip_x - ux * head - uy * head, tip_y - uy * head + ux * head, stroke);
    target.line(tip_x, tip_y, tip_x - ux * head + uy * head, tip_y - uy * head - ux * head, stroke);
}

namespace {

void space_bar(Coverage& target, float cx, float cy, float half, float stroke) {
    float rise = half * 0.45f;
    target.line(cx - half, cy - rise, cx - half, cy + rise * 0.6f, stroke);
    target.line(cx - half, cy + rise * 0.6f, cx + half, cy + rise * 0.6f, stroke);
    target.line(cx + half, cy + rise * 0.6f, cx + half, cy - rise, stroke);
}

void playstation_shape(Coverage& target, int shape, float cx, float cy, float half, float stroke) {
    if (shape == 0) {
        target.line(cx - half, cy - half, cx + half, cy + half, stroke);
        target.line(cx - half, cy + half, cx + half, cy - half, stroke);
    } else if (shape == 1) {
        target.ring(cx, cy, half, stroke);
    } else if (shape == 2) {
        target.box(cx - half, cy - half, cx + half, cy + half, stroke / 2.0f, stroke);
    } else {
        float top = cy - half * 1.05f;
        float bottom = cy + half * 0.75f;
        float side = half * 1.1f;
        target.line(cx, top, cx - side, bottom, stroke);
        target.line(cx - side, bottom, cx + side, bottom, stroke);
        target.line(cx + side, bottom, cx, top, stroke);
    }
}

}

void draw_prompt(Coverage& target, const Prompt& prompt) {
    float s = static_cast<float>(target.size());
    float stroke = std::max(1.6f, s / 15.0f);
    float inset = stroke / 2.0f + 0.5f;
    float mid = s / 2.0f;
    int text_height = static_cast<int>(s * 0.62f);
    switch (prompt.look) {
    case Look::Original:
        break;
    case Look::Key:
        target.box(inset, inset, s - inset, s - inset, s * 0.18f, stroke);
        target.text(prompt.text, stroke * 2.0f, stroke * 1.5f, s - stroke * 2.0f, s - stroke * 1.5f, text_height);
        break;
    case Look::Arrow:
        target.box(inset, inset, s - inset, s - inset, s * 0.18f, stroke);
        arrow(target, mid, mid, s * 0.26f, prompt.detail, stroke);
        break;
    case Look::Space:
        target.box(inset, inset, s - inset, s - inset, s * 0.18f, stroke);
        space_bar(target, mid, mid + s * 0.0243f, s * 0.27f, stroke);
        break;
    case Look::Mouse: {
        float left = s * 0.2f;
        float right = s - s * 0.2f;
        float split = s * 0.45f;
        float radius = (right - left) * 0.48f;
        target.box(left, inset, right, s - inset, radius, stroke);
        target.line(left, split, right, split, stroke);
        if (prompt.detail == 2) {
            target.line(mid, s * 0.12f, mid, split - stroke, stroke * 1.6f);
            break;
        }
        target.line(mid, inset, mid, split, stroke);
        Coverage body(target.size());
        body.box(left, inset, right, s - inset, radius, 0.0f);
        float from = prompt.detail == 0 ? left : mid;
        float to = prompt.detail == 0 ? mid : right;
        target.paint(
            [&](float x, float y) {
                bool inside = x >= from && x <= to && y <= split && body.at(static_cast<int>(x), static_cast<int>(y)) > 0.5f;
                return inside ? -1.0f : 1.0f;
            },
            0.0f);
        break;
    }
    case Look::Face:
        target.ring(mid, mid, mid - inset, stroke);
        target.text(prompt.text, stroke * 2.0f, stroke * 1.5f, s - stroke * 2.0f, s - stroke * 1.5f, text_height);
        break;
    case Look::Shape:
        target.ring(mid, mid, mid - inset, stroke);
        playstation_shape(target, prompt.detail, mid, mid, s * 0.2f, stroke);
        break;
    case Look::Pill:
        target.box(inset, s * 0.18f, s - inset, s - s * 0.18f, s * 0.2f, stroke);
        target.text(prompt.text, stroke * 1.5f, s * 0.18f + stroke, s - stroke * 1.5f, s - s * 0.18f - stroke, static_cast<int>(s * 0.46f));
        break;
    case Look::Stick:
        target.ring(mid, mid, mid - inset, stroke);
        target.ring(mid, mid, s * 0.27f, stroke);
        target.text(prompt.text, mid - s * 0.22f, mid - s * 0.22f, mid + s * 0.22f, mid + s * 0.22f, static_cast<int>(s * 0.36f));
        break;
    case Look::Menu:
        target.ring(mid, mid, mid - inset, stroke);
        for (int i = -1; i <= 1; i++) {
            target.line(mid - s * 0.2f, mid + i * s * 0.14f, mid + s * 0.2f, mid + i * s * 0.14f, stroke);
        }
        break;
    case Look::View:
        target.ring(mid, mid, mid - inset, stroke);
        target.box(mid - s * 0.2f, mid - s * 0.16f, mid + s * 0.06f, mid + s * 0.06f, stroke / 2.0f, stroke);
        target.box(mid - s * 0.06f, mid - s * 0.06f, mid + s * 0.2f, mid + s * 0.16f, stroke / 2.0f, stroke);
        break;
    case Look::House:
        target.ring(mid, mid, mid - inset, stroke);
        target.line(mid - s * 0.22f, mid - s * 0.01f, mid, mid - s * 0.22f, stroke);
        target.line(mid, mid - s * 0.22f, mid + s * 0.22f, mid - s * 0.01f, stroke);
        target.box(mid - s * 0.14f, mid - s * 0.06f, mid + s * 0.14f, mid + s * 0.2f, stroke / 4.0f, stroke);
        break;
    case Look::Shake:
        target.ring(mid, mid, mid - inset, stroke);
        arrow(target, mid, mid, s * 0.27f, 2, stroke);
        arrow(target, mid, mid, s * 0.27f, 3, stroke);
        break;
    case Look::Arrows:
        for (int i = 0; i < 4; i++) {
            float dx[4] = {0.0f, 0.0f, -1.0f, 1.0f};
            float dy[4] = {-1.0f, 1.0f, 0.0f, 0.0f};
            arrow(target, mid + dx[i] * s * 0.27f, mid + dy[i] * s * 0.27f, s * 0.2f, i, stroke);
        }
        break;
    case Look::KeyCluster: {
        float key = s * 0.32f;
        float gap = (s - key * 3.0f) / 2.0f;
        float line_width = std::max(1.2f, stroke * 0.7f);
        float lefts[4] = {gap + key, gap + key, gap, gap + key * 2.0f};
        float tops[4] = {s * 0.5f - key - gap * 0.5f, s * 0.5f + gap * 0.5f, s * 0.5f + gap * 0.5f, s * 0.5f + gap * 0.5f};
        for (int i = 0; i < 4; i++) {
            float l = lefts[i] + line_width / 2.0f;
            float t = tops[i] + line_width / 2.0f;
            float r = lefts[i] + key - line_width / 2.0f;
            float b = tops[i] + key - line_width / 2.0f;
            target.box(l, t, r, b, key * 0.2f, line_width);
            if (prompt.arrows[i] >= 0) {
                arrow(target, (l + r) / 2.0f, (t + b) / 2.0f, key * 0.24f, prompt.arrows[i], line_width);
            } else {
                target.text(prompt.keys[i], l, t, r, b, static_cast<int>(key * 0.75f));
            }
        }
        break;
    }
    }
}

}
