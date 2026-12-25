#include "archive.h"

#include <chrono>
#include <cstdint>
#include <cstring>

#include "attractions.h"
#include "wp/disc.h"
#include "wp/memory.h"
#include "wp/threads.h"

void f_80015de0_translated(wp::Cpu& c);

namespace wp::game {

namespace {

// How far the unpacking of a file has got, as the game keeps it.
constexpr uint32_t kOutput = 0x00;      // where the next byte goes
constexpr uint32_t kRemaining = 0x04;   // bytes still to come
constexpr uint32_t kMost = 0x08;        // bytes wanted at most, 0 for all
constexpr uint32_t kLength = 0x0C;      // length of the repeat being read
constexpr uint32_t kLengthStep = 0x10;  // bytes of that length still to be read
constexpr uint32_t kFlags = 0x11;       // literal or repeat, highest bit first
constexpr uint32_t kFlagsLeft = 0x12;
constexpr uint32_t kHeaderLeft = 0x13;
constexpr uint32_t kLongForm = 0x14;    // repeats have a length of up to three bytes
constexpr uint32_t kStateSize = 0x18;

constexpr uint32_t kWrongFormat = 0xFFFFFFFF;
constexpr uint32_t kTooMuchLeft = 0xFFFFFFFD;
constexpr uint32_t kTooLong = 0xFFFFFFFC;

uint8_t* main_memory(uint32_t address, uint64_t size) {
    return address >= 0x80000000u && static_cast<uint64_t>(address - 0x80000000u) + size <= kPhysicalSize ? g_memory + (address & kAddressMask) : nullptr;
}

bool apart(const uint8_t* a, uint64_t a_size, const uint8_t* b, uint64_t b_size) {
    return a + a_size <= b || b + b_size <= a;
}

struct Unpacker {
    uint8_t* output = nullptr;
    uint32_t written = 0;
    uint32_t remaining = 0;
    uint32_t most = 0;
    uint32_t length = 0;
    uint32_t step = 0;
    uint32_t flags = 0;
    uint32_t flags_left = 0;
    uint32_t header_left = 0;
    uint32_t long_form = 0;

    uint32_t run(const uint8_t* source, uint32_t size);
};

// Bytes the length still needs, one at a time: a piece can end between any two of them. False when this one did.
inline bool read_length(Unpacker& u, const uint8_t*& source, uint32_t& size) {
    while (u.step != 0) {
        u.step--;
        if (u.long_form == 0) {
            u.length = *source++ + 0x30u;
            u.step = 0;
        } else if (u.step == 2) {
            uint32_t byte = *source++;
            if (byte >> 4 == 1) {
                u.length = ((byte << 16) & 0xF0000u) + 0x1110u;
            } else if (byte >> 4 == 0) {
                u.length = ((byte << 8) & 0xF00u) + 0x110u;
                u.step = 1;
            } else {
                u.length = byte + 0x10u;
                u.step = 0;
            }
        } else if (u.step == 1) {
            u.length += static_cast<uint32_t>(*source++) << 8;
        } else if (u.step == 0) {
            u.length += *source++;
        }
        if (--size == 0) {
            return false;
        }
    }
    return true;
}

uint32_t Unpacker::run(const uint8_t* source, uint32_t size) {
    if (header_left != 0) {
        if (header_left == 8) {
            if ((source[0] & 0xF0) != 0x10) {
                return kWrongFormat;
            }
            long_form = source[0] & 0xF;
            if (long_form > 1) {
                return kWrongFormat;
            }
        }
        while (header_left != 0) {
            header_left--;
            if (header_left <= 3) {
                remaining |= static_cast<uint32_t>(*source) << ((3 - header_left) * 8);
            } else if (header_left <= 6) {
                remaining |= static_cast<uint32_t>(*source) << ((6 - header_left) * 8);
            }
            source++;
            size--;
            if (header_left == 4 && static_cast<int32_t>(remaining) > 0) {
                header_left = 0;
            }
            if (size == 0 && header_left != 0) {
                return kWrongFormat;
            }
        }
        if (static_cast<int32_t>(most) > 0 && static_cast<int32_t>(most) < static_cast<int32_t>(remaining)) {
            remaining = most;
        }
        if (size == 0) {
            return remaining;
        }
    }
    while (static_cast<int32_t>(remaining) > 0) {
        if (flags_left == 0) {
            if (size == 0) {
                return remaining;
            }
            flags = *source++;
            size--;
            flags_left = 8;
        }
        if (size == 0) {
            return remaining;
        }
        if ((flags & 0x80) == 0) {
            output[written++] = *source++;
            size--;
            remaining--;
        } else {
            if (!read_length(*this, source, size)) {
                return remaining;
            }
            size--;
            uint32_t back = (((length << 8) & 0xF00u) | *source++) + 1;
            length >>= 4;
            step = 3;
            if (length > remaining) {
                if (most == 0) {
                    return kTooLong;
                }
                length = remaining;
            }
            uint8_t* to = output + written;
            const uint8_t* from = to - back;
            uint32_t left = length;
            if (back >= 8) {
                for (; left >= 8; left -= 8, to += 8, from += 8) {
                    std::memcpy(to, from, 8);
                }
            }
            for (; left != 0; left--) {
                *to++ = *from++;
            }
            written += length;
            remaining -= length;
            length = 0;
        }
        if (remaining == 0) {
            break;
        }
        flags = (flags << 1) & 0xFE;
        flags_left--;
    }
    return most == 0 && size > 0x20 ? kTooMuchLeft : 0;
}

}

bool unpack_piece(Cpu& c) {
    uint32_t state = c.r[3];
    uint32_t size = c.r[5];
    if (g_resume_address != 0 || size == 0 || size > 0x100000u) {
        return false;
    }
    uint8_t* place = main_memory(state, kStateSize);
    const uint8_t* source = main_memory(c.r[4], size);
    if (!place || !source) {
        return false;
    }
    Unpacker u;
    uint32_t output = rd32(state + kOutput);
    u.remaining = rd32(state + kRemaining);
    u.most = rd32(state + kMost);
    u.length = rd32(state + kLength);
    u.step = place[kLengthStep];
    u.flags = place[kFlags];
    u.flags_left = place[kFlagsLeft];
    u.header_left = place[kHeaderLeft];
    u.long_form = place[kLongForm];
    // At the start of a file the length is not known yet, so there is only a bound: what this many bytes can turn into.
    // Repeats reach up to 4096 bytes back.
    constexpr uint32_t kReach = 0x1000;
    if (u.header_left > 8 || u.step > 3 || u.length > 0x200000u) {
        return false;
    }
    uint32_t most_written = u.remaining;
    if (u.header_left != 0) {
        const uint8_t* length = source + 1;
        if (u.header_left != 8 || size < 8 || u.remaining != 0) {
            return false;
        }
        most_written = length[0] | static_cast<uint32_t>(length[1]) << 8 | static_cast<uint32_t>(length[2]) << 16;
        if (most_written == 0) {
            return false;
        }
    }
    if (most_written > 0x4000000u) {
        return false;
    }
    uint8_t* window = main_memory(output - kReach, static_cast<uint64_t>(kReach) + most_written);
    if (!window || !apart(window, static_cast<uint64_t>(kReach) + most_written, source, size) ||
        !apart(window, static_cast<uint64_t>(kReach) + most_written, place, kStateSize) || !apart(source, size, place, kStateSize)) {
        return false;
    }
    u.output = window + kReach;
    c.r[3] = u.run(source, size);
    wr32(state + kOutput, output + u.written);
    wr32(state + kRemaining, u.remaining);
    wr32(state + kLength, u.length);
    place[kLengthStep] = static_cast<uint8_t>(u.step);
    place[kFlags] = static_cast<uint8_t>(u.flags);
    place[kFlagsLeft] = static_cast<uint8_t>(u.flags_left);
    place[kHeaderLeft] = static_cast<uint8_t>(u.header_left);
    place[kLongForm] = static_cast<uint8_t>(u.long_form);
    return true;
}

// The game reads and unpacks 60 KB of a file per picture and then waits for the next picture: two to three seconds for the
// file of an area, nearly all of it waiting. Behind a loading screen this takes the step again and again for part of the
// picture instead, as the game's own way of loading a file at once does (0x80015bd0).
bool load_archive_step(Cpu& c) {
#ifndef WP_LOADING_MICROSECONDS
#ifdef __SWITCH2__
#define WP_LOADING_MICROSECONDS 8000
#else
#define WP_LOADING_MICROSECONDS 0
#endif
#endif
    constexpr std::chrono::microseconds kPerPicture(WP_LOADING_MICROSECONDS);
    constexpr std::chrono::microseconds kNewPicture(12000);
    constexpr uint32_t kUnpackedTo = 0xA0; // where the file is being unpacked; 0 when it is not read in pieces
    constexpr uint32_t kPlace = 0xB4;      // 0xFF until the file is open
    if (g_resume_address != 0 || kPerPicture.count() == 0 || !hud_away() || disc::seconds_since_read("/Movie/") < 0.5) {
        return false;
    }
    // Shared by all the files being loaded.
    static std::chrono::steady_clock::time_point picture{};
    auto now = std::chrono::steady_clock::now();
    if (now - picture > kNewPicture) {
        picture = now;
    }
    uint32_t file = c.r[3];
    while (true) {
        c.r[3] = file;
        f_80015de0_translated(c);
        if (c.r[3] == 1 || rd32(file + kUnpackedTo) == 0 || rd8(file + kPlace) == 0xFF || std::chrono::steady_clock::now() - picture >= kPerPicture) {
            return true;
        }
        poll_interrupts(c);
    }
}

}
