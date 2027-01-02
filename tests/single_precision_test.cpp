// The *_single operations of wp/cpu.h must give the same bits as the general ones for single precision inputs. Results too
// small for a normal number may differ in the last bit: only the new ones round those once, as the console does.
// g++ -std=c++20 -O2 -mfma -ffp-contract=off -DWP_TEST_FUSED -Iengine/include tests/single_precision_test.cpp -o single && ./single
#include <cmath>
#include <cstdio>
#include <cstring>
#include <random>

#include "wp/cpu.h"

namespace wp {
uint8_t* g_memory = nullptr;
bool g_hardware_fma = true;
double hardware_fma(double a, double b, double c) { return __builtin_fma(a, b, c); }

namespace mmio {
uint16_t read16(uint32_t) { return 0; }
uint32_t read32(uint32_t) { return 0; }
void write8(uint32_t, uint8_t) {}
void write16(uint32_t, uint16_t) {}
void write32(uint32_t, uint32_t) {}
void write64(uint32_t, uint64_t) {}
}
}

using namespace wp;

std::mt19937_64 g_random(12345);

float value() {
    uint32_t bits = static_cast<uint32_t>(g_random());
    switch (g_random() % 8) {
    case 0: break;                                                          // anything
    case 1: bits = (bits & 0x807FFFFF) | ((100 + g_random() % 56) << 23); break;
    case 2: bits &= 0xFFF00000; break;                                      // short mantissas: exact ties
    case 3: bits = (bits & 0x80000000) | (g_random() % 4 ? 0 : 0x7F800000); break;
    case 4: bits = (bits & 0x80000003) | 0x3F800000; break;                 // close to 1
    case 5: bits = (bits & 0x807FFFFF) | ((g_random() % 30) << 23); break;  // tiny
    default: bits = (bits & 0x807FF000) | ((120 + g_random() % 14) << 23);
    }
    float out;
    std::memcpy(&out, &bits, 4);
    return out;
}

uint64_t g_checked, g_tiny, g_wrong;

void compare(const char* name, double before, double after) {
    g_checked++;
    if (fpr_bits(before) == fpr_bits(after) || (std::isnan(before) && std::isnan(after))) return;
    if (std::fabs(before) < 1.1754943508222875e-38 * 1.0000001 && std::fabs(before - after) <= 1.5e-45) { g_tiny++; return; }
    if (g_wrong++ < 10) std::printf("%s: %a before, %a after\n", name, before, after);
}

int main() {
    for (long i = 0; i < 40000000; i++) {
        Cpu a{};
        for (int n = 0; n < 4; n++) { a.f[n] = value(); a.ps1[n] = value(); }
        Cpu b = a;
        const char* name = "";
        switch (i % 12) {
        case 0: name = "add"; ps_add(a, 0, 1, 2); ps_add_single(b, 0, 1, 2); break;
        case 1: name = "sub"; ps_sub(a, 0, 1, 2); ps_sub_single(b, 0, 1, 2); break;
        case 2: name = "mul"; ps_mul(a, 0, 1, 2); ps_mul_single(b, 0, 1, 2); break;
        case 3: name = "muls0"; ps_muls0(a, 2, 1, 2); ps_muls0_single(b, 2, 1, 2); break;
        case 4: name = "muls1"; ps_muls1(a, 2, 1, 2); ps_muls1_single(b, 2, 1, 2); break;
        case 5: name = "madds0"; ps_madds0(a, 2, 1, 2, 3); ps_madds0_single(b, 2, 1, 2, 3); break;
        case 6: name = "madds1"; ps_madds1(a, 3, 1, 2, 3); ps_madds1_single(b, 3, 1, 2, 3); break;
        case 7: name = "madd"; ps_madd(a, 3, 1, 2, 3, 1.0, 1.0); ps_madd_single(b, 3, 1, 2, 3, 1.0, 1.0); break;
        case 8: name = "msub"; ps_madd(a, 3, 1, 2, 3, 1.0, -1.0); ps_madd_single(b, 3, 1, 2, 3, 1.0, -1.0); break;
        case 9: name = "nmsub"; ps_madd(a, 3, 1, 2, 3, -1.0, 1.0); ps_madd_single(b, 3, 1, 2, 3, -1.0, 1.0); break;
        case 10: name = "nmadd"; ps_madd(a, 3, 1, 2, 3, -1.0, -1.0); ps_madd_single(b, 3, 1, 2, 3, -1.0, -1.0); break;
        default:
            name = "scalar";
            a.f[0] = round_single(-madd_single(a.f[1], a.f[2], -a.f[3]));
            b.f[0] = static_cast<double>(-madd_float(static_cast<float>(b.f[1]), static_cast<float>(b.f[2]), -static_cast<float>(b.f[3])));
        }
        for (int n = 0; n < 4; n++) { compare(name, a.f[n], b.f[n]); compare(name, a.ps1[n], b.ps1[n]); }
    }
    std::printf("%llu values compared, %llu differ, %llu below the normal range differ in the last bit\n", (unsigned long long)g_checked, (unsigned long long)g_wrong, (unsigned long long)g_tiny);
    return g_wrong != 0;
}
