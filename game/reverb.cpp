#include "reverb.h"

#include <algorithm>
#include <cstdint>
#include <cstring>
#include <iterator>
#include <type_traits>

#include "wp/memory.h"
#include "wp/threads.h"

namespace wp::game {

namespace {

constexpr int kChannels = 3;
constexpr int kSamples = 96;
constexpr uint32_t kLongestLine = 1u << 20;

// The reverb's state at r4. Lines are addresses of floats, one ring buffer each.
constexpr uint32_t kEarlyLines = 0x00;
constexpr uint32_t kEarlyPositions = 0x0C; // Two taps, then the oldest value, which the new one replaces.
constexpr uint32_t kEarlySize = 0x18;
constexpr uint32_t kEarlyGains = 0x20;
constexpr uint32_t kDelayLines = 0x2C;
constexpr uint32_t kDelayPosition = 0x38;
constexpr uint32_t kDelaySize = 0x3C;
constexpr uint32_t kCombLines = 0x44;
constexpr uint32_t kCombPositions = 0x68;
constexpr uint32_t kCombSizes = 0x74;
constexpr uint32_t kCombGains = 0x8C;
constexpr uint32_t kPassLines = 0x98;
constexpr uint32_t kPassPositions = 0xB0;
constexpr uint32_t kPassSizes = 0xB8;
constexpr uint32_t kLastLines = 0xC8;
constexpr uint32_t kLastPositions = 0xD4;
constexpr uint32_t kLastSizes = 0xE0;
constexpr uint32_t kPassGain = 0xF8;
constexpr uint32_t kSmoothed = 0xFC;
constexpr uint32_t kSmoothing = 0x108;
constexpr uint32_t kFlags = 0x10C;
constexpr uint32_t kCrosstalk = 0x12C;
constexpr uint32_t kLateGain = 0x134;
constexpr uint32_t kExtraInput = 0x138;
constexpr uint32_t kExtraOutput = 0x13C;
constexpr uint32_t kOutputGain = 0x140;
constexpr uint32_t kExtraGain = 0x144;

// Constants of the game, from r2.
constexpr uint32_t kZero = 0xFFFFADCC;
constexpr uint32_t kOne = 0xFFFFADD0;
constexpr uint32_t kLateScale = 0xFFFFADD4;
constexpr uint32_t kCrosstalkScale = 0xFFFFADD8;

// Four values at once. The game's are big endian, so the bytes of each are turned around on the way in and out.
typedef float Floats __attribute__((vector_size(16)));
typedef int32_t Words __attribute__((vector_size(16)));
typedef uint32_t Unsigned __attribute__((vector_size(16)));
typedef uint8_t Bytes __attribute__((vector_size(16)));
constexpr uint32_t kLanes = 4;

// Calls work(place, how many) for a number of values: with the constant four as long as it can, so that the compiler knows it.
template <typename Work>
inline __attribute__((always_inline)) void in_fours(uint32_t count, Work work) {
    uint32_t i = 0;
    for (; i + kLanes <= count; i += kLanes) {
        work(i, std::integral_constant<uint32_t, kLanes>{});
    }
    if (i < count) {
        work(i, count - i);
    }
}

template <typename Wide>
inline Wide load_as(const uint8_t* at, uint32_t count) {
    Bytes bytes{};
    std::memcpy(&bytes, at, count * 4);
    return reinterpret_cast<Wide>(__builtin_shufflevector(bytes, bytes, 3, 2, 1, 0, 7, 6, 5, 4, 11, 10, 9, 8, 15, 14, 13, 12));
}

template <typename Wide>
inline void store_as(uint8_t* at, Wide value, uint32_t count) {
    Bytes bytes = reinterpret_cast<Bytes>(value);
    bytes = __builtin_shufflevector(bytes, bytes, 3, 2, 1, 0, 7, 6, 5, 4, 11, 10, 9, 8, 15, 14, 13, 12);
    std::memcpy(at, &bytes, count * 4);
}

inline Floats load(const uint8_t* at, uint32_t count) { return load_as<Floats>(at, count); }
inline Words load_words(const uint8_t* at) { return load_as<Words>(at, kLanes); }

// Up to four values of a block.
inline Floats take(const float* from, uint32_t count) {
    Floats value{};
    std::memcpy(&value, from, count * sizeof(float));
    return value;
}

inline void keep(float* to, Floats value, uint32_t count) {
    std::memcpy(to, &value, count * sizeof(float));
}

// To whole numbers as the console does it: towards zero, and to the nearest end of the range outside of it.
inline Words truncated(Floats value) {
    const Words high = value >= 2147483648.0f;
    const Words low = ~(value > -2147483648.0f);
    const Floats inside = reinterpret_cast<Floats>(reinterpret_cast<Words>(value) & ~(high | low));
    return __builtin_convertvector(inside, Words) | (high & 0x7FFFFFFF) | (low & INT32_MIN);
}

bool in_ram(uint32_t address, uint32_t bytes) {
    uint32_t physical = address & kAddressMask;
    bool memory = (address >> 28) == 0x8 || (address >> 28) == 0x9 || (address >> 28) == 0xC || (address >> 28) == 0xD;
    return memory && (address & 3) == 0 && (address >> 24) != 0xCC && (address >> 24) != 0xCD && physical >= 0x100 &&
           (physical < 0x01800000 ? physical + bytes <= 0x01800000 : physical >= 0x10000000 && physical + bytes <= kPhysicalSize);
}

struct Ring {
    uint8_t* values;
    uint32_t position;
    uint32_t size;
    uint8_t* at() const { return values + 4 * position; }

    // Calls work(place in the ring, place in the block, how many) for a block of samples, in pieces that do not wrap around.
    template <typename Work>
    void pass(Work work) {
        for (uint32_t done = 0; done < kSamples;) {
            const uint32_t count = std::min<uint32_t>(kSamples - done, size - position);
            uint8_t* place = at();
            in_fours(count, [&](uint32_t i, auto lanes) { work(place + 4 * i, done + i, lanes); });
            done += count;
            position = position + count < size ? position + count : 0;
        }
    }
};

using Block = float[kSamples];

struct Channel {
    uint8_t* early;
    Ring delay;
    Ring comb[3];
    Ring pass[2];
    Ring last;
    float smoothed;
    uint8_t* samples;
    const uint8_t* extra_input;
    uint8_t* extra_output;
};

bool open_ring(Ring& ring, uint32_t line, uint32_t position, uint32_t size) {
    ring = {host(line), position, size};
    return size != 0 && size <= kLongestLine && position < size && in_ram(line, 4 * size);
}

void all_pass(Ring& ring, Block& block, float gain) {
    ring.pass([&](uint8_t* place, uint32_t i, auto count) {
        const Floats old = load(place, count);
        const Floats kept = take(block + i, count) + old * gain;
        store_as(place, kept, count);
        keep(block + i, old - kept * gain, count);
    });
}

// The early reflections: two taps and the oldest value of a ring the new values go into. A tap may follow the place that is
// written closely, so a piece is never longer than the way between them.
void reflect(uint8_t* line, uint32_t size, const uint32_t (&first)[3], const float (&gain)[3], const Block& input, Block& out) {
    uint32_t at[3] = {first[0], first[1], first[2]};
    const uint32_t behind = std::min(at[0] < at[2] ? at[2] - at[0] : size - (at[0] - at[2]), at[1] < at[2] ? at[2] - at[1] : size - (at[1] - at[2]));
    for (uint32_t done = 0; done < kSamples;) {
        const uint32_t count = std::min({static_cast<uint32_t>(kSamples) - done, behind, size - at[0], size - at[1], size - at[2]});
        in_fours(count, [&](uint32_t i, auto lanes) {
            uint8_t* oldest = line + 4 * (at[2] + i);
            Floats sum = gain[0] * load(line + 4 * (at[0] + i), lanes) + gain[1] * load(line + 4 * (at[1] + i), lanes);
            sum = gain[2] * load(oldest, lanes) + sum;
            store_as(oldest, take(input + done + i, lanes), lanes);
            keep(out + done + i, sum, lanes);
        });
        done += count;
        for (uint32_t& position : at) {
            position = position + count < size ? position + count : 0;
        }
    }
}

}

bool reverb_block(Cpu& c) {
    const uint32_t state = c.r[4];
    if (g_resume_address != 0 || !in_ram(state, 0x148) || !in_ram(c.r[3], 12) || rd32(state + kFlags) != 0) {
        return false;
    }
    const uint32_t extra_input = rd32(state + kExtraInput);
    const uint32_t extra_output = rd32(state + kExtraOutput);
    if ((extra_input != 0 && !in_ram(extra_input, 12)) || (extra_output != 0 && !in_ram(extra_output, 12))) {
        return false;
    }
    const uint32_t early_size = rd32(state + kEarlySize);
    uint32_t early[3];
    float early_gain[3];
    for (uint32_t i = 0; i < 3; i++) {
        early[i] = rd32(state + kEarlyPositions + 4 * i);
        early_gain[i] = rdf32(state + kEarlyGains + 4 * i);
        if (early[i] >= early_size || early_size > kLongestLine) {
            return false;
        }
    }
    const bool delayed = rd32(state + kDelaySize) != 0;
    Channel channels[kChannels];
    for (uint32_t n = 0; n < kChannels; n++) {
        Channel& channel = channels[n];
        uint32_t line = rd32(state + kEarlyLines + 4 * n);
        uint32_t samples = rd32(c.r[3] + 4 * n);
        bool usual = in_ram(line, 4 * early_size) && in_ram(samples, 4 * kSamples);
        channel.early = host(line);
        channel.samples = host(samples);
        if (delayed) {
            usual &= open_ring(channel.delay, rd32(state + kDelayLines + 4 * n), rd32(state + kDelayPosition), rd32(state + kDelaySize));
        }
        for (uint32_t i = 0; i < 3; i++) {
            usual &= open_ring(channel.comb[i], rd32(state + kCombLines + 12 * n + 4 * i), rd32(state + kCombPositions + 4 * i), rd32(state + kCombSizes + 4 * i));
        }
        for (uint32_t i = 0; i < 2; i++) {
            usual &= open_ring(channel.pass[i], rd32(state + kPassLines + 8 * n + 4 * i), rd32(state + kPassPositions + 4 * i), rd32(state + kPassSizes + 4 * i));
        }
        usual &= open_ring(channel.last, rd32(state + kLastLines + 4 * n), rd32(state + kLastPositions + 4 * n), rd32(state + kLastSizes + 4 * n));
        if (extra_input != 0) {
            uint32_t address = rd32(extra_input + 4 * n);
            usual &= in_ram(address, 4 * kSamples);
            channel.extra_input = host(address);
        }
        if (extra_output != 0) {
            uint32_t address = rd32(extra_output + 4 * n);
            usual &= in_ram(address, 4 * kSamples);
            channel.extra_output = host(address);
        }
        channel.smoothed = rdf32(state + kSmoothed + 4 * n);
        if (!usual) {
            return false;
        }
    }

    const uint32_t constants = c.r[2];
    const float zero = rdf32(constants + kZero);
    const float smoothing = rdf32(state + kSmoothing);
    const float fresh = rdf32(constants + kOne) - smoothing;
    const float late_gain = rdf32(constants + kLateScale) * rdf32(state + kLateGain);
    const float crosstalk = rdf32(constants + kCrosstalkScale) * rdf32(state + kCrosstalk);
    const float pass_gain = rdf32(state + kPassGain);
    const float output_gain = rdf32(state + kOutputGain);
    const float extra_gain = rdf32(state + kExtraGain);
    const float comb_gain[3] = {rdf32(state + kCombGains), rdf32(state + kCombGains + 4), rdf32(state + kCombGains + 8)};

    // The game goes through all of this sample by sample. Every delay is a ring of its own, so one stage after the other over
    // the whole block gives the same values in the same order, four at a time.
    alignas(16) Block reflections[kChannels];
    alignas(16) Block late[kChannels];
    for (int n = 0; n < kChannels; n++) {
        Channel& channel = channels[n];
        alignas(16) Block input;
        for (uint32_t i = 0; i < kSamples; i += kLanes) {
            Words word = load_words(channel.samples + 4 * i);
            if (extra_input != 0) {
                word = reinterpret_cast<Words>(reinterpret_cast<Unsigned>(word) + reinterpret_cast<Unsigned>(load_words(channel.extra_input + 4 * i)));
            }
            keep(input + i, __builtin_convertvector(word, Floats), kLanes);
        }
        reflect(channel.early, early_size, early, early_gain, input, reflections[n]);
        if (delayed) {
            channel.delay.pass([&](uint8_t* place, uint32_t i, auto count) {
                const Floats old = load(place, count);
                store_as(place, take(input + i, count), count);
                keep(input + i, old, count);
            });
        }
        Block& sum = late[n];
        std::fill(std::begin(sum), std::end(sum), zero);
        for (int comb = 0; comb < 3; comb++) {
            const float gain = comb_gain[comb];
            channel.comb[comb].pass([&](uint8_t* place, uint32_t i, auto count) {
                const Floats old = load(place, count);
                keep(sum + i, take(sum + i, count) + old, count);
                store_as(place, take(input + i, count) + old * gain, count);
            });
        }
        for (Ring& ring : channel.pass) {
            all_pass(ring, sum, pass_gain);
        }
    }
    float smoothed[kChannels] = {channels[0].smoothed, channels[1].smoothed, channels[2].smoothed};
    for (uint32_t i = 0; i < kSamples; i++) {
        for (int n = 0; n < kChannels; n++) {
            smoothed[n] = fresh * late[n][i] + smoothing * smoothed[n];
            late[n][i] = smoothed[n];
        }
    }
    for (int n = 0; n < kChannels; n++) {
        channels[n].smoothed = smoothed[n];
        all_pass(channels[n].last, late[n], pass_gain);
        for (uint32_t i = 0; i < kSamples; i += kLanes) {
            keep(late[n] + i, take(late[n] + i, kLanes) * late_gain + take(reflections[n] + i, kLanes), kLanes);
        }
    }
    for (uint32_t i = 0; i < kSamples; i += kLanes) {
        const Floats mixed[kChannels] = {take(late[0] + i, kLanes), take(late[1] + i, kLanes), take(late[2] + i, kLanes)};
        const Floats out[kChannels] = {
            mixed[0] + (mixed[1] + mixed[2]) * crosstalk,
            mixed[1] + (mixed[0] + mixed[2]) * crosstalk,
            mixed[2] + (mixed[0] + mixed[1]) * crosstalk,
        };
        for (int n = 0; n < kChannels; n++) {
            store_as(channels[n].samples + 4 * i, truncated(out[n] * output_gain), kLanes);
        }
        if (extra_output != 0) {
            for (int n = 0; n < kChannels; n++) {
                store_as(channels[n].extra_output + 4 * i, truncated(out[n] * extra_gain), kLanes);
            }
        }
    }
    for (uint32_t& position : early) {
        position = (position + kSamples) % early_size;
    }

    for (uint32_t i = 0; i < 3; i++) {
        wr32(state + kEarlyPositions + 4 * i, early[i]);
        wr32(state + kCombPositions + 4 * i, channels[0].comb[i].position);
        wr32(state + kLastPositions + 4 * i, channels[i].last.position);
        wrf32(state + kSmoothed + 4 * i, channels[i].smoothed);
    }
    wr32(state + kPassPositions, channels[0].pass[0].position);
    wr32(state + kPassPositions + 4, channels[0].pass[1].position);
    if (delayed) {
        wr32(state + kDelayPosition, channels[0].delay.position);
    }
    return true;
}

}
