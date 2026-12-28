#pragma once

#include <cstddef>
#include <cstdint>
#include <string>
#include <vector>

// Shaders written for OpenGL, changed so that deko3d's compiler (uam) takes them: it wants the place of every constant,
// texture and value between the stages spelled out, and it knows no constants outside of blocks.

namespace wp::gl_deko {

struct Uniform {
    std::string name;
    uint32_t binding = 0;
    uint32_t offset = 0; // Within the block of this binding.
    uint32_t size = 0;
};

struct Block {
    uint32_t binding = 0;
    uint32_t size = 0;
};

struct Source {
    std::string text;
    std::vector<Uniform> uniforms; // Those set one by one, the way OpenGL does it.
    std::vector<Block> blocks;     // Blocks those live in.
    uint32_t textures = 0;         // A bit for each texture unit the shader reads.
    uint32_t buffers = 0;          // A bit for each uniform buffer of the renderer the shader reads.
    bool rows = false;             // Reads the rows of vertex constants from a buffer.
};

constexpr uint32_t kLooseBinding = 3;    // Uniforms outside of blocks.
constexpr uint32_t kBufferBinding = 4;   // The renderer's uniform buffers 0 and 1.
constexpr uint32_t kUniformBuffers = 2;

Source adapt(bool vertex, const std::string& glsl);
uint64_t source_hash(bool vertex, const std::string& text);

}
