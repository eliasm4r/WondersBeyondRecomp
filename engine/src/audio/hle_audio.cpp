#include "wp/hle_audio.h"

#include <algorithm>
#include <chrono>
#include <cstdlib>
#include <cstring>

#include "wp/audio.h"
#include "wp/cpu.h"
#include "wp/fast_clock.h"
#include "wp/log.h"
#include "wp/memory.h"

namespace wp::hle_audio {

namespace {

using Clock = FastClock;

constexpr uint32_t kRate = 32000;
constexpr int kFrameSamples = 96;
constexpr uint32_t kVoiceSize = 0x140;
constexpr int kAuxBuses = 3;
constexpr uint32_t kAuxChannel = 0x180;

enum : uint32_t {
    kSrcType = 0x08,
    kState = 0x10,
    kIsStream = 0x12,
    kMixLeft = 0x14,
    kMixRight = 0x18,
    kMixAuxLeft = 0x1C,
    kMixSurround = 0x34,
    kMixAuxSurround = 0x38,
    kEnvelope = 0x6A,
    kLoopFlag = 0x6E,
    kFormat = 0x70,
    kLoopAddress = 0x72,
    kEndAddress = 0x76,
    kCurrentAddress = 0x7A,
    kAdpcmCoefficients = 0x7E,
    kAdpcmScale = 0xA0,
    kAdpcmHistory1 = 0xA2,
    kAdpcmHistory2 = 0xA4,
    kSrcRatio = 0xA6,
    kSrcFraction = 0xAA,
    kSrcLast = 0xAC,
    kLoopScale = 0xB4,
    kLoopHistory1 = 0xB6,
    kLoopHistory2 = 0xB8,
    kFilterOn = 0xBA,
    kFilterHistory = 0xBC,
    kFilterA0 = 0xBE,
    kFilterB0 = 0xC0,
};

enum : int { kAdpcm = 0x00, kPcm16 = 0x0A, kPcm8 = 0x19 };

Layout g_layout;
bool g_configured = false;
uint32_t g_dma_callback = 0;
uint32_t g_dma_bytes = 0;
bool g_running = false;
Clock::time_point g_next_frame;
uint32_t g_aux_in[kAuxBuses] = {};
uint32_t g_aux_out[kAuxBuses] = {};
uint32_t g_small_data = 0;

struct AuxMix {
    int32_t left[kFrameSamples];
    int32_t right[kFrameSamples];
    int32_t surround[kFrameSamples];
};

struct Voice {
    uint32_t block = 0;
    uint32_t current = 0;
    uint32_t end = 0;
    uint32_t loop = 0;
    int format = 0;
    bool looping = false;
    bool stream = false;
    bool running = true;
    int32_t scale = 0;
    int32_t history1 = 0;
    int32_t history2 = 0;
};

uint32_t read_pair(uint32_t address) {
    return (static_cast<uint32_t>(rd16(address)) << 16) | rd16(address + 2);
}

void write_pair(uint32_t address, uint32_t value) {
    wr16(address, static_cast<uint16_t>(value >> 16));
    wr16(address + 2, static_cast<uint16_t>(value));
}

int16_t clamp16(int32_t value) {
    return static_cast<int16_t>(std::clamp(value, -32768, 32767));
}

// What follows the last sample of a voice: the start of its loop, or silence.
void pass_end(Voice& v) {
    v.current = v.loop;
    if (!v.looping) {
        v.running = false;
    } else if (v.format == kAdpcm && !v.stream) {
        v.scale = rd16(v.block + kLoopScale);
        v.history1 = static_cast<int16_t>(rd16(v.block + kLoopHistory1));
        v.history2 = static_cast<int16_t>(rd16(v.block + kLoopHistory2));
    }
}

// The next samples of a voice, as many of them as can be read in one go: up to the end of the voice, and of the 14 samples
// that share a scale. Returns how many those were.
uint32_t read_some(Voice& v, int32_t* out, uint32_t wanted) {
    if (!v.running) {
        std::memset(out, 0, wanted * sizeof *out);
        return wanted;
    }
    uint32_t count = v.current <= v.end ? std::min(wanted, v.end - v.current + 1) : wanted;
    switch (v.format) {
    case kAdpcm: {
        const uint32_t header = v.current & ~15u;
        if ((v.current & 15) < 2) {
            v.current = header + 2;
            count = v.current <= v.end ? std::min(wanted, v.end - v.current + 1) : wanted;
        }
        const uint8_t* bytes = host(header >> 1);
        if ((v.current & 15) == 2) {
            v.scale = bytes[0];
        }
        count = std::min(count, header + 16 - v.current);
        const uint32_t pair = v.block + kAdpcmCoefficients + ((v.scale >> 4) & 7) * 4;
        const int32_t c1 = static_cast<int16_t>(rd16(pair));
        const int32_t c2 = static_cast<int16_t>(rd16(pair + 2));
        const int shift = (v.scale & 15) + 11;
        int32_t history1 = v.history1;
        int32_t history2 = v.history2;
        uint32_t place = v.current & 15;
        for (uint32_t i = 0; i < count; i++, place++) {
            const uint32_t byte = bytes[place >> 1];
            const int32_t nibble = static_cast<int32_t>((place & 1 ? byte << 28 : byte << 24) & 0xF0000000u) >> 28;
            // Added up in 32 bits that wrap around, as in the registers of the processor.
            const uint32_t sum = static_cast<uint32_t>(c1 * history1) + static_cast<uint32_t>(c2 * history2) + (static_cast<uint32_t>(nibble) << shift) + 1024;
            const int32_t sample = clamp16(static_cast<int32_t>(sum) >> 11);
            history2 = history1;
            history1 = sample;
            out[i] = sample;
        }
        v.history1 = history1;
        v.history2 = history2;
        break;
    }
    case kPcm16:
        for (uint32_t i = 0; i < count; i++) {
            out[i] = static_cast<int16_t>(rd16((v.current + i) * 2));
        }
        break;
    case kPcm8:
        for (uint32_t i = 0; i < count; i++) {
            out[i] = static_cast<int8_t>(rd8(v.current + i)) * 256;
        }
        break;
    default:
        std::memset(out, 0, count * sizeof *out);
        break;
    }
    v.current += count - 1;
    if (v.current == v.end) {
        pass_end(v);
    } else {
        v.current++;
    }
    return count;
}

using FrameValues = int32_t[kFrameSamples];

// The products wrap around at 32 bits, as they do in the registers of the processor.
void add_scaled(int32_t* __restrict to, const int32_t* __restrict from, int32_t volume) {
    if (volume == 0) {
        return;
    }
    for (int i = 0; i < kFrameSamples; i++) {
        to[i] += static_cast<int32_t>(static_cast<uint32_t>(from[i]) * static_cast<uint32_t>(volume)) >> 15;
    }
}

void mix_voice(uint32_t block, int32_t* left, int32_t* right, AuxMix* aux) {
    Voice v;
    v.block = block;
    v.current = read_pair(block + kCurrentAddress);
    v.end = read_pair(block + kEndAddress);
    v.loop = read_pair(block + kLoopAddress);
    v.format = rd16(block + kFormat);
    v.looping = rd16(block + kLoopFlag) != 0;
    v.stream = rd16(block + kIsStream) != 0;
    v.scale = rd16(block + kAdpcmScale);
    v.history1 = static_cast<int16_t>(rd16(block + kAdpcmHistory1));
    v.history2 = static_cast<int16_t>(rd16(block + kAdpcmHistory2));
    uint32_t ratio = rd16(block + kSrcType) == 2 ? 0x10000 : read_pair(block + kSrcRatio);
    uint32_t fraction = rd16(block + kSrcFraction);
    int32_t last0 = static_cast<int16_t>(rd16(block + kSrcLast));
    int32_t last1 = static_cast<int16_t>(rd16(block + kSrcLast + 2));
    const int32_t envelope = rd16(block + kEnvelope);
    const int32_t surround = rd16(block + kMixSurround);

    // The voice at the rate of the output, between its samples: the last two of the frame before, then as many as it takes.
    alignas(16) FrameValues voice;
    const uint64_t wanted = (static_cast<uint64_t>(ratio) * kFrameSamples + fraction) >> 16;
    constexpr uint32_t kMostAtOnce = 1024;
    if (wanted <= kMostAtOnce) {
        int32_t samples[2 + kMostAtOnce];
        samples[0] = last0;
        samples[1] = last1;
        for (uint32_t have = 0; have < wanted;) {
            have += read_some(v, samples + 2 + have, static_cast<uint32_t>(wanted) - have);
        }
        uint32_t place = fraction;
        for (int32_t& s : voice) {
            const int32_t* at = samples + (place >> 16);
            s = at[0] + static_cast<int32_t>((static_cast<int64_t>(at[1] - at[0]) * static_cast<int32_t>(place & 0xFFFF)) >> 16);
            place += ratio;
        }
        last0 = samples[wanted];
        last1 = samples[wanted + 1];
        fraction = place & 0xFFFF;
    } else {
        for (int32_t& s : voice) {
            s = last0 + static_cast<int32_t>((static_cast<int64_t>(last1 - last0) * static_cast<int32_t>(fraction)) >> 16);
            for (fraction += ratio; fraction >= 0x10000; fraction -= 0x10000) {
                last0 = last1;
                read_some(v, &last1, 1);
            }
        }
    }
    for (int32_t& s : voice) {
        s = static_cast<int32_t>(static_cast<uint32_t>(s) * static_cast<uint32_t>(envelope)) >> 15;
    }
    int32_t filter_history = static_cast<int16_t>(rd16(block + kFilterHistory));
    if (rd16(block + kFilterOn) != 0) {
        const int32_t filter_a = rd16(block + kFilterA0);
        const int32_t filter_b = rd16(block + kFilterB0);
        for (int32_t& s : voice) {
            s = filter_history = clamp16(static_cast<int32_t>(static_cast<uint32_t>(filter_a * s) + static_cast<uint32_t>(filter_b * filter_history)) >> 15);
        }
    }
    add_scaled(left, voice, rd16(block + kMixLeft) + surround / 2);
    add_scaled(right, voice, rd16(block + kMixRight) + surround / 2);
    for (int b = 0; b < kAuxBuses; b++) {
        if (g_aux_in[b]) {
            add_scaled(aux[b].left, voice, rd16(block + kMixAuxLeft + 8 * b));
            add_scaled(aux[b].right, voice, rd16(block + kMixAuxLeft + 8 * b + 4));
            add_scaled(aux[b].surround, voice, rd16(block + kMixAuxSurround + 4 * b));
        }
    }
    write_pair(block + kCurrentAddress, v.current);
    wr16(block + kSrcFraction, static_cast<uint16_t>(fraction));
    wr16(block + kSrcLast, static_cast<uint16_t>(last0));
    wr16(block + kSrcLast + 2, static_cast<uint16_t>(last1));
    wr16(block + kAdpcmScale, static_cast<uint16_t>(v.scale));
    wr16(block + kAdpcmHistory1, static_cast<uint16_t>(v.history1));
    wr16(block + kAdpcmHistory2, static_cast<uint16_t>(v.history2));
    wr16(block + kFilterHistory, static_cast<uint16_t>(filter_history));
    if (!v.running) {
        wr16(block + kState, 0);
    }
}

// One channel of an effect bus, to and from the game's memory. The buses are ordinary memory, checked once for all of it.
void write_channel(uint32_t address, const int32_t* values) {
    if (slow_address(address) || slow_address(address + kAuxChannel)) {
        for (int i = 0; i < kFrameSamples; i++) {
            wr32(address + i * 4, static_cast<uint32_t>(values[i]));
        }
        return;
    }
    alignas(16) uint32_t swapped[kFrameSamples];
    for (int i = 0; i < kFrameSamples; i++) {
        swapped[i] = __builtin_bswap32(static_cast<uint32_t>(values[i]));
    }
    std::memcpy(host(address), swapped, sizeof swapped);
}

void read_channel(uint32_t address, int32_t* values) {
    if (slow_address(address) || slow_address(address + kAuxChannel)) {
        for (int i = 0; i < kFrameSamples; i++) {
            values[i] = static_cast<int32_t>(rd32(address + i * 4));
        }
        return;
    }
    alignas(16) uint32_t swapped[kFrameSamples];
    std::memcpy(swapped, host(address), sizeof swapped);
    for (int i = 0; i < kFrameSamples; i++) {
        values[i] = static_cast<int32_t>(__builtin_bswap32(swapped[i]));
    }
}

void mix_frame() {
    uint32_t blocks = rd32(g_layout.voices);
    uint32_t count = rd32(g_layout.voice_count);
    alignas(16) int32_t left[kFrameSamples] = {};
    alignas(16) int32_t right[kFrameSamples] = {};
    alignas(16) AuxMix aux[kAuxBuses];
    std::memset(aux, 0, sizeof aux);
    for (uint32_t i = 0; blocks && i < count; i++) {
        uint32_t block = blocks + i * kVoiceSize;
        if (rd16(block + kState) == 1) {
            mix_voice(block, left, right, aux);
        }
    }
    for (int b = 0; b < kAuxBuses; b++) {
        uint32_t in = g_aux_in[b];
        uint32_t from = g_aux_out[b];
        int32_t back = g_small_data ? rd16(g_small_data + static_cast<uint32_t>(g_layout.aux_return[b])) : 0;
        if (in) {
            write_channel(in, aux[b].left);
            write_channel(in + kAuxChannel, aux[b].right);
            write_channel(in + 2 * kAuxChannel, aux[b].surround);
        }
        if (from && back) {
            alignas(16) AuxMix wet;
            read_channel(from, wet.left);
            read_channel(from + kAuxChannel, wet.right);
            read_channel(from + 2 * kAuxChannel, wet.surround);
            for (int i = 0; i < kFrameSamples; i++) {
                int64_t l = wet.left[i];
                int64_t r = wet.right[i];
                int64_t s = wet.surround[i];
                left[i] += static_cast<int32_t>(((l + s / 2) * back) >> 15);
                right[i] += static_cast<int32_t>(((r + s / 2) * back) >> 15);
            }
        }
    }
    int16_t out[kFrameSamples * 2];
    for (int i = 0; i < kFrameSamples; i++) {
        out[i * 2] = clamp16(left[i]);
        out[i * 2 + 1] = clamp16(right[i]);
    }
    audio::push(out, kFrameSamples, kRate);
}

std::chrono::nanoseconds frame_period() {
    uint32_t samples = g_dma_bytes / 4;
    return std::chrono::nanoseconds(static_cast<int64_t>(samples) * 1000000000 / kRate);
}

}

bool wanted() {
    static const bool on = std::getenv("WP_DSP_EMULATED") == nullptr;
    return on;
}

bool active() {
    return g_configured && wanted();
}

void configure(const Layout& layout) {
    g_layout = layout;
    g_configured = true;
    if (active()) {
        log::write("audio", "the game's mixer runs natively instead of on the emulated DSP");
    }
}

void set_dma_callback(uint32_t callback) {
    g_dma_callback = callback;
}

void set_dma_bytes(uint32_t bytes) {
    g_dma_bytes = bytes;
}

void start_dma() {
    if (!g_running && g_dma_bytes >= 4) {
        g_running = true;
        g_next_frame = Clock::now() + frame_period();
        audio::start_output();
    }
}

void stop_dma() {
    g_running = false;
}

void set_aux(int bus, bool output, uint32_t address, uint32_t small_data) {
    if (bus < 0 || bus >= kAuxBuses) {
        return;
    }
    (output ? g_aux_out : g_aux_in)[bus] = address;
    g_small_data = small_data;
}

void run_due_frames(Cpu& c) {
    if (!g_running || !active()) {
        return;
    }
    Clock::time_point now = Clock::now();
    if (now < g_next_frame) {
        return;
    }
    std::chrono::nanoseconds period = frame_period();
    if (period.count() <= 0) {
        return;
    }
    if (now - g_next_frame > period * 20) {
        g_next_frame = now;
    }
    for (int frames = 0; frames < 4 && now >= g_next_frame && g_running; frames++) {
#ifdef WP_CONSOLE_TUNING
        // After a pause the queue would stay short for half a minute, and the next pause would be heard. Mixing a third
        // faster fills it within half a second; it plays at the usual speed.
        g_next_frame += audio::running_short() ? period * 3 / 4 : period;
#else
        g_next_frame += period;
#endif
        mix_frame();
        run_interrupt_callback(c, g_layout.resume_callback);
        if (g_dma_callback) {
            run_interrupt_callback(c, g_dma_callback);
        }
    }
}

}
