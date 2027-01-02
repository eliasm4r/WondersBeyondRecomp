// Draws a small world with the console's own graphics commands, without and with the better graphics, and compares the pictures.
// Needs a graphics card, or a program that stands for one: effects_scene_test [folder for the two pictures].
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <future>
#include <string>
#include <thread>
#include <vector>

#include "wp/gx.h"
#include "wp/gx_render.h"
#include "wp/memory.h"
#include "wp/settings.h"
#include "wp/video.h"

namespace {

using Row = std::vector<float>;

void word(float value) {
    uint32_t bits;
    std::memcpy(&bits, &value, sizeof bits);
    wp::gx::push32(bits);
}

void bp(uint32_t index, uint32_t value) {
    wp::gx::push8(0x61);
    wp::gx::push32(index << 24 | value);
}

void cp(uint8_t index, uint32_t value) {
    wp::gx::push8(0x08);
    wp::gx::push8(index);
    wp::gx::push32(value);
}

void xf(uint32_t index, uint32_t value) {
    wp::gx::push8(0x10);
    wp::gx::push32(index);
    wp::gx::push32(value);
}

void xf_floats(uint32_t index, const Row& values) {
    wp::gx::push8(0x10);
    wp::gx::push32(static_cast<uint32_t>(values.size() - 1) << 16 | index);
    for (float value : values) {
        word(value);
    }
}

void lens() {
    const float near = 1.0f, far = 8000.0f, up = 1.0f / std::tan(25.0f * 0.01745329f);
    xf_floats(0x1020, {up * 456.0f / 832.0f, 0, up, 0, -near / (far - near), -far * near / (far - near)});
    xf(0x1026, 0);
    xf_floats(0x101A, {320, -228, 16777215, 342 + 320, 342 + 228, 16777215});
}

void quad(const float (&corners)[4][3], uint32_t color) {
    lens(); // As the game does for every model; the effects count them to know a world from a menu.
    wp::gx::push8(0x80);
    wp::gx::push16(4);
    for (const float(&corner)[3] : corners) {
        for (float value : corner) {
            word(value);
        }
        wp::gx::push32(color);
    }
}

void box(float x, float y, float z, float half, float height, uint32_t color) {
    const float l = x - half, r = x + half, n = z + half, f = z - half, t = y + height;
    quad({{l, y, n}, {r, y, n}, {r, t, n}, {l, t, n}}, color);
    quad({{r, y, n}, {r, y, f}, {r, t, f}, {r, t, n}}, color);
    quad({{r, y, f}, {l, y, f}, {l, t, f}, {r, t, f}}, color);
    quad({{l, y, f}, {l, y, n}, {l, t, n}, {l, t, f}}, color);
    quad({{l, t, n}, {r, t, n}, {r, t, f}, {l, t, f}}, color);
}

void state() {
    cp(0x50, 1u << 9 | 1u << 13);
    cp(0x60, 0);
    cp(0x70, 1u | 4u << 1 | 1u << 13 | 5u << 14 | 1u << 30);
    cp(0x80, 0);
    cp(0x90, 0);
    cp(0x30, 0);
    xf(0x1018, 0);
    xf(0x1005, 0);
    xf(0x1008, 1);
    xf(0x1009, 1);
    xf(0x100E, 1);
    xf(0x1010, 1);
    xf(0x103F, 0);
    bp(0x00, 1u << 4);
    bp(0x28, 0);
    bp(0xC0, 10u | 0xFFF0u | 1u << 19);
    bp(0xC1, 5u << 4 | 7u << 7 | 7u << 10 | 7u << 13 | 1u << 19);
    bp(0xF6, 4);
    bp(0xF7, 0xE);
    bp(0xF1, 0);
    bp(0xF3, 7u << 16 | 7u << 19);
    bp(0x40, 0x17);
    bp(0x41, 0x18);
    bp(0x43, 0);
    bp(0x20, 342u << 12 | 342u);
    bp(0x21, (342u + 639u) << 12 | (342u + 527u));
    bp(0x53, 21u << 12 | 22u << 18);
    bp(0x54, 21u);
    bp(0x59, 171u << 10 | 171u);
}

void world() {
    // An eye 60 units above the ground that looks a little down, towards -z.
    const float down = 0.25f, c = std::cos(down), s = std::sin(down);
    const Row view = {1, 0, 0, 0, 0, c, -s, -60 * c, 0, s, c, -60 * s};
    Row camera = view;
    camera.push_back(50.0f);
    xf_floats(wp::gx::render::kViewRegisters, camera);
    xf_floats(0, view);
    for (int row = 0; row < 6; row++) {
        for (int column = -3; column < 3; column++) {
            float x = column * 200.0f, z = 100.0f - row * 200.0f;
            quad({{x, 0, z}, {x + 200, 0, z}, {x + 200, 0, z - 200}, {x, 0, z - 200}}, 0x5FA040FF);
        }
    }
    box(-60, 0, -220, 25, 70, 0xC08060FF);
    box(70, 0, -300, 30, 110, 0xB0B0C0FF);
}

void finish() {
    bp(0x49, 0);
    bp(0x4A, 639u | 455u << 10);
    bp(0x4B, 0x01000000 >> 5);
    bp(0x4D, 1280 >> 5);
    bp(0x4E, 256);
    bp(0x4F, 0xFF90);
    bp(0x50, 0xC0FF);
    bp(0x51, 0xFFFFFF);
    bp(0x52, 1u << 14 | 1u << 11 | 3u);
}

struct Picture {
    std::vector<uint32_t> pixels;
    uint32_t width = 0, height = 0;
};

Picture play(int frames) {
    Picture picture;
    for (int i = 0; i < frames; i++) {
        state();
        world();
        finish();
        std::promise<void> done;
        wp::gx::run_frame_task([&] {
            if (i + 1 == frames) {
                wp::gx::render::read_frame(picture.pixels, picture.width, picture.height);
            }
            done.set_value();
        });
        done.get_future().wait();
        std::this_thread::sleep_for(std::chrono::milliseconds(15));
    }
    return picture;
}

int compare(const std::string& folder) {
    const char* renderer = wp::gx::render::api_name(); // Waits until the renderer is chosen.
    wp::settings::store("video.effects", "0");
    Picture plain = play(3);
    std::printf("%s, better graphics %s\n", renderer, wp::gx::render::has_effects() ? "possible" : "NOT possible");
    if (!wp::gx::render::has_effects()) {
        return 1;
    }
    wp::settings::store("video.effects", "2");
    Picture better;
    size_t changed = 0;
    // The pipelines are compiled meanwhile: slow without a real graphics card.
    for (int round = 0; round < 60 && changed * 2 <= plain.pixels.size(); round++) {
        better = play(40);
        changed = 0;
        for (size_t i = 0; i < plain.pixels.size() && i < better.pixels.size(); i++) {
            changed += plain.pixels[i] != better.pixels[i];
        }
    }
    better = play(80);
    std::printf("%u x %u, %zu of %zu pixels changed\n", plain.width, plain.height, changed, plain.pixels.size());
    if (!folder.empty()) {
        wp::video::save_png((folder + "/plain.png").c_str(), plain.pixels, plain.width, plain.height);
        wp::video::save_png((folder + "/better.png").c_str(), better.pixels, better.width, better.height);
    }
    return !plain.pixels.empty() && changed * 2 > plain.pixels.size() ? 0 : 1;
}

}

int main(int count, char** arguments) {
    wp::g_memory = static_cast<uint8_t*>(std::calloc(wp::kMemorySize, 1));
    std::string folder = count > 1 ? arguments[1] : "";
    wp::settings::store("video.effects", "2"); // A Mac picks the renderer that can draw them when it starts.
    wp::video::start();
    std::thread([folder] {
        int result = compare(folder);
        std::fflush(stdout);
        std::_Exit(result);
    }).detach();
    wp::video::serve_main_thread();
}
