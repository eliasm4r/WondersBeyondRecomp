#pragma once

#include <algorithm>
#include <cstdint>
#include <cstdlib>
#include <iterator>

#include "gx_effects_textures.h"
#include "wp/custom_textures.h"

namespace wp::gx::render {

/// The constants of the effect shaders.
struct EffectsCamera {
    float lens[4] = {};
    float screen[4] = {};
    float range[4] = {};
    float size[4] = {};
    float sun[4] = {};
    float switches[4] = {};
    float world_from_eye[4][4] = {};
    float sun_from_world[2][4][4] = {};
    float eye_place[4] = {};
    float ground[4] = {};
    float relief[4] = {};
    uint32_t parts[4] = {~0u, 0, 0, 0};
    float hour[4] = {};
    float weather[4] = {};
    float star[4] = {};
};

/// How the better graphics treat what a batch draws.
struct Surface {
    bool water = false;
    bool falls = false;
    bool leaves = false;
    bool casts = false;
    bool solid = false;
    bool decal = false;
    bool sky = false;

    bool operator==(const Surface&) const = default;
};

/// The other pictures that a batch is drawn into again.
enum ExtraPass { kNoExtra, kExtraWater, kExtraFalls, kExtraFallsDepth, kExtraLeaves, kExtraSunNear, kExtraSunFar, kExtraGround, kExtraRelief, kExtraPasses, kExtraMotion };

inline TextureKind kind_of(const custom_textures::TextureName& name) {
    uint64_t hash = std::strtoull(name.texture.c_str(), nullptr, 16);
    auto holds = [hash](const auto& hashes) { return std::find(std::begin(hashes), std::end(hashes), hash) != std::end(hashes); };
    return holds(kFallsTextures) ? kFallsTexture : holds(kLeafTextures) ? kLeafTexture : kPlainTexture;
}

}
