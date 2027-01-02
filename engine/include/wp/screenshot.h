#pragma once

#include <cstddef>
#include <cstdint>
#include <ctime>
#include <string>
#include <vector>

namespace wp::screenshot {

constexpr const char* kFolder = "screenshots";
constexpr const char* kPhotoFolder = "photos";
constexpr const char* kPhotoIndex = "game/photos.txt";
constexpr uint32_t kPhotoWidth = 640;
constexpr uint32_t kPhotoHeight = 350;

constexpr uint32_t kRecentWidth = 1400;
constexpr size_t kRecentImages = 360;
constexpr uint64_t kRecentBytes = 1024ull << 20;

std::string file_name(const char* prefix, const std::tm& time, int attempt);
// The game draws every shape in the same picture; a saved one is stretched to the shape it has on the screen.
void to_shape(std::vector<uint32_t>& pixels, uint32_t& width, uint32_t height, double aspect);
uint32_t recent_level(uint32_t width);
size_t recent_count(uint32_t width, uint32_t height);
std::string recent_folder(const char* prefix, const std::tm& time);
std::string recent_name(size_t index, bool between);
void photo_taken(std::vector<uint32_t> pixels, uint32_t width, uint32_t height);
bool photo_pending();
std::string photo_stored();
std::vector<uint8_t> photo_signature(const uint32_t* pixels, uint32_t width, uint32_t height, bool red_low);
std::string photo_matching(const std::vector<uint8_t>& signature);

}
