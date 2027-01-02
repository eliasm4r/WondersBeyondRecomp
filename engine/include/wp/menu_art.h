#pragma once

#include <cstdint>
#include <string>

#include "wp/canvas.h"

namespace wp::menu_art {

enum class Art { Sign, Portrait, Star, Pikachu, Oshawott, Snivy, Tepig, Count };

constexpr uint32_t kPaper = 0xFFFFFAF0;
constexpr uint32_t kWood = 0xFF8A5A30;
constexpr uint32_t kInk = 0xFF4A2C14;
constexpr uint32_t kSoft = 0xFF8A6A4C;
constexpr uint32_t kOrange = 0xFFF5780F;
constexpr uint32_t kOrangeEdge = 0xFFA33800;
constexpr uint32_t kTitle = 0xFFD9560A;
constexpr uint32_t kWell = 0xFFF3EADC;
constexpr uint32_t kWhite = 0xFFFFFFFF;

// Reads the pictures from the player's disc, or their larger versions when the player has them.
void prepare();
uint32_t version();
bool draw(canvas::Canvas& canvas, Art art, int left, int top, int width, int height, unsigned opacity = 255);
bool draw_star(canvas::Canvas& canvas, int tier, int left, int top, int width, int height);
// The left part is sharp and the rest is still made of large pixels.
bool draw_portrait(canvas::Canvas& canvas, int left, int top, int size, double sharp);

void orange_ticket(canvas::Canvas& canvas, int left, int top, int width, int height);
void paper_ticket(canvas::Canvas& canvas, int left, int top, int width, int height);
void panel(canvas::Canvas& canvas, int left, int top, int right, int bottom, int radius, int border, uint32_t edge = kWood);
void shadow(canvas::Canvas& canvas, int left, int top, int right, int bottom, int radius, int blur, unsigned strength);
void outlined(canvas::Canvas& canvas, const canvas::Face& face, uint32_t color, uint32_t edge, float width, const std::string& text, int left, int top, int right,
              int bottom, canvas::Align align, bool ellipsis = true);
// The largest face of this size or less that keeps the text inside the width.
canvas::Face fitted(canvas::FontId font, int pixel_height, const std::string& text, int width);

}
