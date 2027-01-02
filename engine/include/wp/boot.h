#pragma once

#include <cstdint>
#include <string>

namespace wp {

bool init_boot_memory(const std::string& extracted_directory);
constexpr uint32_t kHostBlockSize = 0x4000;
uint32_t host_block();

}
