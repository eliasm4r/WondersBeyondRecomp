#pragma once

#include <cstdint>

namespace wp::gx::render {

// What a texture shows, by the hash of its pixels (the one in the names of custom textures).
enum TextureKind : uint8_t { kPlainTexture = 0, kFallsTexture = 1, kLeafTexture = 2 };

/// Falling water and the foam at its foot.
constexpr uint64_t kFallsTextures[] = {
    0x032291aa1fc94825, 0x0a029aa6c59f9fbd, 0x0a3143cb0e676dab, 0x12e65ffc513ba15a, 0x13d90818f61dbc99, 0x2354a4cf48b6fcd7,
    0x2aff3c021fdf1f8a, 0x2d6bf518a8916bdf, 0x2de24d496c0d2361, 0x436f11ac4a9c59d0, 0x57e8e896f5b49a21, 0x634672aae409bc3e,
    0x669c17eac1137618, 0x674615ffc4ca4140, 0x837c48c4806ac37e, 0x8699432b960abee6, 0x90377838b0045a18, 0xcb95ba26f5d8a965,
    0xdb6e7ba717b9f88e, 0xde06263a29965a1b, 0xede792e17d5839a3, 0xf4005cdb4d6d3b2c, 0xfbe36a198eb4fd3f, 0xff1503db7e847201, 0xd073372aec699fd9};

/// Crowns of trees, bushes and climbing plants.
constexpr uint64_t kLeafTextures[] = {
    0x00578ffb8095f9c7, 0x03e0447a4f28fb99, 0x1003a5c9c4f599dc, 0x111416d3ca8e1b8d, 0x25cfd9c762a9af46, 0x28dcadfe9b67d1fe,
    0x3b6fdb209c568f9e, 0x3cc48f8c67c19238, 0x45dcc65a643568fa, 0x4d6472e65c1ad34c, 0x54a7c8645a858e53, 0x5629d427439e46e5,
    0x581ade51d084ed40, 0x588a32b93ceb01e2, 0x5dee6faa79c10caf, 0x7693677134563914, 0x7a3575c588e6b499, 0x7ad2cea354cf97a1,
    0x7e9c35ce2df4602c, 0x819e326b8c9b9a69, 0x849714e1d1c3e706, 0x892579d0e375e69e, 0x956a103001f49826, 0x9734c968cfa97fa1,
    0xa3a085a0a5d914eb, 0xa594682fb589be18, 0xa6a4ab28d2fb04fe, 0xa8659139c82373ba, 0xb01430cb6233106f, 0xb7225a84327364c5,
    0xbb96af9f95c797ec, 0xbcd0549d8c6b600e, 0xbcd476c232c37b4e, 0xbf70695557b74ce7, 0xcd7be4e8322554ad, 0xcfeadd8bac0df238,
    0xd551af75dffe0132, 0xf2e442fde2dccc21, 0xf3c255bda2939b2b, 0xfd11ac2ec651f5b7};

}
