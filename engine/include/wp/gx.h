#pragma once

#include <chrono>
#include <cstddef>
#include <cstdint>
#include <functional>

#ifdef __3DS__
#include "wp/pipe.h"
#endif

namespace wp::gx {

void push(uint64_t value, unsigned bytes);
#ifdef __3DS__
void expect_token(uint16_t token);
void pipe_changed();
void settle_pipe();
void mark_frame();
bool frames_finished();
#endif
void mark_right_anchor(bool on);
void mark_view(uint32_t view);
void process();
void profile_current_thread(const char* path);
bool take_finish_interrupt();
bool take_token_interrupt();
// Keeps the last shown image (black at boot) instead of the game's new frames.
void set_screen_hidden(bool hidden);
void set_drawing_skipped(bool skipped);
void set_veil(float level, double seconds, double delay = 0.0);
float veil_level();
bool veil_moving();
void write_pixel_engine_control(uint16_t value);
uint64_t frames_drawn();
size_t gpu_backlog();
bool frame_owed();
bool shape_box(uint32_t list, float low[3], float high[3]);
bool take_frame_held();
void run_frame_task(std::function<void()> task);
bool wait_for_token(std::chrono::milliseconds limit);
void wait_for_interrupt(std::chrono::microseconds limit);
double facing_area(const float a[3], const float b[3], const float c[3]);

}
