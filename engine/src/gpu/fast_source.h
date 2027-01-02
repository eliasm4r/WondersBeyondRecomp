#pragma once

#include <cstdint>
#include <cstring>
#include <string>
#include <vector>

#include "gx_render_common.h"

// Shaders for the Switch 1, written out for one material and one kind of vertex at a time.
//
// The generic shaders imitate the Wii's whole numbers step by step. The Switch 1's graphics chip (Maxwell) needs three
// instructions for a multiplication of whole numbers and four times as long as for a plain calculation to round or
// convert one, so nearly all of their time went there. These calculate with colors from 0 to 1, where clamping costs
// nothing, and round only where the Wii's rounding decides something: comparisons, values that wrap around, and pictures
// with 6 bits per color. The result can differ from the generic shader's in the last bits of a color.

namespace wp::gx::render {

enum class ShaderDialect { kGles, kDeko };

/// What pixel shaders can read, prepared by the processor. Each shader only takes the rows of four numbers it uses, see
/// FastPixel. The names are those in the shaders' texts, see kPixelRows in fast_source.cpp.
struct FastConstants {
    float konst[4][4];
    float konst_low[4][4];   // The same as the lowest 8 bits, the way the first three inputs of a stage read them.
    float initial[4][4];
    float initial_low[4][4];
    float plain[8][4];       // For each two stages: what turns a coordinate into the texture's own, xy and zw.
    float up[4][4];          // For each two coordinates: to 1/128 texel.
    float down[4][4];        // For each two textures: from 1/128 texel.
    float indirect[6][4];    // Rows of the indirect matrices in 1/128 texel; w: the factor for matrices made of a coordinate.
    float fog[4];            // The distance is x / (y - depth * z), or x * depth; w: where the fog starts.
    float fog_color[4];
    float fog_side[4];       // Fog that grows towards the sides: x and y turn a column into an offset.
    float fog_range[3][4];
    float test[4];           // x and y: limits of the alpha test; z: alpha to write.
};

void fill_fast_constants(FastConstants& fast, const Constants& constants);

/// Everything a pixel shader is made for. `projective`: the coordinates that need a division, a bit for each.
struct FastPixelKey {
    uint32_t count = 0;
    uint32_t words[kVariantHeader + kMaxStages * 5];

    bool operator==(const FastPixelKey& other) const { return count == other.count && std::memcmp(words, other.words, count * sizeof words[0]) == 0; }
    std::string text() const { return std::string(reinterpret_cast<const char*>(words), count * sizeof words[0]); }
};
FastPixelKey fast_pixel_words(const Constants& constants, bool early_depth, uint32_t projective);
std::string fast_pixel_key(const Constants& constants, bool early_depth, uint32_t projective);
struct FastPixel {
    std::string source;
    std::vector<uint8_t> rows; // The row of FastConstants for each row of the shader's own constants.
};
FastPixel fast_pixel_source(const std::string& key, ShaderDialect dialect);
/// Coordinates the pixel shader of this key takes; the vertex shader has to hand over as many.
uint32_t fast_pixel_inputs(const std::string& key);
/// Whether the pixel shader has one output instead of two. Blending must not ask for the second one then.
bool fast_single_output(const Constants& constants);

/// Everything a vertex shader is made for.
struct FastVertexKey {
    uint32_t words[5] = {};
    bool operator==(const FastVertexKey& other) const = default;
};

struct FastVertexKeyHash {
    size_t operator()(const FastVertexKey& key) const;
};

/// `minus_one`: the graphics library wants depths from -1 to 1 and not from 0.
FastVertexKey fast_vertex_key(const VertexRun& run, uint32_t outputs, bool minus_one);
/// For vertices the processor has placed already.
FastVertexKey fast_screen_key(uint32_t outputs, bool minus_one);
uint32_t fast_vertex_outputs(const FastVertexKey& key);
std::string fast_vertex_source(const FastVertexKey& key, ShaderDialect dialect);
/// The coordinates of a run whose third part is not always 1.
uint32_t projective_inputs(const VertexRun& run);

/// Puts what the vertex shader of this key reads into rows and returns how many it used.
constexpr uint32_t kFastRunRows = 5 + 6 * 8 + 7 + 4 * 8;
uint32_t pack_fast_run(float (*rows)[4], const VertexRun& run, const FastVertexKey& key);

/// The matrices of runs whose vertices choose their own: 66 rows of the Wii's, then the normals one to a row.
constexpr uint32_t kFastPaletteRows = 66 + 34;
void fill_fast_palette(float (*rows)[4], const void* matrices, const void* normals);

}
