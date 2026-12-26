#pragma once

#include <cstddef>
#include <cstdint>
#include <vector>

#include "prompt_art.h"

namespace wp::game {

enum class ControlScene { Aim, Press, Dance, Pose, Shake, Fly, Field, Bomb, Card, CardOne, CardTwo, Badge, AddLabel };

struct ControlStep {
    ControlScene scene = ControlScene::Press;
    float x = 0.0f;
    float y = 0.0f;
    bool pressed = false;
};

struct ControlPrompts {
    bool pad = false;
    Prompt a;
    Prompt one;
    Prompt two;
    Prompt shake;
    Prompt move;
};

struct ControlImage {
    int width = 0;
    int height = 0;
    std::vector<uint32_t> pixels;
};

struct ControlKind {
    uint32_t format;
    int width;
    int height;
    size_t bytes;
};

constexpr uint32_t kControlRgba8 = 6;
constexpr uint32_t kControlCi8 = 9;
constexpr uint32_t kControlCmpr = 14;

const ControlKind* find_control_kind(uint32_t format, int width, int height);

uint32_t control_fingerprint(const uint8_t* data, size_t size);
const ControlStep* find_control_step(uint32_t fingerprint);
ControlStep step_in_attraction(ControlStep step, int attraction);
ControlImage draw_control_picture(const ControlStep& step, const ControlPrompts& prompts, int attraction);
void draw_bomb_label(const Prompt& prompt, uint8_t* rgba8);
std::vector<uint8_t> encode_cmpr(const ControlImage& image);
std::vector<uint8_t> encode_ci8(const ControlImage& image, size_t colours, std::vector<uint16_t>& palette);

}
