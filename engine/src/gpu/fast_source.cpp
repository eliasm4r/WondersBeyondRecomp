#include "fast_source.h"

#include <algorithm>
#include <array>
#include <cmath>
#include <cstddef>
#include <cstdio>
#include <cstring>
#include <iterator>
#include <map>
#include <utility>
#include <vector>

namespace wp::gx::render {

namespace {

// Second word of a pixel shader's key.
constexpr uint32_t kEarly = 1u << 0;
constexpr uint32_t kSixBits = 1u << 1;
constexpr uint32_t kDither = 1u << 2;
constexpr uint32_t kOutputShift = 3;
constexpr uint32_t kFixedAlpha = 1u << 5;
constexpr uint32_t kFogFlat = 1u << 6;
constexpr uint32_t kFogSides = 1u << 7;
constexpr uint32_t kFogShift = 8;
constexpr uint32_t kFirstTestShift = 11;
constexpr uint32_t kSecondTestShift = 14;
constexpr uint32_t kTestLogicShift = 17;
constexpr uint32_t kProjectiveShift = 24;

constexpr int kLowest = -1024;
constexpr int kHighest = 1023;

struct PixelRows {
    const char* name;
    uint32_t first;
    uint32_t count; // 0: one row without a number
    bool together;  // The shader calculates which one it wants.
};

#define WP_ROW(member) static_cast<uint32_t>(offsetof(FastConstants, member) / sizeof(float[4]))
constexpr PixelRows kPixelRows[] = {
    {"konst", WP_ROW(konst), 4, false},
    {"konst_low", WP_ROW(konst_low), 4, false},
    {"initial", WP_ROW(initial), 4, false},
    {"initial_low", WP_ROW(initial_low), 4, false},
    {"plain", WP_ROW(plain), 8, false},
    {"up", WP_ROW(up), 4, false},
    {"down", WP_ROW(down), 4, false},
    {"indirect", WP_ROW(indirect), 6, false},
    {"fog", WP_ROW(fog), 0, false},
    {"fog_color", WP_ROW(fog_color), 0, false},
    {"fog_side", WP_ROW(fog_side), 0, false},
    {"fog_range", WP_ROW(fog_range), 3, true},
    {"test", WP_ROW(test), 0, false},
};
#undef WP_ROW

std::string number(int64_t value) {
    return std::to_string(value);
}

std::string real(double value) {
    char text[40];
    std::snprintf(text, sizeof text, "%.9g", value);
    std::string out = text;
    if (out.find_first_of(".e") == std::string::npos) {
        out += ".0";
    }
    return out;
}

std::string header(ShaderDialect dialect, bool two_outputs) {
    if (dialect == ShaderDialect::kDeko) {
        return "#version 460\n";
    }
    return std::string("#version 320 es\n") + (two_outputs ? "#extension GL_EXT_blend_func_extended : require\n" : "") +
           "precision highp float;\nprecision highp int;\nprecision highp sampler2D;\n";
}

std::string pair_of(const char* name, uint32_t index) {
    return std::string(name) + "[" + number(index / 2) + "]" + (index % 2 ? ".zw" : ".xy");
}

/// The text of a shader's own array of constants. OpenGL's are set one by one and sent along with the drawing commands.
std::string constant_rows(ShaderDialect dialect, const char* block, uint32_t binding, const char* name, uint32_t count) {
    if (count == 0) {
        return "";
    }
    const std::string rows = std::string("vec4 ") + name + "[" + number(count) + "];\n";
    if (dialect == ShaderDialect::kGles) {
        return "uniform " + rows;
    }
    return "layout(std140, binding = " + number(binding) + ") uniform " + block + " {\n    " + rows + "};\n";
}

/// Replaces the names in kPixelRows by rows of the shader's own and notes which row of FastConstants belongs in each.
std::string own_rows(const std::string& body, std::vector<uint8_t>& rows) {
    std::map<uint32_t, uint32_t> given;
    auto own = [&](uint32_t row, uint32_t count) {
        auto [found, fresh] = given.try_emplace(row, static_cast<uint32_t>(rows.size()));
        for (uint32_t k = 0; fresh && k < count; k++) {
            rows.push_back(static_cast<uint8_t>(row + k));
        }
        return found->second;
    };
    std::string out;
    size_t at = 0;
    auto letter = [](char c) { return (c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') || (c >= '0' && c <= '9') || c == '_'; };
    while (at < body.size()) {
        if (!letter(body[at])) {
            out += body[at++];
            continue;
        }
        size_t end = at;
        while (end < body.size() && letter(body[end])) {
            end++;
        }
        const std::string word = body.substr(at, end - at);
        const bool member = at > 0 && body[at - 1] == '.';
        at = end;
        const PixelRows* known = nullptr;
        for (const PixelRows& entry : kPixelRows) {
            if (!member && word == entry.name) {
                known = &entry;
            }
        }
        if (!known) {
            out += word;
        } else if (known->count == 0) {
            out += "own[" + number(own(known->first, 1)) + "]";
        } else if (known->together) {
            out += "own[" + number(own(known->first, known->count)) + "u + ";
            at++; // The bracket.
        } else {
            const uint32_t index = static_cast<uint32_t>(body[at + 1] - '0');
            out += "own[" + number(own(known->first + index, 1)) + "]";
            at += 3;
        }
    }
    return out;
}

/// A color or an alpha: 255 on the Wii is 1 here. `lo` and `hi` limit it in the Wii's numbers.
struct Value {
    std::string text;
    std::string low; // The same as its lowest 8 bits, if that is known already.
    int lo = 0;
    int hi = 255;
    bool zero = false;
    bool one = false;
    bool narrow() const { return lo >= 0 && hi <= 255; }
};

struct Writer {
    std::string body;
    uint32_t names = 0;
    bool wraps[2] = {};
    std::map<std::pair<int, std::string>, std::string> known;

    std::string name(const char* kind) { return kind + number(names++); }

    /// A variable with this value; the same one if it was asked for before.
    std::string once(int parts, const std::string& text) {
        static const char* const kTypes[5] = {"", "float", "vec2", "vec3", "vec4"};
        auto [found, fresh] = known.try_emplace({parts, text});
        if (fresh) {
            found->second = name("n");
            body += std::string("    ") + kTypes[parts] + " " + found->second + " = " + text + ";\n";
        }
        return found->second;
    }

    Value low(const Value& value, int parts) {
        if (value.narrow()) {
            return value;
        }
        Value out;
        if (!value.low.empty()) {
            out.text = value.low;
        } else {
            wraps[parts == 3] = true;
            out.text = once(parts, "wrapped(" + value.text + ")");
        }
        return out;
    }

    std::string whole(const std::string& text, int parts) { return once(parts, "roundEven(" + text + " * 255.0)"); }
};

Value constant(int value, int parts) {
    Value out;
    out.lo = out.hi = value;
    out.zero = value == 0;
    out.one = value == 255;
    std::string text = real(value / 255.0);
    out.text = parts == 3 ? "vec3(" + text + ")" : text;
    return out;
}

constexpr int kFractions[8] = {255, 223, 191, 159, 128, 96, 64, 32};

Value uniform_value(const char* name, uint32_t index, const std::string& parts) {
    Value out;
    std::string at = "[" + number(index) + "]." + parts;
    out.text = name + at;
    out.low = std::string(name) + "_low" + at;
    out.lo = kLowest;
    out.hi = kHighest;
    return out;
}

Value konst_color(uint32_t sel) {
    if (sel < 8) {
        return constant(kFractions[sel], 3);
    }
    if (sel >= 12 && sel < 16) {
        return uniform_value("konst", sel - 12, "rgb");
    }
    if (sel >= 16) {
        return uniform_value("konst", (sel - 16) & 3, std::string(3, "rgba"[(sel - 16) >> 2]));
    }
    return constant(0, 3);
}

Value konst_alpha(uint32_t sel) {
    if (sel < 8) {
        return constant(kFractions[sel], 1);
    }
    if (sel >= 16) {
        return uniform_value("konst", (sel - 16) & 3, std::string(1, "rgba"[(sel - 16) >> 2]));
    }
    return constant(0, 1);
}

/// Texture or vertex color after the swap table: color, alpha three times, and alpha.
struct Source {
    Value color;
    Value alphas;
    Value alpha;
};

Source plain_source(int value) {
    return {constant(value, 3), constant(value, 3), constant(value, 1)};
}

Source swapped(const std::string& name, uint32_t table) {
    char order[5] = {};
    for (int i = 0; i < 4; i++) {
        order[i] = "rgba"[(table >> (2 * i)) & 3];
    }
    Source out;
    out.color.text = name + "." + std::string(order, 3);
    out.alphas.text = name + "." + std::string(3, order[3]);
    out.alpha.text = name + "." + std::string(1, order[3]);
    return out;
}

struct Registers {
    Value color[4];
    Value alpha[4];
};

Value thrice(const Value& alpha) {
    Value out = alpha;
    auto spread = [](const std::string& text) {
        // A component of a constant can be repeated by name, anything else is a variable.
        size_t dot = text.rfind('.');
        return dot != std::string::npos && text.back() == 'a' && text[dot - 1] == ']' ? text + "aa" : "vec3(" + text + ")";
    };
    out.text = spread(alpha.text);
    out.low = alpha.low.empty() ? "" : spread(alpha.low);
    return out;
}

Value color_input(uint32_t sel, const Registers& r, const Source& tex, const Source& ras, const Value& konst) {
    switch (sel) {
    case 0:
    case 2:
    case 4:
    case 6: return r.color[sel / 2];
    case 1:
    case 3:
    case 5:
    case 7: return thrice(r.alpha[sel / 2]);
    case 8: return tex.color;
    case 9: return tex.alphas;
    case 10: return ras.color;
    case 11: return ras.alphas;
    case 12: return constant(255, 3);
    case 13: return constant(128, 3);
    case 14: return konst;
    default: return constant(0, 3);
    }
}

Value alpha_input(uint32_t sel, const Registers& r, const Source& tex, const Source& ras, const Value& konst) {
    switch (sel) {
    case 4: return tex.alpha;
    case 5: return ras.alpha;
    case 6: return konst;
    case 7: return constant(0, 1);
    default: return r.alpha[sel];
    }
}

/// (d + bias +- (a * (1 - c) + b * c)) * scale, leaving out what the settings make 0 or 1. The Wii rounds the middle
/// part to a whole number, this does not.
Value combine(const Value& a, const Value& b, const Value& c, const Value& d, uint32_t bias_code, bool subtract, uint32_t scale_code, int parts) {
    const int bias = bias_code == 1 ? 128 : bias_code == 2 ? -128 : 0;
    const int scale = scale_code == 1 ? 2 : scale_code == 2 ? 4 : 1;
    const bool half = scale_code == 3;
    std::string mixed;
    int most = 255;
    if ((a.zero && b.zero) || (a.zero && c.zero) || (b.zero && c.one)) {
        most = 0;
    } else if (c.zero || a.text == b.text) {
        mixed = a.text;
        most = a.hi;
    } else if (c.one) {
        mixed = b.text;
        most = b.hi;
    } else if (a.zero) {
        mixed = b.one ? c.text : b.text + " * " + c.text;
    } else if (b.zero) {
        mixed = a.text + " - " + a.text + " * " + c.text;
    } else {
        mixed = "(" + b.text + " - " + a.text + ") * " + c.text + " + " + a.text;
    }
    std::string base = d.zero ? "" : d.text;
    if (bias != 0) {
        base += (base.empty() ? "" : " + ") + real(bias / 255.0);
    }
    Value out;
    if (mixed.empty() && base.empty()) {
        return constant(0, parts);
    }
    if (mixed.empty()) {
        out.text = base;
    } else if (base.empty()) {
        out.text = subtract ? "-(" + mixed + ")" : mixed;
    } else {
        out.text = subtract ? "(" + base + ") - (" + mixed + ")" : mixed + " + (" + base + ")";
    }
    out.lo = (d.lo + bias - (subtract ? most : 0)) * scale;
    out.hi = (d.hi + bias + (subtract ? 0 : most)) * scale;
    if (half) {
        out.lo = (out.lo - 1) / 2;
        out.hi = (out.hi + 1) / 2;
    }
    if (scale != 1 || half) {
        out.text = "(" + out.text + ") * " + real(half ? 0.5 : scale);
    }
    if (parts == 3 && mixed.empty() && d.zero) {
        out.text = "vec3(" + out.text + ")";
    }
    return out;
}

/// Comes to the same as `value`, but as a variable within the limits of a register.
Value stored(Writer& writer, Value value, bool narrow, int parts) {
    if (value.zero || value.one) {
        return value;
    }
    const int lo = narrow ? 0 : kLowest;
    const int hi = narrow ? 255 : kHighest;
    if (value.lo < lo || value.hi > hi) {
        if (value.lo >= lo) {
            value.text = "min(" + value.text + ", " + real(hi / 255.0) + ")";
        } else if (value.hi <= hi && !narrow) {
            value.text = "max(" + value.text + ", " + real(lo / 255.0) + ")";
        } else {
            value.text = "clamp(" + value.text + ", " + real(lo / 255.0) + ", " + real(hi / 255.0) + ")";
        }
        // The chip limits a result to 0 to 1 for free, but only both ends together.
        if (narrow) {
            value.text = "clamp(" + value.text.substr(value.text.find('(') + 1);
            value.text = value.text.substr(0, value.text.rfind(')'));
            size_t limits = value.lo >= lo ? value.text.rfind(", ") : value.text.rfind(", ", value.text.rfind(", ") - 1);
            value.text = value.text.substr(0, limits) + ", 0.0, 1.0)";
        }
        value.lo = std::max(value.lo, lo);
        value.hi = std::min(value.hi, hi);
    }
    value.low.clear();
    std::string name = writer.name(parts == 3 ? "c" : "a");
    writer.body += std::string("    ") + (parts == 3 ? "vec3 " : "float ") + name + " = " + value.text + ";\n";
    value.text = name;
    return value;
}

std::string packed(const std::string& v, uint32_t mode) {
    std::string value = v + ".r";
    if (mode >= 1) {
        value += " + " + v + ".g * 256.0";
    }
    if (mode >= 2) {
        value += " + " + v + ".b * 65536.0";
    }
    return "(" + value + ")";
}

std::string test_text(uint32_t mode, const std::string& alpha, const char* limit) {
    switch (mode) {
    case 1:
    case 3: return alpha + " < " + limit;
    case 2: return "abs(" + alpha + " - " + limit + ") < " + real(0.5 / 255.0);
    case 4:
    case 6: return alpha + " > " + limit;
    case 5: return "abs(" + alpha + " - " + limit + ") > " + real(0.5 / 255.0);
    default: return mode == 0 ? "false" : "true";
    }
}

float test_limit(uint32_t mode, uint32_t reference) {
    const float shift = mode == 1 || mode == 6 ? -0.5f : mode == 3 || mode == 4 ? 0.5f : 0.0f;
    return (static_cast<float>(reference) + shift) / 255.0f;
}

uint32_t output_source(const Constants& constants) {
    return (constants.header[3] >> 2) & 3;
}

float lowest_bits(float value) {
    return static_cast<float>(static_cast<int>(std::lround(value * 255.0f)) & 255) / 255.0f;
}

}

void fill_fast_constants(FastConstants& fast, const Constants& constants) {
    std::memset(&fast, 0, sizeof fast);
    std::memcpy(fast.konst, constants.konst, sizeof fast.konst);
    std::memcpy(fast.initial, constants.initial, sizeof fast.initial);
    for (int i = 0; i < 4; i++) {
        for (int k = 0; k < 4; k++) {
            fast.konst_low[i][k] = lowest_bits(constants.konst[i][k]);
            fast.initial_low[i][k] = lowest_bits(constants.initial[i][k]);
        }
    }
    for (uint32_t i = 0; i < 8; i++) {
        for (uint32_t k = 0; k < 2; k++) {
            fast.up[i / 2][i % 2 * 2 + k] = constants.texdims[i][2 + k] * 128.0f;
            fast.down[i / 2][i % 2 * 2 + k] = 1.0f / (constants.texdims[i][k] * 128.0f);
        }
    }
    const uint32_t texgens = (constants.indirect[0] >> 8) & 15;
    for (uint32_t i = 0; i < std::min(constants.header[0], kMaxStages); i++) {
        const uint32_t order = constants.stage[i][2];
        uint32_t coord = (order >> 3) & 7;
        coord = coord >= texgens ? 0 : coord;
        for (uint32_t k = 0; k < 2; k++) {
            fast.plain[i / 2][i % 2 * 2 + k] = constants.texdims[coord][2 + k] / constants.texdims[order & 7][k];
        }
    }
    for (uint32_t i = 0; i < 6; i++) {
        const float shift = std::ldexp(1.0f, -constants.indmtx[i][3]);
        for (uint32_t k = 0; k < 3; k++) {
            fast.indirect[i][k] = static_cast<float>(constants.indmtx[i][k]) * shift / 8.0f;
        }
        fast.indirect[i][3] = shift / 256.0f;
    }
    if (constants.fog_integer[0] & 1) {
        fast.fog[0] = constants.fog[0];
    } else {
        fast.fog[0] = constants.fog[0] * 16777216.0f;
        fast.fog[1] = static_cast<float>(constants.fog_integer[1]);
        fast.fog[2] = std::ldexp(1.0f, 24 - constants.fog_integer[3]);
    }
    fast.fog[3] = constants.fog[1];
    for (uint32_t k = 0; k < 3; k++) {
        fast.fog_color[k] = static_cast<float>((constants.fog_integer[2] >> (16 - 8 * k)) & 255) / 255.0f;
    }
    fast.fog_side[0] = 2.0f / constants.fog[3];
    fast.fog_side[1] = -1.0f - constants.fog[2];
    std::memcpy(fast.fog_range, constants.fog_range, sizeof fast.fog_range);
    const uint32_t test = constants.header[1];
    fast.test[0] = test_limit((test >> 16) & 7, test & 255);
    fast.test[1] = test_limit((test >> 19) & 7, (test >> 8) & 255);
    fast.test[2] = static_cast<float>(constants.header[2] & 255) / 255.0f;
}

bool fast_single_output(const Constants& constants) {
    return output_source(constants) == 0 && !(constants.header[3] & 1) && !(constants.header[2] & 0x100);
}

FastPixelKey fast_pixel_words(const Constants& constants, bool early_depth, uint32_t projective) {
    FastPixelKey key;
    key.count = variant_words(constants, false, key.words);
    uint32_t steps = early_depth ? kEarly : 0;
    steps |= (constants.header[3] & 1 ? kSixBits : 0) | (constants.header[3] & 2 ? kDither : 0);
    steps |= output_source(constants) << kOutputShift;
    steps |= constants.header[2] & 0x100 ? kFixedAlpha : 0;
    const uint32_t fog = static_cast<uint32_t>(constants.fog_integer[0]);
    if ((fog >> 1) & 7) {
        steps |= (fog & 1 ? kFogFlat : 0) | (fog & 16 ? kFogSides : 0) | (((fog >> 1) & 7) << kFogShift);
    }
    const uint32_t test = constants.header[1];
    uint32_t first = (test >> 16) & 7;
    uint32_t second = (test >> 19) & 7;
    uint32_t logic = (test >> 22) & 3;
    const AlphaTestResult result = alpha_test_result(test);
    if (!result.can_fail) {
        first = second = 7;
        logic = 0;
    } else if (!result.can_pass) {
        first = second = logic = 0;
    }
    steps |= (first << kFirstTestShift) | (second << kSecondTestShift) | (logic << kTestLogicShift);
    const uint32_t texgens = std::min((key.words[6] >> 8) & 15, 8u);
    steps |= (projective & ((1u << texgens) - 1)) << kProjectiveShift;
    key.words[1] = steps;
    return key;
}

std::string fast_pixel_key(const Constants& constants, bool early_depth, uint32_t projective) {
    return fast_pixel_words(constants, early_depth, projective).text();
}

uint32_t fast_pixel_inputs(const std::string& key) {
    uint32_t word = 0;
    std::memcpy(&word, key.data() + 6 * sizeof word, sizeof word);
    return std::min((word >> 8) & 15, 8u);
}

FastPixel fast_pixel_source(const std::string& key, ShaderDialect dialect) {
    std::vector<uint32_t> words(key.size() / sizeof(uint32_t));
    std::memcpy(words.data(), key.data(), words.size() * sizeof(uint32_t));
    const uint32_t count = words[0];
    const uint32_t steps = words[1];
    const uint32_t* swaps = words.data() + 2;
    const uint32_t* indirect = words.data() + 6;
    const uint32_t indirect_stages = std::min(indirect[0] & 7, 4u);
    const uint32_t texgens = std::min((indirect[0] >> 8) & 15, 8u);
    const uint32_t projective = steps >> kProjectiveShift;
    const uint32_t source = (steps >> kOutputShift) & 3;
    const bool single = source == 0 && !(steps & (kSixBits | kFixedAlpha));

    Writer w;
    uint32_t textures = 0;
    // The coordinate itself; the Wii cuts it to 1/128 texel, which is finer than what its filter can show.
    auto place = [&](uint32_t coord) {
        const std::string in = "v_uv[" + number(coord) + "]";
        return (projective >> coord) & 1 ? w.once(2, in + ".xy / " + in + ".z") : in + ".xy";
    };
    auto slopes = [&](uint32_t coord, const std::string& ratio) {
        const std::string at = place(coord);
        return w.once(2, "dFdx(" + at + ")") + " * " + ratio + ", " + w.once(2, "dFdy(" + at + ")") + " * " + ratio;
    };
    auto valid = [texgens](uint32_t coord) { return coord >= texgens ? 0u : coord; };

    std::string texel[4];
    for (uint32_t j = 0; j < indirect_stages; j++) {
        if (texgens == 0) {
            texel[j] = "vec3(0.0)";
            continue;
        }
        const uint32_t reference = indirect[1] >> (6 * j);
        const uint32_t map = reference & 7;
        const uint32_t coord = valid((reference >> 3) & 7);
        const uint32_t scales = (j < 2 ? indirect[2] : indirect[3]) >> ((j & 1) * 8);
        const std::string ratio = "(" + pair_of("up", coord) + " * " + pair_of("down", map) + ")";
        const std::string shrink = "vec2(" + real(std::ldexp(1.0, -static_cast<int>(scales & 15))) + ", " + real(std::ldexp(1.0, -static_cast<int>((scales >> 4) & 15))) + ")";
        textures |= 1u << map;
        texel[j] = w.once(3, "roundEven(textureGrad(t" + number(map) + ", " + place(coord) + " * " + ratio + " * " + shrink + ", " + slopes(coord, ratio) + ").abg * 255.0)");
    }

    Registers r;
    for (uint32_t i = 0; i < 4; i++) {
        r.color[i] = uniform_value("initial", i, "rgb");
        r.alpha[i] = uniform_value("initial", i, "a");
    }
    std::string bump = "0.0";
    std::string moved = "vec2(0.0)";
    Value color;
    Value alpha;
    color.text = "v_c0.rgb";
    alpha.text = "v_c0.a";

    for (uint32_t i = 0; i < count; i++) {
        const uint32_t* stage = words.data() + kVariantHeader + i * 5;
        const uint32_t ce = stage[0];
        const uint32_t ae = stage[1];
        const uint32_t order = stage[2];
        const uint32_t ksel = stage[3];
        const uint32_t ind = stage[4];
        const uint32_t map = order & 7;
        const uint32_t coord = valid((order >> 3) & 7);
        const uint32_t bt = ind & 3;
        const uint32_t format = (ind >> 2) & 3;
        const uint32_t bias = (ind >> 4) & 7;
        const uint32_t bump_part = (ind >> 7) & 3;
        const uint32_t matrix_index = (ind >> 9) & 3;
        const uint32_t matrix_id = (ind >> 11) & 3;
        const uint32_t wrap[2] = {(ind >> 13) & 7, (ind >> 16) & 7};
        const bool add_previous = ((ind >> 20) & 1) != 0;
        const bool has_stage = bt < indirect_stages;
        const bool offsets = has_stage && matrix_index != 0 && matrix_id != 3;
        const bool plain = wrap[0] == 0 && wrap[1] == 0 && !add_previous && !offsets;
        const bool sampled = (order & 0x40) != 0 && texgens != 0;

        if (has_stage && bump_part != 0) {
            constexpr int kBumpShifts[4] = {0, 5, 4, 3};
            bump = w.once(1, "float((int(" + texel[bt] + "." + "xyz"[bump_part - 1] + ") << " + number(kBumpShifts[format]) + ") & 248)");
        }
        // The next stage may continue from this coordinate even when this one reads no texture.
        const bool followed = i + 1 < count && ((words[kVariantHeader + (i + 1) * 5 + 4] >> 20) & 1) != 0;
        std::string at;
        if (texgens != 0 && (followed || !plain)) {
            const std::string base = w.once(2, place(coord) + " * " + pair_of("up", coord));
            std::string parts[2];
            for (int axis = 0; axis < 2; axis++) {
                const std::string part = base + (axis ? ".y" : ".x");
                if (wrap[axis] == 0) {
                    parts[axis] = part;
                } else if (wrap[axis] >= 6) {
                    parts[axis] = "0.0";
                } else {
                    const double size = 256 << 7 >> (wrap[axis] - 1);
                    parts[axis] = "(" + part + " - floor(" + part + " * " + real(1.0 / size) + ") * " + real(size) + ")";
                }
            }
            at = "vec2(" + parts[0] + ", " + parts[1] + ")";
            if (add_previous) {
                at = moved + " + " + at;
            }
            if (offsets) {
                constexpr double kFormatSteps[4] = {1.0, 1.0 / 8.0, 1.0 / 16.0, 1.0 / 32.0};
                std::string crd = format == 0 ? texel[bt] : "floor(" + texel[bt] + " * " + real(kFormatSteps[format]) + ")";
                if (bias != 0) {
                    const std::string add = format == 0 ? "-128.0" : "1.0";
                    crd += " + vec3(" + (bias & 1 ? add : "0.0") + ", " + (bias & 2 ? add : "0.0") + ", " + (bias & 4 ? add : "0.0") + ")";
                }
                crd = w.once(3, crd);
                const std::string row = "indirect[" + number(2 * (matrix_index - 1)) + "]";
                const std::string next = "indirect[" + number(2 * (matrix_index - 1) + 1) + "]";
                if (matrix_id == 0) {
                    at += " + vec2(dot(" + row + ".xyz, " + crd + "), dot(" + next + ".xyz, " + crd + "))";
                } else {
                    at += " + " + base + " * (" + crd + (matrix_id == 1 ? ".x" : ".y") + " * " + row + ".w)";
                }
            }
            moved = w.once(2, at);
        } else {
            moved = "vec2(0.0)";
        }

        Source tex = plain_source((order & 0x40) == 0 ? 255 : 0);
        if (sampled) {
            textures |= 1u << map;
            const std::string ratio = pair_of("plain", i);
            // Two stages with the same texture and coordinate have the same factor, so they share what the first one reads.
            const std::string shared = "t" + number(map) + "/" + number(coord);
            std::string name;
            if (plain) {
                auto found = w.known.find({4, shared});
                if (found == w.known.end()) {
                    name = w.once(4, "texture(t" + number(map) + ", " + place(coord) + " * " + ratio + ")");
                    w.known[{4, shared}] = name;
                } else {
                    name = found->second;
                }
            } else {
                name = w.once(4, "textureGrad(t" + number(map) + ", " + moved + " * " + pair_of("down", map) + ", " + slopes(coord, ratio) + ")");
            }
            tex = swapped(name, swaps[(ae >> 2) & 3]);
        }

        const uint32_t channel = (order >> 7) & 7;
        Source ras = plain_source(0);
        if (channel <= 1) {
            ras = swapped(channel ? "v_c1" : "v_c0", swaps[ae & 3]);
        } else if ((channel == 5 || channel == 6) && bump != "0.0") {
            const std::string value = w.once(1, channel == 5 ? bump + " * " + real(1.0 / 255.0) : "(" + bump + " + floor(" + bump + " * 0.03125)) * " + real(1.0 / 255.0));
            ras.color.text = ras.alphas.text = "vec3(" + value + ")";
            ras.alpha.text = value;
            for (Value* part : {&ras.color, &ras.alphas, &ras.alpha}) {
                part->zero = false;
                part->hi = 255;
            }
        }

        const Value kc = konst_color(ksel & 31);
        const Value ka = konst_alpha((ksel >> 5) & 31);
        const uint32_t bias_code = (ce >> 16) & 3;
        const uint32_t scale_code = (ce >> 20) & 3;
        const bool color_flag = ((ce >> 18) & 1) != 0;
        const uint32_t alpha_bias = (ae >> 16) & 3;
        const uint32_t alpha_scale = (ae >> 20) & 3;
        const bool alpha_flag = ((ae >> 18) & 1) != 0;
        const Value inputs[4] = {color_input((ce >> 12) & 15, r, tex, ras, kc), color_input((ce >> 8) & 15, r, tex, ras, kc), color_input((ce >> 4) & 15, r, tex, ras, kc),
                                 color_input(ce & 15, r, tex, ras, kc)};
        const Value alphas[4] = {alpha_input((ae >> 13) & 7, r, tex, ras, ka), alpha_input((ae >> 10) & 7, r, tex, ras, ka), alpha_input((ae >> 7) & 7, r, tex, ras, ka),
                                 alpha_input((ae >> 4) & 7, r, tex, ras, ka)};
        // Whether the first two color inputs, taken as one number of up to 24 bits, are equal or the first is larger.
        auto compared = [&](uint32_t mode, bool equal) {
            const std::string first = w.whole(w.low(inputs[0], 3).text, 3);
            const std::string second = w.whole(w.low(inputs[1], 3).text, 3);
            return packed(first, mode) + (equal ? " == " : " > ") + packed(second, mode);
        };
        Value next_color;
        if (bias_code != 3) {
            next_color = combine(w.low(inputs[0], 3), w.low(inputs[1], 3), w.low(inputs[2], 3), inputs[3], bias_code, color_flag, scale_code, 3);
        } else {
            const Value c = w.low(inputs[2], 3);
            const char* base = inputs[3].zero ? "" : " + ";
            next_color.lo = inputs[3].lo;
            next_color.hi = inputs[3].hi + c.hi;
            if (scale_code == 3) {
                const std::string first = w.whole(w.low(inputs[0], 3).text, 3);
                const std::string second = w.whole(w.low(inputs[1], 3).text, 3);
                next_color.text = "vec3(" + std::string(color_flag ? "equal(" : "greaterThan(") + first + ", " + second + ")) * " + c.text;
            } else {
                next_color.text = "(" + compared(scale_code, color_flag) + " ? " + c.text + " : vec3(0.0))";
            }
            next_color.text += base + (inputs[3].zero ? std::string() : inputs[3].text);
        }
        Value next_alpha;
        if (alpha_bias != 3) {
            next_alpha = combine(w.low(alphas[0], 1), w.low(alphas[1], 1), w.low(alphas[2], 1), alphas[3], alpha_bias, alpha_flag, alpha_scale, 1);
        } else {
            const Value c = w.low(alphas[2], 1);
            next_alpha.lo = alphas[3].lo;
            next_alpha.hi = alphas[3].hi + c.hi;
            std::string passed;
            if (alpha_scale == 3) {
                passed = w.whole(w.low(alphas[0], 1).text, 1) + (alpha_flag ? " == " : " > ") + w.whole(w.low(alphas[1], 1).text, 1);
            } else {
                passed = compared(alpha_scale, alpha_flag);
            }
            next_alpha.text = "(" + passed + " ? " + c.text + " : 0.0)" + (alphas[3].zero ? "" : " + " + alphas[3].text);
        }
        color = stored(w, next_color, ((ce >> 19) & 1) != 0, 3);
        alpha = stored(w, next_alpha, ((ae >> 19) & 1) != 0, 1);
        r.color[(ce >> 22) & 3] = color;
        r.alpha[(ae >> 22) & 3] = alpha;
    }
    color = w.low(color, 3);
    alpha = w.low(alpha, 1);

    // The test comes first: a pixel that fails it needs nothing of what follows.
    std::string& body = w.body;
    const uint32_t first = (steps >> kFirstTestShift) & 7;
    const uint32_t second = (steps >> kSecondTestShift) & 7;
    const uint32_t logic = (steps >> kTestLogicShift) & 3;
    if (first != 7 || second != 7 || logic >= 2) {
        const std::string one = "(" + test_text(first, alpha.text, "test.x") + ")";
        const std::string two = "(" + test_text(second, alpha.text, "test.y") + ")";
        std::string passed = one + (logic == 0 ? " && " : logic == 1 ? " || " : logic == 2 ? " != " : " == ") + two;
        if (logic == 0 && (first == 7 || second == 7)) {
            passed = first == 7 ? two : one;
        } else if (logic == 1 && (first == 0 || second == 0)) {
            passed = first == 0 ? two : one;
        }
        body += "    if (!(" + passed + ")) {\n        discard;\n    }\n";
    }
    if (steps & kDither) {
        const std::string whole = w.whole(color.text, 3);
        body += "    ivec2 odd = ivec2(gl_FragCoord.xy) & 1;\n";
        color.text = w.once(3, "(" + whole + " - floor(" + whole + " * 0.015625) + float((odd.x ^ odd.y) * 2 + odd.y)) * " + real(1.0 / 255.0));
    }
    const uint32_t fog = (steps >> kFogShift) & 7;
    if (fog != 0) {
        body += steps & kFogFlat ? "    float far = fog.x * gl_FragCoord.z;\n" : "    float far = fog.x / (fog.y - gl_FragCoord.z * fog.z);\n";
        if (steps & kFogSides) {
            body += R"GLSL(    float side = gl_FragCoord.x * fog_side.x + fog_side.y;
    float index = clamp(9.0 - abs(side) * 9.0, 0.0, 9.0);
    uint lower = uint(index);
    uint upper = min(lower + 1u, 9u);
    float slant = mix(fog_range[(lower >> 2u)][lower & 3u], fog_range[(upper >> 2u)][upper & 3u], fract(index));
    far *= sqrt(side * side + slant * slant) / slant;
)GLSL";
        }
        body += "    float amount = clamp(far - fog.w, 0.0, 1.0);\n";
        if (fog == 4) {
            body += "    amount = 1.0 - exp2(-8.0 * amount);\n";
        } else if (fog == 5) {
            body += "    amount = 1.0 - exp2(-8.0 * amount * amount);\n";
        } else if (fog == 6) {
            body += "    amount = exp2(-8.0 * (1.0 - amount));\n";
        } else if (fog == 7) {
            body += "    amount = exp2(-8.0 * (1.0 - amount) * (1.0 - amount));\n";
        }
        color.text = w.once(3, "(fog_color.rgb - " + color.text + ") * amount + " + color.text);
    }
    const std::string all = "vec4(" + color.text + ", " + alpha.text + ")";
    if (single) {
        body += "    out_color = " + all + ";\n";
    } else {
        body += "    out_blend = " + all + ";\n";
        std::string rgb = source == 0 ? color.text : source == 1 ? "vec3(0.0)" : source == 2 ? "vec3(1.0)" : "1.0 - " + color.text;
        std::string a = source == 0 ? alpha.text : source == 1 ? "0.0" : source == 2 ? "1.0" : "1.0 - " + alpha.text;
        if (steps & kFixedAlpha) {
            a = "test.z";
        }
        if (steps & kSixBits) {
            const std::string scale = " * 255.0) * 0.25) * " + real(1.0 / 63.0);
            rgb = "floor(roundEven((" + rgb + ")" + scale;
            a = "floor(roundEven((" + a + ")" + scale;
        }
        body += "    out_color = vec4(" + rgb + ", " + a + ");\n";
    }

    std::string out = header(dialect, !single);
    if (steps & kEarly) {
        out += "layout(early_fragment_tests) in;\n";
    }
    FastPixel result;
    body = own_rows(body, result.rows);
    out += constant_rows(dialect, "Constants", 0, "own", static_cast<uint32_t>(result.rows.size()));
    for (uint32_t map = 0; map < kTextureMaps; map++) {
        if (textures & (1u << map)) {
            out += "layout(binding = " + number(map) + ") uniform sampler2D t" + number(map) + ";\n";
        }
    }
    out += "layout(location = 0) in vec4 v_c0;\nlayout(location = 1) in vec4 v_c1;\n";
    if (texgens != 0) {
        out += "layout(location = 2) in vec3 v_uv[" + number(texgens) + "];\n";
    }
    out += single ? "layout(location = 0) out vec4 out_color;\n" : "layout(location = 0, index = 0) out vec4 out_color;\nlayout(location = 0, index = 1) out vec4 out_blend;\n";
    for (int parts = 0; parts < 2; parts++) {
        if (w.wraps[parts]) {
            const std::string type = parts ? "vec3" : "float";
            out += type + " wrapped(" + type + " value) {\n    " + type + " whole = roundEven(value * 255.0);\n    return (whole - floor(whole * 0.00390625) * 256.0) * " +
                   real(1.0 / 255.0) + ";\n}\n";
        }
    }
    result.source = out + "void main() {\n" + body + "}\n";
    return result;
}

namespace {

// First word of a vertex shader's key.
constexpr uint32_t kTwoSteps = 1u << 4;
constexpr uint32_t kLit = 1u << 5;
constexpr uint32_t kFlat = 1u << 6;
constexpr uint32_t kIndices = 1u << 7;
constexpr uint32_t kOutputsShift = 8;
constexpr uint32_t kScreen = 1u << 12;
constexpr uint32_t kMinusOne = 1u << 13;

uint32_t light_mask(uint32_t control) {
    return control & 2 ? ((control >> 2) & 15) | (((control >> 11) & 15) << 4) : 0;
}

/// The bits of a light control that matter: two controls that do the same give one shader.
uint32_t used_control(uint32_t control) {
    if (!(control & 2)) {
        return control & 1;
    }
    return light_mask(control) ? control & 0x7FFF : control & 0x43;
}

uint32_t unit_word(const FastVertexKey& key, uint32_t unit) {
    return (key.words[1 + unit / 4] >> (unit % 4 * 8)) & 255;
}

uint32_t control_word(const FastVertexKey& key, uint32_t channel, bool alpha) {
    return (key.words[3 + channel] >> (alpha ? 16 : 0)) & 0xFFFF;
}

uint32_t lights_of(const FastVertexKey& key) {
    uint32_t mask = 0;
    for (uint32_t channel = 0; channel < 2; channel++) {
        mask |= light_mask(control_word(key, channel, false)) | light_mask(control_word(key, channel, true));
    }
    return mask;
}

/// Where in the rows of a run the shader finds things. The same for pack_fast_run() and fast_vertex_source().
struct RunPlaces {
    uint32_t position = 2;
    uint32_t matrix[8] = {};
    uint32_t post[8] = {};
    uint32_t colors = 0;
    uint32_t normal = 0;
    uint32_t light[8] = {};
    uint32_t end = 0;

    explicit RunPlaces(const FastVertexKey& key) {
        const bool indices = (key.words[0] & kIndices) != 0;
        uint32_t at = 2 + (indices ? 0 : 3);
        for (uint32_t i = 0; i < (key.words[0] & 15); i++) {
            matrix[i] = at;
            at += indices ? 0 : 3;
            post[i] = at;
            at += key.words[0] & kTwoSteps ? 3 : 0;
        }
        if (key.words[0] & kLit) {
            colors = at;
            at += 4;
            normal = at;
            at += indices ? 0 : 3;
            for (uint32_t n = 0; n < 8; n++) {
                if (lights_of(key) & (1u << n)) {
                    light[n] = at;
                    at += 4;
                }
            }
        }
        end = at;
    }
};

const float (*unit_rows(const VertexRun& run, uint32_t unit))[4] {
    return run.rows + kRunHeaderRows + kRunUnitRows * unit;
}

const float (*light_rows(const VertexRun& run))[4] {
    return run.rows + run.row_count - kRunLightRows;
}

bool is_row(const float* row, float x, float y, float z, float w) {
    return row[0] == x && row[1] == y && row[2] == z && row[3] == w;
}

}

size_t FastVertexKeyHash::operator()(const FastVertexKey& key) const {
    uint64_t hash = 1469598103934665603ull;
    for (uint32_t word : key.words) {
        hash = (hash ^ word) * 1099511628211ull;
        hash ^= hash >> 29;
    }
    return static_cast<size_t>(hash);
}

FastVertexKey fast_vertex_key(const VertexRun& run, uint32_t outputs, bool minus_one) {
    const uint32_t setup = static_cast<uint32_t>(run.rows[3][3]);
    const uint32_t count = std::min({setup & 15, 8u, outputs});
    FastVertexKey key;
    key.words[0] = count | (setup & 16 && count != 0 ? kTwoSteps : 0) | (setup & 32 ? kLit : 0) | (run.rows[1][2] != 0.0f ? kFlat : 0) | (run.matrix_indices ? kIndices : 0) |
                   (outputs << kOutputsShift) | (minus_one ? kMinusOne : 0);
    for (uint32_t i = 0; i < count; i++) {
        const float* info = unit_rows(run, i)[0];
        const uint32_t source = std::min(static_cast<uint32_t>(info[0]), 15u);
        key.words[1 + i / 4] |= (source | (static_cast<uint32_t>(info[1]) << 4)) << (i % 4 * 8);
    }
    if (setup & 32) {
        const float* controls = light_rows(run)[0];
        for (uint32_t channel = 0; channel < 2; channel++) {
            key.words[3 + channel] = used_control(static_cast<uint32_t>(controls[channel])) | (used_control(static_cast<uint32_t>(controls[2 + channel])) << 16);
        }
    }
    return key;
}

FastVertexKey fast_screen_key(uint32_t outputs, bool minus_one) {
    FastVertexKey key;
    key.words[0] = kScreen | (outputs << kOutputsShift) | (minus_one ? kMinusOne : 0);
    return key;
}

uint32_t fast_vertex_outputs(const FastVertexKey& key) {
    return (key.words[0] >> kOutputsShift) & 15;
}

uint32_t projective_inputs(const VertexRun& run) {
    const uint32_t setup = static_cast<uint32_t>(run.rows[3][3]);
    uint32_t mask = 0;
    for (uint32_t i = 0; i < std::min(setup & 15, 8u); i++) {
        const float (*rows)[4] = unit_rows(run, i);
        const uint32_t flags = static_cast<uint32_t>(rows[0][1]);
        bool always_one = !(flags & 1);
        if (setup & 16) {
            always_one = is_row(rows[6], 0.0f, 0.0f, 0.0f, 1.0f) || (is_row(rows[6], 0.0f, 0.0f, 1.0f, 0.0f) && !(flags & 5));
        }
        mask |= always_one ? 0 : 1u << i;
    }
    return mask;
}

uint32_t pack_fast_run(float (*to)[4], const VertexRun& run, const FastVertexKey& key) {
    const RunPlaces places(key);
    const float (*from)[4] = run.rows;
    const double depth_range = 16777215.0;
    const double x_scale = from[2][0];
    const double x_offset = from[2][1];
    const double y_scale = from[2][2];
    const double y_offset = from[2][3];
    const double z_scale = from[3][0] / depth_range;
    const double z_offset = 1.0 - from[3][1] / depth_range;
    // Projection and viewport in one step: x and y are x * scale + (z or 1) * offset, the depth is z * scale + offset.
    const double side = key.words[0] & kFlat ? 1.0 : -1.0;
    to[0][0] = static_cast<float>(from[0][0] * x_scale);
    to[0][1] = static_cast<float>(from[0][1] * x_scale + side * x_offset);
    to[0][2] = static_cast<float>(from[0][2] * y_scale);
    to[0][3] = static_cast<float>(from[0][3] * y_scale + side * y_offset);
    to[1][0] = static_cast<float>(from[1][0] * z_scale + (key.words[0] & kFlat ? 0.0 : -z_offset));
    to[1][1] = static_cast<float>(from[1][1] * z_scale + (key.words[0] & kFlat ? z_offset : 0.0));
    to[1][2] = to[1][3] = 0.0f;
    constexpr size_t kMatrix = sizeof(float[3][4]);
    const bool indices = (key.words[0] & kIndices) != 0;
    if (!indices) {
        std::memcpy(to + places.position, from + 4, kMatrix);
    }
    for (uint32_t i = 0; i < (key.words[0] & 15); i++) {
        const float (*unit)[4] = unit_rows(run, i);
        if (!indices) {
            std::memcpy(to + places.matrix[i], unit + 1, kMatrix);
        }
        if (key.words[0] & kTwoSteps) {
            std::memcpy(to + places.post[i], unit + 4, kMatrix);
        }
    }
    if (key.words[0] & kLit) {
        const float (*light)[4] = light_rows(run);
        for (uint32_t row = 0; row < 4; row++) {
            for (uint32_t k = 0; k < 4; k++) {
                to[places.colors + row][k] = light[1 + row][k] / 255.0f;
            }
        }
        if (!indices) {
            const float* packed = light[5];
            for (uint32_t row = 0; row < 3; row++) {
                std::memcpy(to[places.normal + row], packed + 3 * row, sizeof(float[3]));
                to[places.normal + row][3] = 0.0f;
            }
        }
        for (uint32_t n = 0; n < 8; n++) {
            if (lights_of(key) & (1u << n)) {
                for (uint32_t k = 0; k < 4; k++) {
                    to[places.light[n]][k] = light[8 + n * 4][k] / 255.0f;
                }
                std::memcpy(to + places.light[n] + 1, light + 9 + n * 4, kMatrix);
            }
        }
    }
    return places.end;
}

void fill_fast_palette(float (*rows)[4], const void* matrices, const void* normals) {
    std::memcpy(rows, matrices, kPaletteRows * sizeof(float[4]));
    const uint8_t* from = static_cast<const uint8_t*>(normals);
    for (uint32_t row = 0; row < kFastPaletteRows - kPaletteRows; row++) {
        std::memcpy(rows[kPaletteRows + row], from + row * sizeof(float[3]), sizeof(float[3]));
        rows[kPaletteRows + row][3] = 0.0f;
    }
}

namespace {

/// How strongly a light reaches a vertex, as a variable.
std::string light_factor(Writer& w, const RunPlaces& places, uint32_t light, uint32_t control) {
    const uint32_t diffuse = (control >> 7) & 3;
    const uint32_t attenuation = (control >> 9) & 3;
    auto row = [&](uint32_t k) { return "run[" + number(places.light[light] + k) + "]"; };
    const std::string away = w.once(3, "vec3(" + row(2) + ".zw, " + row(3) + ".x) - eye");
    const std::string direction = row(3) + ".yzw";
    std::string toward;
    std::string amount;
    auto share = [&](const std::string& over, const std::string& under) {
        const std::string n = w.once(1, "max(" + over + ", 0.0)");
        const std::string d = w.once(1, under);
        return w.once(1, "(" + d + " == 0.0 ? (" + n + " > 0.0 ? 1.0 : 0.0) : " + n + " / " + d + ")");
    };
    if (attenuation == 1) {
        toward = w.once(3, "unit(" + away + ")");
        const std::string shine = w.once(1, "(dot(" + toward + ", normal) >= 0.0 ? max(dot(" + direction + ", normal), 0.0) : 0.0)");
        const std::string powers = w.once(3, "vec3(1.0, " + shine + ", " + shine + " * " + shine + ")");
        std::string range = "vec3(" + row(1) + ".w, " + row(2) + ".xy)";
        if (diffuse != 0) {
            range = w.once(3, "unit(" + range + ")");
        }
        amount = share("dot(" + powers + ", " + row(1) + ".xyz)", "dot(" + powers + ", " + range + ")");
    } else if (attenuation == 3) {
        const std::string square = w.once(1, "dot(" + away + ", " + away + ")");
        const std::string inverse = w.once(1, "inversesqrt(max(" + square + ", 1e-30))");
        toward = w.once(3, away + " * " + inverse);
        const std::string along = w.once(1, "max(dot(" + toward + ", " + direction + "), 0.0)");
        amount = share("(" + row(1) + ".z * " + along + " + " + row(1) + ".y) * " + along + " + " + row(1) + ".x",
                       row(2) + ".y * " + square + " + (" + row(2) + ".x * (" + square + " * " + inverse + ") + " + row(1) + ".w)");
    } else {
        toward = w.once(3, "(" + away + " == vec3(0.0) ? normal : unit(" + away + "))");
    }
    if (diffuse != 1 && diffuse != 2) {
        return amount.empty() ? "1.0" : amount;
    }
    std::string facing = "dot(" + toward + ", normal)";
    if (diffuse == 2) {
        facing = "max(" + facing + ", 0.0)";
    }
    return w.once(1, amount.empty() ? facing : amount + " * " + facing);
}

}

std::string fast_vertex_source(const FastVertexKey& key, ShaderDialect dialect) {
    const uint32_t setup = key.words[0];
    const uint32_t outputs = (setup >> kOutputsShift) & 15;
    const bool deko = dialect == ShaderDialect::kDeko;
    std::string out = header(dialect, false);
    std::string shared = "layout(location = 0) out vec4 v_c0;\nlayout(location = 1) out vec4 v_c1;\n";
    if (outputs != 0) {
        shared += "layout(location = 2) out vec3 v_uv[" + number(outputs) + "];\n";
    }
    // OpenGL counts lines from the bottom and deko3d from the top. The Wii's first line comes first in memory with both.
    const std::string up = deko ? "" : "-";
    const std::string depth = setup & kMinusOne ? "2.0 * z - w" : "z";
    if (setup & kScreen) {
        out += "layout(location = 0) in vec4 a_position;\nlayout(location = 1) in vec4 a_c0;\nlayout(location = 2) in vec4 a_c1;\n";
        for (uint32_t i = 0; i < outputs; i++) {
            out += "layout(location = " + number(3 + i) + ") in vec3 a_uv" + number(i) + ";\n";
        }
        out += shared + "void main() {\n    float z = a_position.z;\n    float w = a_position.w;\n    gl_Position = vec4(a_position.x, " + up + "a_position.y, " + depth +
               ", w);\n    v_c0 = a_c0;\n    v_c1 = a_c1;\n";
        for (uint32_t i = 0; i < outputs; i++) {
            out += "    v_uv[" + number(i) + "] = a_uv" + number(i) + ";\n";
        }
        return out + "}\n";
    }

    const RunPlaces places(key);
    const uint32_t count = setup & 15;
    const bool indices = (setup & kIndices) != 0;
    const bool lit = (setup & kLit) != 0;
    uint32_t inputs = 0;
    bool normal = lit;
    bool more_indices[3] = {indices, false, false};
    for (uint32_t i = 0; i < count; i++) {
        const uint32_t source = unit_word(key, i) & 15;
        normal |= source == 1;
        if (source >= 5 && source < 13) {
            inputs |= 1u << (source - 5);
        }
        more_indices[(i + 1) / 4] |= indices;
    }

    Writer w;
    auto run = [](uint32_t at) { return "run[" + number(at) + "]"; };
    // Which matrix of the Wii's memory a vertex uses is a number of a row.
    auto matrix = [&](uint32_t at, uint32_t index) {
        std::string rows[3];
        for (uint32_t k = 0; k < 3; k++) {
            rows[k] = indices ? "palette[a_m" + number(index / 4) + "." + "xyzw"[index % 4] + " + " + number(k) + "u]" : run(at + k);
        }
        return std::array<std::string, 3>{rows[0], rows[1], rows[2]};
    };
    // Every pass over the same model has to place its vertices in exactly the same spot, whatever else its shader does.
    const auto place = matrix(places.position, 0);
    w.body += "    precise vec3 eye;\n";
    for (int k = 0; k < 3; k++) {
        const std::string row = indices ? w.once(4, place[k]) : place[k];
        w.body += std::string("    eye.") + "xyz"[k] + " = fma(" + row + ".x, a_position.x, fma(" + row + ".y, a_position.y, fma(" + row + ".z, a_position.z, " + row + ".w)));\n";
    }
    w.body += "    precise float x;\n    precise float y;\n    precise float z;\n";
    if (setup & kFlat) {
        w.body += "    x = fma(eye.x, run[0].x, run[0].y);\n    y = fma(eye.y, run[0].z, run[0].w);\n    float w = 1.0;\n";
    } else {
        w.body += "    x = fma(eye.x, run[0].x, eye.z * run[0].y);\n    y = fma(eye.y, run[0].z, eye.z * run[0].w);\n    float w = -eye.z;\n";
    }
    w.body += "    z = fma(eye.z, run[1].x, run[1].y);\n    gl_Position = vec4(x, " + up + "y, " + depth + ", w);\n";

    for (uint32_t i = 0; i < outputs; i++) {
        const std::string target = "    v_uv[" + number(i) + "] = ";
        if (i >= count) {
            w.body += target + "vec3(0.0, 0.0, 1.0);\n";
            continue;
        }
        const uint32_t source = unit_word(key, i) & 15;
        const uint32_t flags = unit_word(key, i) >> 4;
        std::string given = "vec2(0.0)";
        std::string third = "1.0";
        if (source <= 1) {
            given = source ? "a_normal.xy" : "a_position.xy";
            third = flags & 2 ? (source ? "a_normal.z" : "a_position.z") : "1.0";
        } else if (source >= 5 && source < 13) {
            given = "a_t" + number(source - 5);
        }
        // Row times (x, y, third, 1), leaving out what is 0 or 1.
        auto times = [](const std::string& row, const std::string& xy, const std::string& z) {
            const std::string rest = z == "1.0" ? "(" + row + ".z + " + row + ".w)" : "(" + row + ".z * " + z + " + " + row + ".w)";
            return xy == "vec2(0.0)" ? rest : row + ".x * " + xy + ".x + (" + row + ".y * " + xy + ".y + " + rest + ")";
        };
        const auto rows = matrix(places.matrix[i], i + 1);
        std::string row[3];
        for (uint32_t k = 0; k < 3; k++) {
            row[k] = indices && (k < 2 || (flags & 1)) ? w.once(4, rows[k]) : rows[k];
        }
        std::string x = times(row[0], given, third);
        std::string y = times(row[1], given, third);
        std::string z = flags & 1 ? times(row[2], given, third) : "1.0";
        if (setup & kTwoSteps) {
            std::string coord = w.once(3, "vec3(" + x + ", " + y + ", " + z + ")");
            if (flags & 4) {
                coord = w.once(3, "unit(" + coord + ")");
            }
            const std::string last = z == "1.0" && !(flags & 4) ? "1.0" : coord + ".z";
            x = times(run(places.post[i]), coord + ".xy", last);
            y = times(run(places.post[i] + 1), coord + ".xy", last);
            z = times(run(places.post[i] + 2), coord + ".xy", last);
        }
        if (z == "1.0") {
            w.body += target + "vec3(" + x + ", " + y + ", 1.0);\n";
        } else {
            const std::string coord = w.once(3, "vec3(" + x + ", " + y + ", " + z + ")");
            w.body += target + coord + ".z == 0.0 ? vec3(clamp(" + coord + ".xy * 0.5, -1.0, 1.0), 1.0) : " + coord + ";\n";
        }
    }

    if (!lit) {
        w.body += "    v_c0 = a_c0;\n    v_c1 = a_c1;\n";
    } else {
        const uint32_t all = lights_of(key);
        if (all != 0) {
            if (indices) {
                w.body += "    uint turn = (a_m0.x & 31u) + " + number(kPaletteRows) + "u;\n";
            }
            std::string turned;
            for (uint32_t k = 0; k < 3; k++) {
                turned += (k ? ", dot(" : "dot(") + (indices ? "palette[turn + " + number(k) + "u]" : run(places.normal + k)) + ".xyz, a_normal)";
            }
            w.body += "    vec3 normal = unit(vec3(" + turned + "));\n";
        }
        for (uint32_t channel = 0; channel < 2; channel++) {
            const std::string given = channel ? "a_c1" : "a_c0";
            const std::string material = run(places.colors + channel);
            const std::string ambient = run(places.colors + 2 + channel);
            std::string results[2];
            for (int alpha = 0; alpha < 2; alpha++) {
                const uint32_t control = control_word(key, channel, alpha != 0);
                const std::string parts = alpha ? ".a" : ".rgb";
                const std::string own = (control & 1 ? given : material) + parts;
                if (!(control & 2)) {
                    results[alpha] = own;
                    continue;
                }
                std::string sum = (control & 64 ? given : ambient) + parts;
                for (uint32_t n = 0; n < 8; n++) {
                    if (light_mask(control) & (1u << n)) {
                        sum = run(places.light[n]) + parts + " * " + light_factor(w, places, n, control) + " + (" + sum + ")";
                    }
                }
                results[alpha] = own + " * clamp(" + sum + ", 0.0, 1.0)";
            }
            w.body += "    v_c" + number(channel) + " = vec4(" + results[0] + ", " + results[1] + ");\n";
        }
    }

    out += constant_rows(dialect, "Run", 1, "run", places.end);
    if (indices) {
        out += constant_rows(dialect, "Palette", 2, "palette", kFastPaletteRows);
    }
    out += "layout(location = 0) in vec3 a_position;\nlayout(location = 1) in vec4 a_c0;\nlayout(location = 2) in vec4 a_c1;\n";
    if (normal) {
        out += "layout(location = 3) in vec3 a_normal;\n";
    }
    for (uint32_t i = 0; i < 3; i++) {
        if (more_indices[i]) {
            out += "layout(location = " + number(4 + i) + ") in uvec4 a_m" + number(i) + ";\n";
        }
    }
    for (uint32_t i = 0; i < 8; i++) {
        if (inputs & (1u << i)) {
            out += "layout(location = " + number(7 + i) + ") in vec2 a_t" + number(i) + ";\n";
        }
    }
    out += shared + "vec3 unit(vec3 v) {\n    return v * inversesqrt(max(dot(v, v), 1e-30));\n}\n";
    return out + "void main() {\n" + w.body + "}\n";
}

}
