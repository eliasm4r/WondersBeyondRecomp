#pragma once

#include <algorithm>
#include <array>
#include <cmath>
#include <string>
#include <vector>

namespace wp::game {

enum class Look { Original, Key, Arrow, Space, Mouse, Face, Shape, Pill, Stick, KeyCluster, Arrows, Menu, View, House, Shake };

struct Prompt {
    Look look = Look::Original;
    std::string text;
    int detail = 0;
    std::array<std::string, 4> keys;
    std::array<int, 4> arrows{};
};

class Coverage {
public:
    explicit Coverage(int size) : size_(size), values_(static_cast<size_t>(size) * size, 0.0f) {}

    int size() const { return size_; }
    float at(int x, int y) const { return values_[static_cast<size_t>(y) * size_ + x]; }

    template <typename Distance> void paint(Distance distance, float stroke) {
        for (int y = 0; y < size_; y++) {
            for (int x = 0; x < size_; x++) {
                float d = distance(x + 0.5f, y + 0.5f);
                float value = stroke > 0.0f ? stroke / 2.0f + 0.5f - std::fabs(d) : 0.5f - d;
                put(x, y, value);
            }
        }
    }

    void ring(float cx, float cy, float radius, float stroke) {
        paint([=](float x, float y) { return std::hypot(x - cx, y - cy) - radius; }, stroke);
    }

    void box(float left, float top, float right, float bottom, float radius, float stroke) {
        float cx = (left + right) / 2.0f;
        float cy = (top + bottom) / 2.0f;
        float hx = (right - left) / 2.0f - radius;
        float hy = (bottom - top) / 2.0f - radius;
        paint(
            [=](float x, float y) {
                float qx = std::fabs(x - cx) - hx;
                float qy = std::fabs(y - cy) - hy;
                return std::hypot(std::max(qx, 0.0f), std::max(qy, 0.0f)) + std::min(std::max(qx, qy), 0.0f) - radius;
            },
            stroke);
    }

    void line(float x0, float y0, float x1, float y1, float stroke) {
        paint(
            [=](float x, float y) {
                float dx = x1 - x0;
                float dy = y1 - y0;
                float length = dx * dx + dy * dy;
                float t = length > 0.0f ? std::clamp(((x - x0) * dx + (y - y0) * dy) / length, 0.0f, 1.0f) : 0.0f;
                return std::hypot(x - x0 - t * dx, y - y0 - t * dy) - stroke / 2.0f;
            },
            0.0f);
    }

    void text(const std::string& value, float left, float top, float right, float bottom, int largest);

private:
    void put(int x, int y, float value) {
        float& slot = values_[static_cast<size_t>(y) * size_ + x];
        slot = std::max(slot, std::clamp(value, 0.0f, 1.0f));
    }

    int size_;
    std::vector<float> values_;
};

void arrow(Coverage& target, float cx, float cy, float half, int direction, float stroke);
void draw_prompt(Coverage& target, const Prompt& prompt);

}
