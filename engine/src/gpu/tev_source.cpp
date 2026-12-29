#include "tev_source.h"

#include <cstring>

#include "gx_render_common.h"

namespace wp::gx::render {

namespace {

std::string number(int64_t value) {
    return std::to_string(value);
}

std::string swizzle(uint32_t table) {
    std::string out = ".";
    for (int i = 0; i < 4; i++) {
        out += "rgba"[(table >> (2 * i)) & 3];
    }
    return out;
}

constexpr int kFractions[8] = {255, 223, 191, 159, 128, 96, 64, 32};

std::string konst_color(uint32_t sel) {
    if (sel < 8) {
        return "ivec3(" + number(kFractions[sel]) + ")";
    }
    if (sel >= 12 && sel < 16) {
        return "k" + number(sel - 12) + ".rgb";
    }
    if (sel >= 16) {
        return "k" + number((sel - 16) & 3) + "." + std::string(3, "rgba"[(sel - 16) >> 2]);
    }
    return "ivec3(0)";
}

std::string konst_alpha(uint32_t sel) {
    if (sel < 8) {
        return number(kFractions[sel]);
    }
    if (sel >= 16) {
        return "k" + number((sel - 16) & 3) + "." + "rgba"[(sel - 16) >> 2];
    }
    return "0";
}

std::string color_input(uint32_t sel, const std::string& kc) {
    static const char* const kInputs[16] = {"r0.rgb",  "r0.aaa",  "r1.rgb",  "r1.aaa",  "r2.rgb",     "r2.aaa",     "r3.rgb", "r3.aaa",
                                            "tex.rgb", "tex.aaa", "ras.rgb", "ras.aaa", "ivec3(255)", "ivec3(128)", nullptr,  "ivec3(0)"};
    return kInputs[sel] ? kInputs[sel] : kc;
}

std::string alpha_input(uint32_t sel, const std::string& ka) {
    static const char* const kInputs[8] = {"r0.a", "r1.a", "r2.a", "r3.a", "tex.a", "ras.a", nullptr, "0"};
    return kInputs[sel] ? kInputs[sel] : ka;
}

// The same integer arithmetic as combine() in the generic shader, with the settings folded in.
std::string combine(const std::string& type, const char* a, const char* b, const char* c, const char* d, uint32_t c_sel_zero, uint32_t bias_code, bool subtract,
                    uint32_t scale_code) {
    const int bias = bias_code == 1 ? 128 : bias_code == 2 ? -128 : 0;
    const int shift = scale_code == 1 ? 1 : scale_code == 2 ? 2 : 0;
    const int rounding = scale_code == 3 ? 0 : subtract ? 127 : 128;
    std::string weighted = std::string("(") + a + " << 8)";
    if (!c_sel_zero) {
        weighted += std::string(" + (") + b + " - " + a + ") * (" + c + " + (" + c + " >> 7))";
    }
    std::string blended = "(((" + weighted + ") << " + number(shift) + ") + " + number(rounding) + ") >> 8";
    std::string value = "((" + std::string(d) + " + " + number(bias) + ") << " + number(shift) + ") " + (subtract ? "-" : "+") + " (" + blended + ")";
    if (scale_code == 3) {
        value = "(" + value + ") >> 1";
    }
    return type + "(" + value + ")";
}

std::string packed(const char* v, uint32_t mode) {
    std::string value = std::string(v) + ".r";
    if (mode >= 1) {
        value += std::string(" + ") + v + ".g * 256";
    }
    if (mode >= 2) {
        value += std::string(" + ") + v + ".b * 65536";
    }
    return "(" + value + ")";
}

std::string clamped(const char* name, bool narrow) {
    return std::string("    ") + name + " = clamp(" + name + ", " + (narrow ? "0, 255" : "-1024, 1023") + ");\n";
}

constexpr const char* kHelpers = R"GLSL(
ivec4 quantized(vec4 value) {
    return ivec4(roundEven(value * 255.0));
}

int idot(ivec3 a, ivec3 b) {
    return a.x * b.x + a.y * b.y + a.z * b.z;
}

bool compare_alpha(uint mode, uint value, uint reference) {
    return ((value < reference ? 1u : (value == reference ? 2u : 4u)) & mode) != 0u;
}

void main() {
)GLSL";

}

uint32_t absent_steps(const Constants& constants) {
    const uint32_t test = constants.header[1];
    const bool first = ((test >> 16) & 7) == 7;
    const bool second = ((test >> 19) & 7) == 7;
    const uint32_t logic = (test >> 22) & 3;
    const bool passes = logic == 0 ? first && second : logic == 1 ? first || second : logic == 3 && first && second;
    return ((constants.fog_integer[0] >> 1) & 7 ? 0 : kNoFog) | (constants.header[3] & 2 ? 0 : kNoDither) | (passes ? kNoAlphaTest : 0) |
           ((constants.header[3] >> 2) & 3 || constants.header[2] & 0x100 ? 0 : kPlainOutput);
}

std::string straight_tev_fragment(const char* generic, const uint32_t* words) {
    const char* helpers = std::strstr(generic, "vec2 select_uv(");
    const char* finish = std::strstr(generic, "    result &= 255;");
    const char* dither = std::strstr(generic, "    if ((header.w & 2u) != 0u) {");
    const char* fog = std::strstr(generic, "    uint fog_select = ");
    const char* test = std::strstr(generic, "    uint compare = header.y;");
    const char* output = std::strstr(generic, "    out_blend = vec4(result) / 255.0;");
    if (!helpers || !finish || !dither || !fog || !test || !output || !(finish < dither && dither < fog && fog < test && test < output)) {
        return {};
    }
    const uint32_t count = words[0];
    const uint32_t* swaps = words + 2;
    const uint32_t* indirect = words + 6;
    const uint32_t indirect_stages = indirect[0] & 7;
    const uint32_t texgens = (indirect[0] >> 8) & 15;
    auto stage = [words](uint32_t i) { return words + kVariantHeader + i * 5; };
    auto coordinate = [texgens](uint32_t coord) { return coord >= texgens ? 0u : coord; };

    std::string body;
    bool uses_coordinate[8] = {};
    bool uses_gradient[8] = {};

    if (indirect_stages != 0) {
        body += "    ivec3 it0 = ivec3(0), it1 = ivec3(0), it2 = ivec3(0), it3 = ivec3(0);\n";
    }
    for (uint32_t j = 0; j < indirect_stages && j < 4; j++) {
        uint32_t reference = indirect[1] >> (6 * j);
        std::string map = number(reference & 7);
        uint32_t coord = coordinate((reference >> 3) & 7);
        uint32_t scales = (j < 2 ? indirect[2] : indirect[3]) >> ((j & 1) * 8);
        std::string c = number(coord);
        uses_coordinate[coord] = uses_gradient[coord] = true;
        body += "    it" + number(j) + " = quantized(textureGrad(t" + map + ", vec2(ivec2(b" + c + ".x >> " + number(scales & 15) + ", b" + c + ".y >> " +
                number((scales >> 4) & 15) + ")) / (texdims[" + map + "].xy * 128.0), gx" + c + " * (texdims[" + c + "].zw / texdims[" + map + "].xy), gy" + c +
                " * (texdims[" + c + "].zw / texdims[" + map + "].xy))).abg;\n";
    }

    for (uint32_t i = 0; i < count; i++) {
        const uint32_t ce = stage(i)[0];
        const uint32_t ae = stage(i)[1];
        const uint32_t order = stage(i)[2];
        const uint32_t ksel = stage(i)[3];
        const uint32_t ind = stage(i)[4];
        const uint32_t coord = coordinate((order >> 3) & 7);
        const std::string c = number(coord);
        const uint32_t bt = ind & 3;
        const uint32_t format = (ind >> 2) & 3;
        const uint32_t bias = (ind >> 4) & 7;
        const uint32_t bump = (ind >> 7) & 3;
        const uint32_t matrix_index = (ind >> 9) & 3;
        const uint32_t matrix_id = (ind >> 11) & 3;
        const uint32_t wrap[2] = {(ind >> 13) & 7, (ind >> 16) & 7};
        const bool add_previous = ((ind >> 20) & 1) != 0;
        const bool has_stage = bt < indirect_stages;
        const bool offsets = has_stage && matrix_index != 0;
        const std::string texel = "it" + number(bt);

        body += "    {\n";
        if (has_stage && bump != 0) {
            constexpr int kBumpShifts[4] = {0, 5, 4, 3};
            body += "    alphabump = (" + texel + "." + "xyz"[bump - 1] + " << " + number(kBumpShifts[format]) + ") & 248;\n";
        }
        if (offsets) {
            constexpr int kFormatShifts[4] = {0, 3, 4, 5};
            const std::string m = number(2 * (matrix_index - 1));
            const std::string m1 = number(2 * (matrix_index - 1) + 1);
            const std::string add = format == 0 ? "-128" : "1";
            body += "    ivec3 crd = (" + texel + " >> " + number(kFormatShifts[format]) + ") + ivec3(" + (bias & 1 ? add : "0") + ", " + (bias & 2 ? add : "0") + ", " +
                    (bias & 4 ? add : "0") + ");\n";
            if (matrix_id == 0) {
                body += "    ivec2 offset = ivec2(idot(indmtx[" + m + "].xyz, crd), idot(indmtx[" + m1 + "].xyz, crd)) >> 3;\n";
            } else if (matrix_id == 3) {
                body += "    ivec2 offset = ivec2(0);\n";
            } else {
                uses_coordinate[coord] = true;
                body += "    ivec2 offset = (b" + c + " * crd." + (matrix_id == 1 ? "xx" : "yy") + ") >> 8;\n";
            }
            body += "    offset = indmtx[" + m + "].w >= 0 ? (offset >> indmtx[" + m + "].w) : (offset << (-indmtx[" + m + "].w));\n";
        }
        std::string wrapped[2];
        for (int axis = 0; axis < 2; axis++) {
            const std::string base = "b" + c + (axis ? ".y" : ".x");
            if (wrap[axis] >= 6) {
                wrapped[axis] = "0";
            } else {
                uses_coordinate[coord] = true;
                wrapped[axis] = wrap[axis] == 0 ? base : "(" + base + " & " + number((256 << 7 >> (wrap[axis] - 1)) - 1) + ")";
            }
        }
        const bool plain = wrap[0] == 0 && wrap[1] == 0 && !add_previous && !offsets;
        body += std::string("    tevcoord = ") + (add_previous ? "tevcoord + " : "") + "ivec2(" + wrapped[0] + ", " + wrapped[1] + ")" + (offsets ? " + offset" : "") + ";\n";
        body += "    tevcoord = (tevcoord << 8) >> 8;\n";

        if ((order & 0x40) == 0) {
            body += "    ivec4 tex = ivec4(255);\n";
        } else if (texgens == 0) {
            body += "    ivec4 tex = ivec4(0);\n";
        } else {
            const std::string map = number(order & 7);
            const std::string at = "vec2(tevcoord) / (texdims[" + map + "].xy * 128.0)";
            std::string sample;
            if (plain) {
                // An untouched coordinate has the derivatives the hardware takes by itself, which is much cheaper.
                sample = "texture(t" + map + ", " + at + ")";
            } else {
                uses_coordinate[coord] = uses_gradient[coord] = true;
                const std::string ratio = "(texdims[" + c + "].zw / texdims[" + map + "].xy)";
                sample = "textureGrad(t" + map + ", " + at + ", gx" + c + " * " + ratio + ", gy" + c + " * " + ratio + ")";
            }
            body += "    ivec4 tex = quantized(" + sample + ")" + swizzle(swaps[(ae >> 2) & 3]) + ";\n";
        }

        const uint32_t chan = (order >> 7) & 7;
        const char* raster = chan == 0 ? "c0" : chan == 1 ? "c1" : chan == 5 ? "ivec4(alphabump)" : chan == 6 ? "ivec4(alphabump | (alphabump >> 5))" : "ivec4(0)";
        body += std::string("    ivec4 ras = ") + raster + swizzle(swaps[ae & 3]) + ";\n";

        const std::string kc = konst_color(ksel & 31);
        const std::string ka = konst_alpha((ksel >> 5) & 31);
        const uint32_t bias_code = (ce >> 16) & 3;
        const uint32_t scale_code = (ce >> 20) & 3;
        const bool color_flag = ((ce >> 18) & 1) != 0;
        body += "    ivec3 a = " + color_input((ce >> 12) & 15, kc) + " & 255;\n";
        body += "    ivec3 b = " + color_input((ce >> 8) & 15, kc) + " & 255;\n";
        body += "    ivec3 c = " + color_input((ce >> 4) & 15, kc) + " & 255;\n";
        body += "    ivec3 d = " + color_input(ce & 15, kc) + ";\n";
        if (bias_code != 3) {
            body += "    ivec3 color = " + combine("ivec3", "a", "b", "c", "d", ((ce >> 4) & 15) == 15, bias_code, color_flag, scale_code) + ";\n";
        } else if (scale_code == 3) {
            const std::string op = color_flag ? " == " : " > ";
            body += "    ivec3 color = d + ivec3(a.r" + op + "b.r ? c.r : 0, a.g" + op + "b.g ? c.g : 0, a.b" + op + "b.b ? c.b : 0);\n";
        } else {
            body += "    ivec3 color = d + (" + packed("a", scale_code) + (color_flag ? " == " : " > ") + packed("b", scale_code) + " ? c : ivec3(0));\n";
        }
        body += clamped("color", ((ce >> 19) & 1) != 0);

        const uint32_t alpha_bias = (ae >> 16) & 3;
        const uint32_t alpha_scale = (ae >> 20) & 3;
        const bool alpha_flag = ((ae >> 18) & 1) != 0;
        body += "    int aa = " + alpha_input((ae >> 13) & 7, ka) + " & 255;\n";
        body += "    int ab = " + alpha_input((ae >> 10) & 7, ka) + " & 255;\n";
        body += "    int ac = " + alpha_input((ae >> 7) & 7, ka) + " & 255;\n";
        body += "    int ad = " + alpha_input((ae >> 4) & 7, ka) + ";\n";
        if (alpha_bias != 3) {
            body += "    int alpha = " + combine("int", "aa", "ab", "ac", "ad", ((ae >> 7) & 7) == 7, alpha_bias, alpha_flag, alpha_scale) + ";\n";
        } else {
            const std::string op = alpha_flag ? " == " : " > ";
            const std::string passed = alpha_scale == 3 ? "aa" + op + "ab" : packed("a", alpha_scale) + op + packed("b", alpha_scale);
            body += "    int alpha = ad + (" + passed + " ? ac : 0);\n";
        }
        body += clamped("alpha", ((ae >> 19) & 1) != 0);
        body += "    r" + number((ce >> 22) & 3) + ".rgb = color;\n";
        body += "    r" + number((ae >> 22) & 3) + ".a = alpha;\n";
        body += "    }\n";
    }

    std::string out(generic, helpers);
    out += kHelpers;
    for (int i = 0; i < 4; i++) {
        const std::string n = number(i);
        out += "    ivec4 k" + n + " = quantized(konst[" + n + "]);\n";
        out += "    ivec4 r" + n + " = quantized(initial[" + n + "]);\n";
    }
    out += "    ivec4 c0 = quantized(v_c0);\n    ivec4 c1 = quantized(v_c1);\n    ivec2 tevcoord = ivec2(0);\n    int alphabump = 0;\n";
    for (uint32_t coord = 0; coord < 8; coord++) {
        const std::string n = number(coord);
        if (uses_coordinate[coord] || uses_gradient[coord]) {
            out += "    vec2 p" + n + " = projected(v_uv[" + n + "]);\n";
            out += "    ivec2 b" + n + " = ivec2(p" + n + " * texdims[" + n + "].zw * 128.0);\n";
        }
        if (uses_gradient[coord]) {
            out += "    vec2 gx" + n + " = dFdx(p" + n + ");\n    vec2 gy" + n + " = dFdy(p" + n + ");\n";
        }
    }
    out += body;
    if (count > 0) {
        out += "    ivec4 result = ivec4(r" + number((stage(count - 1)[0] >> 22) & 3) + ".rgb, r" + number((stage(count - 1)[1] >> 22) & 3) + ".a);\n";
    } else {
        out += "    ivec4 result = c0;\n";
    }
    const uint32_t absent = words[1];
    out.append(finish, dither);
    if (!(absent & kNoDither)) {
        out.append(dither, fog);
    }
    if (!(absent & kNoFog)) {
        out.append(fog, test);
    }
    if (!(absent & kNoAlphaTest)) {
        out.append(test, output);
    }
    if (absent & kPlainOutput) {
        out += "    out_blend = vec4(result) / 255.0;\n    out_color = out_blend;\n}\n";
    } else {
        out += output;
    }
    return out;
}

}
