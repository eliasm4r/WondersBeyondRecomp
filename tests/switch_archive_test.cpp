// The native unpacker (game/archive.cpp) must leave the same bytes, the same state and the same answer as the translated
// one, whatever pieces a file comes in. Links with the PC build of the game, where the translated function is
// f_802c0ae0_translated (or f_802c0ae0 when native_functions.csv does not name it). Arguments: the packed files to try.
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <random>
#include <vector>

#include "archive.h"
#include "wp/cpu.h"
#include "wp/memory.h"
#include "wp/threads.h"

#ifndef TRANSLATED
#define TRANSLATED f_802c0ae0_translated
#endif
void TRANSLATED(wp::Cpu& c);

using namespace wp;

namespace {

constexpr uint32_t kState[2] = {0x80700000, 0x80700100}, kOutput[2] = {0x90100000, 0x92100000}, kSource = 0x80800000, kStack = 0x80600000;
constexpr uint32_t kReach = 0x1000, kMostOutput = 0x1F00000;
uint64_t g_native = 0, g_left = 0, g_bad = 0;

// The same file through both, each with a state and an output of its own.
void compare(const char* what, const std::vector<uint8_t>& file, uint32_t most, std::mt19937& random, uint32_t largest) {
    for (int side = 0; side < 2; side++) {
        std::memset(host(kState[side]), 0, 0x20);
        wr32(kState[side], kOutput[side]);
        wr32(kState[side] + 8, most);
        host(kState[side])[0x10] = 3;
        host(kState[side])[0x13] = 8;
    }
    if (file.size() < 8 || (file[1] | file[2] << 8 | file[3] << 16) > static_cast<int>(kMostOutput)) return;
    uint32_t written = 0;
    for (size_t at = 0; at < file.size();) {
        uint32_t size = static_cast<uint32_t>(std::min<size_t>(file.size() - at, 1 + random() % largest));
        if (at == 0) size = static_cast<uint32_t>(std::min<size_t>(file.size(), std::max(size, 8u)));
        std::memcpy(host(kSource), file.data() + at, size);
        Cpu c{};
        c.r[1] = kStack; c.r[3] = kState[0]; c.r[4] = kSource; c.r[5] = size;
        Cpu d = c;
        d.r[3] = kState[1];
        TRANSLATED(c);
        if (game::unpack_piece(d)) {
            g_native++;
        } else {
            g_left++;
            d.r[3] = kState[1];
            TRANSLATED(d);
        }
        uint32_t now = rd32(kState[0]) - kOutput[0];
        bool same = c.r[3] == d.r[3] && now == rd32(kState[1]) - kOutput[1] && std::memcmp(host(kState[0]) + 4, host(kState[1]) + 4, 0x14) == 0 &&
                    std::memcmp(host(kOutput[0]) + written, host(kOutput[1]) + written, now - written + 16) == 0;
        if (!same) {
            if (g_bad++ < 10) std::printf("%s: differs at byte %zu, answers %08x %08x\n", what, at, c.r[3], d.r[3]);
            std::memcpy(host(kOutput[1]) - kReach, host(kOutput[0]) - kReach, now + 2 * kReach);
            return;
        }
        written = now;
        at += size;
        if (static_cast<int32_t>(c.r[3]) <= 0) return;
    }
}

}

int main(int argc, char** argv) {
    g_memory = static_cast<uint8_t*>(std::calloc(kMemorySize, 1));
    g_poll_counter = 0xFFFFFFFF;
    std::mt19937 random(7);
    for (int i = 1; i < argc; i++) {
        std::FILE* handle = std::fopen(argv[i], "rb");
        if (!handle) continue;
        std::vector<uint8_t> file(12u << 20);
        file.resize(std::fread(file.data(), 1, file.size(), handle));
        std::fclose(handle);
        if (file.size() < 16) continue;
        compare(argv[i], file, 0, random, 61440 * 2);
        if (file.size() < (1u << 20)) compare(argv[i], file, 0, random, 40);
        compare(argv[i], file, 1 + random() % 100000, random, 3000);
        for (int damaged = 0; damaged < 3; damaged++) {
            std::vector<uint8_t> broken(file.begin(), file.begin() + static_cast<long>(std::min<size_t>(file.size(), 200000)));
            for (int n = 0; n < 20; n++) broken[8 + random() % (broken.size() - 8)] = static_cast<uint8_t>(random());
            compare("damaged", broken, damaged == 2 ? 50000 : 0, random, 5000);
        }
    }
    for (int run = 0; run < 3000; run++) {
        std::vector<uint8_t> file(16 + random() % 3000);
        for (uint8_t& byte : file) byte = static_cast<uint8_t>(random());
        file[0] = run % 10 == 0 ? static_cast<uint8_t>(random()) : 0x10 + (run & 1);
        file[3] = run % 7 == 0 ? static_cast<uint8_t>(random() & 7) : 0;
        compare("random", file, run % 3 == 0 ? random() % 5000 : 0, random, 1 + random() % 500);
    }
    std::printf("%llu pieces compared, %llu left to the translated function, %llu differences\n", static_cast<unsigned long long>(g_native),
                static_cast<unsigned long long>(g_left), static_cast<unsigned long long>(g_bad));
    std::fflush(stdout);
    std::_Exit(g_bad ? 1 : 0);
}
