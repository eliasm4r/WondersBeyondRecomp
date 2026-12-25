#pragma once

#include <algorithm>
#include <cstddef>
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <vector>

// File reads and writes whose buffer is guest memory.
//
// The Switch takes the pages of a read buffer away from the whole program until the file system has filled them, and
// makes the pages of a write buffer read-only. The console the game was written for does neither, and other threads
// may look at that memory meanwhile, which ends the program. So on the Switch the file system only sees a private
// buffer.
namespace wp::guest_file {

constexpr size_t kChunk = 512 << 10;

inline size_t read(std::FILE* file, uint8_t* guest, size_t size) {
#ifdef __SWITCH__
    thread_local std::vector<uint8_t> buffer;
    size_t done = 0;
    while (done < size) {
        size_t wanted = std::min(size - done, kChunk);
        if (buffer.size() < wanted) {
            buffer.resize(wanted);
        }
        size_t got = std::fread(buffer.data(), 1, wanted, file);
        std::memcpy(guest + done, buffer.data(), got);
        done += got;
        if (got != wanted) {
            break;
        }
    }
    return done;
#else
    return std::fread(guest, 1, size, file);
#endif
}

inline size_t write(std::FILE* file, const uint8_t* guest, size_t size) {
#ifdef __SWITCH__
    std::vector<uint8_t> buffer(std::min(size, kChunk));
    size_t done = 0;
    while (done < size) {
        size_t wanted = std::min(size - done, kChunk);
        std::memcpy(buffer.data(), guest + done, wanted);
        size_t put = std::fwrite(buffer.data(), 1, wanted, file);
        done += put;
        if (put != wanted) {
            break;
        }
    }
    return done;
#else
    return std::fwrite(guest, 1, size, file);
#endif
}

}
