#include <algorithm>
#include <bit>
#include <chrono>
#include <cmath>
#include <cstdint>
#include <cstring>

#include "wp/cpu.h"
#include "wp/gx.h"
#include "wp/hle.h"
#include "wp/hle_audio.h"
#include "wp/locals.h"

namespace wp::native {

namespace {

float load(uint32_t address) {
    return local::rdf32(address);
}

void save(uint32_t address, float value) {
    local::wrf32(address, value);
}

template <int Count> void load_floats(float* out, uint32_t address) {
    const uint8_t* from = host(address);
    for (int i = 0; i < Count; i++) {
        uint32_t bits;
        std::memcpy(&bits, from + i * 4, sizeof bits);
        out[i] = std::bit_cast<float>(__builtin_bswap32(bits));
    }
}

template <int Count> void save_floats(uint32_t address, const float* values) {
    uint8_t* to = host(address);
    for (int i = 0; i < Count; i++) {
        uint32_t bits = __builtin_bswap32(std::bit_cast<uint32_t>(values[i]));
        std::memcpy(to + i * 4, &bits, sizeof bits);
    }
}

template <int Count> void copy_words(uint32_t from, uint32_t to) {
    std::memmove(host(to), host(from), Count * 4);
}

void multiply(const float* a, uint32_t second, uint32_t to) {
    float b[12];
    load_floats<12>(b, second);
    float out[12];
    for (int row = 0; row < 12; row += 4) {
        float x = a[row];
        float y = a[row + 1];
        float z = a[row + 2];
        out[row] = x * b[0] + y * b[4] + z * b[8];
        out[row + 1] = x * b[1] + y * b[5] + z * b[9];
        out[row + 2] = x * b[2] + y * b[6] + z * b[10];
        out[row + 3] = x * b[3] + y * b[7] + z * b[11] + a[row + 3];
    }
    save_floats<12>(to, out);
}

struct SineCosine {
    float sine;
    float cosine;
};

SineCosine sine_cosine(float angle, float turn) {
    constexpr uint32_t kTable = 0x8041A9C0;
    float size = std::fabs(angle);
    while (size > turn) {
        size -= turn;
    }
    uint32_t whole = std::min<uint32_t>(static_cast<uint32_t>(size), 0xFFFF);
    float part = size - static_cast<float>(whole);
    uint32_t entry = kTable + (whole & 0xFF) * 16;
    float sine = load(entry) + load(entry + 8) * part;
    return {angle < 0.0f ? -sine : sine, load(entry + 4) + load(entry + 12) * part};
}

bool normal_matrix(uint32_t from, float* out) {
    constexpr uint32_t kSmallest = 0x804B4B08;
    float m[12];
    load_floats<12>(m, from);
    out[0] = m[5] * m[10] - m[6] * m[9];
    out[1] = m[6] * m[8] - m[4] * m[10];
    out[2] = m[4] * m[9] - m[5] * m[8];
    out[3] = m[2] * m[9] - m[1] * m[10];
    out[4] = m[0] * m[10] - m[2] * m[8];
    out[5] = m[1] * m[8] - m[0] * m[9];
    out[6] = m[1] * m[6] - m[2] * m[5];
    out[7] = m[2] * m[4] - m[0] * m[6];
    out[8] = m[0] * m[5] - m[1] * m[4];
    float determinant = m[0] * out[0] + m[4] * out[3] + m[8] * out[6];
    if (!(std::fabs(determinant) >= load(kSmallest))) {
        for (int i = 0; i < 9; i++) {
            out[i] = m[i / 3 * 4 + i % 3];
        }
        return false;
    }
    float scale = 1.0f / determinant;
    for (int i = 0; i < 9; i++) {
        out[i] *= scale;
    }
    return true;
}

void set_light_register(uint32_t index, uint32_t value) {
    constexpr uint8_t kLoadLighting = 0x10;
    local::wr8(kFifoAddress, kLoadLighting);
    local::wr16(kFifoAddress, 0);
    local::wr16(kFifoAddress, static_cast<uint16_t>(index));
    local::wr32(kFifoAddress, value);
}

uint32_t with_lights(uint32_t control, uint32_t lights, bool from_register) {
    constexpr uint32_t kLightBits = 0x783C;
    control &= ~(kLightBits | (from_register ? 2u : 0u));
    return control | ((lights << 2) & 0x3C) | ((lights << 7) & 0x7800);
}

class Delay {
public:
    Delay() = default;

    Delay(uint32_t samples, uint32_t index, uint32_t length)
        : first_(reinterpret_cast<uint32_t*>(host(samples))), at_(first_ + local::rd32(index)), end_(first_ + local::rd32(length)) {}

    float read() const {
        return std::bit_cast<float>(__builtin_bswap32(*at_));
    }

    void write(float value) {
        *at_ = __builtin_bswap32(std::bit_cast<uint32_t>(value));
    }

    void advance() {
        if (++at_ >= end_) {
            at_ = first_;
        }
    }

    float feed(float input, float gain) {
        float before = read();
        write(input + before * gain);
        advance();
        return before;
    }

    float all_pass(float input, float gain) {
        float before = read();
        float stored = input + before * gain;
        write(stored);
        advance();
        return before - stored * gain;
    }

    uint32_t index() const {
        return static_cast<uint32_t>(at_ - first_);
    }

private:
    uint32_t* first_ = nullptr;
    uint32_t* at_ = nullptr;
    uint32_t* end_ = nullptr;
};

}

void copy_matrix(Cpu& c, HleFunction) {
    copy_words<12>(c.r[3], c.r[4]);
}

void copy_matrix44(Cpu& c, HleFunction) {
    copy_words<16>(c.r[4], c.r[3]);
}

void copy_matrix33(Cpu& c, HleFunction) {
    for (uint32_t row = 0; row < 3; row++) {
        copy_words<3>(c.r[4] + row * 16, c.r[3] + row * 12);
    }
}

void multiply_matrix(Cpu& c, HleFunction) {
    float a[12];
    load_floats<12>(a, c.r[3]);
    multiply(a, c.r[4], c.r[5]);
}

void multiply_matrices(Cpu& c, HleFunction) {
    float a[12];
    load_floats<12>(a, c.r[3]);
    for (uint32_t i = 0; i < c.r[6]; i++) {
        multiply(a, c.r[4] + i * 48, c.r[5] + i * 48);
    }
}

void move_matrix(Cpu& c, HleFunction) {
    float m[12];
    float v[3];
    load_floats<12>(m, c.r[4]);
    load_floats<3>(v, c.r[5]);
    for (int row = 0; row < 12; row += 4) {
        m[row + 3] += m[row] * v[0] + m[row + 1] * v[1] + m[row + 2] * v[2];
    }
    save_floats<12>(c.r[3], m);
}

void scale_matrix(Cpu& c, HleFunction) {
    float m[12];
    float v[3];
    load_floats<12>(m, c.r[4]);
    load_floats<3>(v, c.r[5]);
    for (int row = 0; row < 12; row += 4) {
        m[row] *= v[0];
        m[row + 1] *= v[1];
        m[row + 2] *= v[2];
    }
    save_floats<12>(c.r[3], m);
}

void rotate_matrix(Cpu& c, HleFunction) {
    float turn = load(c.r[2] - 0x5548);
    auto [s1, c1] = sine_cosine(static_cast<float>(c.f[1]), turn);
    auto [s2, c2] = sine_cosine(static_cast<float>(c.f[2]), turn);
    auto [s3, c3] = sine_cosine(static_cast<float>(c.f[3]), turn);
    const float m[12] = {c3 * c2, s1 * c3 * s2 - c1 * s3, c1 * c3 * s2 + s1 * s3, 0.0f,
                         s3 * c2, s1 * s3 * s2 + c1 * c3, c1 * s3 * s2 - s1 * c3, 0.0f,
                         -s2, s1 * c2, c1 * c2, 0.0f};
    save_floats<12>(c.r[3], m);
}

void normal_matrix33(Cpu& c, HleFunction) {
    float out[9];
    bool inverted = normal_matrix(c.r[4], out);
    save_floats<9>(c.r[3], out);
    c.r[3] = inverted;
}

void normal_matrix34(Cpu& c, HleFunction) {
    float out[9];
    bool inverted = normal_matrix(c.r[4], out);
    if (inverted || c.r[3] != c.r[4]) {
        for (uint32_t row = 0; row < 3; row++) {
            save_floats<3>(c.r[3] + row * 16, out + row * 3);
            save(c.r[3] + row * 16 + 12, 0.0f);
        }
    }
    c.r[3] = inverted;
}

namespace {

void run_reverb(const uint32_t* values) {
    constexpr int kSamples = 96;
    const uint32_t state = values[3];
    const uint32_t constants = values[4];
    const float tap_gain[3] = {load(state + 0x20), load(state + 0x24), load(state + 0x28)};
    const float comb_gain[3] = {load(state + 0x8C), load(state + 0x90), load(state + 0x94)};
    const float pass_gain = load(state + 0xF8);
    const float damping = load(state + 0x108);
    const float open = load(constants - 0x5230) - damping;
    const float wet = load(constants - 0x522C) * load(state + 0x134);
    const float cross = load(constants - 0x5228) * load(state + 0x12C);
    const float bias = load(constants - 0x5234);
    const float level = load(state + 0x140);
    const bool predelay = local::rd32(state + 0x3C) != 0;
    int32_t* channel[3];
    float out[3][kSamples];
    for (uint32_t side = 0; side < 3; side++) {
        channel[side] = reinterpret_cast<int32_t*>(host(values[side]));
        const uint32_t line = local::rd32(state + side * 4);
        Delay taps[3] = {{line, state + 0x0C, state + 0x18}, {line, state + 0x10, state + 0x18}, {line, state + 0x14, state + 0x18}};
        Delay before_combs;
        if (predelay) {
            before_combs = {local::rd32(state + 0x2C + side * 4), state + 0x38, state + 0x3C};
        }
        Delay combs[3];
        for (uint32_t i = 0; i < 3; i++) {
            combs[i] = {local::rd32(state + 0x44 + side * 12 + i * 4), state + 0x68 + i * 4, state + 0x74 + i * 4};
        }
        Delay passes[2];
        for (uint32_t i = 0; i < 2; i++) {
            passes[i] = {local::rd32(state + 0x98 + side * 8 + i * 4), state + 0xB0 + i * 4, state + 0xB8 + i * 4};
        }
        const uint32_t position = state + 0xD4 + side * 4;
        Delay last(local::rd32(state + 0xC8 + side * 4), position, state + 0xE0 + side * 4);
        float smooth = load(state + 0xFC + side * 4);
        for (int i = 0; i < kSamples; i++) {
            float input = static_cast<float>(static_cast<int32_t>(__builtin_bswap32(static_cast<uint32_t>(channel[side][i]))));
            float early = tap_gain[0] * taps[0].read() + tap_gain[1] * taps[1].read();
            early = tap_gain[2] * taps[2].read() + early;
            taps[2].write(input);
            for (Delay& tap : taps) {
                tap.advance();
            }
            if (predelay) {
                float older = before_combs.read();
                before_combs.write(input);
                before_combs.advance();
                input = older;
            }
            float sum = bias;
            for (int k = 0; k < 3; k++) {
                sum += combs[k].feed(input, comb_gain[k]);
            }
            for (Delay& pass : passes) {
                sum = pass.all_pass(sum, pass_gain);
            }
            smooth = open * sum + damping * smooth;
            out[side][i] = last.all_pass(smooth, pass_gain) * wet + early;
        }
        save(state + 0xFC + side * 4, smooth);
        local::wr32(position, last.index());
        if (side == 2) {
            for (uint32_t i = 0; i < 3; i++) {
                local::wr32(state + 0x0C + i * 4, taps[i].index());
                local::wr32(state + 0x68 + i * 4, combs[i].index());
            }
            for (uint32_t i = 0; i < 2; i++) {
                local::wr32(state + 0xB0 + i * 4, passes[i].index());
            }
            if (predelay) {
                local::wr32(state + 0x38, before_combs.index());
            }
        }
    }
    for (int i = 0; i < kSamples; i++) {
        const float a = out[0][i];
        const float b = out[1][i];
        const float s = out[2][i];
        const float mixed[3] = {a + (b + s) * cross, b + (a + s) * cross, s + (a + b) * cross};
        for (int side = 0; side < 3; side++) {
            channel[side][i] = static_cast<int32_t>(__builtin_bswap32(static_cast<uint32_t>(static_cast<int32_t>(mixed[side] * level))));
        }
    }
}

}

void reverb(Cpu& c, HleFunction original) {
    const uint32_t state = c.r[4];
    if (local::rd32(state + 0x10C) || local::rd32(state + 0x138) || local::rd32(state + 0x13C)) {
        original(c);
        return;
    }
    const uint32_t values[5] = {local::rd32(c.r[3]), local::rd32(c.r[3] + 4), local::rd32(c.r[3] + 8), state, c.r[2]};
#ifdef __3DS__
    hle_audio::run_beside(run_reverb, values);
#else
    run_reverb(values);
#endif
}

void reverb_change(Cpu& c, HleFunction original) {
#ifdef __3DS__
    hle_audio::finish_beside();
#endif
    original(c);
}

void load_channels(Cpu& c, HleFunction) {
    constexpr uint32_t kState = 0x804DF980;
    constexpr uint32_t kSendChannels = 0x8025DD30;
    const uint32_t channels = local::rd32(c.r[3]);
    if (channels == 0) {
        return;
    }
    const bool plain = c.r[9] != 0;
    const uint32_t first = local::rd32(channels);
    if (first & 0x3) {
        set_light_register(0x100C, local::rd32(channels + 0x04));
    }
    if (first & 0xC) {
        const float scale = load(c.r[2] - 0x5718);
        const float round = load(c.r[2] - 0x571C);
        uint32_t ambient = 0;
        for (uint32_t i = 0; i < 4; i++) {
            const int32_t product = local::rd8(c.r[8] + i) * local::rd8(channels + 0x08 + i);
            ambient = ambient << 8 | (static_cast<uint32_t>(static_cast<int32_t>(round + scale * static_cast<float>(product))) & 0xFF);
        }
        set_light_register(0x100A, ambient);
    }
    if (first & 0x10) {
        set_light_register(0x100E, with_lights(local::rd32(channels + 0x0C), c.r[4], plain));
    }
    if (first & 0x20) {
        set_light_register(0x1010, with_lights(local::rd32(channels + 0x10), c.r[5], plain));
    }
    if (local::rd8(kState + 1) == 2) {
        const uint32_t second = local::rd32(channels + 0x14);
        if (second & 0x3) {
            set_light_register(0x100D, local::rd32(channels + 0x18));
        }
        if (second & 0xC) {
            set_light_register(0x100B, local::rd32(channels + 0x1C));
        }
        if (second & 0x10) {
            set_light_register(0x100F, with_lights(local::rd32(channels + 0x20), c.r[6], plain));
        }
        if (second & 0x20) {
            set_light_register(0x1011, with_lights(local::rd32(channels + 0x24), c.r[7], plain));
        }
    } else {
        set_light_register(0x100F, 0);
        set_light_register(0x1011, 0);
    }
    const uint32_t pending = local::rd32(kState + 8);
    if ((pending & 4) && (pending & 3) != 3) {
        for (uint32_t i = 0; i < 4; i++) {
            c.r[3 + i] = local::rd8(kState + i);
        }
        c.r[7] = local::rd32(kState + 4);
        call(c, kSendChannels);
        local::wr32(kState + 8, local::rd32(kState + 8) | 3);
    }
}

void load_texture_object(Cpu& c, HleFunction original) {
    constexpr uint32_t kLoadBp = 0x61;
    constexpr uint32_t kContext = 0x5388;
    const uint32_t object = c.r[3];
    const uint32_t region = c.r[4];
    const uint32_t map = c.r[5];
    if (!(local::rd8(object + 0x1F) & 2)) {
        original(c);
        return;
    }
    const struct {
        uint32_t address;
        uint32_t ids;
    } registers[] = {{object, 0x3CD8}, {object + 4, 0x3CD0}, {object + 8, 0x3CC8}, {region, 0x3CC0}, {region + 4, 0x3CB8}, {object + 12, 0x3CB0}};
    for (const auto& entry : registers) {
        const uint32_t value = (local::rd32(entry.address) & 0xFFFFFF) | local::rd8(c.r[13] - entry.ids + map) << 24;
        local::wr32(entry.address, value);
        local::wr8(kFifoAddress, kLoadBp);
        local::wr32(kFifoAddress, value);
    }
    const uint32_t context = local::rd32(c.r[2] - kContext);
    local::wr32(context + map * 4 + 0x564, local::rd32(object + 8));
    local::wr32(context + map * 4 + 0x584, local::rd32(object));
    local::wr32(context + 0x5FC, local::rd32(context + 0x5FC) | 1);
    local::wr16(context + 2, 0);
}

void load_textures(Cpu& c, HleFunction) {
    constexpr uint32_t kLoaded = 0x804DFA00;
    constexpr uint32_t kSizes = 0x804DF98C;
    constexpr uint32_t kLoadTextureObject = 0x802A92E0;
    constexpr uint32_t kWords = 8;
    const uint32_t textures = local::rd32(c.r[3]);
    if (textures == 0) {
        return;
    }
    for (uint32_t i = 0; i < 8; i++) {
        if (!(local::rd32(textures) & (1u << i))) {
            continue;
        }
        const uint32_t object = textures + 4 + i * 32;
        const uint32_t loaded = kLoaded + i * 32;
        const uint32_t known = local::rd8(kLoaded + 0x100);
        bool same = (known & (1u << i)) != 0;
        for (uint32_t w = 0; same && w < kWords; w++) {
            same = local::rd32(object + w * 4) == local::rd32(loaded + w * 4);
        }
        if (same) {
            continue;
        }
        local::wr8(kLoaded + 0x100, static_cast<uint8_t>(known | (1u << i)));
        for (uint32_t w = 0; w < kWords; w++) {
            local::wr32(loaded + w * 4, local::rd32(object + w * 4));
        }
        c.r[3] = object;
        c.r[4] = i;
        call(c, kLoadTextureObject);
        const uint32_t size = local::rd32(object + 8);
        local::wr16(kSizes + i * 4 + 4, static_cast<uint16_t>((size & 0x3FF) + 1));
        local::wr16(kSizes + i * 4 + 6, static_cast<uint16_t>(((size >> 10) & 0x3FF) + 1));
        local::wr32(kSizes, (local::rd32(kSizes) | 2) & ~1u);
    }
    local::wr8(c.r[13] - 0x2F10, 1);
}

#ifdef WP_3DS
namespace {

bool g_building_views = false;

}
#endif

void build_views(Cpu& c, HleFunction original) {
#ifdef WP_3DS
    constexpr std::chrono::milliseconds kLongestWait(200);
    constexpr std::chrono::microseconds kStep(500);
    const auto end = std::chrono::steady_clock::now() + kLongestWait;
    while (!gx::frames_finished() && std::chrono::steady_clock::now() < end) {
        poll_interrupts(c);
        gx::wait_for_interrupt(kStep);
    }
    g_building_views = true;
    original(c);
    g_building_views = false;
#else
    original(c);
#endif
}

void draw_done(Cpu& c, HleFunction original) {
#ifdef WP_3DS
    if (g_building_views) {
        gx::mark_frame();
        return;
    }
#endif
    original(c);
}

void timer_period(Cpu& c, HleFunction original) {
    [[maybe_unused]] const bool picture = c.r[4] == 1;
    original(c);
#ifdef WP_3DS
    if (picture) {
        constexpr uint32_t kLatePictures = 2;
        const uint64_t period = (static_cast<uint64_t>(c.r[3]) << 32 | c.r[4]) * kLatePictures;
        c.r[3] = static_cast<uint32_t>(period >> 32);
        c.r[4] = static_cast<uint32_t>(period);
    }
#endif
}

}
