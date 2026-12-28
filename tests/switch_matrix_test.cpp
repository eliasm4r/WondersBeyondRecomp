// The native matrix functions (game/matrix.cpp) must leave guest memory and send to the graphics pipe exactly what the
// translated functions do. matrix_translated.inc holds those functions, taken from the generated code. Which "not a number"
// comes out of a calculation may differ on a PC.
//   python3 tests/switch_matrix_functions.py build/pokepark2/generated/dol > OUT/matrix_translated.inc
//   g++ -std=c++20 -O2 -mfma -ffp-contract=off -DWP_FAST_GUEST -Iengine/include -Igame -Igame/eur -IOUT tests/switch_matrix_test.cpp game/matrix.cpp
#include <cmath>
#include <cstdio>
#include <cstring>
#include <random>
#include <vector>

#include "matrix.h"
#include "wp/cpu.h"
#include "wp/gx.h"
#include "wp/threads.h"

#undef WP_ENTER
#define WP_ENTER(...)

namespace {
std::vector<uint8_t> g_sent;
void send(const void* data, size_t count) { g_sent.insert(g_sent.end(), static_cast<const uint8_t*>(data), static_cast<const uint8_t*>(data) + count); }
}

namespace wp {
uint8_t* g_block = static_cast<uint8_t*>(std::calloc(1, kMemorySize));
#undef g_memory
uint8_t* const g_memory = g_block;
bool g_hardware_fma = true;
double hardware_fma(double a, double b, double c) { return __builtin_fma(a, b, c); }
uint32_t g_resume_address = 0, g_taken_resume_address = 0, g_poll_counter = 0;
void poll_interrupts(Cpu&) {}
namespace gx {
void push8(uint8_t v) { send(&v, 1); }
void push16(uint16_t v) { v = __builtin_bswap16(v); send(&v, 2); }
void push32(uint32_t v) { v = __builtin_bswap32(v); send(&v, 4); }
void push_bytes(const uint8_t* data, size_t count) { if (count > kMostPushedBytes) std::abort(); send(data, count); }
}
namespace mmio {
uint16_t read16(uint32_t) { std::abort(); }
uint32_t read32(uint32_t a) { uint32_t v; std::memcpy(&v, host(a), 4); return __builtin_bswap32(v); }
void write8(uint32_t a, uint8_t v) { if (a != kFifoAddress) std::abort(); gx::push8(v); }
void write16(uint32_t, uint16_t) { std::abort(); }
void write32(uint32_t a, uint32_t v) { if (a == kFifoAddress) { gx::push32(v); return; } v = __builtin_bswap32(v); std::memcpy(host(a), &v, 4); }
void write64(uint32_t, uint64_t) { std::abort(); }
}
}

#include "matrix_translated.inc"

using namespace wp;

namespace {

struct Case { const char* name; void (*translated)(Cpu&); bool (*native)(Cpu&); int kind; };
const Case kCases[] = {
    {"copy", f_802a2300, game::matrix_copy, 0},          {"concat", f_802a2340, game::matrix_concat, 1},
    {"concat_array", f_802a2410, game::matrix_concat_array, 2}, {"identity", f_802a22d0, game::matrix_identity, 3},
    {"transform_point", f_802a2e90, game::matrix_transform_point, 1}, {"to_rotation", f_8027d3a0, game::matrix_to_rotation, 0},
    {"move_by", f_8027d640, game::matrix_move_by, 1},    {"scale_by", f_8027d5e0, game::matrix_scale_by, 1},
    {"send_position", f_802ab300, game::send_position_matrix, 4}, {"send_light", f_802a86d0, game::send_light, 5}};

constexpr uint32_t kRam = 0x80400000, kSmall = 0x80700000, kToc = 0x80600000, kLight = 0x80650000, kStack = 0x80300000, kArea = 0x2000;

std::mt19937_64 g_random(7);

float some_float(int kind) {
    uint32_t bits = static_cast<uint32_t>(g_random());
    std::uniform_real_distribution<float> usual(-100.f, 100.f);
    static const float special[] = {0.f, -0.f, 1.f, -1.f, INFINITY, -INFINITY, 1e-42f, -3e-39f, 3e38f, -2.5e38f, 1.17549435e-38f};
    if (kind == 0 || g_random() % 12) { if (kind != 1) return usual(g_random); }
    else return special[g_random() % std::size(special)];
    float value;
    std::memcpy(&value, &bits, 4);
    return std::isnan(value) ? 1.5f : value; // A signalling one may come out quiet when it is only copied.
}

bool same(const uint8_t* a, const uint8_t* b, size_t size, size_t& where) {
    if (std::memcmp(a, b, size) == 0) return true;
    for (size_t i = 0; i + 4 <= size; i += 4) {
        uint32_t x, y;
        std::memcpy(&x, a + i, 4); std::memcpy(&y, b + i, 4);
        if (x == y) continue;
        x = __builtin_bswap32(x); y = __builtin_bswap32(y);
        float p, q; std::memcpy(&p, &x, 4); std::memcpy(&q, &y, 4);
        if (std::isnan(p) && std::isnan(q)) continue;
        where = i;
        return false;
    }
    return true;
}

}

int main(int argc, char** argv) {
    long rounds = argc > 1 ? std::atol(argv[1]) : 300000;
    uint8_t* areas[3] = {host(kRam), host(kLockedCacheBase), host(kLight)};
    std::vector<uint8_t> before[3], after[3];
    for (const Case& test : kCases) {
        long equal = 0, left = 0;
        for (long round = 0; round < rounds; round++) {
            int kind = static_cast<int>(round % 3);
            for (int a = 0; a < 2; a++) for (uint32_t i = 0; i < kArea; i += 4) if (round % 16 == 0 || g_random() % 8 == 0) wrf32((a ? kLockedCacheBase : kRam) + i, some_float(kind));
            wrf32(0x804b0768, 0.f); wrf32(0x804b076c, 1.f);
            wrf32(kSmall + 0xffffc308u, 0.f); wrf32(kSmall + 0xffffc30cu, 1.f);
            wrf32(kToc + 0xffffac1cu, 0.f); wrf32(kToc + 0xffffac18u, 1.f); wr32(kToc + 0xffffac78u, kLight);
            auto place = [&] { return (g_random() % 2 ? kRam : kLockedCacheBase) + static_cast<uint32_t>(g_random() % (g_random() % 4 ? 0x600 : 0x40)) * 4; };
            Cpu c{};
            for (int i = 14; i < 32; i++) { c.r[i] = static_cast<uint32_t>(g_random()); c.f[i] = some_float(0); c.ps1[i] = some_float(0); }
            c.r[1] = kStack; c.r[2] = kToc; c.r[13] = kSmall; c.lr = 0x80001234;
            for (int i = 3; i < 6; i++) c.r[i] = place();
            if (g_random() % 4 == 0) c.r[5] = c.r[3 + g_random() % 2];
            if (g_random() % 8 == 0) c.r[4] = c.r[3];
            if (test.kind == 2) c.r[6] = 2 + static_cast<uint32_t>(g_random() % 12);
            if (test.kind == 4) { c.r[4] = static_cast<uint32_t>(g_random() % 200); c.r[5] = static_cast<uint32_t>(g_random() % 3); }
            if (test.kind == 5) c.r[4] = 1u << (g_random() % 8);
            Cpu d = c;
            for (int a = 0; a < 3; a++) before[a].assign(areas[a], areas[a] + (a == 2 ? 16 : kArea));
            g_sent.clear();
            test.translated(c);
            std::vector<uint8_t> sent = g_sent;
            for (int a = 0; a < 3; a++) { after[a].assign(areas[a], areas[a] + before[a].size()); std::memcpy(areas[a], before[a].data(), before[a].size()); }
            g_sent.clear();
            bool done = test.native(d);
            size_t where = 0;
            if (!done) {
                left++;
                for (int a = 0; a < 3; a++) if (std::memcmp(areas[a], before[a].data(), before[a].size()) != 0) { std::printf("%s changed memory and then refused\n", test.name); return 1; }
                if (!g_sent.empty()) return 1;
                for (int a = 0; a < 3; a++) std::memcpy(areas[a], after[a].data(), after[a].size());
                continue;
            }
            for (int a = 0; a < 3; a++) if (!same(after[a].data(), areas[a], after[a].size(), where)) {
                uint32_t x = 0, y = 0; std::memcpy(&x, after[a].data() + where, 4); std::memcpy(&y, areas[a] + where, 4);
                std::printf("%s round %ld: area %d differs at %zx: %08x, native %08x (r3 %08x r4 %08x r5 %08x r6 %u)\n", test.name, round, a, where, __builtin_bswap32(x), __builtin_bswap32(y), d.r[3], d.r[4], d.r[5], d.r[6]);
                return 1;
            }
            if (sent != g_sent) { std::printf("%s round %ld: sends something else\n", test.name, round); return 1; }
            // The original concat only saves the first half of the three registers it borrows.
            for (int i : {1, 2, 13, 14, 15, 16, 17, 18, 19, 20, 21, 22, 23, 24, 25, 26, 27, 28, 29, 30, 31}) if (c.r[i] != d.r[i] || (i > 13 && (c.f[i] != d.f[i] || (c.ps1[i] != d.ps1[i] && !(test.native == game::matrix_concat && (i == 14 || i == 15 || i == 31)))))) { std::printf("%s: register %d differs\n", test.name, i); return 1; }
            if (c.lr != d.lr) return 1;
            equal++;
        }
        std::printf("%-16s %ld calls the same, %ld left to the translated function\n", test.name, equal, left);
    }
}
