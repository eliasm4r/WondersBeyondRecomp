#pragma once

#include <chrono>
#include <cstddef>
#include <cstdint>
#include <functional>

namespace wp::gx {

void push(uint64_t value, unsigned bytes);
void push8(uint8_t value);
void push16(uint16_t value);
void push32(uint32_t value);
void push64(uint64_t value);
/// The same as pushing these bytes one after another; at most kMostPushedBytes, and not a write of a BP register.
constexpr size_t kMostPushedBytes = 128;
void push_bytes(const uint8_t* data, size_t count);
/// Brings the registers of the graphics pipe up to date with what was written to it. Before anyone reads or changes them.
void settle_pipe();
void mark_right_anchor(bool on);
void process();
/// Like process(), but lets a small amount wait a moment for more. For callers that come by all the time.
void process_soon();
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
/// The graphics chip has raised an interrupt that is not delivered yet.
bool interrupt_waiting();
bool take_frame_held();
void run_frame_task(std::function<void()> task);
bool wait_for_token(std::chrono::milliseconds limit);
void wait_for_interrupt(std::chrono::microseconds limit);
double facing_area(const float a[3], const float b[3], const float c[3]);

}
