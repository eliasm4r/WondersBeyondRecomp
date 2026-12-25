#include "reverb.h"

#include <cstdint>
#include <cstring>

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

float load(const uint8_t* at) {
    uint32_t bits;
    std::memcpy(&bits, at, sizeof bits);
    bits = __builtin_bswap32(bits);
    float value;
    std::memcpy(&value, &bits, sizeof value);
    return value;
}

void store(uint8_t* at, float value) {
    uint32_t bits;
    std::memcpy(&bits, &value, sizeof bits);
    bits = __builtin_bswap32(bits);
    std::memcpy(at, &bits, sizeof bits);
}

uint32_t load_word(const uint8_t* at) {
    uint32_t value;
    std::memcpy(&value, at, sizeof value);
    return __builtin_bswap32(value);
}

void store_word(uint8_t* at, uint32_t value) {
    value = __builtin_bswap32(value);
    std::memcpy(at, &value, sizeof value);
}

uint32_t truncated(float value) {
    if (!(value > -2147483648.0f)) {
        return 0x80000000;
    }
    return value >= 2147483648.0f ? 0x7FFFFFFF : static_cast<uint32_t>(static_cast<int32_t>(value));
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
    void step() { position = position + 1 < size ? position + 1 : 0; }
};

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

float all_pass(Ring& ring, float value, float gain) {
    float old = load(ring.at());
    float kept = value + old * gain;
    store(ring.at(), kept);
    return old - kept * gain;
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

    for (uint32_t sample = 0; sample < 4 * kSamples; sample += 4) {
        float mixed[kChannels];
        for (int n = 0; n < kChannels; n++) {
            Channel& channel = channels[n];
            uint32_t word = load_word(channel.samples + sample);
            if (extra_input != 0) {
                word += load_word(channel.extra_input + sample);
            }
            const float input = static_cast<float>(static_cast<int32_t>(word));

            uint8_t* oldest = channel.early + 4 * early[2];
            float reflections = early_gain[0] * load(channel.early + 4 * early[0]) + early_gain[1] * load(channel.early + 4 * early[1]);
            reflections = early_gain[2] * load(oldest) + reflections;
            store(oldest, input);

            float value = input;
            if (delayed) {
                value = load(channel.delay.at());
                store(channel.delay.at(), input);
                channel.delay.step();
            }
            float sum = zero;
            for (int i = 0; i < 3; i++) {
                float old = load(channel.comb[i].at());
                sum = sum + old;
                store(channel.comb[i].at(), value + old * comb_gain[i]);
                channel.comb[i].step();
            }
            for (Ring& ring : channel.pass) {
                sum = all_pass(ring, sum, pass_gain);
                ring.step();
            }
            channel.smoothed = fresh * sum + smoothing * channel.smoothed;
            float late = all_pass(channel.last, channel.smoothed, pass_gain);
            channel.last.step();
            mixed[n] = late * late_gain + reflections;
        }
        const float out[kChannels] = {
            mixed[0] + (mixed[1] + mixed[2]) * crosstalk,
            mixed[1] + (mixed[0] + mixed[2]) * crosstalk,
            mixed[2] + (mixed[0] + mixed[1]) * crosstalk,
        };
        for (int n = 0; n < kChannels; n++) {
            store_word(channels[n].samples + sample, truncated(out[n] * output_gain));
        }
        if (extra_output != 0) {
            for (int n = 0; n < kChannels; n++) {
                store_word(channels[n].extra_output + sample, truncated(out[n] * extra_gain));
            }
        }
        for (uint32_t& position : early) {
            position = position + 1 < early_size ? position + 1 : 0;
        }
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
