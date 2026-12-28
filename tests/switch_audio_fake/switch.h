#pragma once
// The part of libnx's audout service that audio.cpp uses. It plays in real time into a recording, one block after the
// other, with silence where a block came too late.
#include <chrono>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <deque>
#include <mutex>
#include <thread>
#include <vector>

typedef uint8_t u8;
typedef uint32_t u32;
typedef uint64_t u64;
typedef int32_t s32;
typedef u32 Result;
typedef u32 Handle;
#define R_SUCCEEDED(result) ((result) == 0)
#define R_FAILED(result) ((result) != 0)
#define CUR_THREAD_HANDLE 0xFFFF8000
enum PcmFormat { PcmFormat_Int16 = 2 };
struct AudioOutBuffer { AudioOutBuffer* next; void* buffer; u64 buffer_size; u64 data_size; u64 data_offset; };

struct FakeAudout {
    using Clock = std::chrono::steady_clock;
    struct Playing { AudioOutBuffer* buffer; Clock::time_point end; std::vector<int16_t> data; };
    std::mutex lock;
    std::deque<Playing> queue;
    std::vector<int16_t> recording;
    std::vector<size_t> gaps; // Where a silence for a late block starts and ends.
    Clock::time_point last_end{};
    int late = 0, wrong = 0, refuse = 0, opened = 0;
    bool started = false;
    Result open_result = 0;
};
inline FakeAudout g_audout;

inline Result svcSetThreadPriority(Handle, u32) { return 0; }
inline void svcSleepThread(int64_t ns) { std::this_thread::sleep_for(std::chrono::nanoseconds(ns)); }
inline void armDCacheFlush(void*, size_t) {}
inline Result audoutInitialize() { if (g_audout.open_result) return g_audout.open_result; g_audout.opened++; return 0; }
inline void audoutExit() { g_audout.opened--; }
inline Result audoutStartAudioOut() { g_audout.started = true; return 0; }
inline Result audoutStopAudioOut() { g_audout.started = false; return 0; }
inline u32 audoutGetSampleRate() { return 48000; }
inline u32 audoutGetChannelCount() { return 2; }
inline PcmFormat audoutGetPcmFormat() { return PcmFormat_Int16; }
inline Result audoutAppendAudioOutBuffer(AudioOutBuffer* b) {
    FakeAudout& a = g_audout;
    std::lock_guard<std::mutex> hold(a.lock);
    if (a.refuse > 0) { a.refuse--; return 0xA99; }
    if (reinterpret_cast<uintptr_t>(b->buffer) % 0x1000 || b->buffer_size % 0x1000 || !b->data_size || b->data_size > b->buffer_size || !a.started) a.wrong++;
    for (auto& p : a.queue) if (p.buffer == b) a.wrong++;
    auto now = FakeAudout::Clock::now();
    if (a.last_end < now) {
        if (a.last_end != FakeAudout::Clock::time_point{}) {
            a.late++;
            a.gaps.push_back(a.recording.size() / 2);
            a.recording.resize(a.recording.size() + 2 * static_cast<size_t>(std::chrono::duration<double>(now - a.last_end).count() * 48000));
            a.gaps.push_back(a.recording.size() / 2);
        }
        a.last_end = now;
    }
    a.last_end += std::chrono::nanoseconds(b->data_size / 4 * 1000000000ull / 48000);
    const int16_t* s = static_cast<const int16_t*>(b->buffer);
    a.queue.push_back({b, a.last_end, std::vector<int16_t>(s, s + b->data_size / 2)});
    a.recording.insert(a.recording.end(), s, s + b->data_size / 2);
    static std::FILE* file = std::getenv("FAKE_AUDOUT_FILE") ? std::fopen(std::getenv("FAKE_AUDOUT_FILE"), "wb") : nullptr;
    if (file) { std::fwrite(s, 1, b->data_size, file); std::fflush(file); }
    return 0;
}
inline Result audoutGetReleasedAudioOutBuffer(AudioOutBuffer** out, u32* count) {
    FakeAudout& a = g_audout;
    std::lock_guard<std::mutex> hold(a.lock);
    *out = nullptr;
    *count = 0;
    if (!a.queue.empty() && a.queue.front().end <= FakeAudout::Clock::now()) {
        auto& p = a.queue.front();
        if (std::memcmp(p.data.data(), p.buffer->buffer, p.data.size() * 2) != 0) a.wrong++;
        *out = p.buffer;
        *count = 1;
        a.queue.pop_front();
    }
    return 0;
}
inline Result audoutWaitPlayFinish(AudioOutBuffer** out, u32* count, u64 timeout) {
    auto until = FakeAudout::Clock::now() + std::chrono::nanoseconds(timeout);
    for (;;) {
        audoutGetReleasedAudioOutBuffer(out, count);
        if (*count) return 0;
        auto next = until;
        { std::lock_guard<std::mutex> hold(g_audout.lock); if (!g_audout.queue.empty()) next = std::min(next, g_audout.queue.front().end); }
        if (FakeAudout::Clock::now() >= until) return 0xEA01;
        std::this_thread::sleep_until(next);
    }
}
