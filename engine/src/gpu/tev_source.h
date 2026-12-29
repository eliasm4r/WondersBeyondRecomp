#pragma once

#include <cstdint>
#include <string>

#include "gx_render_common.h"

namespace wp::gx::render {

// Steps of the generic shader this draw does not need, added to the second word of its variant key.
constexpr uint32_t kNoFog = 2;
constexpr uint32_t kNoDither = 4;
constexpr uint32_t kNoAlphaTest = 8;
constexpr uint32_t kPlainOutput = 16;
uint32_t absent_steps(const Constants& constants);

// The TEV fragment shader for one variant key, written out as straight-line code: no loop over the stages, no indexed
// arrays, only the textures and coordinates in use. `generic` is the generic shader, whose declarations and last steps
// (alpha test, fog, output) are kept. `words` is the variant key (see variant_key). Returns an empty string when the
// generic shader no longer has the expected parts.
std::string straight_tev_fragment(const char* generic, const uint32_t* words);

}
