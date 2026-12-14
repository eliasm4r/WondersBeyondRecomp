#pragma once

#include <cstddef>
#include <cstdint>
#include <filesystem>
#include <string>
#include <unordered_map>
#include <unordered_set>
#include <vector>

namespace wp::gx::disc_textures {

size_t export_flat(const std::filesystem::path& files, const std::filesystem::path& folder);
struct Picture {
    std::vector<uint32_t> pixels;
    uint32_t width = 0;
    uint32_t height = 0;
};

std::unordered_map<std::string, Picture> find(const std::filesystem::path& file, const std::unordered_set<std::string>& wanted);
bool unpack_lz11(const std::vector<uint8_t>& in, std::vector<uint8_t>& out);

}
