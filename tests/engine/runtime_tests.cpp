#include <algorithm>
#include <chrono>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <ctime>
#include <filesystem>
#include <fstream>
#include <functional>
#include <map>
#include <memory>
#include <random>
#include <set>
#include <sstream>
#include <string>
#include <thread>
#include <vector>

#include "wp/fast_clock.h"
#include "../../game/achievement_rules.h"
#include "../../game/coop_rules.h"
#include "wp/fiber.h"
#include "wp/touch.h"
#include "wp/attraction.h"
#include "wp/free_camera.h"
#include "wp/canvas.h"
#include "wp/color.h"
#include "wp/control_names.h"
#include "wp/cpu.h"
#include "wp/custom_textures.h"
#include "wp/disc_textures.h"
#include "wp/function_table.h"
#include "wp/hint.h"
#include "wp/hollywood.h"
#include "wp/achievements.h"
#include "wp/auto_setup.h"
#include "wp/gx.h"
#include "wp/gx_state.h"
#include "wp/input.h"
#include "wp/ios.h"
#include "wp/keymap.h"
#include "wp/modules.h"
#include "wp/nand.h"
#include "wp/options.h"
#include "wp/menu_art.h"
#include "wp/options_window.h"
#include "wp/disc.h"
#include "wp/chat.h"
#include "wp/text_entry.h"
#include "wp/ghosts.h"
#include "wp/online.h"
#include "wp/presence.h"
#include "wp/discord.h"
#include "wp/relay.h"
#include "wp/save_backup.h"
#include "wp/save_cloud.h"
#include "wp/padmap.h"
#include "wp/frame_pacing.h"
#include "wp/free_camera.h"
#include "wp/perf.h"
#include "wp/photo_mode.h"
#include "wp/perf_overlay.h"
#include "wp/play_time.h"
#include "wp/input.h"
#include "wp/runtime.h"
#include "wp/screenshot.h"
#include "wp/stall_watch.h"
#include "wp/settings.h"
#include "wp/sky.h"
#include "wp/hd_textures.h"
#include "wp/ui_text.h"
#include "wp/update_check.h"
#include "wp/video.h"
#include "wp/wiimote.h"

namespace wp::gx::render {
uint64_t hash_bytes(const uint8_t* data, size_t size);
std::vector<uint32_t> decode_texture(const uint8_t* data, uint32_t width, uint32_t height, uint32_t format, const uint8_t* tlut, uint32_t tlut_format);
std::vector<uint8_t> cmpr_to_bc1(const uint8_t* data, uint32_t width, uint32_t height);
}

namespace {

int failures = 0;

void check(bool condition, const char* expression, int line) {
    if (!condition) {
        std::fprintf(stderr, "line %d: %s\n", line, expression);
        failures++;
    }
}

#define CHECK(expression) check((expression), #expression, __LINE__)

void test_fast_clock() {
    auto fast_start = wp::FastClock::now();
    auto steady_start = std::chrono::steady_clock::now();
    wp::FastClock::time_point last = fast_start;
    bool monotonic = true;
    while (std::chrono::steady_clock::now() - steady_start < std::chrono::milliseconds(1300)) {
        wp::FastClock::time_point now = wp::FastClock::now();
        monotonic = monotonic && now >= last;
        last = now;
    }
    double fast = std::chrono::duration<double>(wp::FastClock::now() - fast_start).count();
    double steady = std::chrono::duration<double>(std::chrono::steady_clock::now() - steady_start).count();
    CHECK(monotonic);
    CHECK(std::fabs(fast - steady) < 0.005);
}

void test_software_fma() {
    std::mt19937_64 random(2026);
    std::uniform_real_distribution<double> mantissa(-2.0, 2.0);
    std::uniform_int_distribution<int> exponent(-60, 60);
    int mismatches = 0;
    for (int i = 0; i < 200000; i++) {
        double a = std::ldexp(mantissa(random), exponent(random));
        double b = std::ldexp(mantissa(random), exponent(random));
        double c = std::ldexp(mantissa(random), exponent(random) * 2);
        double expected = wp::g_hardware_fma ? wp::hardware_fma(a, b, c) : std::fma(a, b, c);
        if (wp::fpr_bits(wp::software_fma(a, b, c)) != wp::fpr_bits(expected)) {
            mismatches++;
        }
    }
    CHECK(!wp::g_hardware_fma || mismatches == 0);
    CHECK(wp::fpr_bits(wp::software_fma(339099.27191141015, 292340.0665708075, -16.0)) == 0x423714bee95cb1a9ull);
}

void test_memory() {
    wp::wr32(0x80001000, 0x11223344);
    CHECK(wp::rd8(0x80001000) == 0x11);
    CHECK(wp::rd16(0x80001002) == 0x3344);
    CHECK(wp::rd32(0x80001000) == 0x11223344);
    CHECK(wp::rd32_reversed(0x80001000) == 0x44332211);
    wp::wr64(0x80001008, 0x0102030405060708ull);
    CHECK(wp::rd32(0x80001008) == 0x01020304);
    CHECK(wp::rd64(0x80001008) == 0x0102030405060708ull);
    CHECK(wp::host(0x80001000) == wp::host(0xC0001000));
    wp::wrf32(0x80001010, 1.5f);
    CHECK(wp::rd32(0x80001010) == 0x3FC00000);
    CHECK(wp::rdf32(0x80001010) == 1.5f);
    wp::wrf64(0x80001018, -2.25);
    CHECK(wp::rdf64(0x80001018) == -2.25);
    wp::wr32(0x80002000, 0xFFFFFFFF);
    wp::wr32(0x80002020, 0xFFFFFFFF);
    wp::dcbz(0x80002010);
    CHECK(wp::rd32(0x80002000) == 0);
    CHECK(wp::rd32(0x8000201C) == 0);
    CHECK(wp::rd32(0x80002020) == 0xFFFFFFFF);
}

void test_rotate_and_shift() {
    wp::Cpu c{};
    CHECK(wp::rotl(0x80000001u, 1) == 3);
    CHECK(wp::rotl(0x12345678u, 0) == 0x12345678);
    CHECK(wp::rotl(0x12345678u, 32) == 0x12345678);
    CHECK(wp::slw(1, 31) == 0x80000000);
    CHECK(wp::slw(1, 32) == 0);
    CHECK(wp::srw(0x80000000u, 31) == 1);
    CHECK(wp::srw(0x80000000u, 32) == 0);
    CHECK(wp::sraw(c, 0xFFFFFFF0u, 4) == 0xFFFFFFFF);
    CHECK(c.xer_ca == 0);
    CHECK(wp::sraw(c, 0xFFFFFFF1u, 4) == 0xFFFFFFFF);
    CHECK(c.xer_ca == 1);
    CHECK(wp::sraw(c, 0x80000000u, 40) == 0xFFFFFFFF);
    CHECK(c.xer_ca == 1);
    CHECK(wp::sraw(c, 0x40000000u, 40) == 0);
    CHECK(c.xer_ca == 0);
}

void test_arithmetic() {
    wp::Cpu c{};
    CHECK(wp::add_carry(c, 0xFFFFFFFFu, 1, 0) == 0);
    CHECK(c.xer_ca == 1);
    CHECK(wp::add_carry(c, 1, 2, 0) == 3);
    CHECK(c.xer_ca == 0);
    c.xer_ca = 1;
    CHECK(wp::add_extended(c, 1, 2) == 4);
    c.xer_ca = 0;
    CHECK(wp::sub_carry(c, 3, 5) == 2);
    CHECK(c.xer_ca == 1);
    CHECK(wp::sub_carry(c, 5, 3) == 0xFFFFFFFE);
    CHECK(c.xer_ca == 0);
    CHECK(wp::sub_carry(c, 5, 5) == 0);
    CHECK(c.xer_ca == 1);
    CHECK(wp::mulhw(0xFFFFFFFFu, 2) == 0xFFFFFFFF);
    CHECK(wp::mulhwu(0xFFFFFFFFu, 2) == 1);
    CHECK(wp::divw(static_cast<uint32_t>(-7), 2) == static_cast<uint32_t>(-3));
    CHECK(wp::divw(5, 0) == 0);
    CHECK(wp::divwu(7, 2) == 3);
    CHECK(wp::cntlzw(0) == 32);
    CHECK(wp::cntlzw(1) == 31);
    CHECK(wp::cntlzw(0x80000000u) == 0);
    CHECK(wp::sign_extend8(0x80) == 0xFFFFFF80);
    CHECK(wp::sign_extend16(0x7FFF) == 0x7FFF);
}

void test_condition_register() {
    wp::Cpu c{};
    wp::compare_signed(c, 3, 0xFFFFFFFFu, 1);
    CHECK(c.cr[3] == 8);
    wp::compare_unsigned(c, 3, 0xFFFFFFFFu, 1);
    CHECK(c.cr[3] == 4);
    wp::compare_signed(c, 3, 5, 5);
    CHECK(c.cr[3] == 2);
    CHECK(wp::cr_get(c, 14));
    CHECK(!wp::cr_get(c, 13));
    CHECK(!wp::cr_get(c, 12));
    wp::cr_set(c, 12, true);
    CHECK(c.cr[3] == 10);
    wp::mtcrf(c, 0xFF, 0x12345678);
    CHECK(wp::mfcr(c) == 0x12345678);
    wp::mtcrf(c, 0x80, 0xF0000000);
    CHECK(wp::mfcr(c) == 0xF2345678);
    c.xer_so = 1;
    wp::record(c, 0);
    CHECK(c.cr[0] == 3);
    wp::mtxer(c, 0xE0000005);
    CHECK(c.xer_so == 1 && c.xer_ov == 1 && c.xer_ca == 1 && c.xer_byte_count == 5);
    CHECK(wp::mfxer(c) == 0xE0000005);
}

void test_floating_point() {
    wp::Cpu c{};
    wp::compare_float(c, 1, 1.0, 2.0);
    CHECK(c.cr[1] == 8);
    wp::compare_float(c, 1, 2.0, 1.0);
    CHECK(c.cr[1] == 4);
    wp::compare_float(c, 1, 2.0, 2.0);
    CHECK(c.cr[1] == 2);
    wp::compare_float(c, 1, std::nan(""), 2.0);
    CHECK(c.cr[1] == 1);
    CHECK(wp::fpr_bits(wp::convert_to_int(-1.9, true)) == 0xFFF80000FFFFFFFFull);
    CHECK(wp::fpr_bits(wp::convert_to_int(2.5, false)) == 0xFFF8000000000002ull);
    CHECK(wp::fpr_bits(wp::convert_to_int(3e10, true)) == 0xFFF800007FFFFFFFull);
    CHECK(wp::fsel(-1.0, 10.0, 20.0) == 10.0);
    CHECK(wp::fsel(0.0, 10.0, 20.0) == 20.0);
    CHECK(wp::round_single(0.1) == static_cast<double>(0.1f));
}

void test_paired_singles() {
    wp::Cpu c{};
    c.f[1] = 1.0;
    c.ps1[1] = 2.0;
    c.f[2] = 10.0;
    c.ps1[2] = 20.0;
    wp::ps_add(c, 3, 1, 2);
    CHECK(c.f[3] == 11.0 && c.ps1[3] == 22.0);
    wp::ps_merge(c, 4, 1, 2, true, false);
    CHECK(c.f[4] == 2.0 && c.ps1[4] == 10.0);
    wp::ps_madd(c, 5, 1, 2, 1, 1.0, 1.0);
    CHECK(c.f[5] == 11.0 && c.ps1[5] == 42.0);
    wp::ps_madd(c, 5, 1, 2, 1, -1.0, 1.0);
    CHECK(c.f[5] == -9.0 && c.ps1[5] == -38.0);
    wp::ps_sum0(c, 6, 1, 2, 1);
    CHECK(c.f[6] == 3.0 && c.ps1[6] == 20.0);
    wp::ps_muls1(c, 7, 1, 2);
    CHECK(c.f[7] == 20.0 && c.ps1[7] == 40.0);
}

void test_quantization() {
    wp::Cpu c{};
    uint32_t size = 0;
    c.spr[wp::kSprGqr0] = 0;
    wp::wrf32(0x80003000, 3.5f);
    wp::wrf32(0x80003004, -1.25f);
    wp::load_quantized(c, 1, 0x80003000, 0, 0, size);
    CHECK(c.f[1] == 3.5 && c.ps1[1] == -1.25 && size == 8);
    wp::load_quantized(c, 2, 0x80003000, 1, 0, size);
    CHECK(c.f[2] == 3.5 && c.ps1[2] == 1.0 && size == 4);

    c.spr[wp::kSprGqr0 + 1] = (7u << 16) | (4u << 24);
    wp::wr16(0x80003010, 0xFFF0);
    wp::wr16(0x80003012, 32);
    wp::load_quantized(c, 3, 0x80003010, 0, 1, size);
    CHECK(c.f[3] == -1.0 && c.ps1[3] == 2.0 && size == 4);

    c.spr[wp::kSprGqr0 + 2] = 7u | (4u << 8);
    c.f[4] = -1.0;
    c.ps1[4] = 2.0;
    wp::store_quantized(c, 4, 0x80003020, 0, 2, size);
    CHECK(wp::rd16(0x80003020) == 0xFFF0 && wp::rd16(0x80003022) == 32 && size == 4);

    c.spr[wp::kSprGqr0 + 3] = 4u | (0u << 8);
    c.f[5] = 300.0;
    wp::store_quantized(c, 5, 0x80003030, 1, 3, size);
    CHECK(wp::rd8(0x80003030) == 255 && size == 1);
}

void test_disc_drive() {
    int32_t drive = wp::ios::open("/dev/di");
    const uint32_t command = 0x80200000;
    const uint32_t output = 0x80201000;

    wp::wr32(command + 4, 0x20);
    wp::wr32(command + 8, 0x460A0000);
    CHECK(wp::ios::ioctl(drive, 0x8D, command, 0x20, output, 0x20) == 2);
    CHECK(wp::ios::ioctl(drive, 0xE0, command, 0x20, output, 0x20) == 1);
    CHECK(wp::rd32(output) == 0x52100);
    CHECK(wp::ios::ioctl(drive, 0xE0, command, 0x20, output, 0x20) == 1);
    CHECK(wp::rd32(output) == 0);

    wp::wr32(command + 8, 0);
    CHECK(wp::ios::ioctl(drive, 0x8D, command, 0x20, output, 0x20) == 1);

    CHECK(wp::ios::ioctl(drive, 0xA4, command, 0x20, output, 0x20) == 2);
    CHECK(wp::ios::ioctl(drive, 0xE0, command, 0x20, output, 0x20) == 1);
    CHECK(wp::rd32(output) == 0x53100);
}

void write_file(const std::filesystem::path& path, const std::string& contents) {
    std::filesystem::create_directories(path.parent_path());
    std::ofstream file(path, std::ios::binary | std::ios::trunc);
    file << contents;
}

std::string read_file(const std::filesystem::path& path) {
    std::ifstream file(path, std::ios::binary);
    return std::string(std::istreambuf_iterator<char>(file), std::istreambuf_iterator<char>());
}

void test_presence() {
    using wp::presence::Link;
    Link host;
    CHECK(host.host(0, "Host"));
    uint16_t port = host.port();
    CHECK(port != 0);
    Link first;
    Link second;
    CHECK(first.join("127.0.0.1", port, "First"));
    CHECK(second.join("127.0.0.1", port, "Second\x01"));
    auto settle = [&](double now) {
        for (int i = 0; i < 40; i++) {
            host.pump(now);
            first.pump(now);
            second.pump(now);
            std::this_thread::sleep_for(std::chrono::milliseconds(1));
        }
    };
    first.send({1.0f, 2.0f, 3.0f});
    second.send({4.0f, 5.0f, 6.0f});
    settle(1.0);
    host.send({7.0f, 8.0f, 9.0f}, 102);
    first.send({1.5f, 2.0f, 3.0f});
    second.send({4.5f, 5.0f, 6.0f});
    settle(1.1);
    CHECK(host.peers().size() == 2);
    CHECK(first.peers().size() == 2);
    CHECK(second.peers().size() == 2);
    bool saw_host = false;
    bool saw_first = false;
    for (const auto& peer : second.peers()) {
        saw_host = saw_host || (peer.name == "Host" && peer.position[0] == 7.0f && peer.zone == 102);
        saw_first = saw_first || (peer.name == "First" && peer.position[0] == 1.5f);
    }
    CHECK(saw_host);
    CHECK(saw_first);
    bool cleaned = false;
    for (const auto& peer : first.peers()) {
        cleaned = cleaned || peer.name == "Second?";
    }
    CHECK(cleaned);
    wp::presence::Pose waiting;
    waiting.waiting = wp::presence::kWaitingAttraction;
    first.send({1.5f, 2.0f, 3.0f}, 0, waiting);
    settle(1.2);
    bool saw_waiting = false;
    for (const auto& peer : second.peers()) {
        saw_waiting = saw_waiting || (peer.name == "First" && peer.pose.waiting == wp::presence::kWaitingAttraction);
    }
    CHECK(saw_waiting);
    waiting.waiting = wp::presence::kAloneAtAttraction;
    waiting.story = 3070;
    waiting.sent_ms = 5000;
    waiting.npcs = {{0x10150000, {82.375f, -9.5f, -2010.125f}, -90.0f, 7, 0xbeef, 9}};
    first.send({1.5f, 2.0f, 3.0f}, 0, waiting);
    settle(1.21);
    waiting.npcs = {{0x10160000, {1.0f, 2.0f, 3.0f}, 179.0f, 1}};
    first.send({1.5f, 2.0f, 3.0f}, 0, waiting);
    settle(1.22);
    bool saw_npcs = false;
    for (const auto& peer : second.peers()) {
        if (peer.name != "First" || peer.pose.npcs.size() != 2) {
            continue;
        }
        const wp::presence::Npc& kept = peer.pose.npcs[1];
        saw_npcs = peer.pose.waiting == wp::presence::kAloneAtAttraction && peer.pose.npcs[0].number == 0x10160000 && kept.number == 0x10150000 && kept.position[0] == 82.375f &&
                   kept.position[2] == -2010.125f && std::fabs(kept.heading + 90.0f) < 0.1f && kept.term == 7 && kept.motion == 0xbeef && kept.motion_serial == 9 && kept.sent_ms == 5000;
    }
    CHECK(saw_npcs);
    CHECK(!wp::presence::npc_in_reach({1, {5000.0f, 0.0f, 0.0f}, 0.0f}));
    waiting.waiting = wp::presence::kWaitingAttraction;
    waiting.npcs.clear();
    first.send({1.5f, 2.0f, 3.0f}, 0, waiting);
    settle(1.23);
    bool host_saw_waiting = false;
    for (const auto& peer : host.peers()) {
        host_saw_waiting = host_saw_waiting || (peer.name == "First" && peer.pose.waiting == wp::presence::kWaitingAttraction);
    }
    CHECK(host_saw_waiting);
    wp::presence::Pose chunked;
    chunked.progress_index = 3;
    chunked.progress_total = 5;
    chunked.progress_hash = 77;
    chunked.talk = 0x1234567A;
    chunked.boxes_read = 3;
    chunked.answer = 0x33;
    chunked.progress_chunk[0] = 9;
    chunked.progress_chunk[63] = 8;
    chunked.chat_serial = 4;
    chunked.chat_quick = 1;
    first.send({1.5f, 2.0f, 3.0f}, 0, chunked);
    settle(1.3);
    bool saw_chunk = false;
    for (const auto& peer : host.peers()) {
        saw_chunk = saw_chunk || (peer.name == "First" && peer.pose.progress_index == 3 && peer.pose.progress_total == 5 && peer.pose.progress_hash == 77 && peer.pose.progress_chunk[0] == 9 &&
                                  peer.pose.progress_chunk[63] == 8 && peer.pose.chat_serial == 4 && peer.pose.talk == 0x1234567A && peer.pose.boxes_read == 3 && peer.pose.answer == 0x33);
    }
    CHECK(saw_chunk);
    wp::presence::Pose pose;
    wp::presence::Event sent;
    sent.serial = 9;
    sent.kind = 2;
    sent.id = 0x20010003;
    sent.a = 13;
    sent.f1 = 0.5f;
    sent.offset = {1.0f, 2.0f, 3.0f};
    pose.events = {sent, sent};
    first.send({1.5f, 2.0f, 3.0f}, 0, pose);
    settle(1.2);
    bool got_events = false;
    for (const auto& peer : host.peers()) {
        got_events = got_events || (peer.name == "First" && peer.pose.events.size() == 2 && peer.pose.events[1].id == 0x20010003 && peer.pose.events[1].a == 13 && peer.pose.events[1].offset[2] == 3.0f);
    }
    CHECK(got_events);
    sent.serial = 10;
    pose.events = {sent};
    first.send({1.5f, 2.0f, 3.0f}, 0, pose);
    sent.serial = 11;
    pose.events = {sent};
    first.send({1.5f, 2.0f, 3.0f}, 0, pose);
    settle(1.3);
    bool kept_both = false;
    for (const auto& peer : host.peers()) {
        bool ten = std::any_of(peer.pose.events.begin(), peer.pose.events.end(), [](const auto& event) { return event.serial == 10; });
        kept_both = kept_both || (peer.name == "First" && ten && peer.pose.events.back().serial == 11);
    }
    CHECK(kept_both);
    pose.events = {sent};
    pose.chat_serial = 77;
    pose.chat_quick = 0;
    pose.chat_text = "Salut \xC3\xA0 tous\x01";
    first.send({1.5f, 2.0f, 3.0f}, 0, pose);
    settle(1.4);
    bool got_chat = false;
    for (const auto& peer : second.peers()) {
        got_chat = got_chat || (peer.name == "First" && peer.pose.chat_serial == 77 && peer.pose.chat_text == "Salut \xC3\xA0 tous" && !peer.pose.events.empty());
    }
    CHECK(got_chat);
    pose.chat_serial = 78;
    pose.chat_quick = 3;
    pose.chat_text.clear();
    first.send({1.5f, 2.0f, 3.0f}, 0, pose);
    settle(1.5);
    bool got_quick = false;
    for (const auto& peer : host.peers()) {
        got_quick = got_quick || (peer.name == "First" && peer.pose.chat_serial == 78 && peer.pose.chat_quick == 3 && peer.pose.chat_text.empty());
    }
    CHECK(got_quick);
    pose.chat_serial = 0;
    pose.events.assign(wp::presence::kMostEvents, sent);
    pose.chat_serial = 79;
    pose.chat_quick = 0;
    pose.chat_text = std::string(400, 'x');
    first.send({1.5f, 2.0f, 3.0f}, 0, pose);
    settle(1.6);
    bool got_full = false;
    for (const auto& peer : host.peers()) {
        got_full = got_full || (peer.name == "First" && peer.pose.chat_serial == 79 && peer.pose.chat_text == std::string(wp::presence::kChatCharacters, 'x'));
    }
    CHECK(got_full);
    settle(7.0);
    CHECK(host.peers().empty());
    CHECK(first.peers().empty());
    CHECK(wp::disc::field_in_path("game/extracted/files/Field/Fd0102Res.dac") == 102);
    CHECK(wp::disc::field_in_path("game/extracted/files/Field/Fd0301Dat.dac") == 0);
    CHECK(wp::disc::field_in_path("game/extracted/files/Field/FdAB02Res.dac") == 0);
    CHECK(wp::disc::field_in_path("game/extracted/files/Archive/MenuField.dac") == 0);
    CHECK(wp::disc::field_in_path("Field/Fd") == 0);
    std::vector<uint8_t> msbt(0x20);
    std::memcpy(msbt.data(), "MsgStdBn", 8);
    msbt[0xf] = 2;
    auto put = [&](std::initializer_list<uint32_t> words) {
        for (uint32_t word : words) {
            for (int shift = 24; shift >= 0; shift -= 8) {
                msbt.push_back(static_cast<uint8_t>(word >> shift));
            }
        }
    };
    auto section = [&](const char* magic, std::vector<uint8_t> body) {
        msbt.insert(msbt.end(), magic, magic + 4);
        put({static_cast<uint32_t>(body.size()), 0, 0});
        body.resize((body.size() + 15) & ~size_t{15});
        msbt.insert(msbt.end(), body.begin(), body.end());
    };
    section("LBL1", {0, 0, 0, 1, 0, 0, 0, 1, 0, 0, 0, 12, 6, 'F', 'd', '0', '1', '0', '1', 0, 0, 0, 0});
    section("TXT2", {0, 0, 0, 1, 0, 0, 0, 8, 0, 'B', 0, 0x0e, 0, 0, 0, 3, 0, 2, 0, 1, 0, 0xe9, 0, 0});
    std::vector<uint8_t> archive(7, 0);
    archive.insert(archive.end(), msbt.begin(), msbt.end());
    std::map<std::string, std::string> texts = wp::disc::message_texts(archive);
    CHECK(texts.size() == 1 && texts["Fd0101"] == "B\xC3\xA9");
    CHECK(wp::disc::field_name(101).empty());
}

void test_chat() {
    using wp::presence::clean_chat;
    CHECK(clean_chat("  Bonjour \xC3\xA9t\xC3\xA9  ") == "Bonjour \xC3\xA9t\xC3\xA9");
    CHECK(clean_chat("a\x01" "b\nc\x7F") == "abc");
    CHECK(clean_chat("bad \xC3 end") == "bad  end");
    CHECK(clean_chat("\xC0\xAF") == "");
    CHECK(clean_chat("\xED\xA0\x80ok") == "ok");
    CHECK(clean_chat("emoji \xF0\x9F\x98\x80") == "emoji \xF0\x9F\x98\x80");
    CHECK(clean_chat("   ") == "");
    CHECK(clean_chat(std::string(150, 'a')).size() == wp::presence::kChatCharacters);
    std::string wide;
    for (int i = 0; i < 100; i++) {
        wide += "\xC3\xA9";
    }
    CHECK(clean_chat(wide).size() == wp::presence::kChatBytes);
    std::string typed;
    CHECK(wp::chat::append_typed(typed, "Salut"));
    CHECK(!wp::chat::append_typed(typed, "\r"));
    CHECK(wp::chat::append_typed(typed, " \xC3\xA0"));
    CHECK(typed == "Salut \xC3\xA0");
    wp::chat::erase_last(typed);
    CHECK(typed == "Salut ");
    wp::chat::erase_last(typed);
    CHECK(typed == "Salut");
    std::string full(wp::presence::kChatCharacters, 'a');
    CHECK(!wp::chat::append_typed(full, "b"));
    CHECK(full.size() == wp::presence::kChatCharacters);
    std::string empty;
    wp::chat::erase_last(empty);
    CHECK(empty.empty());
    CHECK(wp::chat::fade_step(0.0) == wp::chat::kOpaque);
    CHECK(wp::chat::fade_step(9.9) == wp::chat::kOpaque);
    CHECK(wp::chat::fade_step(10.5) > 0 && wp::chat::fade_step(10.5) < wp::chat::kOpaque);
    CHECK(wp::chat::fade_step(11.0) == 0);
    CHECK(wp::chat::quick_key(4) == "chat.quick.4");
    for (uint32_t quick = 1; quick <= wp::chat::kQuickCount; quick++) {
        std::string key = wp::chat::quick_key(quick);
        CHECK(wp::ui::label(key.c_str(), wp::ui::Language::English) != key);
        CHECK(wp::ui::label(key.c_str(), wp::ui::Language::French) != wp::ui::label(key.c_str(), wp::ui::Language::English));
    }
    CHECK(std::string(wp::keymap::action(wp::keymap::Action::Chat).defaults) == "T");
    CHECK(wp::keymap::setting_key(static_cast<size_t>(wp::keymap::Action::Chat)) == "keys.chat");
    CHECK(!wp::chat::holds_key('T'));
}

void test_text_entry() {
    namespace entry = wp::entry;
    std::string out;
    entry::begin("ab-c d\xC3\xA9", 21, true);
    CHECK(entry::active());
    CHECK(entry::shown() == "ABCD_");
    entry::text("127.0.0.1");
    CHECK(entry::shown() == "ABCD127.0.0.1_");
    entry::key(0x08, false);
    CHECK(entry::take(out) == entry::Result::Editing && out == "ABCD127.0.0.");
    entry::key(0x0D, false);
    CHECK(entry::take(out) == entry::Result::Done && out == "ABCD127.0.0.");
    CHECK(!entry::active() && entry::take(out) == entry::Result::Idle);
    entry::begin("Melio", 6, false);
    entry::text("\xC3\xA9t\xC3\xA9");
    CHECK(entry::take(out) == entry::Result::Editing && out == "Melio\xC3\xA9");
    entry::erase();
    entry::pick(1);
    CHECK(entry::shown() == "Melio[A]");
    entry::pick(-1);
    CHECK(entry::shown() == "Melio[ ]");
    entry::pick(2);
    entry::add_picked();
    entry::add_picked();
    CHECK(entry::shown() == "MelioB_");
    entry::key(0x1B, false);
    CHECK(entry::take(out) == entry::Result::Cancelled);
    entry::begin("", 21, true);
    entry::pick(1);
    entry::pick(1);
    CHECK(entry::shown() == "[1]");
    entry::paste(" wb-k7m q2x ");
    entry::finish();
    CHECK(entry::take(out) == entry::Result::Done && out == "WBK7MQ2X");
}

void test_presence_relay() {
    using wp::presence::Link;
    Link host;
    CHECK(host.open_room(true, 0, "Host"));
    int sent = 0;
    std::vector<std::vector<uint8_t>> packets;
    host.use_relay([&](const uint8_t*, size_t) { sent++; });
    std::vector<std::unique_ptr<Link>> guests;
    for (const char* name : {"One", "Two", "Three"}) {
        guests.push_back(std::make_unique<Link>());
        CHECK(guests.back()->open_room(false, 0, name));
        guests.back()->use_relay([&](const uint8_t* data, size_t size) { packets.emplace_back(data, data + size); });
        guests.back()->send({1.0f, 0.0f, 0.0f});
    }
    for (const auto& packet : packets) {
        host.relay_packet(packet.data(), packet.size());
    }
    CHECK(host.peers().size() == 3);
    sent = 0;
    host.send({2.0f, 0.0f, 0.0f});
    CHECK(sent == 1);
    sent = 0;
    host.goodbye();
    CHECK(sent == 1);
}

void test_presence_rejoin() {
    using wp::presence::Link;
    Link host;
    CHECK(host.host(0, "Host"));
    Link other;
    CHECK(other.join("127.0.0.1", host.port(), "Other"));
    auto first = std::make_unique<Link>();
    CHECK(first->join("127.0.0.1", host.port(), "Guest"));
    double now = 1.0;
    auto exchange = [&](Link* guest, int rounds) {
        for (int round = 0; round < rounds; round++) {
            now += 0.02;
            guest->send({1.0f, 0.0f, 0.0f});
            other.send({2.0f, 0.0f, 0.0f});
            host.send({3.0f, 0.0f, 0.0f});
            std::this_thread::sleep_for(std::chrono::milliseconds(2));
            host.pump(now);
            guest->pump(now);
            other.pump(now);
        }
    };
    exchange(first.get(), 10);
    CHECK(host.peers().size() == 2);
    CHECK(other.peers().size() == 2);
    uint32_t old_id = 0;
    for (const auto& peer : host.peers()) {
        old_id = peer.name == "Guest" ? peer.id : old_id;
    }
    first.reset();
    for (int i = 0; i < 20; i++) {
        std::this_thread::sleep_for(std::chrono::milliseconds(2));
        host.pump(now);
        other.pump(now);
    }
    now += 3.5;
    Link again;
    CHECK(again.join("127.0.0.1", host.port(), "Guest"));
    exchange(&again, 10);
    auto guests = [](const std::vector<wp::presence::Peer>& peers, uint32_t& id) {
        int count = 0;
        for (const auto& peer : peers) {
            if (peer.name == "Guest") {
                count++;
                id = peer.id;
            }
        }
        return count;
    };
    uint32_t seen_id = 0;
    CHECK(guests(host.peers(), seen_id) == 1);
    CHECK(seen_id != old_id);
    CHECK(guests(other.peers(), seen_id) == 1);
    CHECK(seen_id != old_id);
    Link twin;
    CHECK(twin.join("127.0.0.1", host.port(), "Guest"));
    for (int round = 0; round < 10; round++) {
        now += 0.02;
        again.send({1.0f, 0.0f, 0.0f});
        twin.send({4.0f, 0.0f, 0.0f});
        std::this_thread::sleep_for(std::chrono::milliseconds(2));
        host.pump(now);
        again.pump(now);
        twin.pump(now);
    }
    CHECK(guests(host.peers(), seen_id) == 2);
    twin.goodbye();
    now += 1.0;
    Link slow;
    CHECK(slow.join("127.0.0.1", host.port(), "Guest"));
    slow.send({5.0f, 0.0f, 0.0f});
    std::this_thread::sleep_for(std::chrono::milliseconds(2));
    host.pump(now);
    CHECK(guests(host.peers(), seen_id) == 2);
}

void test_presence_session() {
    using wp::presence::Link;
    Link host;
    CHECK(host.host(0, "Host"));
    Link guest;
    Link other;
    CHECK(guest.join("127.0.0.1", host.port(), "Guest"));
    CHECK(other.join("127.0.0.1", host.port(), "Other"));
    double now = 1.0;
    auto exchange = [&](int rounds) {
        for (int round = 0; round < rounds; round++) {
            now += 0.02;
            guest.send({1.0f, 0.0f, 0.0f});
            other.send({2.0f, 0.0f, 0.0f});
            host.send({3.0f, 0.0f, 0.0f});
            std::this_thread::sleep_for(std::chrono::milliseconds(2));
            host.pump(now);
            guest.pump(now);
            other.pump(now);
        }
    };
    exchange(30);
    CHECK(guest.host_present() && other.host_present() && !host.host_present());
    CHECK(guest.peers().size() == 2 && host.peers().size() == 2);
    bool measured = false;
    for (const auto& peer : guest.peers()) {
        measured = measured || (peer.hosting && peer.ping_ms >= 0 && peer.ping_ms < 500);
    }
    CHECK(measured);
    other.goodbye();
    other.send({9.0f, 0.0f, 0.0f});
    std::this_thread::sleep_for(std::chrono::milliseconds(5));
    host.pump(now);
    std::this_thread::sleep_for(std::chrono::milliseconds(5));
    guest.pump(now);
    CHECK(host.peers().size() == 1 && guest.peers().size() == 1 && !guest.host_left());
    host.goodbye();
    std::this_thread::sleep_for(std::chrono::milliseconds(5));
    guest.pump(now);
    CHECK(guest.host_left() && !guest.host_present());

    Link new_host;
    CHECK(new_host.host(0, "Host"));
    new_host.set_version("9.9.9-test");
    Link old_guest;
    CHECK(old_guest.join("127.0.0.1", new_host.port(), "Guest"));
    old_guest.send({1.0f, 0.0f, 0.0f});
    std::this_thread::sleep_for(std::chrono::milliseconds(5));
    new_host.pump(1.0);
    CHECK(new_host.peers().empty() && new_host.other_version() == wp::update::version());

    const uint8_t mask[4] = {1, 2, 3, 4};
    for (size_t size : {size_t{5}, size_t{125}, size_t{126}, size_t{1200}}) {
        std::vector<uint8_t> payload(size);
        for (size_t i = 0; i < size; i++) {
            payload[i] = static_cast<uint8_t>(i * 7);
        }
        std::vector<uint8_t> stream = wp::relay::frame(payload.data(), size, mask);
        std::vector<uint8_t> partial(stream.begin(), stream.end() - 1);
        std::vector<uint8_t> message;
        int opcode = 0;
        CHECK(!wp::relay::unframe(partial, message, opcode));
        CHECK(wp::relay::unframe(stream, message, opcode) && opcode == 2 && message == payload && stream.empty());
    }
    std::vector<uint8_t> huge = {0x82, 127, 0, 0, 0, 0, 0, 1, 0, 0};
    std::vector<uint8_t> message;
    int opcode = 0;
    CHECK(wp::relay::unframe(huge, message, opcode) && opcode == 8);
}

void test_npc_leads() {
    wp::game::NpcLeads one;
    wp::game::NpcLeads two;
    CHECK(!one.decide(5, 1, true, 2.0f, 2.0f, 60, 100) && !two.decide(5, 2, false, 2.0f, 2.0f, 90, 100));
    CHECK(one.decide(5, 1, true, 2.0f, 2.0f, 60, 160) && one.term(5) == 1);
    two.heard(5, 1, one.term(5), 165);
    CHECK(!two.decide(5, 2, false, 9.0f, 8.0f, 90, 200) && two.leader(5) == 1);
    CHECK(!two.decide(5, 2, true, 8.0f, 9.0f, 90, 210));
    two.heard(5, 1, one.term(5), 210);
    CHECK(two.decide(5, 2, true, 2.0f, 30.0f, 90, 220) && two.term(5) == 2);
    one.heard(5, 2, two.term(5), 221);
    CHECK(!one.decide(5, 1, false, 30.0f, 2.0f, 60, 222) && one.leader(5) == 2);
    two.heard(5, 1, 1, 223);
    CHECK(two.leader(5) == 2);
    CHECK(!one.decide(5, 1, false, 30.0f, 2.0f, 60, 370) && one.decide(5, 1, false, 30.0f, 2.0f, 60, 371) && one.term(5) == 3);
    wp::game::NpcLeads three;
    three.decide(5, 3, true, 0.0f, 0.0f, 0, 0);
    three.heard(5, 1, 1, 1);
    CHECK(three.leader(5) == 1);
    three.heard(5, 2, 1, 2);
    CHECK(three.leader(5) == 1);
    three.take(5, 3, 3);
    CHECK(three.leader(5) == 3 && three.term(5) == 2 && three.decide(5, 3, false, 50.0f, 1.0f, 60, 4));
    one.heard(6, 2, 1, 400);
    CHECK(!one.decide(6, 1, true, 2.0f, 2.3f, 60, 440) && one.decide(6, 1, true, 2.0f, 2.6f, 60, 440));
    wp::game::NpcLeads wrapped;
    wrapped.heard(5, 1, 0xffff, 1);
    wrapped.heard(5, 2, 0, 2);
    CHECK(wrapped.leader(5) == 2);
    std::vector<wp::presence::Npc> moving;
    std::vector<wp::presence::Npc> still;
    for (uint32_t i = 0; i < 16; i++) {
        moving.push_back({100 + i, {}, 0.0f});
        still.push_back({200 + i, {}, 0.0f});
    }
    std::map<uint32_t, uint32_t> sent;
    std::map<uint32_t, int> times;
    for (uint32_t turn = 1; turn <= 32; turn++) {
        std::vector<wp::presence::Npc> picked = wp::presence::pick_npcs(moving, still, sent, turn);
        CHECK(picked.size() == wp::presence::kMostNpcs);
        for (const wp::presence::Npc& npc : picked) {
            times[npc.number]++;
        }
    }
    CHECK(times.size() == 32);
    for (const auto& [number, count] : times) {
        CHECK(number < 200 ? count >= 8 && count <= 11 : count == 4);
    }
    sent.clear();
    CHECK(wp::presence::pick_npcs({moving[0]}, still, sent, 1).size() == wp::presence::kMostNpcs);
    CHECK(wp::presence::pick_npcs(moving, {}, sent, 2).size() == wp::presence::kMostNpcs);
    CHECK(wp::presence::pick_npcs({}, {}, sent, 3).empty());
}

void test_coop_rules() {
    std::vector<uint8_t> mine(0x14c0, 0);
    std::vector<uint8_t> theirs(0x14c0, 0);
    mine[0] = 0x0b;
    mine[1] = 0xfe;
    theirs[0] = 0x0c;
    theirs[1] = 0x00;
    mine[0x28 + 8 * 3 + 1] = 100;
    theirs[0x28 + 8 * 3 + 1] = 40;
    theirs[0x500] = 7;
    mine[0x1474] = 0x55;
    theirs[0x1474] = 0x11;
    mine[0x14a8] = 3;
    theirs[0x14a8] = 5;
    mine[0x1200] = 9;
    CHECK(wp::game::merge_progress(mine.data(), theirs.data()));
    CHECK(wp::game::save_chapter(mine.data()) == 0x0c00);
    CHECK(mine[0x500] == 7);
    CHECK(mine[0x28 + 8 * 3 + 1] == 100);
    CHECK(mine[0x1474] == 0x55 && mine[0x1200] == 9);
    CHECK(mine[0x14a8] == 7);
    CHECK(!wp::game::merge_progress(mine.data(), theirs.data()));
    std::vector<uint8_t> behind(0x14c0, 0);
    behind[0x28 + 8 * 5 + 1] = 100;
    behind[0x10c0] = 0x80;
    behind[0x1071 + 2 * 4 + 1] = 1;
    behind[0x700] = 1;
    CHECK(wp::game::merge_progress(mine.data(), behind.data()));
    CHECK(mine[0x28 + 8 * 5 + 1] == 100 && mine[0x10c0] == 0x80 && mine[0x1071 + 2 * 4 + 1] == 1);
    CHECK(mine[0x700] == 0 && wp::game::save_chapter(mine.data()) == 0x0c00);
    CHECK(wp::game::plausible_save(mine.data()));
    behind[0x14a6] = 6;
    behind[0x14a7] = 1;
    behind[0x148d] = 4;
    behind[0x14aa] = 5;
    CHECK(wp::game::arrival_in(behind.data(), 601).point == 4 && wp::game::arrival_in(behind.data(), 601).kind == 5);
    CHECK(wp::game::arrival_in(behind.data(), 101).point == 0 && wp::game::arrival_in(behind.data(), 101).kind == 0);
    std::vector<uint8_t> absurd(0x14c0, 0xff);
    CHECK(!wp::game::plausible_save(absurd.data()));
    std::vector<uint8_t> same = mine;
    CHECK(!wp::game::won_beyond(mine.data(), same.data()));
    same[0x28 + 8 * 9 + 1] = 99;
    CHECK(!wp::game::won_beyond(mine.data(), same.data()));
    same[0x28 + 8 * 9 + 1] = 100;
    CHECK(wp::game::won_beyond(mine.data(), same.data()));
    CHECK(!wp::game::won_beyond(same.data(), mine.data()));
    same = mine;
    same[1] = 0x01;
    CHECK(wp::game::won_beyond(mine.data(), same.data()));
    std::vector<wp::presence::Event> events(3);
    events[0].kind = wp::game::kSharedHit;
    events[1].kind = wp::game::kAttractionResult;
    events[2].kind = 1;
    CHECK(wp::game::event_to_drop(events) == 2);
    events[2].kind = wp::game::kSharedWin;
    CHECK(wp::game::event_to_drop(events) == 0);
    events[2].kind = wp::game::kSharedStep;
    events[1].kind = 1;
    CHECK(wp::game::event_to_drop(events) == 1);
    CHECK(wp::game::vote_result({{0, 1}, {1, 0}}) == 1);
    CHECK(wp::game::vote_result({{1, 1}, {0, 0}}) == 0);
    CHECK(wp::game::vote_result({{0, 1}, {1, 0}, {2, 0}}) == 0);
    CHECK(wp::game::vote_result({{3, 1}, {2, 1}, {1, 0}, {0, 0}}) == 0);
    CHECK(wp::game::vote_result({{0, -1}}) == -1);
    CHECK(wp::game::shared_step(1, "Chapter0530"));
    CHECK(wp::game::step_of_arrival(0) && wp::game::step_of_arrival(3) && !wp::game::step_of_arrival(1) && !wp::game::shared_step(0, "Chapter0530"));
    CHECK(wp::game::shared_step(7, "Chapter0540"));
    CHECK(wp::game::shared_step(2, "TkPochama00"));
    CHECK(!wp::game::shared_step(0, "Chapter0100"));
    CHECK(!wp::game::shared_step(1, "ChapterDemo"));
    CHECK(!wp::game::shared_step(1, "TkPochama00"));
    CHECK(!wp::game::shared_step(2, "GkTreasure"));
}

void test_achievement_rules() {
    std::vector<uint8_t> save(wp::game::kSaveDataSize, 0);
    std::vector<uint8_t> slots(4 * wp::game::kSpecies, 0);
    std::vector<uint8_t> groups(wp::game::kSpecies, 0);
    groups[4] = 1;
    groups[5] = 1;
    slots[4 * 4 + 3] = 10;
    slots[4 * 5 + 3] = 11;
    int tiers[4] = {};
    for (const wp::game::Achievement& state : wp::game::achievement_states(save.data(), slots.data(), groups.data())) {
        tiers[wp::game::achievement_tier(state.name)]++;
    }
    CHECK(tiers[0] == 12 && tiers[1] == 16 && tiers[2] == 16 && tiers[3] == 6);
    auto has = [&](const char* name) {
        for (const wp::game::Achievement& state : wp::game::achievement_states(save.data(), slots.data(), groups.data())) {
            if (std::strcmp(state.name, name) == 0) {
                return state.earned;
            }
        }
        return false;
    };
    auto none = [&]() {
        for (const wp::game::Achievement& state : wp::game::achievement_states(save.data(), slots.data(), groups.data())) {
            if (state.earned) {
                return false;
            }
        }
        return true;
    };
    save[1] = 90;
    CHECK(none());
    save[0] = 0x04;
    save[1] = 0xba;
    CHECK(has("story_start") && has("hero_oshawott") && !has("boss_1"));
    save[0x28 + 10 * 8 + 1] = 100;
    CHECK(has("friends_1") && !has("friends_all"));
    save[0x28 + 11 * 8] = 1;
    CHECK(has("friends_all"));
    save[0x1190 + 0x90 + 0x16 * 4 + 3] = 60;
    save[0x1190 + 3 * 0x90 + 0x16 * 4 + 3] = 40;
    CHECK(has("photo_first") && has("photos_100"));
    save[0x1474 + 1] = 0x01;
    save[0x1474 + 2] = 0x86;
    save[0x1474 + 3] = 0x9f;
    CHECK(has("berries_10000") && has("berries_max"));
    save[0x1410 + 2 * 0x18 + 3] = 0x10;
    CHECK(has("chase_win") && !has("chases_all"));
    save[0x1410 + 0x18 + 4 * 5 + 3] = 0x40;
    CHECK(has("tournament") && has("battle_win"));
    save[0x1491 + 6] = 2;
    CHECK(has("attack_max") && !has("attacks_all_max"));
    save[0x1190 + 0x0d * 4 + 3] = 37;
    for (const wp::game::Achievement& state : wp::game::achievement_states(save.data(), slots.data(), groups.data())) {
        if (std::strcmp(state.name, "greetings_100") == 0) {
            CHECK(!state.earned && state.progress == 37 && state.goal == 100);
        }
        if (std::strcmp(state.name, "photos_100") == 0) {
            CHECK(state.earned && state.progress == 100 && state.goal == 100);
        }
        if (std::strcmp(state.name, "story_start") == 0) {
            CHECK(state.goal == 0);
        }
    }
    std::string remembered = (std::filesystem::temp_directory_path() / "wp_achievements_test.txt").string();
    {
        std::ofstream file(remembered, std::ios::trunc);
        file << "boss_1 1700000000 0\nfriends_50 0 0 0 23 50\n";
    }
    wp::achievements::keep_dates(remembered);
    wp::achievements::publish({{"boss_1", false, 0, 0, 1}, {"friends_50", false, 0, 50, 1}}, false);
    std::vector<wp::achievements::State> before = wp::achievements::states();
    CHECK(before.size() == 2 && before[0].earned && before[0].unlocked_at == 1700000000 && !before[1].earned && before[1].progress == 23);
    wp::achievements::publish({{"boss_1", true, 0, 0, 1}, {"friends_50", false, 31, 50, 1}});
    wp::achievements::keep_dates(remembered);
    wp::achievements::publish({{"boss_1", false, 0, 0, 1}, {"friends_50", false, 0, 50, 1}}, false);
    std::vector<wp::achievements::State> after = wp::achievements::states();
    CHECK(after.size() == 2 && !after[0].earned && after[1].progress == 0);
    std::ifstream saved(remembered);
    std::string text((std::istreambuf_iterator<char>(saved)), std::istreambuf_iterator<char>());
    CHECK(text.find("friends_50 0 0 0 31 50") != std::string::npos && text.find("boss_1 1700000000 0 1 0 0") != std::string::npos);
    wp::achievements::mark_cheated("GD1", {"boss_1", "story_start"});
    wp::achievements::keep_dates(remembered);
    std::vector<std::string> kept;
    CHECK(wp::achievements::cheated_save("GD1", kept) && kept.size() == 2 && kept[1] == "story_start");
    CHECK(!wp::achievements::cheated_save("GD0", kept));
    wp::achievements::clear_cheated("GD1");
    CHECK(!wp::achievements::cheated_save("GD1", kept));
    wp::achievements::publish({});
}

void test_discord_invite() {
    CHECK(wp::discord::party_json("", 2).empty());
    std::string party = wp::discord::party_json("K7P01Z", 2);
    CHECK(party.find("\"size\":[2,4]") != std::string::npos && party.find("\"join\":\"K7P01Z\"") != std::string::npos);
    CHECK(wp::discord::join_secret("{\"cmd\":\"DISPATCH\",\"data\":{\"secret\":\"K7P01Z\"},\"evt\":\"ACTIVITY_JOIN\"}") == "K7P01Z");
    CHECK(wp::discord::join_secret("{\"cmd\":\"DISPATCH\",\"data\":{\"secret\":\"../bad\"},\"evt\":\"ACTIVITY_JOIN\"}").empty());
    CHECK(wp::discord::join_secret("{\"cmd\":\"SUBSCRIBE\",\"data\":{\"evt\":\"ACTIVITY_JOIN\"},\"evt\":null}").empty());
    CHECK(wp::discord::join_secret("{\"cmd\":\"DISPATCH\",\"data\":{\"secret\":\"K7P01Z\"},\"evt\":\"READY\"}").empty());
}

void test_ghost_projection() {
    wp::ghosts::Projection p{1.0f, 0.0f, 1.0f, 0.0f, 1.0f, 0.0f, 2.0f * 228.0f / 528.0f, 1.0f - 456.0f / 528.0f, 0, 0};
    wp::ghosts::View view{1.0f, 0.0f, 0.0f, 0.0f, 0.0f, 1.0f, 0.0f, 0.0f, 0.0f, 0.0f, 1.0f, 0.0f};
    float u = 0.0f;
    float v = 0.0f;
    CHECK(wp::ghosts::to_picture(p, view, {0.0f, 0.0f, -2.0f}, u, v));
    CHECK(std::fabs(u - 0.5f) < 1e-4f && std::fabs(v - 0.5f) < 1e-4f);
    CHECK(wp::ghosts::to_picture(p, view, {1.0f, 0.0f, -2.0f}, u, v));
    CHECK(std::fabs(u - 0.75f) < 1e-4f);
    CHECK(wp::ghosts::to_picture(p, view, {0.0f, 1.0f, -2.0f}, u, v));
    CHECK(v < 0.5f);
    CHECK(!wp::ghosts::to_picture(p, view, {0.0f, 0.0f, 2.0f}, u, v));
    CHECK(!wp::ghosts::to_picture(p, view, {9.0f, 0.0f, -2.0f}, u, v));
    CHECK(!wp::ghosts::to_picture(p, wp::ghosts::View{}, {0.0f, 0.0f, -2.0f}, u, v));
    p.margin_x = 80;
    CHECK(wp::ghosts::to_picture(p, view, {0.0f, 0.0f, -2.0f}, u, v));
    CHECK(std::fabs(u - 0.5f) < 1e-4f);
}

void test_snapshot_blend() {
    using wp::presence::Snapshot;
    std::vector<Snapshot> shots = {{1.0, {0.0f, 0.0f, 0.0f}, {0.0f, 350.0f, 0.0f}}, {2.0, {10.0f, 0.0f, 0.0f}, {0.0f, 10.0f, 0.0f}}, {3.0, {100.0f, 0.0f, 0.0f}, {0.0f, 10.0f, 0.0f}}};
    Snapshot middle = wp::presence::snapshot_at(shots, 1.5, 30.0f);
    CHECK(std::fabs(middle.position[0] - 5.0f) < 1e-4f);
    CHECK(std::fabs(middle.rotation[1] - 360.0f) < 1e-3f);
    CHECK(wp::presence::snapshot_at(shots, 0.5, 30.0f).position[0] == 0.0f);
    CHECK(wp::presence::snapshot_at(shots, 9.0, 30.0f).position[0] == 100.0f);
    CHECK(wp::presence::snapshot_at(shots, 2.5, 30.0f).position[0] == 100.0f);

    std::vector<Snapshot> path;
    wp::presence::add_snapshot(path, {0.0, {0.0f, 0.0f, 0.0f}, {}}, 32, 8.0f);
    wp::presence::add_snapshot(path, {0.1, {1.0f, 0.0f, 0.0f}, {}}, 32, 8.0f);
    wp::presence::add_snapshot(path, {0.2, {60.0f, 5.0f, -40.0f}, {}}, 32, 8.0f);
    wp::presence::add_snapshot(path, {0.3, {2.0f, 0.0f, 0.0f}, {}}, 32, 8.0f);
    CHECK(path.size() == 3);
    CHECK(path[2].position[0] == 2.0f);
    wp::presence::add_snapshot(path, {0.4, {200.0f, 0.0f, 0.0f}, {}}, 32, 8.0f);
    wp::presence::add_snapshot(path, {0.5, {201.0f, 0.0f, 0.0f}, {}}, 32, 8.0f);
    CHECK(path.size() == 5);
    CHECK(path[3].position[0] == 200.0f);
    std::vector<Snapshot> run;
    for (int i = 0; i < 40; i++) {
        wp::presence::add_snapshot(run, {i * 0.033, {i * 6.0f, 0.0f, 0.0f}, {}}, 32, 8.0f);
    }
    CHECK(run.size() == 32);
    CHECK(run.back().position[0] == 39 * 6.0f);
    CHECK(run.front().position[0] == 8 * 6.0f);
}

void test_online_menu() {
    for (const char* good : {"127.0.0.1", "192.168.1.20", "0.0.0.0", "255.255.255.255"}) {
        CHECK(wp::online::valid_address(good));
    }
    for (const char* bad : {"", "1.2.3", "1.2.3.4.5", "256.1.1.1", "1..2.3", "a.b.c.d", "1.2.3.", "1234.1.1.1"}) {
        CHECK(!wp::online::valid_address(bad));
    }
    wp::settings::load("");
    wp::options::Menu menu;
    menu.set_open(true);
    menu.select_tab(8);
    CHECK((wp::options::tab_keys(8) == std::vector<std::string>{"online.status", "online.name", "online.address", "online.host", "online.join", "online.color", "online.hero", "online.names", "online.volume"}));
    menu.select(1);
    menu.handle(wp::options::Action::Accept);
    CHECK(wp::options::code_entry_open() && wp::options::take_keyboard_request());
    for (int i = 0; i < 12; i++) {
        wp::options::code_entry_key(0x08);
    }
    CHECK(wp::options::kind("saves.cloud_code") == wp::options::Kind::Info);
    CHECK(wp::options::kind("online.names") == wp::options::Kind::Toggle && wp::options::kind("online.volume") == wp::options::Kind::Slider);
    CHECK(wp::options::code_entry_key(0x25) && wp::options::code_entry_key(0x27));
    CHECK(wp::options::type_code("ab-1"));
    CHECK(wp::options::code_entry_key(0x0D) && !wp::options::code_entry_open());
    CHECK(wp::settings::text("online.name", nullptr) == "ab1");
    menu.select(2);
    menu.handle(wp::options::Action::Accept);
    wp::options::type_code("10.0.0");
    CHECK(wp::options::code_entry_key(0x0D) && wp::options::code_entry_open());
    CHECK(wp::options::code_entry_key(0xBE));
    CHECK(wp::options::code_entry_key('7'));
    CHECK(wp::options::code_entry_key(0x0D) && !wp::options::code_entry_open());
    CHECK(wp::settings::text("online.address", nullptr) == "10.0.0.7");
    wp::options::take_keyboard_request();
    menu.select(2);
    menu.handle(wp::options::Action::Accept);
    CHECK(wp::options::code_entry_open());
    wp::options::paste_text(" k7-pol9 ");
    menu.handle(wp::options::Action::Close);
    CHECK(wp::options::code_entry_open());
    menu.handle(wp::options::Action::Down);
    CHECK(!wp::options::code_entry_open());
    CHECK(wp::settings::text("online.address", nullptr) == "10.0.0.7");
    menu.select(2);
    menu.handle(wp::options::Action::Accept);
    wp::options::paste_text(" k7-pol9 ");
    menu.handle(wp::options::Action::Down);
    CHECK(!wp::options::code_entry_open() && wp::settings::text("online.address", nullptr) == "K7P019");
    wp::options::take_keyboard_request();
    CHECK(wp::online::clean_code("k7-pol") == "K7P01" && !wp::online::valid_code("K7P01") && wp::online::valid_code("K7P01Z"));
    CHECK(wp::online::host("Host", 0, false));
    CHECK(wp::online::running() && (wp::options::tab_keys(8) == std::vector<std::string>{"online.status", "online.local", "online.players", "online.leave", "online.color", "online.hero", "online.names", "online.volume"}));
    wp::online::leave();
    CHECK(!wp::online::running() && wp::online::state() == wp::online::State::Off);
    CHECK(!wp::online::join("nope", "Guest", 1) && wp::online::state() == wp::online::State::Failed);
    wp::online::leave();
}

void test_save_cloud() {
    namespace fs = std::filesystem;
    using namespace wp::cloud;
    auto hex = [](const uint8_t* data, size_t size) {
        std::string out;
        char pair[3];
        for (size_t i = 0; i < size; i++) {
            std::snprintf(pair, sizeof pair, "%02x", data[i]);
            out += pair;
        }
        return out;
    };
    const std::string abc = "abc";
    CHECK(sha256_hex(reinterpret_cast<const uint8_t*>(abc.data()), abc.size()) == "ba7816bf8f01cfea414140de5dae2223b00361a396177a9cb410ff61f20015ad");
    Bytes one = pbkdf2_sha256("password", "salt", 1, 32);
    CHECK(hex(one.data(), one.size()) == "120fb6cffcf8b32c43e7225256c4f837a86548c92ccc35480805987cb70be17b");
    Bytes two = pbkdf2_sha256("password", "salt", 2, 32);
    CHECK(hex(two.data(), two.size()) == "ae4d0c95af6b46d32d0adff928f06dd02a303f8ef3c251dfd6e2d85a95474c43");
    Key key{};
    for (size_t i = 0; i < key.size(); i++) {
        key[i] = static_cast<uint8_t>(0x80 + i);
    }
    const Nonce nonce = {0x07, 0, 0, 0, 0x40, 0x41, 0x42, 0x43, 0x44, 0x45, 0x46, 0x47};
    const Bytes extra = {0x50, 0x51, 0x52, 0x53, 0xc0, 0xc1, 0xc2, 0xc3, 0xc4, 0xc5, 0xc6, 0xc7};
    const std::string poem = "Ladies and Gentlemen of the class of '99: If I could offer you only one tip for the future, sunscreen would be it.";
    Bytes sealed = seal_with_nonce(key, nonce, extra, Bytes(poem.begin(), poem.end()));
    CHECK(sealed.size() == poem.size() + 16);
    CHECK(hex(sealed.data(), 16) == "d31a8d34648e60db7b86afbc53ef7ec2");
    CHECK(hex(sealed.data() + poem.size(), 16) == "1ae10b594f09e26a7e902ecbd0600691");
    Bytes opened;
    CHECK(open_sealed(key, nonce, extra, sealed.data(), sealed.size(), opened));
    CHECK(std::string(opened.begin(), opened.end()) == poem);
    sealed[3] ^= 1;
    CHECK(!open_sealed(key, nonce, extra, sealed.data(), sealed.size(), opened));

    std::string code = new_code();
    std::string cleaned;
    CHECK(code.size() == 10);
    CHECK(clean_code(shown_code(code), cleaned) && cleaned == code);
    CHECK(clean_code("k7p4q-x29tm", cleaned) && cleaned == "K7P4QX29TM");
    CHECK(clean_code("o1il0 abcde", cleaned) && cleaned == "01110ABCDE");
    CHECK(!clean_code("K7P4Q", cleaned));
    CHECK(!clean_code("K7P4Q-X29TU", cleaned));
    CHECK(shown_code("K7P4QX29TM") == "K7P4Q-X29TM");
    Keys keys = derive_keys("K7P4QX29TM");
    CHECK(keys.id.size() == 64);
    CHECK(derive_keys("K7P4QX29TM").id == keys.id);
    CHECK(derive_keys("K7P4QX29TN").id != keys.id);

    Snapshot snapshot;
    snapshot.saved_at = 1790000000;
    snapshot.play_seconds = 3600;
    snapshot.device = "PC";
    snapshot.files = {{"GD0", Bytes(5344, 7)}, {"GD0M", Bytes(5344, 8)}, {"banner.bin", Bytes(29344, 9)}};
    Bytes box = seal(keys.key, snapshot);
    CHECK(box.size() < 65536);
    Snapshot back;
    CHECK(open(keys.key, box, back));
    CHECK(back.device == "PC" && back.saved_at == 1790000000 && back.play_seconds == 3600 && back.files.size() == 3);
    CHECK(progress_hash(back) == progress_hash(snapshot));
    Key wrong = keys.key;
    wrong[0] ^= 1;
    CHECK(!open(wrong, box, back));
    box[box.size() / 2] ^= 1;
    CHECK(!open(keys.key, box, back));
    Snapshot unsafe = snapshot;
    unsafe.files = {{"../evil", Bytes(4, 1)}};
    CHECK(!open(keys.key, seal(keys.key, unsafe), back));

    std::error_code error;
    fs::path folder = fs::temp_directory_path(error) / "wp_save_cloud_tests";
    fs::remove_all(folder, error);
    fs::create_directories(folder, error);
    {
        std::ofstream photo(folder / "Pic0", std::ios::binary);
        photo << "photo";
    }
    CHECK(write_save(folder, snapshot));
    CHECK(read_file(folder / "Pic0") == "photo");
    Snapshot stored;
    CHECK(read_save(folder, stored));
    CHECK(progress_hash(stored) == progress_hash(snapshot));
    Snapshot smaller = snapshot;
    smaller.files.pop_back();
    CHECK(write_save(folder, smaller));
    CHECK(!fs::exists(folder / "banner.bin", error));
    fs::remove_all(folder, error);

    auto facts = [](const char* local, const char* agreed, const char* remote, bool start) {
        Facts value;
        value.local = local;
        value.agreed = agreed;
        value.remote = remote;
        value.at_start = start;
        return decide(value);
    };
    CHECK(facts("", "", "", true) == Decision::Nothing);
    CHECK(facts("a", "", "", true) == Decision::Upload);
    CHECK(facts("a", "", "a", true) == Decision::Nothing);
    CHECK(facts("", "", "b", true) == Decision::Download);
    CHECK(facts("", "", "b", false) == Decision::Nothing);
    CHECK(facts("a", "", "b", true) == Decision::Ask);
    CHECK(facts("a", "a", "b", true) == Decision::Download);
    CHECK(facts("a", "a", "b", false) == Decision::Nothing);
    CHECK(facts("c", "a", "a", false) == Decision::Upload);
    CHECK(facts("c", "a", "b", true) == Decision::Ask);
}

void test_save_backups() {
    namespace fs = std::filesystem;
    using wp::saves::Result;
    std::error_code error;
    fs::path root = fs::temp_directory_path(error) / "wp_save_backup_tests";
    fs::remove_all(root, error);
    fs::path nand = root / "nand";
    fs::path backups = wp::saves::backups_beside(nand);
    fs::path relative = wp::saves::save_relative(0x53555045);
    fs::path save = nand / relative;
    const std::time_t start = 1790000000;
    CHECK(relative == fs::path("title/00010000/53555045/data"));
    CHECK(backups == root / "backups");
    CHECK(wp::saves::backups_beside(fs::path(nand) += "/") == backups);

    CHECK(wp::saves::back_up(nand, relative, backups, 5, start).result == Result::NoSave);
    CHECK(wp::saves::list(backups).empty());

    write_file(save / "GD0", "first");
    write_file(save / "banner.bin", "banner");
    std::string problem;
    CHECK(wp::saves::validate(save, problem));
    wp::saves::Outcome first = wp::saves::back_up(nand, relative, backups, 5, start);
    CHECK(first.result == Result::Created);
    CHECK(wp::saves::list(backups).size() == 1);
    CHECK(wp::saves::same_contents(save, first.backup / relative));
    CHECK(read_file(first.backup / relative / "GD0") == "first");

    CHECK(wp::saves::back_up(nand, relative, backups, 5, start + 10).result == Result::Unchanged);
    CHECK(wp::saves::list(backups).size() == 1);

    write_file(save / "GD0", "second");
    wp::saves::Outcome same_second = wp::saves::back_up(nand, relative, backups, 5, start);
    CHECK(same_second.result == Result::Created);
    std::vector<wp::saves::Backup> listed = wp::saves::list(backups);
    CHECK(listed.size() == 2 && listed.front().path == same_second.backup && listed.back().path == first.backup);

    for (int i = 0; i < 4; i++) {
        write_file(save / "GD0", "round " + std::to_string(i));
        CHECK(wp::saves::back_up(nand, relative, backups, 3, start + 100 + i).result == Result::Created);
    }
    listed = wp::saves::list(backups);
    CHECK(listed.size() == 3);
    CHECK(listed.size() == 3 && read_file(listed[0].path / relative / "GD0") == "round 3");
    CHECK(listed.size() == 3 && read_file(listed[2].path / relative / "GD0") == "round 1");
    CHECK(!fs::exists(first.backup) && !fs::exists(same_second.backup));
    CHECK(read_file(save / "GD0") == "round 3");

    write_file(save / "GD0", "current");
    wp::saves::Backup oldest = listed.back();
    CHECK(wp::saves::saved_relative(oldest) == relative);
    wp::saves::Outcome restored = wp::saves::restore(nand, backups, oldest, 3, start + 200);
    CHECK(restored.result == Result::Created);
    CHECK(read_file(save / "GD0") == "round 1");
    CHECK(read_file(save / "banner.bin") == "banner");
    listed = wp::saves::list(backups);
    CHECK(listed.size() == 3 && read_file(listed[0].path / relative / "GD0") == "current");
    CHECK(!fs::exists(fs::path(save) += ".replaced") && !fs::exists(fs::path(save) += ".restoring"));
    CHECK(wp::saves::restore(nand, backups, listed[0], 3, start + 300).result == Result::Created);
    CHECK(read_file(save / "GD0") == "current");
    CHECK(wp::saves::restore(nand, backups, listed[0], 3, start + 400).result == Result::Unchanged);
    listed = wp::saves::list(backups);
    CHECK(listed.size() == 3 && read_file(listed[0].path / relative / "GD0") == "round 1");

    wp::saves::Backup empty{"2026-01-01_00-00-00", backups / "2026-01-01_00-00-00"};
    fs::create_directories(empty.path);
    CHECK(wp::saves::restore(nand, backups, empty, 3, start + 500).result == Result::Failed);
    CHECK(read_file(save / "GD0") == "current");
    fs::create_directories(backups / "notes");
    fs::create_directories(backups / "2026-01-01_00-00-00.partial");
    CHECK(wp::saves::list(backups).size() == 4);
    fs::remove_all(root, error);
}

void test_adopt_root_files() {
    namespace fs = std::filesystem;
    std::error_code error;
    fs::path nand = fs::temp_directory_path(error) / "wp_adopt_tests";
    fs::remove_all(nand, error);
    fs::path relative = wp::saves::save_relative(0x53555050);
    write_file(nand / "GD0", "misplaced");
    write_file(nand / "banner.bin", "banner");
    write_file(nand / "shared2" / "sys" / "SYSCONF", "config");
    std::vector<std::string> moved = wp::saves::adopt_root_files(nand, relative);
    CHECK(moved.size() == 2);
    CHECK(read_file(nand / relative / "GD0") == "misplaced");
    CHECK(read_file(nand / relative / "banner.bin") == "banner");
    CHECK(!fs::exists(nand / "GD0") && !fs::exists(nand / "banner.bin"));
    CHECK(read_file(nand / "shared2" / "sys" / "SYSCONF") == "config");
    write_file(nand / "GD0", "stale");
    CHECK(wp::saves::adopt_root_files(nand, relative).empty());
    CHECK(read_file(nand / relative / "GD0") == "misplaced");
    CHECK(read_file(nand / "GD0") == "stale");
    fs::remove_all(nand, error);
}

void test_title_data_directory() {
    namespace fs = std::filesystem;
    std::error_code error;
    fs::path parent = fs::temp_directory_path(error) / "wp_title_tests";
    fs::remove_all(parent, error);
    fs::path nand = parent / "nand";
    wp::wr32(0x80000000, 0x53555050);
    CHECK(wp::nand::mount(nand.string()));
    CHECK(fs::is_directory(nand / "title" / "00010000" / "53555050" / "data"));
    fs::remove_all(parent, error);
}

void test_read_directory_forms() {
    namespace fs = std::filesystem;
    std::error_code error;
    fs::path parent = fs::temp_directory_path(error) / "wp_read_directory_tests";
    fs::remove_all(parent, error);
    fs::path nand = parent / "nand";
    CHECK(wp::nand::mount(nand.string()));
    fs::create_directories(nand / "tmp" / "list", error);
    for (const char* name : {"a", "b", "c"}) {
        write_file(nand / "tmp" / "list" / name, "x");
    }
    int32_t file_system = wp::ios::open("/dev/fs", 0);
    const uint32_t path = 0x80202000;
    const uint32_t vectors = 0x80203000;
    const uint32_t count = 0x80204000;
    const uint32_t sentinel = 0x80204100;
    const uint32_t maximum = 0x80204200;
    const uint32_t names = 0x80205000;
    std::memcpy(wp::host(path), "/tmp/list", 10);

    wp::wr32(vectors, path);
    wp::wr32(vectors + 4, 64);
    wp::wr32(vectors + 8, count);
    wp::wr32(vectors + 12, 4);
    wp::wr32(vectors + 16, sentinel);
    wp::wr32(sentinel, 0xDEADBEEF);
    CHECK(wp::ios::ioctlv(file_system, 4, 1, 1, vectors) == 0);
    CHECK(wp::rd32(count) == 3);
    CHECK(wp::rd32(sentinel) == 0xDEADBEEF);

    wp::wr32(maximum, 2);
    wp::wr32(vectors + 8, maximum);
    wp::wr32(vectors + 12, 4);
    wp::wr32(vectors + 16, names);
    wp::wr32(vectors + 20, 2 * 13);
    wp::wr32(vectors + 24, count);
    wp::wr32(vectors + 28, 4);
    CHECK(wp::ios::ioctlv(file_system, 4, 2, 2, vectors) == 0);
    CHECK(wp::rd32(count) == 2);
    CHECK(wp::rd8(names) != 0 && wp::rd8(names + 13) != 0);
    fs::remove_all(parent, error);
}

void test_file_attributes() {
    namespace fs = std::filesystem;
    std::error_code error;
    fs::path parent = fs::temp_directory_path(error) / "wp_file_attribute_tests";
    fs::remove_all(parent, error);
    fs::path nand = parent / "nand";
    CHECK(wp::nand::mount(nand.string()));
    fs::create_directories(nand / "tmp", error);
    write_file(nand / "tmp" / "save", "x");
    int32_t file_system = wp::ios::open("/dev/fs", 0);
    const uint32_t request = 0x80206000;
    const uint32_t input = 0x80206100;
    const uint32_t output = 0x80206200;
    auto get_attributes = [&](const char* path) {
        std::memset(wp::host(input), 0, 64);
        std::memcpy(wp::host(input), path, std::strlen(path) + 1);
        std::memset(wp::host(output), 0xCC, 80);
        wp::wr32(request, 6);
        wp::wr32(request + 8, static_cast<uint32_t>(file_system));
        wp::wr32(request + 12, 6);
        wp::wr32(request + 16, input);
        wp::wr32(request + 20, 64);
        wp::wr32(request + 24, output);
        wp::wr32(request + 28, 74);
        uint64_t ticks = 0;
        return wp::ios::send(request, ticks);
    };
    CHECK(get_attributes("/tmp/save") == 0);
    CHECK(wp::rd32(output) == 0x1000 && wp::rd16(output + 4) == 0x3031);
    CHECK(std::strcmp(reinterpret_cast<const char*>(wp::host(output + 6)), "/tmp/save") == 0);
    CHECK(wp::rd8(output + 70) == 3 && wp::rd8(output + 71) == 3 && wp::rd8(output + 72) == 3 && wp::rd8(output + 73) == 0);
    CHECK(wp::rd8(output + 74) == 0xCC);
    CHECK(get_attributes("/tmp/missing") < 0);
    fs::remove_all(parent, error);
}

void test_descriptor_reuse() {
    const uint32_t request = 0x80206000;
    auto close = [&](int32_t descriptor) {
        wp::wr32(request, 2);
        wp::wr32(request + 8, static_cast<uint32_t>(descriptor));
        uint64_t ticks = 0;
        return wp::ios::send(request, ticks);
    };
    int32_t kept = wp::ios::open("/dev/di");
    int32_t highest = kept;
    for (int i = 0; i < 300; i++) {
        int32_t first = wp::ios::open("/dev/di");
        int32_t second = wp::ios::open("/dev/di");
        CHECK(first >= 0 && second >= 0 && first != second && first != kept && second != kept);
        highest = std::max(highest, std::max(first, second));
        CHECK(close(first) == 0);
        CHECK(close(second) == 0);
    }
    CHECK(highest < 24);
    CHECK(close(kept) == 0);
}

void test_pad_mapping() {
    using namespace wp::padmap;
    CHECK(format_binding(default_binding(3, true)) == "south");
    CHECK(format_binding(default_binding(2, true)) == "east,west");
    CHECK(format_binding(default_binding(0, true)) == "north,right_shoulder");
    CHECK(format_binding(default_binding(8, true)) == "left_shoulder+dpad_up");
    CHECK(format_binding(default_binding(kPointerAction, true)) == "left_stick");
    CHECK(format_binding(default_binding(0, false)) == "south,right_shoulder");
    CHECK(format_binding(default_binding(3, false)) == "north");
    CHECK(format_binding(parse_binding("auto", 2, true)) == "east,west");
    CHECK(format_binding(parse_binding(" West , EAST ", 2, true)) == "east,west");
    CHECK(format_binding(parse_binding("", 0, true)) == "north,right_shoulder");
    CHECK(format_binding(parse_binding("nimporte", 0, true)) == "north,right_shoulder");
    CHECK(parse_binding("none", 0, true).empty());
    CHECK(format_binding({}) == "none");
    CHECK(format_binding(parse_binding("dpad_up+Left_Shoulder", 8, true)) == "left_shoulder+dpad_up");
    Mapping mapping;
    for (size_t i = 0; i < kActionCount; i++) {
        mapping[i] = default_binding(i, true);
    }
    Pressed south;
    south.held[kSouth] = true;
    CHECK(buttons(south, mapping) == wp::input::kButtonTwo);
    mapping[3] = parse_binding("west", 3, true);
    Pressed west;
    west.held[kWest] = true;
    CHECK((buttons(west, mapping) & wp::input::kButtonTwo) != 0);
    CHECK(buttons(south, mapping) == 0);
    Pressed chord;
    chord.held[kLeftShoulder] = true;
    chord.held[kDpadUp] = true;
    mapping[3] = parse_binding("dpad_up", 3, true);
    CHECK(buttons(chord, mapping) == wp::input::kMotionSwingUp);
    Pressed stick;
    stick.held[kLeftStick] = true;
    CHECK(held(default_binding(kPointerAction, true), stick));
    CHECK(!held(default_binding(kPointerAction, true), south));
    CHECK(!held({}, south));
    CHECK(without("north,right_shoulder", kNorth, 0, true) == "right_shoulder");
    CHECK(without("north", kNorth, 0, true) == "none");
    CHECK(without("left_shoulder+dpad_up", kDpadUp, 8, true) == "left_shoulder+dpad_up");
    CHECK(physical_from_name("left_trigger") == kLeftTrigger);
    CHECK(physical_from_name("auto") < 0);
    CHECK(std::string(physical_name(kRightShoulder)) == "right_shoulder");
    CHECK(setting_key(6) == "pad.home");
}

void test_control_names() {
    using wp::padmap::Family;
    wp::ui::set_language(wp::ui::Language::English);
    CHECK(wp::control_names::pad_button(wp::padmap::kSouth, Family::Xbox) == "A");
    CHECK(wp::control_names::pad_button(wp::padmap::kSouth, Family::Switch) == "B");
    CHECK(wp::control_names::pad_button(wp::padmap::kSouth, Family::PlayStation4) == "Cross");
    CHECK(wp::control_names::pad_button(wp::padmap::kBack, Family::PlayStation5) == "Create");
    CHECK(wp::control_names::pad_button(wp::padmap::kBack, Family::Xbox360) == "Back");
    CHECK(wp::control_names::pad_button(wp::padmap::kStart, Family::PlayStation3) == "Start");
    CHECK(wp::control_names::pad_button(wp::padmap::kLeftTrigger, Family::Switch) == "ZL");
    CHECK(wp::control_names::pad_button(wp::padmap::kRightShoulder, Family::PlayStation4) == "R1");
    CHECK(wp::control_names::pad_binding(wp::padmap::parse_binding("north,right_shoulder", 0, true), Family::PlayStation4) == "Triangle, R1");
    CHECK(wp::control_names::pad_binding(wp::padmap::parse_binding("left_shoulder+dpad_up", 8, true), Family::Xbox) == "LB + D-pad up");
    CHECK(wp::control_names::pad_binding({}, Family::Xbox) == "\xE2\x80\x94");
    wp::ui::set_language(wp::ui::Language::French);
    CHECK(wp::control_names::pad_button(wp::padmap::kSouth, Family::PlayStation4) == "Croix");
    CHECK(wp::control_names::pad_button(wp::padmap::kDpadUp, Family::PlayStation4).find("Croix dir") == 0);
    for (wp::ui::Language language : {wp::ui::Language::English, wp::ui::Language::French, wp::ui::Language::Spanish, wp::ui::Language::Galician, wp::ui::Language::German, wp::ui::Language::Italian, wp::ui::Language::Dutch, wp::ui::Language::Portuguese}) {
        wp::ui::set_language(language);
        for (Family family : {Family::Xbox, Family::Xbox360, Family::PlayStation3, Family::PlayStation4, Family::PlayStation5, Family::Switch}) {
            for (int physical = 0; physical < wp::padmap::kPhysicalCount; physical++) {
                std::string name = wp::control_names::pad_button(physical, family);
                CHECK(!name.empty() && name.rfind("pad.", 0) != 0);
            }
        }
    }
    auto azerty = [](int code) -> uint32_t { return code == '1' ? '&' : code == '2' ? 0xE9 : code >= 'A' && code <= 'Z' ? static_cast<uint32_t>(code) : 0; };
    auto nothing = [](int) -> uint32_t { return 0; };
    wp::ui::set_language(wp::ui::Language::English);
    CHECK(wp::control_names::key('1', azerty) == "&");
    CHECK(wp::control_names::key('2', azerty) == "\xC3\xA9");
    CHECK(wp::control_names::key('E', azerty) == "E");
    CHECK(wp::control_names::key('E', nothing) == "E");
    CHECK(wp::control_names::key(0x01, azerty) == "Left click");
    CHECK(wp::control_names::key(0x20, azerty) == "Space");
    CHECK(wp::control_names::key(0x78, azerty) == "F9");
    CHECK(wp::control_names::key(0x26, azerty) == "Up");
    CHECK(wp::control_names::key(0x60, azerty) == "Num 0");
    CHECK(wp::control_names::keys({}) == "—");
    wp::ui::set_language(wp::ui::Language::French);
    CHECK(wp::control_names::key(0x01, azerty) == "Clic gauche");
    CHECK(wp::control_names::key(0x08, azerty) == "Retour arrière");
    CHECK(wp::control_names::key(0x20, azerty) == "Espace");
    for (wp::ui::Language language : {wp::ui::Language::English, wp::ui::Language::French, wp::ui::Language::Spanish, wp::ui::Language::Galician, wp::ui::Language::German, wp::ui::Language::Italian, wp::ui::Language::Dutch, wp::ui::Language::Portuguese}) {
        wp::ui::set_language(language);
        for (int code = 0; code < 0x200; code++) {
            if (!wp::keymap::key_name(code).empty()) {
                std::string name = wp::control_names::key(code, nothing);
                CHECK(!name.empty() && name.rfind("key.", 0) != 0);
            }
        }
    }
    wp::ui::set_language(wp::ui::Language::English);
}

void test_custom_texture_hash() {
    using wp::gx::custom_textures::xxh64;
    const char* sentence = "Nobody inspects the spammish repetition";
    uint8_t sequence[256];
    for (int i = 0; i < 256; i++) {
        sequence[i] = static_cast<uint8_t>(i);
    }
    CHECK(xxh64("", 0) == 0xEF46DB3751D8E999ull);
    CHECK(xxh64("a", 1) == 0xD24EC4F1A98C6E5Bull);
    CHECK(xxh64("abc", 3) == 0x44BC2CF5AD770999ull);
    CHECK(xxh64(sentence, std::strlen(sentence)) == 0xFBCEA83C8A378BF1ull);
    CHECK(xxh64(sequence, sizeof sequence) == 0x1FACBE8406CD904Bull);
    CHECK(xxh64("", 0, 0x9E3779B1) == 0xAC75FDA2929B17EFull);
    CHECK(xxh64("abc", 3, 0x9E3779B1) == 0x1318DF30094A85FDull);
    CHECK(xxh64(sentence, std::strlen(sentence), 0x9E3779B1) == 0x56DB22DD5B051147ull);
    CHECK(xxh64(sequence, sizeof sequence, 0x9E3779B1) == 0xD48195F45908996Cull);
}

void test_custom_texture_names() {
    namespace ct = wp::gx::custom_textures;
    const uint8_t c4[] = {0x35, 0x74};
    ct::PaletteRange range = ct::used_palette_range(c4, sizeof c4, 8);
    CHECK(range.first == 3 && range.count == 5);
    const uint8_t c8[] = {10, 200, 50};
    range = ct::used_palette_range(c8, sizeof c8, 9);
    CHECK(range.first == 10 && range.count == 191);
    const uint8_t c14[] = {0x12, 0x34, 0x00, 0x05, 0xC0, 0x07};
    range = ct::used_palette_range(c14, sizeof c14, 10);
    CHECK(range.first == 5 && range.count == 0x1230);
    range = ct::used_palette_range(c8, sizeof c8, 4);
    CHECK(range.count == 0);

    uint8_t data[32];
    for (int i = 0; i < 32; i++) {
        data[i] = static_cast<uint8_t>(i);
    }
    ct::TextureName plain = ct::name_texture(data, sizeof data, 4, 4, 4, false, nullptr);
    CHECK(plain.full() == "tex1_4x4_cbf59c5116ff32b4_4");
    CHECK(plain.wildcard() == "tex1_4x4_cbf59c5116ff32b4_$_4");
    CHECK(ct::name_texture(data, sizeof data, 4, 4, 4, true, nullptr).full() == "tex1_4x4_m_cbf59c5116ff32b4_4");

    uint8_t indices[32];
    for (int i = 0; i < 32; i++) {
        indices[i] = static_cast<uint8_t>(i % 4 + 2);
    }
    uint8_t tlut[512];
    for (int i = 0; i < 512; i++) {
        tlut[i] = static_cast<uint8_t>(i);
    }
    ct::TextureName palette = ct::name_texture(indices, sizeof indices, 8, 4, 9, false, tlut);
    CHECK(palette.full() == "tex1_8x4_5e9da7e61227046a_6ac8c5a2eb076b8a_9");
    CHECK(palette.wildcard() == "tex1_8x4_5e9da7e61227046a_$_9");
    CHECK(ct::level_name(palette.full(), 0) == palette.full());
    CHECK(ct::level_name(palette.full(), 2) == palette.full() + "_mip2");
}

void test_custom_texture_index() {
    namespace ct = wp::gx::custom_textures;
    ct::Index index;
    ct::TextureName name{"tex1_8x4", "5e9da7e61227046a", "_6ac8c5a2eb076b8a", "9"};
    CHECK(index.resolve(name).empty());
    CHECK(index.add("pack/menus/TEX1_8x4_5E9DA7E61227046A_6AC8C5A2EB076B8A_9.PNG"));
    CHECK(!index.add("pack/tex1_8x4_5e9da7e61227046a_6ac8c5a2eb076b8a_9.dds"));
    CHECK(!index.add("pack/readme.png"));
    CHECK(index.add("pack/tex1_4x4_0000000000000001_5_arb.png"));
    CHECK(index.add("pack/tex1_4x4_0000000000000001_5_mip1.png"));
    CHECK(index.size() == 3);
    CHECK(index.resolve(name) == "tex1_8x4_5e9da7e61227046a_6ac8c5a2eb076b8a_9");
    CHECK(index.find("tex1_4x4_0000000000000001_5") != nullptr);
    CHECK(index.find(ct::level_name("tex1_4x4_0000000000000001_5", 1)) != nullptr);
    CHECK(index.find(ct::level_name("tex1_4x4_0000000000000001_5", 2)) == nullptr);
    CHECK(index.add("pack/tex1_8x4_5e9da7e61227046a_$_9.png"));
    CHECK(index.resolve(name) == "tex1_8x4_5e9da7e61227046a_$_9");
    name.texture = "0000000000000000";
    CHECK(index.resolve(name).empty());

    std::error_code error;
    std::filesystem::path root = std::filesystem::temp_directory_path(error) / "wp_custom_textures_test";
    std::filesystem::remove_all(root, error);
    std::filesystem::create_directories(root / "S2LP01" / "menus", error);
    std::ofstream(root / "S2LP01" / "menus" / "tex1_4x4_cbf59c5116ff32b4_4.png") << "x";
    std::ofstream(root / "S2LP01" / "notes.txt") << "x";
    ct::Index scanned;
    CHECK(scanned.scan(root) == 1);
    CHECK(scanned.find("tex1_4x4_cbf59c5116ff32b4_4") != nullptr);
    CHECK(scanned.scan(root / "missing") == 0);

    std::vector<uint32_t> pixels = {0xFF0000FFu, 0x8000FF00u, 0x00FF0000u, 0x12345678u, 0xFFFFFFFFu, 0x00000000u};
    std::filesystem::path png = root / "round_trip.png";
    wp::video::save_png_rgba(png.string().c_str(), pixels, 3, 2);
    std::vector<uint32_t> decoded;
    uint32_t width = 0;
    uint32_t height = 0;
    CHECK(ct::decode_png(png, decoded, width, height));
    CHECK(width == 3 && height == 2 && decoded == pixels);
    CHECK(!ct::decode_png(root / "S2LP01" / "menus" / "tex1_4x4_cbf59c5116ff32b4_4.png", decoded, width, height));
    CHECK(width == 3 && height == 2 && decoded == pixels);
    std::filesystem::remove_all(root, error);
}

std::vector<uint8_t> lz11_runs(const std::vector<uint8_t>& data) {
    std::vector<uint8_t> out = {0x11, static_cast<uint8_t>(data.size()), static_cast<uint8_t>(data.size() >> 8), static_cast<uint8_t>(data.size() >> 16)};
    size_t flags = 0;
    int bit = -1;
    for (size_t at = 0; at < data.size(); bit--) {
        if (bit < 0) {
            flags = out.size();
            out.push_back(0);
            bit = 7;
        }
        size_t run = 0;
        while (at > 0 && at + run < data.size() && data[at + run] == data[at - 1] && run < 0x110) {
            run++;
        }
        if (run < 0x11) {
            out.push_back(data[at++]);
            continue;
        }
        out[flags] |= static_cast<uint8_t>(1 << bit);
        out.insert(out.end(), {static_cast<uint8_t>((run - 0x11) >> 4), static_cast<uint8_t>((run - 0x11) << 4), 0});
        at += run;
    }
    return out;
}

void test_hd_progress_text() {
    for (wp::ui::Language language : {wp::ui::Language::English, wp::ui::Language::French, wp::ui::Language::Spanish, wp::ui::Language::Galician, wp::ui::Language::German, wp::ui::Language::Italian, wp::ui::Language::Dutch, wp::ui::Language::Portuguese}) {
        wp::ui::set_language(language);
        for (wp::hd_textures::State state : {wp::hd_textures::State::Reading, wp::hd_textures::State::Downloading, wp::hd_textures::State::Enlarging,
                                             wp::hd_textures::State::Retrying, wp::hd_textures::State::Checking, wp::hd_textures::State::Done,
                                             wp::hd_textures::State::Failed}) {
            wp::hd_textures::Progress job;
            job.state = state;
            job.done = 312;
            job.total = 1104;
            job.found = 2784;
            job.again = 1104;
            job.still_empty = 2;
            job.made = 2380;
            job.seconds_left = 1500;
            job.error = "vkQueueSubmit failed -4";
            std::vector<std::string> lines = wp::hd_textures::describe(job);
            CHECK(!lines.empty());
            for (const std::string& line : lines) {
                CHECK(!line.empty() && line.find('{') == std::string::npos && line.find("hd.") != 0);
            }
        }
    }
    wp::ui::set_language(wp::ui::Language::English);
    wp::hd_textures::Progress retry;
    retry.state = wp::hd_textures::State::Retrying;
    retry.done = 312;
    retry.total = 1104;
    retry.again = 1104;
    retry.still_empty = 2;
    retry.seconds_left = 1500;
    std::vector<std::string> lines = wp::hd_textures::describe(retry);
    CHECK(lines.size() == 3);
    CHECK(lines[1] == "1104 came out empty after a graphics card error");
    CHECK(lines[2] == "310 of 1104 redone \xC2\xB7 2 still empty \xC2\xB7 about 25 min left");
    wp::hd_textures::Progress done;
    done.state = wp::hd_textures::State::Done;
    done.made = 2380;
    done.again = 1104;
    done.still_empty = 2;
    lines = wp::hd_textures::describe(done);
    CHECK(lines.size() == 3 && lines[1] == "2380 textures in HD \xC2\xB7 1102 redone" && lines[2] == "2 could not be enlarged and keep their original look");
    done.kept = 40;
    lines = wp::hd_textures::describe(done);
    CHECK(lines.size() == 4 && lines[2] == "40 kept as they are on purpose: enlarging them changed their drawing");
    CHECK(wp::hd_textures::describe(wp::hd_textures::Progress{}).empty());
    std::vector<uint32_t> original(8 * 8);
    for (size_t i = 0; i < original.size(); i++) {
        original[i] = (i % 3 == 0 ? 0xFF2040E0u : 0xFFE0C020u);
    }
    std::vector<uint32_t> larger(32 * 32);
    for (uint32_t y = 0; y < 32; y++) {
        for (uint32_t x = 0; x < 32; x++) {
            larger[y * 32 + x] = original[(y / 4) * 8 + x / 4];
        }
    }
    CHECK(wp::hd_textures::matches(original, 8, 8, larger, 32, 32));
    CHECK(!wp::hd_textures::matches(original, 8, 8, larger, 32, 16));
    std::vector<uint32_t> broken = larger;
    std::fill(broken.begin() + 32 * 4, broken.end(), 0u);
    CHECK(!wp::hd_textures::matches(original, 8, 8, broken, 32, 32));
    broken = larger;
    std::fill(broken.begin() + 32 * 28, broken.end(), 0xFF00FF00u);
    CHECK(!wp::hd_textures::matches(original, 8, 8, broken, 32, 32));
    std::vector<uint32_t> same = larger;
    wp::hd_textures::Range range = wp::hd_textures::keep_in_range(original, 8, 8, same, 32, 32);
    CHECK(range.matched && !range.changed && range.strayed == 0.0 && same == larger);
    CHECK(!wp::hd_textures::keep_in_range(original, 8, 8, same, 32, 16).matched);
    std::vector<uint32_t> dark(8 * 8, 0xFF000000u);
    dark[3 * 8 + 3] = 0xFF181818u;
    std::vector<uint32_t> speck(32 * 32, 0xFF000000u);
    speck[13 * 32 + 13] = 0xFFC8C8C8u;
    speck[30 * 32 + 30] = 0xFF505050u;
    range = wp::hd_textures::keep_in_range(dark, 8, 8, speck, 32, 32);
    CHECK(range.changed && range.strayed == 2.0 / 1024);
    CHECK(speck[13 * 32 + 13] == 0xFF181818u && speck[30 * 32 + 30] == 0xFF000000u);
}

void test_disc_textures() {
    namespace ct = wp::gx::custom_textures;
    auto put32 = [](std::vector<uint8_t>& data, size_t at, uint32_t value) {
        for (int i = 0; i < 4; i++) {
            data[at + i] = static_cast<uint8_t>(value >> (24 - 8 * i));
        }
    };
    std::vector<uint8_t> tpl(0x80 + 32);
    put32(tpl, 0, 0x0020AF30);
    put32(tpl, 4, 2);
    put32(tpl, 8, 0x0C);
    put32(tpl, 0x0C, 0x1C);
    put32(tpl, 0x14, 0x40);
    for (size_t header : {0x1C, 0x40}) {
        put32(tpl, header, 4 << 16 | 8);
        put32(tpl, header + 4, 1);
        put32(tpl, header + 8, 0x80);
        put32(tpl, header + 0x14, header == 0x1C ? 1 : 5);
    }
    std::fill(tpl.begin() + 0x80, tpl.end(), 0x80);
    std::vector<uint8_t> archive(0x40);
    put32(archive, 0, 0x55AA382D);
    put32(archive, 4, 0x20);
    put32(archive, 0x20, 0x01000000);
    put32(archive, 0x28, 2);
    put32(archive, 0x30, 0x40);
    put32(archive, 0x34, static_cast<uint32_t>(tpl.size()));
    archive.insert(archive.end(), tpl.begin(), tpl.end());

    std::error_code error;
    std::filesystem::path root = std::filesystem::temp_directory_path(error) / "wp_disc_textures_test";
    std::filesystem::remove_all(root, error);
    std::filesystem::create_directories(root / "files" / "Archive", error);
    std::vector<uint8_t> packed = lz11_runs(archive);
    CHECK(packed.size() < archive.size());
    for (const char* name : {"Archive/MenuRes_Fr.dac", "Archive/MenuRes_Ge.dac"}) {
        std::ofstream(root / "files" / name, std::ios::binary).write(reinterpret_cast<const char*>(packed.data()), static_cast<std::streamsize>(packed.size()));
    }
    std::ofstream(root / "files" / "readme.txt") << "not a texture";
    CHECK(wp::gx::disc_textures::export_flat(root / "files", root / "out") == 1);
    std::string name = ct::name_texture(tpl.data() + 0x80, 32, 8, 4, 1, false, nullptr).full();
    std::vector<uint32_t> pixels;
    uint32_t width = 0;
    uint32_t height = 0;
    CHECK(ct::decode_png(root / "out" / (name + ".png"), pixels, width, height));
    CHECK(width == 8 && height == 4 && pixels.size() == 32 && pixels[0] == pixels[31]);
    size_t written = 0;
    for (const auto& entry : std::filesystem::directory_iterator(root / "out", error)) {
        written += entry.is_regular_file() ? 1 : 0;
    }
    CHECK(written == 1);
    std::filesystem::remove_all(root, error);
}

int blend_factor(wp::gx::BlendFactor factor, int written, int tev, int destination) {
    using wp::gx::BlendFactor;
    switch (factor) {
    case BlendFactor::Zero:
        return 0;
    case BlendFactor::One:
        return 255;
    case BlendFactor::SourceColor:
    case BlendFactor::SourceAlpha:
        return written;
    case BlendFactor::InverseSourceColor:
    case BlendFactor::InverseSourceAlpha:
        return 255 - written;
    case BlendFactor::DestinationColor:
    case BlendFactor::DestinationAlpha:
        return destination;
    case BlendFactor::InverseDestinationColor:
    case BlendFactor::InverseDestinationAlpha:
        return 255 - destination;
    case BlendFactor::TevColor:
    case BlendFactor::TevAlpha:
        return tev;
    case BlendFactor::InverseTevAlpha:
        return 255 - tev;
    }
    return -1;
}

int blend_channel(const wp::gx::BlendState& state, bool alpha, int tev, int destination) {
    using wp::gx::LogicSource;
    int written = state.output == LogicSource::Tev ? tev : (state.output == LogicSource::Zero ? 0 : (state.output == LogicSource::One ? 255 : 255 - tev));
    if (!state.enable) {
        return written;
    }
    double source = written * blend_factor(alpha ? state.source_alpha : state.source, written, tev, destination) / (255.0 * 255.0);
    double target = destination * blend_factor(alpha ? state.destination_alpha : state.destination, written, tev, destination) / (255.0 * 255.0);
    wp::gx::BlendOperation operation = alpha ? state.alpha_operation : state.operation;
    double value = operation == wp::gx::BlendOperation::Add ? source + target
                   : (operation == wp::gx::BlendOperation::Subtract ? source - target : target - source);
    value = value < 0.0 ? 0.0 : (value > 1.0 ? 1.0 : value);
    return static_cast<int>(value * 255.0 + 0.5);
}

int logic_reference(uint32_t op, int s, int d) {
    int results[16] = {0, s & d, s & ~d, s, ~s & d, d, s ^ d, s | d, ~(s | d), ~(s ^ d), ~d, s | ~d, ~s, ~s | d, ~(s & d), 255};
    return results[op] & 255;
}

void test_gx_logic_ops() {
    using namespace wp::gx;
    for (uint32_t op = 0; op < 16; op++) {
        uint32_t mode = 2 | (1u << 3) | (1u << 4) | (op << 12);
        BlendState state = blend_state(mode, true, false, true);
        CHECK(state.logic_op);
        CHECK(state.logic_mode == op);
        if (op == 5) {
            CHECK(!state.color_update && !state.alpha_update && !state.enable);
            CHECK(blend_state(mode, true, true, true).alpha_update);
            continue;
        }
        CHECK(state.color_update && state.alpha_update);
        bool binary = true;
        for (int s = 0; s <= 255; s += 255) {
            for (int d = 0; d <= 255; d += 255) {
                binary &= blend_channel(state, false, s, d) == logic_reference(op, s, d);
                binary &= blend_channel(state, true, s, d) == logic_reference(op, s, d);
            }
        }
        CHECK(binary);
        bool exact = true;
        for (int s = 0; s < 256; s++) {
            for (int d = 0; d < 256; d++) {
                exact &= blend_channel(state, false, s, d) == logic_reference(op, s, d) && blend_channel(state, true, s, d) == logic_reference(op, s, d);
            }
        }
        CHECK(exact == logic_op_exact(op));
        BlendState constant = blend_state(mode, true, true, true);
        CHECK(!constant.enable || (constant.source_alpha == BlendFactor::One && constant.destination_alpha == BlendFactor::Zero &&
                                   constant.alpha_operation == BlendOperation::Add));
    }
    CHECK(logic_op_exact(0) && logic_op_exact(3) && logic_op_exact(5) && logic_op_exact(10) && logic_op_exact(12) && logic_op_exact(15));
    CHECK(!logic_op_exact(1) && !logic_op_exact(6) && !logic_op_exact(7) && !logic_op_exact(14));
    CHECK(std::string(logic_op_name(6)) == "xor");

    uint32_t all = 1 | 2 | (1u << 11) | (1u << 3) | (1u << 4) | (6u << 12);
    BlendState subtract = blend_state(all, true, false, true);
    CHECK(subtract.enable && !subtract.logic_op && subtract.operation == BlendOperation::ReverseSubtract);
    CHECK(subtract.source == BlendFactor::One && subtract.destination == BlendFactor::One);
    BlendState subtract_alone = blend_state((1u << 11) | (1u << 3), true, false, true);
    CHECK(!subtract_alone.enable && !subtract_alone.logic_op);
    BlendState subtract_logic = blend_state(2 | (1u << 11) | (1u << 3) | (6u << 12), true, false, true);
    CHECK(subtract_logic.logic_op && subtract_logic.logic_mode == 6 && subtract_logic.operation == BlendOperation::Add);
    BlendState subtract_constant = blend_state(all, true, true, true);
    CHECK(subtract_constant.alpha_operation == BlendOperation::Add && subtract_constant.destination_alpha == BlendFactor::Zero);

    uint32_t blend = 1 | 2 | (1u << 3) | (1u << 4) | (4u << 8) | (5u << 5) | (6u << 12);
    BlendState alpha_blend = blend_state(blend, true, false, true);
    CHECK(alpha_blend.enable && !alpha_blend.logic_op && alpha_blend.operation == BlendOperation::Add);
    CHECK(alpha_blend.source == BlendFactor::TevAlpha && alpha_blend.destination == BlendFactor::InverseTevAlpha);
    CHECK(alpha_blend.source_alpha == BlendFactor::TevAlpha && alpha_blend.destination_alpha == BlendFactor::InverseTevAlpha);
    CHECK(alpha_blend.output == LogicSource::Tev);
    BlendState color_blend = blend_state(1 | (1u << 3) | (1u << 4) | (2u << 8) | (3u << 5), true, false, true);
    CHECK(color_blend.source == BlendFactor::DestinationColor && color_blend.destination == BlendFactor::InverseSourceColor);
    CHECK(color_blend.source_alpha == BlendFactor::DestinationAlpha && color_blend.destination_alpha == BlendFactor::InverseTevAlpha);
    BlendState no_alpha = blend_state(1 | (1u << 3) | (1u << 4) | (6u << 8) | (7u << 5), false, false, true);
    CHECK(no_alpha.source == BlendFactor::One && no_alpha.destination == BlendFactor::Zero && !no_alpha.alpha_update);
    BlendState constant_blend = blend_state(blend, true, true, true);
    CHECK(constant_blend.source_alpha == BlendFactor::One && constant_blend.destination_alpha == BlendFactor::Zero);
    BlendState failing = blend_state(blend, true, false, false);
    CHECK(!failing.color_update && !failing.alpha_update);
    BlendState disabled = blend_state((1u << 3) | (1u << 4) | (4u << 8), true, false, true);
    CHECK(!disabled.enable && !disabled.logic_op && disabled.output == LogicSource::Tev);
}

[[gnu::used]] const char kTestSalt[] = "TSALT22826";

void test_texture_keys() {
    using wp::gx::texture_key;
    // The old XOR key mixed address << 20 with height << 32: these two textures shared an entry.
    uint32_t image0_small = (63u << 10) | 63u;
    uint32_t image0_tall = (127u << 10) | 63u;
    CHECK(texture_key(image0_small, 0x1000, 0, 0) != texture_key(image0_tall, 0x1000, 0, 0));
    CHECK(texture_key(image0_small, 0x1000, 0, 0) != texture_key(image0_small, 0x1001, 0, 0));
    CHECK(texture_key(image0_small, 0x1000, 0, 0) != texture_key(image0_small | (1u << 20), 0x1000, 0, 0));
    CHECK(texture_key(image0_small, 0x1000, 0, 0) != texture_key(image0_small, 0x1000, 1, 0));
    CHECK(texture_key(image0_small, 0x1000, 0, 0x001) != texture_key(image0_small, 0x1000, 0, 0x400));
    CHECK(texture_key(image0_small, 0x1000, 12, 0xFFF) == texture_key(image0_small, 0x1000, 12, 0xFFF));
    CHECK(texture_key(0xFFFFFF, 0xFFFFFF, 15, 0xFFF) == ~0ull);
}

void test_texture_hash_sees_every_byte() {
    for (size_t size : {1u, 7u, 8u, 31u, 32u, 33u, 64u, 71u, 200u}) {
        std::vector<uint8_t> bytes(size);
        for (size_t i = 0; i < size; i++) {
            bytes[i] = static_cast<uint8_t>(i * 37 + 11);
        }
        uint64_t reference = wp::gx::render::hash_bytes(bytes.data(), size);
        for (size_t i = 0; i < size; i++) {
            bytes[i] ^= 0x40;
            CHECK(wp::gx::render::hash_bytes(bytes.data(), size) != reference);
            bytes[i] ^= 0x40;
        }
        CHECK(wp::gx::render::hash_bytes(bytes.data(), size) == reference);
    }
}

uint32_t reference_texel(const uint8_t* data, uint32_t width, uint32_t x, uint32_t y, uint32_t format, const uint8_t* tlut, uint32_t tlut_format) {
    auto be16 = [](const uint8_t* p) { return static_cast<uint32_t>(p[0] << 8 | p[1]); };
    auto rgba = [](uint32_t r, uint32_t g, uint32_t b, uint32_t a) { return r | g << 8 | b << 16 | a << 24; };
    auto e5 = [](uint32_t v) { return v << 3 | v >> 2; };
    auto e6 = [](uint32_t v) { return v << 2 | v >> 4; };
    auto e3 = [](uint32_t v) { return v << 5 | v << 2 | v >> 1; };
    auto c565 = [&](uint32_t v) { return rgba(e5(v >> 11 & 31), e6(v >> 5 & 63), e5(v & 31), 255); };
    auto c5a3 = [&](uint32_t v) {
        if (v & 0x8000) {
            return rgba(e5(v >> 10 & 31), e5(v >> 5 & 31), e5(v & 31), 255);
        }
        return rgba((v >> 8 & 15) * 17, (v >> 4 & 15) * 17, (v & 15) * 17, e3(v >> 12 & 7));
    };
    auto entry = [&](uint32_t index) {
        uint32_t v = be16(tlut + index * 2);
        return tlut_format == 0 ? rgba(v & 255, v & 255, v & 255, v >> 8) : tlut_format == 1 ? c565(v) : c5a3(v);
    };
    uint32_t bw = (format == 0 || format == 8 || format == 14) ? 8 : (format == 1 || format == 2 || format == 9) ? 8 : 4;
    uint32_t bh = (format == 0 || format == 8 || format == 14) ? 8 : 4;
    uint32_t blocks_across = (width + bw - 1) / bw;
    uint32_t bytes = format == 6 ? 64 : 32;
    const uint8_t* block = data + ((y / bh) * blocks_across + x / bw) * bytes;
    uint32_t lx = x % bw;
    uint32_t ly = y % bh;
    switch (format) {
    case 0: {
        uint32_t v = (block[ly * 4 + lx / 2] >> ((lx & 1) ? 0 : 4) & 15) * 17;
        return rgba(v, v, v, v);
    }
    case 1:
        return rgba(block[ly * 8 + lx], block[ly * 8 + lx], block[ly * 8 + lx], block[ly * 8 + lx]);
    case 2: {
        uint32_t v = block[ly * 8 + lx];
        return rgba((v & 15) * 17, (v & 15) * 17, (v & 15) * 17, (v >> 4) * 17);
    }
    case 3:
        return rgba(block[(ly * 4 + lx) * 2 + 1], block[(ly * 4 + lx) * 2 + 1], block[(ly * 4 + lx) * 2 + 1], block[(ly * 4 + lx) * 2]);
    case 4:
        return c565(be16(block + (ly * 4 + lx) * 2));
    case 5:
        return c5a3(be16(block + (ly * 4 + lx) * 2));
    case 6: {
        uint32_t i = (ly * 4 + lx) * 2;
        return rgba(block[i + 1], block[32 + i], block[33 + i], block[i]);
    }
    case 8:
        return entry(block[ly * 4 + lx / 2] >> ((lx & 1) ? 0 : 4) & 15);
    case 9:
        return entry(block[ly * 8 + lx]);
    case 10:
        return entry(be16(block + (ly * 4 + lx) * 2) & 0x3FFF);
    default: {
        const uint8_t* sub = block + ((ly / 4) * 2 + lx / 4) * 8;
        uint32_t a = be16(sub);
        uint32_t b = be16(sub + 2);
        uint32_t r0 = e5(a >> 11 & 31), g0 = e6(a >> 5 & 63), b0 = e5(a & 31);
        uint32_t r1 = e5(b >> 11 & 31), g1 = e6(b >> 5 & 63), b1 = e5(b & 31);
        uint32_t pick = sub[4 + ly % 4] >> (6 - 2 * (lx % 4)) & 3;
        if (pick == 0) {
            return rgba(r0, g0, b0, 255);
        }
        if (pick == 1) {
            return rgba(r1, g1, b1, 255);
        }
        if (a > b) {
            return pick == 2 ? rgba((2 * r0 + r1) / 3, (2 * g0 + g1) / 3, (2 * b0 + b1) / 3, 255) : rgba((r0 + 2 * r1) / 3, (g0 + 2 * g1) / 3, (b0 + 2 * b1) / 3, 255);
        }
        return pick == 2 ? rgba((r0 + r1) / 2, (g0 + g1) / 2, (b0 + b1) / 2, 255) : 0u;
    }
    }
}

void test_texture_decoder_matches_reference() {
    std::mt19937 random(11);
    std::vector<uint8_t> data(64 * 1024);
    std::vector<uint8_t> tlut(32 * 1024);
    for (uint8_t& byte : data) {
        byte = static_cast<uint8_t>(random());
    }
    for (uint8_t& byte : tlut) {
        byte = static_cast<uint8_t>(random());
    }
    int wrong = 0;
    for (uint32_t format : {0u, 1u, 2u, 3u, 4u, 5u, 6u, 8u, 9u, 10u, 14u}) {
        for (uint32_t tlut_format : {0u, 1u, 2u}) {
            for (auto size : {std::pair<uint32_t, uint32_t>{16, 16}, {13, 7}, {32, 8}, {1, 1}, {24, 40}}) {
                std::vector<uint32_t> pixels = wp::gx::render::decode_texture(data.data(), size.first, size.second, format, tlut.data(), tlut_format);
                CHECK(pixels.size() == static_cast<size_t>(size.first) * size.second);
                for (uint32_t y = 0; y < size.second && pixels.size() == static_cast<size_t>(size.first) * size.second; y++) {
                    for (uint32_t x = 0; x < size.first; x++) {
                        if (pixels[y * size.first + x] != reference_texel(data.data(), size.first, x, y, format, tlut.data(), tlut_format)) {
                            wrong++;
                        }
                    }
                }
            }
        }
    }
    CHECK(wrong == 0);
}

void test_cmpr_to_bc1_matches_decoder() {
    std::mt19937 random(5);
    std::vector<uint8_t> data(16 * 1024);
    for (uint8_t& byte : data) {
        byte = static_cast<uint8_t>(random());
    }
    auto e5 = [](uint32_t v) { return v << 3 | v >> 2; };
    auto e6 = [](uint32_t v) { return v << 2 | v >> 4; };
    int wrong = 0;
    for (auto size : {std::pair<uint32_t, uint32_t>{8, 8}, {4, 4}, {16, 8}, {12, 20}, {64, 32}}) {
        uint32_t width = size.first;
        uint32_t height = size.second;
        std::vector<uint32_t> pixels = wp::gx::render::decode_texture(data.data(), width, height, 14, nullptr, 0);
        std::vector<uint8_t> blocks = wp::gx::render::cmpr_to_bc1(data.data(), width, height);
        CHECK(blocks.size() == static_cast<size_t>((width + 3) / 4) * ((height + 3) / 4) * 8);
        for (uint32_t y = 0; y < height; y++) {
            for (uint32_t x = 0; x < width; x++) {
                const uint8_t* block = blocks.data() + (static_cast<size_t>(y / 4) * ((width + 3) / 4) + x / 4) * 8;
                uint32_t a = block[0] | block[1] << 8;
                uint32_t b = block[2] | block[3] << 8;
                uint32_t pick = block[4 + y % 4] >> (2 * (x % 4)) & 3;
                uint32_t r0 = e5(a >> 11 & 31), g0 = e6(a >> 5 & 63), b0 = e5(a & 31);
                uint32_t r1 = e5(b >> 11 & 31), g1 = e6(b >> 5 & 63), b1 = e5(b & 31);
                uint32_t r = 0, g = 0, bl = 0, alpha = 255;
                if (pick == 0) {
                    r = r0, g = g0, bl = b0;
                } else if (pick == 1) {
                    r = r1, g = g1, bl = b1;
                } else if (a > b) {
                    r = pick == 2 ? (2 * r0 + r1) / 3 : (r0 + 2 * r1) / 3;
                    g = pick == 2 ? (2 * g0 + g1) / 3 : (g0 + 2 * g1) / 3;
                    bl = pick == 2 ? (2 * b0 + b1) / 3 : (b0 + 2 * b1) / 3;
                } else if (pick == 2) {
                    r = (r0 + r1) / 2, g = (g0 + g1) / 2, bl = (b0 + b1) / 2;
                } else {
                    alpha = 0;
                }
                if (pixels[y * width + x] != (r | g << 8 | bl << 16 | alpha << 24)) {
                    wrong++;
                }
            }
        }
    }
    CHECK(wrong == 0);
}

void test_fit_motion() {
    const float camera[4][4] = {{0.99f, 0.0f, 0.00000002f, 0.03f}, {0.0f, 1.0f, 0.0f, -0.01f}, {50000.0f, 0.0f, 0.98f, 100000.0f}, {0.01f, 0.0f, 0.0f, 1.02f}};
    std::mt19937 random(7);
    std::uniform_real_distribution<float> unit(-1.0f, 1.0f);
    std::vector<std::array<float, 4>> from;
    std::vector<std::array<float, 4>> to;
    for (int i = 0; i < 300; i++) {
        float w = 5.0f + 100.0f * std::fabs(unit(random));
        std::array<float, 4> f = {unit(random) * w, unit(random) * w, 16000000.0f * (0.5f + 0.4f * unit(random)) * w, w};
        std::array<float, 4> t{};
        for (int r = 0; r < 4; r++) {
            for (int c = 0; c < 4; c++) {
                t[r] += camera[r][c] * f[c];
            }
        }
        if (i % 5 == 0) {
            t[0] += 0.3f * w;
            t[1] -= 0.2f * w;
        }
        from.push_back(f);
        to.push_back(t);
    }
    auto points = [](const std::vector<std::array<float, 4>>& list) { return reinterpret_cast<const float(*)[4]>(list.data()); };
    float fitted[4][4];
    CHECK(wp::gx::fit_motion(points(from), points(to), from.size(), fitted));
    for (size_t i = 1; i < from.size(); i += 7) {
        if (i % 5 == 0) {
            continue;
        }
        for (int r : {0, 1, 3}) {
            float value = 0.0f;
            for (int c = 0; c < 4; c++) {
                value += fitted[r][c] * from[i][c];
            }
            CHECK(std::fabs(value - to[i][r]) < 0.002f * to[i][3]);
        }
    }
    for (auto& t : to) {
        t = {unit(random) * 50.0f, unit(random) * 50.0f, 0.0f, 50.0f};
    }
    CHECK(!wp::gx::fit_motion(points(from), points(to), from.size(), fitted));
    CHECK(!wp::gx::fit_motion(points(from), points(to), 5, fitted));
    from.clear();
    to.clear();
    for (int i = 0; i < 40; i++) {
        std::array<float, 4> f = {unit(random), unit(random), 1000.0f, 1.0f};
        from.push_back(f);
        to.push_back({f[0] + 0.1f, f[1], f[2], f[3]});
    }
    CHECK(wp::gx::fit_motion(points(from), points(to), from.size(), fitted));
    CHECK(std::fabs(fitted[0][0] * 0.5f + fitted[0][1] * 0.25f + fitted[0][2] * 1000.0f + fitted[0][3] - 0.6f) < 0.001f);
    from.clear();
    to.clear();
    for (int i = 0; i < 80; i++) {
        std::array<float, 4> f = {unit(random) * 230.0f, unit(random) * 230.0f, 0.00768637f, 230.0f};
        from.push_back(f);
        to.push_back(f);
    }
    for (int i = 0; i < 20; i++) {
        float w = 56.0f + unit(random);
        std::array<float, 4> f = {unit(random) * 10.0f, unit(random) * 10.0f, 0.00943592f, w};
        from.push_back(f);
        to.push_back({f[0] + (i % 2 == 0 ? 20.0f : -20.0f) + 6.0f * unit(random), f[1] + 6.0f * unit(random), f[2], f[3] + unit(random)});
    }
    CHECK(wp::gx::fit_motion(points(from), points(to), from.size(), fitted));
    for (int r = 0; r < 4; r++) {
        for (int c = 0; c < 4; c++) {
            CHECK(std::fabs(fitted[r][c] - (r == c ? 1.0f : 0.0f)) < 0.001f);
        }
    }
}

void test_gx_line_point_offsets() {
    using namespace wp::gx;
    uint32_t bp[256] = {};
    CHECK(line_point_offsets(bp).line_coordinates == 0 && line_point_offsets(bp).point_coordinates == 0);
    bp[0x30] = (1u << 18) | 0xFF;
    bp[0x32] = 1u << 19;
    bp[0x34] = 3u << 18;
    bp[0x31] = 3u << 18;
    CHECK(line_point_offsets(bp).line_coordinates == 0 && line_point_offsets(bp).point_coordinates == 0);
    bp[0x22] = (3u << 16) | (5u << 19) | 0x1234;
    LinePointOffsets offsets = line_point_offsets(bp);
    CHECK(offsets.line == 0.25f && offsets.point == 1.0f);
    CHECK(offsets.line_coordinates == 5 && offsets.point_coordinates == 6);
    const float expected[8] = {0.0f, 1.0f / 16.0f, 1.0f / 8.0f, 1.0f / 4.0f, 1.0f / 2.0f, 1.0f, 1.0f, 1.0f};
    for (uint32_t code = 0; code < 8; code++) {
        bp[0x22] = (code << 16) | (code << 19);
        CHECK(line_point_offsets(bp).line == expected[code] && line_point_offsets(bp).point == expected[code]);
    }
    CHECK(line_offset_negative_side(0.5f, 0.1f, false));
    CHECK(!line_offset_negative_side(-0.5f, 0.1f, false));
    CHECK(line_offset_negative_side(0.1f, -0.5f, true));
    CHECK(!line_offset_negative_side(0.1f, 0.5f, true));
    ScreenVertex vertex{};
    vertex.uv[0][0] = 0.5f;
    vertex.uv[2][1] = 0.25f;
    vertex.uv[0][2] = 1.0f;
    vertex.uv[2][2] = 1.0f;
    offset_texture_coordinates(vertex, 5, 0.125f, 0.5f);
    CHECK(vertex.uv[0][0] == 0.625f && vertex.uv[0][1] == 0.5f);
    CHECK(vertex.uv[1][0] == 0.0f && vertex.uv[1][1] == 0.0f);
    CHECK(vertex.uv[2][0] == 0.125f && vertex.uv[2][1] == 0.75f);
}

void test_key_names() {
    using namespace wp::keymap;
    CHECK(key_code("A") == 'A');
    CHECK(key_code("a") == 'A');
    CHECK(key_code("7") == '7');
    CHECK(key_code("F1") == 0x70);
    CHECK(key_code("f24") == 0x87);
    CHECK(key_code("F25") == -1);
    CHECK(key_code("F0") == -1);
    CHECK(key_code("F01") == -1);
    CHECK(key_code("Enter") == 0x0D);
    CHECK(key_code(" space ") == 0x20);
    CHECK(key_code("BACKSPACE") == 0x08);
    CHECK(key_code("Tab") == 0x09);
    CHECK(key_code("Shift") == 0x10);
    CHECK(key_code("LeftShift") == 0xA0);
    CHECK(key_code("Ctrl") == 0x11);
    CHECK(key_code("Alt") == 0x12);
    CHECK(key_code("Up") == 0x26);
    CHECK(key_code("Down") == 0x28);
    CHECK(key_code("Left") == 0x25);
    CHECK(key_code("Right") == 0x27);
    CHECK(key_code("Plus") == 0xBB);
    CHECK(key_code("Minus") == 0xBD);
    CHECK(key_code("NumPlus") == 0x6B);
    CHECK(key_code("MouseLeft") == 0x01);
    CHECK(key_code("MouseRight") == 0x02);
    CHECK(key_code("MouseMiddle") == 0x04);
    CHECK(key_code("MouseX1") == 0x05);
    CHECK(key_code("MouseX2") == 0x06);
    CHECK(key_code("WheelUp") == kWheelUp);
    CHECK(key_code("WheelDown") == kWheelDown);
    CHECK(key_code("") == -1);
    CHECK(key_code("Banana") == -1);
    CHECK(key_code("AB") == -1);
    CHECK(key_name('Q') == "Q");
    CHECK(key_name(0x7A) == "F11");
    CHECK(key_name(0xA0) == "LeftShift");
    CHECK(key_name(kWheelDown) == "WheelDown");
    CHECK(key_name(0x3000).empty());
    for (int code = 0; code < 0x200; code++) {
        std::string name = key_name(code);
        CHECK(name.empty() || key_code(name) == code);
    }
    CHECK(reserved(key_code("F11")));
    CHECK(!reserved(key_code("F12")));
    CHECK(reserved(key_code("F10")));
    CHECK(reserved(key_code("F1")));
    CHECK(!reserved(key_code("F9")));
    Parsed parsed = parse(" Enter , space,MouseLeft,,Nope,F10,enter,F11 ");
    CHECK(parsed.codes.size() == 3);
    CHECK(format(parsed.codes) == "Enter,Space,MouseLeft");
    CHECK(format(parsed.codes, ", ") == "Enter, Space, MouseLeft");
    CHECK(parsed.invalid.size() == 3);
    CHECK(parsed.invalid.size() == 3 && parsed.invalid[0] == "Nope" && parsed.invalid[1] == "F10" && parsed.invalid[2] == "F11");
    CHECK(parse("").codes.empty() && parse("").invalid.empty());
}

void test_key_defaults() {
    using namespace wp::keymap;
    Bindings keys = defaults();
    CHECK(format(keys.of(Action::A)) == "E");
    CHECK(format(keys.of(Action::B)) == "C");
    CHECK(format(keys.of(Action::One)) == "MouseLeft,Backspace");
    CHECK(format(keys.of(Action::Two)) == "Space,Enter");
    CHECK(format(keys.of(Action::Plus)) == "Tab");
    CHECK(format(keys.of(Action::Minus)) == "P");
    CHECK(format(keys.of(Action::TiltLeft)) == "J");
    CHECK(format(keys.of(Action::TiltRight)) == "L");
    CHECK(format(keys.of(Action::TiltUp)) == "I");
    CHECK(format(keys.of(Action::TiltDown)) == "K");
    CHECK(!keys.bound(0xA0) && !keys.bound(0x04) && !keys.bound('1') && !keys.bound('2'));
    CHECK(format(keys.of(Action::Home)) == "H");
    CHECK(format(keys.of(Action::Right)) == "Right,D");
    CHECK(std::string(action(Action::Up).defaults) == "Up,W");
    auto azerty = [](int letter) { return letter == 'W' ? 'Z' : letter == 'Z' ? 'W' : letter == 'A' ? 'Q' : letter == 'Q' ? 'A' : letter; };
    CHECK(localize("Up,W", azerty) == "Up,Z");
    CHECK(localize("Left,A", azerty) == "Left,Q");
    CHECK(localize("Q", azerty) == "A");
    CHECK(localize("Enter,Space,MouseLeft", azerty) == "Enter,Space,MouseLeft");
    auto us_file = [](const std::string& key) {
        for (size_t i = 0; i < kActionCount; i++) {
            if (setting_key(i) == key) {
                return std::string(action(static_cast<Action>(i)).defaults);
            }
        }
        return std::string();
    };
    std::vector<size_t> pending = unlocalized(us_file);
    for (size_t i = 0; i < kActionCount; i++) {
        CHECK((std::find(pending.begin(), pending.end(), i) != pending.end()) == (local_defaults(i) != action(static_cast<Action>(i)).defaults));
    }
    if (!pending.empty()) {
        std::string changed = setting_key(pending[0]);
        CHECK(unlocalized([&](const std::string& key) { return key == changed ? std::string("F8") : us_file(key); }).empty());
    }
    std::vector<std::string> ignored;
    auto old_file = [](const std::string& key) {
        return std::string(key == "keys.up" ? "Up,A" : key == "keys.down" ? "Down,D" : key == "keys.left" ? "left, s" : key == "keys.right" ? "Right,W" : key == "keys.a" ? "Z" : "");
    };
    CHECK(legacy_directions(old_file));
    Bindings upgraded = load(old_file, ignored);
    CHECK(format(upgraded.of(Action::Left)) == local_defaults(static_cast<size_t>(Action::Left)));
    CHECK(format(upgraded.of(Action::Down)) == local_defaults(static_cast<size_t>(Action::Down)));
    CHECK(format(upgraded.of(Action::A)) == "Z");
    auto custom_file = [](const std::string& key) {
        return std::string(key == "keys.up" ? "Up,A" : key == "keys.down" ? "Down,D" : key == "keys.left" ? "Left,S" : key == "keys.right" ? "Right,K" : "");
    };
    CHECK(!legacy_directions(custom_file));
    CHECK(format(load(custom_file, ignored).of(Action::Up)) == "Up,A");
    CHECK(format(keys.of(Action::Shake)) == "MouseRight");
    CHECK(format(keys.of(Action::SwingUp)) == "WheelUp,T");
    CHECK(format(keys.of(Action::SwingDown)) == "WheelDown,G");
    CHECK(format(keys.of(Action::Screenshot)) == "F9");
    CHECK(action(Action::Screenshot).buttons == 0);
    CHECK(setting_key(static_cast<size_t>(Action::Screenshot)) == "keys.screenshot");
    CHECK(action(Action::A).buttons == wp::input::kButtonA);
    CHECK(action(Action::TiltDown).buttons == wp::input::kMotionTiltDown);
    CHECK(std::string(action(Action::MouseMotion).defaults) == "Z");
    CHECK(format(keys.of(Action::MouseMotion)) == local_defaults(static_cast<size_t>(Action::MouseMotion)));
    CHECK(action(Action::MouseMotion).buttons == 0);
    wp::input::MouseMotionState mouse;
    CHECK(wp::input::mouse_motion(mouse, false, 0, 0, 0) == 0);
    CHECK(wp::input::mouse_motion(mouse, true, 100, 100, 0) == 0);
    CHECK(wp::input::mouse_motion(mouse, true, 110, 100, 10) == wp::input::kMotionTiltRight);
    CHECK(wp::input::mouse_motion(mouse, true, 110, 100, 60) == wp::input::kMotionTiltRight);
    CHECK(wp::input::mouse_motion(mouse, true, 110, 100, 200) == 0);
    CHECK(wp::input::mouse_motion(mouse, true, 110, 90, 210) == wp::input::kMotionTiltUp);
    CHECK(wp::input::mouse_motion(mouse, true, 110, 40, 220) == wp::input::kMotionSwingUp);
    CHECK(wp::input::mouse_motion(mouse, true, 40, 40, 230) == wp::input::kMotionShake);
    CHECK(wp::input::mouse_motion(mouse, false, 40, 40, 240) == 0);
    CHECK(keys.has(Action::Two, 0x0D));
    CHECK(!keys.has(Action::B, 0x0D));
    CHECK(keys.bound('E'));
    CHECK(!keys.bound(0x7A));
    CHECK(!keys.bound(0x7B));
    for (size_t i = 0; i < kActionCount; i++) {
        CHECK(parse(action(i).defaults).invalid.empty());
        CHECK(!keys.codes[i].empty());
        CHECK(setting_key(i) == std::string("keys.") + action(i).name);
    }
    std::map<std::string, std::string> file = {{"keys.a", "K,Wrong"}, {"keys.screenshot", ""}, {"keys.b", "F10"}};
    std::vector<std::string> invalid;
    Bindings loaded = load(
        [&](const std::string& key) {
            auto it = file.find(key);
            if (it != file.end()) {
                return it->second;
            }
            for (size_t i = 0; i < kActionCount; i++) {
                if (setting_key(i) == key) {
                    return std::string(action(i).defaults);
                }
            }
            return std::string();
        },
        invalid);
    CHECK(format(loaded.of(Action::A)) == "K");
    CHECK(loaded.of(Action::Screenshot).empty());
    CHECK(loaded.of(Action::B).empty());
    CHECK(format(loaded.of(Action::Home)) == "H");
    CHECK(invalid.size() == 2 && invalid[0] == "keys.a: Wrong" && invalid[1] == "keys.b: F10");
}

std::function<std::string(const std::string&)> file_reader(const std::map<std::string, std::string>& file) {
    return [&file](const std::string& key) {
        auto it = file.find(key);
        return it != file.end() ? it->second : std::string();
    };
}

void test_bindings_upgrade() {
    using namespace wp::keymap;
    auto azerty = [](int letter) { return letter == 'W' ? 'Z' : letter == 'Z' ? 'W' : letter == 'A' ? 'Q' : letter == 'Q' ? 'A' : letter; };
    std::map<std::string, std::string> old_file = {
        {"keys.a", "Enter,Space,MouseLeft"}, {"keys.b", "Backspace,MouseRight"}, {"keys.one", "1"},       {"keys.two", "2"},
        {"keys.plus", "Plus,NumPlus"},      {"keys.minus", "Minus,NumMinus"},    {"keys.home", "H"},      {"keys.up", "Up,Z"},
        {"keys.down", "Down,S"},            {"keys.left", "Left,Q"},             {"keys.right", "Right,D"}, {"keys.shake", "MouseMiddle,LeftShift"},
        {"keys.swing_up", "WheelUp,T"},     {"keys.swing_down", "WheelDown,G"},  {"keys.tilt_left", "A"}, {"keys.tilt_right", "E"},
        {"keys.tilt_up", "R"},              {"keys.tilt_down", "F"},             {"keys.screenshot", "F9"}, {"keys.mouse_motion", "W"},
        {"keys.pointer", "Ctrl"},           {"keys.overlay", "F2"},
    };
    CHECK(outdated(file_reader(old_file), azerty).size() == 11);
    std::map<std::string, std::string> us_file = old_file;
    us_file["keys.tilt_left"] = "Q";
    CHECK(outdated(file_reader(us_file), azerty).size() == 11);
    std::map<std::string, std::string> custom = old_file;
    custom["keys.a"] = "Space";
    std::vector<size_t> pending = outdated(file_reader(custom), azerty);
    CHECK(pending.size() == 9);
    CHECK(std::find(pending.begin(), pending.end(), static_cast<size_t>(Action::A)) == pending.end());
    CHECK(std::find(pending.begin(), pending.end(), static_cast<size_t>(Action::Two)) == pending.end());
    std::map<std::string, std::string> holds_e = old_file;
    holds_e["keys.mouse_motion"] = "E";
    std::vector<size_t> kept_a = outdated(file_reader(holds_e), azerty);
    CHECK(kept_a.size() == 8);
    for (Action held_by_a : {Action::A, Action::One, Action::Two}) {
        CHECK(std::find(kept_a.begin(), kept_a.end(), static_cast<size_t>(held_by_a)) == kept_a.end());
    }
    CHECK(std::find(kept_a.begin(), kept_a.end(), static_cast<size_t>(Action::TiltRight)) != kept_a.end());
    std::map<std::string, std::string> fresh;
    for (size_t i = 0; i < kActionCount; i++) {
        fresh[setting_key(i)] = localize(action(i).defaults, azerty);
    }
    CHECK(outdated(file_reader(fresh), azerty).empty());
    CHECK(previous_defaults(static_cast<size_t>(Action::Home)) == nullptr);
    CHECK(std::string(previous_defaults(static_cast<size_t>(Action::One))) == "1");

    const char* path = "runtime_tests_bindings.ini";
    {
        std::ofstream file(path, std::ios::binary | std::ios::trunc);
        file << "[keys]\na=Enter,Space,MouseLeft\nb=Backspace,MouseRight\none=1\ntwo=2\nplus=Plus,NumPlus\nminus=Minus,NumMinus\n"
                "shake=MouseMiddle,LeftShift\ntilt_left=Q\ntilt_right=E\ntilt_up=R\ntilt_down=F\n[pad]\na=auto\none= Auto \n";
    }
    wp::settings::load(path);
    wp::input::upgrade_bindings();
    CHECK(wp::settings::text("keys.one", nullptr) == "MouseLeft,Backspace");
    CHECK(wp::settings::text("keys.a", nullptr) == "E");
    CHECK(wp::settings::text("keys.shake", nullptr) == "MouseRight");
    CHECK(wp::settings::text("pad.a", nullptr) == "south,right_shoulder");
    CHECK(wp::settings::text("pad.one", nullptr) == "west");
    CHECK(wp::settings::number("input.bindings_version", nullptr) == 2);
    wp::settings::store("keys.one", "1");
    wp::input::upgrade_bindings();
    CHECK(wp::settings::text("keys.one", nullptr) == "1");
    std::remove(path);
    wp::settings::load("");
}

void test_keyboard_buttons() {
    wp::keymap::Bindings keys = wp::keymap::defaults();
    auto only = [](int code) { return [code](int c) { return c == code; }; };
    CHECK(wp::input::keyboard_buttons(keys, only(0x01), false) == wp::input::kButtonOne);
    CHECK(wp::input::keyboard_buttons(keys, only(0x01), true) == wp::input::kButtonA);
    CHECK(wp::input::keyboard_buttons(keys, only(0x08), true) == wp::input::kButtonOne);
    CHECK(wp::input::keyboard_buttons(keys, only(0x20), false) == wp::input::kButtonTwo);
    CHECK(wp::input::keyboard_buttons(keys, only(0x02), false) == wp::input::kMotionShake);
    CHECK(wp::input::keyboard_buttons(keys, only(0xA0), false) == 0);
    CHECK(wp::keymap::mouse(0x01) && wp::keymap::mouse(wp::keymap::kWheelUp) && !wp::keymap::mouse(0x20));
}

void test_settings_file_keys() {
    const char* path = "runtime_tests_settings.ini";
    {
        std::ofstream file(path, std::ios::binary | std::ios::trunc);
        file << "[keys]\na = K, MouseX1\nunknown=1\n";
    }
    wp::settings::load(path);
    CHECK(wp::settings::text("keys.a", nullptr) == "K, MouseX1");
    CHECK(wp::settings::text("keys.screenshot", nullptr) == "F9");
    CHECK(wp::settings::text("video.scale", nullptr) == "0");
    std::ifstream file(path, std::ios::binary);
    std::stringstream contents;
    contents << file.rdbuf();
    std::string text = contents.str();
    CHECK(text.find("[keys]\n") != std::string::npos);
    CHECK(text.find("a=K, MouseX1\n") != std::string::npos);
    CHECK(text.find("unknown") == std::string::npos);
    CHECK(text.find("[video]\nscale=0\n") == 0);
    for (size_t i = 0; i < wp::keymap::kActionCount; i++) {
        std::string line = "\n" + std::string(wp::keymap::action(i).name) + "=";
        CHECK(text.find(line, text.find("[keys]")) != std::string::npos);
    }
    file.close();
    std::remove(path);
}

void test_recent_images() {
    using namespace wp::screenshot;
    CHECK(recent_level(640) == 0);
    CHECK(recent_level(1280) == 0);
    CHECK(recent_level(1920) == 1);
    CHECK(recent_level(2560) == 1);
    CHECK(recent_level(3840) == 2);
    CHECK(recent_count(1280, 1056) == 198);
    CHECK(recent_count(640, 528) == 360);
    CHECK(recent_count(0, 528) == 0);
    std::tm time{};
    time.tm_year = 126;
    time.tm_mon = 8;
    time.tm_mday = 6;
    time.tm_hour = 9;
    time.tm_min = 5;
    time.tm_sec = 3;
    CHECK(recent_folder("pokepark2", time) == "pokepark2_2026-09-06_09-05-03_recent");
    CHECK(recent_name(7, false) == "007.png");
    CHECK(recent_name(112, true) == "112_between.png");
}

void test_screenshot_names() {
    std::tm time{};
    time.tm_year = 2026 - 1900;
    time.tm_mon = 8;
    time.tm_mday = 6;
    time.tm_hour = 9;
    time.tm_min = 5;
    time.tm_sec = 3;
    CHECK(wp::screenshot::file_name("pokepark2", time, 1) == "pokepark2_2026-09-06_09-05-03.png");
    CHECK(wp::screenshot::file_name("pokepark2", time, 2) == "pokepark2_2026-09-06_09-05-03_2.png");
    CHECK(wp::screenshot::file_name("pokepark2", time, 13) == "pokepark2_2026-09-06_09-05-03_13.png");
    time.tm_mon = 11;
    time.tm_mday = 31;
    time.tm_hour = 23;
    time.tm_min = 59;
    time.tm_sec = 59;
    CHECK(wp::screenshot::file_name("game", time, 1) == "game_2026-12-31_23-59-59.png");
    CHECK(std::string(wp::screenshot::kFolder) == "screenshots");
    std::vector<uint8_t> png = wp::video::encode_png({0x00FF0000, 0x0000FF00, 0x000000FF, 0x00FFFFFF, 0, 0x00123456}, 3, 2);
    const uint8_t signature[] = {0x89, 'P', 'N', 'G', 0x0D, 0x0A, 0x1A, 0x0A};
    CHECK(png.size() > 45 && std::equal(signature, signature + 8, png.begin()));
    CHECK(png.size() > 24 && png[12] == 'I' && png[13] == 'H' && png[14] == 'D' && png[15] == 'R' && png[19] == 3 && png[23] == 2);
}

void test_live_settings() {
    const char* path = "runtime_tests_settings.ini";
    wp::settings::load(path);
    wp::settings::LiveFlag mute("audio.mute", nullptr);
    wp::settings::LiveNumber scale("video.scale", nullptr);
    CHECK(!mute());
    CHECK(scale() == 0);
    uint32_t revision = wp::settings::revision();
    wp::settings::store("audio.mute", "1");
    wp::settings::store("video.scale", "3");
    CHECK(wp::settings::revision() == revision + 2);
    CHECK(mute());
    CHECK(scale() == 3);
    wp::settings::load(path);
    CHECK(mute());
    CHECK(scale() == 3);
    CHECK(!wp::settings::reload_if_changed());
    {
        std::ofstream file(path, std::ios::binary | std::ios::trunc);
        file << "[video]\nscale=2\n[keys]\ntilt_left=Z\n";
    }
    std::this_thread::sleep_for(std::chrono::milliseconds(50));
    {
        std::ofstream file(path, std::ios::binary | std::ios::app);
        file << "[audio]\nmute=0\n";
    }
    CHECK(wp::settings::reload_if_changed());
    CHECK(scale() == 2 && !mute());
    CHECK(wp::settings::text("keys.tilt_left", nullptr) == "Z");
    CHECK(!wp::settings::reload_if_changed());
    wp::settings::store("video.scale", "3");
    CHECK(!wp::settings::reload_if_changed());
    std::vector<std::string> keys = wp::settings::keys();
    CHECK(std::find(keys.begin(), keys.end(), "system.options_menu") != keys.end());
    CHECK(wp::settings::flag("system.options_menu", nullptr));
    wp::settings::load("");
    CHECK(!mute());
    CHECK(scale() == 0);
    std::remove(path);
}

void test_pad_motion() {
    using namespace wp::padmap;
    Mapping upright;
    for (size_t i = 0; i < kActionCount; i++) {
        upright[i] = default_binding(i, false);
    }
    Pressed pressed;
    CHECK(buttons(pressed, upright) == 0);
    pressed.held[kLeftTrigger] = true;
    CHECK(buttons(pressed, upright) == wp::input::kMotionShake);
    pressed = Pressed{};
    pressed.held[kRightStickUp] = true;
    CHECK(buttons(pressed, upright) == 0);
    pressed.held[kLeftShoulder] = true;
    CHECK(buttons(pressed, upright) == wp::input::kMotionTiltUp);
    pressed.held[kRightStickUp] = false;
    pressed.held[kRightStickLeft] = true;
    pressed.held[kDpadDown] = true;
    CHECK(buttons(pressed, upright) == (wp::input::kMotionTiltLeft | wp::input::kMotionSwingDown));
    Mapping custom = upright;
    custom[7] = parse_binding("north", 7, false);
    pressed = Pressed{};
    pressed.held[kNorth] = true;
    CHECK(buttons(pressed, custom) == (wp::input::kMotionShake | wp::input::kButtonTwo));
    pressed = Pressed{};
    pressed.held[kLeftTrigger] = true;
    CHECK(buttons(pressed, custom) == 0);
    custom = upright;
    custom[0] = parse_binding("left_trigger", 0, false);
    CHECK(buttons(pressed, custom) == (wp::input::kButtonA | wp::input::kMotionShake));
    CHECK(wp::padmap::device_key("Xbox 360 Controller", 1) == "Xbox 360 Controller#2");
    std::string players = wp::padmap::assign("", "Pad A#1", 3);
    CHECK(players == "Pad A#1=3" && wp::padmap::assigned(players, "Pad A#1") == 3 && wp::padmap::assigned(players, "Pad A#2") == 0);
    players = wp::padmap::assign(players, "Pad B#1", 1);
    players = wp::padmap::assign(players, "Pad A#1", 0);
    CHECK(players == "Pad B#1=1");
    std::vector<std::string> pad_keys = {"Pad A#1", "Pad A#2", "Pad B#1"};
    CHECK((wp::padmap::plan_slots(pad_keys, {-1, -1, -1}, "", "", false) == std::vector<int>{0, 1, 2}));
    CHECK((wp::padmap::plan_slots(pad_keys, {-1, -1, -1}, "", "", true) == std::vector<int>{1, 2, 3}));
    CHECK((wp::padmap::plan_slots(pad_keys, {-1, -1, -1}, "Pad A#1", "", false) == std::vector<int>{-1, 0, 1}));
    CHECK((wp::padmap::plan_slots(pad_keys, {-1, -1, -1}, "", "Pad B#1=1", false) == std::vector<int>{1, 2, 0}));
    CHECK((wp::padmap::plan_slots(pad_keys, {-1, -1, -1}, "", "Pad A#1=2;Pad A#2=2", false) == std::vector<int>{1, 0, 2}));
    CHECK((wp::padmap::plan_slots(pad_keys, {-1, 2, 0}, "", "", false) == std::vector<int>{1, 2, 0}));
    CHECK((wp::padmap::plan_slots(pad_keys, {-1, -1, -1}, "", "Pad B#1=1", true) == std::vector<int>{1, 2, 0}));
    std::string list = wp::padmap::toggled("", "Xbox 360 Controller#2");
    CHECK(list == "Xbox 360 Controller#2");
    CHECK(wp::padmap::listed(list, "Xbox 360 Controller#2"));
    CHECK(!wp::padmap::listed(list, "Xbox 360 Controller#1"));
    list = wp::padmap::toggled(list, "Pad B#1");
    CHECK(list == "Xbox 360 Controller#2;Pad B#1");
    list = wp::padmap::toggled(list, "Xbox 360 Controller#2");
    CHECK(list == "Pad B#1");
    CHECK(wp::padmap::toggled(list, "Pad B#1").empty());
    for (wp::ui::Language language : {wp::ui::Language::English, wp::ui::Language::Spanish, wp::ui::Language::Galician, wp::ui::Language::German, wp::ui::Language::Italian, wp::ui::Language::Dutch, wp::ui::Language::Portuguese}) {
        for (const char* key : {"input.player1_keyboard_only", "pad.use", "pad.view_title", "pad.view_none", "pad.cross", "pad.circle", "pad.square", "pad.triangle", "pad.right_stick_up", "pad.right_stick_down", "pad.right_stick_left", "pad.right_stick_right",
                                "pad.motion_help"}) {
            CHECK(std::string(key) != wp::ui::label(key, language));
        }
    }
    std::vector<std::string> keys = wp::settings::keys();
    CHECK(std::find(keys.begin(), keys.end(), "input.player1_keyboard_only") != keys.end());
    CHECK(std::find(keys.begin(), keys.end(), "input.ignored_gamepads") == keys.end());
    wp::settings::load("");
    CHECK(!wp::settings::flag("input.player1_keyboard_only", nullptr));
    CHECK(wp::settings::text("input.ignored_gamepads", nullptr).empty());
}

void test_color() {
    using wp::color::Adjust;
    using wp::color::apply;
    Adjust original;
    CHECK(wp::color::neutral(original));
    CHECK(apply(0x102030, original) == 0x102030);
    CHECK(apply(0xFF0000, Adjust{1.0f, 1.0f, 0.0f, 1.0f}) == 0x363636);
    CHECK(apply(0x804020, Adjust{1.0f, 1.0f, 2.0f, 1.0f}) == 0xB53500);
    CHECK(apply(0x404040, Adjust{1.5f, 1.0f, 1.0f, 1.0f}) == 0x606060);
    CHECK(apply(0xC0C0C0, Adjust{1.5f, 1.0f, 1.0f, 1.0f}) == 0xFFFFFF);
    CHECK(apply(0x404040, Adjust{1.0f, 1.5f, 1.0f, 1.0f}) == 0x202020);
    CHECK(apply(0xC0C0C0, Adjust{1.0f, 1.5f, 1.0f, 1.0f}) == 0xE0E0E0);
    CHECK(apply(0x404040, Adjust{1.0f, 1.0f, 1.0f, 1.5f}) == 0x656565);
    CHECK(apply(0x808080, Adjust{1.0f, 1.0f, 1.0f, 0.5f}) == 0x404040);
    CHECK(apply(0x000000, Adjust{1.0f, 1.0f, 1.0f, 1.5f}) == 0x000000);
    CHECK(apply(0xFFFFFF, Adjust{1.0f, 1.0f, 1.0f, 1.5f}) == 0xFFFFFF);
    CHECK(!wp::color::neutral(Adjust{1.0f, 1.0f, 1.0f, 1.5f}));
    std::vector<uint32_t> pixels = {0xFF0000, 0x00FF00};
    wp::color::apply(pixels, Adjust{1.0f, 1.0f, 0.0f, 1.0f});
    CHECK(pixels[0] == 0x363636 && pixels[1] == 0xB6B6B6);

    wp::settings::load("");
    CHECK(wp::color::neutral(wp::color::current()));
    wp::settings::store("video.brightness", "150");
    wp::settings::store("video.contrast", "10");
    wp::settings::store("video.saturation", "500");
    wp::settings::store("video.gamma", "75");
    Adjust stored = wp::color::current();
    CHECK(stored.brightness == 1.5f && stored.contrast == 0.5f && stored.saturation == 2.0f && stored.gamma == 0.75f);
    wp::settings::store("video.saturation", "0");
    CHECK(wp::color::current().saturation == 0.0f);
    wp::settings::load("");
}

void test_facing_of_thin_triangles() {
    const float a[3] = {0x1.287a06p+9f, 0x1.541966p+9f, 0x1.d3fb02p+9f};
    const float b[3] = {0x1.193f02p+9f, 0x1.44e126p+9f, 0x1.cbf0bap+9f};
    const float c[3] = {0x1.29cd8p+9f, 0x1.566a28p+9f, 0x1.dbbb58p+9f};
    CHECK(wp::gx::facing_area(a, b, c) > 0.0);
    CHECK(wp::gx::facing_area(a, c, b) < 0.0);
    const float p[3] = {0.0f, 0.0f, 1.0f};
    const float q[3] = {1.0f, 0.0f, 1.0f};
    const float r[3] = {0.0f, 1.0f, 1.0f};
    CHECK(wp::gx::facing_area(p, q, r) == 1.0);
}

void test_guest_call_chain() {
    wp::wr32(0x80003000, 0x80003020);
    wp::wr32(0x80003020, 0x80003040);
    wp::wr32(0x80003024, 0x80201234);
    wp::wr32(0x80003040, 0);
    wp::wr32(0x80003044, 0x80205678);
    CHECK((wp::guest_call_chain(0x80003000, 8) == std::vector<uint32_t>{0x80201234, 0x80205678}));
    CHECK((wp::guest_call_chain(0x80003000, 1) == std::vector<uint32_t>{0x80201234}));
    CHECK(wp::guest_call_chain(0, 8).empty());
    CHECK(wp::guest_call_chain(0x12345678, 8).empty());
    wp::wr32(0x80003060, 0x80003060);
    CHECK(wp::guest_call_chain(0x80003060, 8).empty());
}

void test_stall_watch() {
    using std::chrono::seconds;
    std::chrono::steady_clock::time_point start{};
    wp::StallWatch watch(seconds(15));
    CHECK(!watch.update(0, false, start));
    CHECK(!watch.update(0, false, start + seconds(60)));
    CHECK(!watch.update(10, false, start + seconds(61)));
    CHECK(!watch.update(10, false, start + seconds(76)));
    CHECK(watch.update(10, false, start + seconds(77)));
    CHECK(!watch.update(10, false, start + seconds(120)));
    CHECK(!watch.update(11, false, start + seconds(121)));
    CHECK(!watch.update(11, true, start + seconds(140)));
    CHECK(!watch.update(11, false, start + seconds(150)));
    CHECK(watch.update(11, false, start + seconds(156)));
}

void test_token_wait() {
    CHECK(wp::gx::wait_for_token(std::chrono::milliseconds(0)));
}

void test_free_camera() {
    namespace fc = wp::free_camera;
    auto near = [](float a, float b) { return std::fabs(a - b) < 0.01f; };
    fc::View view = fc::from_offset(0.0f, 0.0f, 10.0f);
    CHECK(near(view.yaw, 0.0f) && near(view.elevation, 0.0f) && near(view.distance, 10.0f));
    float offset[3];
    fc::to_offset(fc::View{1.0f, 0.5f, 20.0f}, offset);
    view = fc::from_offset(offset[0], offset[1], offset[2]);
    CHECK(near(view.yaw, 1.0f) && near(view.elevation, 0.5f) && near(view.distance, 20.0f));
    CHECK(near(fc::wrap(7.0f), 7.0f - 2.0f * 3.14159265f) && near(fc::wrap(-4.0f), -4.0f + 2.0f * 3.14159265f));

    fc::Settings settings{true, 1.0f, 1.0f, false};
    fc::Turn right = fc::turn(10.0f, 0.0f, 0.0f, 0.0f, 0.0f, settings);
    CHECK(right.yaw < 0.0f && right.pitch == 0.0f);
    fc::Turn down = fc::turn(0.0f, 10.0f, 0.0f, 0.0f, 0.0f, settings);
    CHECK(down.pitch > 0.0f && down.yaw == 0.0f);
    fc::Turn inverted = fc::turn(0.0f, 10.0f, 0.0f, 0.0f, 0.0f, fc::Settings{true, 1.0f, 1.0f, true});
    CHECK(near(inverted.pitch, -down.pitch));
    fc::Turn faster = fc::turn(10.0f, 0.0f, 0.0f, 0.0f, 0.0f, fc::Settings{true, 2.0f, 1.0f, false});
    CHECK(near(faster.yaw, 2.0f * right.yaw));
    fc::Turn stick = fc::turn(0.0f, 0.0f, 1.0f, 0.0f, 0.5f, settings);
    CHECK(stick.yaw < 0.0f);
    fc::Turn idle = fc::turn(0.0f, 0.0f, 0.1f, -0.1f, 0.5f, settings);
    CHECK(idle.yaw == 0.0f && idle.pitch == 0.0f);

    const float target[3] = {100.0f, 5.0f, -50.0f};
    float game[3];
    fc::to_offset(fc::View{0.3f, 0.2f, 25.0f}, game);
    fc::Orbit orbit;
    float out[3];
    orbit.update(game, target, fc::Turn{}, false, 1.0f / 30.0f, out);
    CHECK(near(out[0], game[0]) && near(out[1], game[1]) && near(out[2], game[2]));
    orbit.update(game, target, fc::Turn{0.5f, 0.0f}, false, 1.0f / 30.0f, out);
    view = fc::from_offset(out[0], out[1], out[2]);
    CHECK(near(view.yaw, 0.8f) && near(view.elevation, 0.2f) && near(view.distance, 25.0f));
    fc::to_offset(fc::View{-1.0f, 0.2f, 30.0f}, game);
    orbit.update(game, target, fc::Turn{}, false, 1.0f / 30.0f, out);
    view = fc::from_offset(out[0], out[1], out[2]);
    CHECK(near(view.yaw, 0.8f) && near(view.distance, 30.0f));

    orbit.update(game, target, fc::Turn{0.0f, 10.0f}, false, 1.0f / 30.0f, out);
    view = fc::from_offset(out[0], out[1], out[2]);
    CHECK(near(view.elevation, fc::kMaxElevation));
    orbit.update(game, target, fc::Turn{0.0f, -0.1f}, false, 1.0f / 30.0f, out);
    view = fc::from_offset(out[0], out[1], out[2]);
    CHECK(near(view.elevation, fc::kMaxElevation - 0.1f));
    orbit.update(game, target, fc::Turn{0.0f, -10.0f}, false, 1.0f / 30.0f, out);
    view = fc::from_offset(out[0], out[1], out[2]);
    CHECK(near(view.elevation, fc::kMinElevation));
    float rested[3];
    fc::to_offset(fc::View{view.yaw, 0.1f, view.distance}, rested);
    orbit.rest_on(rested[0], rested[1], rested[2]);
    orbit.update(game, target, fc::Turn{}, false, 1.0f / 30.0f, out);
    CHECK(near(fc::from_offset(out[0], out[1], out[2]).elevation, 0.1f));
    orbit.rest_on(out[0], out[1] - 5.0f, out[2]);
    orbit.update(game, target, fc::Turn{}, false, 1.0f / 30.0f, out);
    CHECK(near(fc::from_offset(out[0], out[1], out[2]).elevation, 0.1f));

    orbit.update(game, target, fc::Turn{}, true, 1.0f / 30.0f, out);
    for (int frame = 0; frame < 60; frame++) {
        orbit.update(game, target, fc::Turn{}, false, 1.0f / 30.0f, out);
    }
    CHECK(near(out[0], game[0]) && near(out[1], game[1]) && near(out[2], game[2]));

    orbit.update(game, target, fc::Turn{1.0f, 0.0f}, false, 1.0f / 30.0f, out);
    orbit.update(game, target, fc::Turn{}, true, 1.0f / 30.0f, out);
    orbit.update(game, target, fc::Turn{0.2f, 0.0f}, false, 1.0f / 30.0f, out);
    float before = fc::from_offset(out[0], out[1], out[2]).yaw;
    orbit.update(game, target, fc::Turn{}, false, 1.0f / 30.0f, out);
    CHECK(near(fc::from_offset(out[0], out[1], out[2]).yaw, before));

    const float moved[3] = {400.0f, 5.0f, -50.0f};
    orbit.update(game, moved, fc::Turn{}, false, 1.0f / 30.0f, out);
    CHECK(near(out[0], game[0]) && near(out[2], game[2]));
    orbit.update(game, moved, fc::Turn{0.4f, 0.0f}, false, 1.0f / 30.0f, out);
    orbit.reset();
    orbit.update(game, moved, fc::Turn{}, false, 1.0f / 30.0f, out);
    CHECK(near(out[0], game[0]) && near(out[2], game[2]));

    fc::note_buttons(wp::input::kButtonB);
    fc::note_buttons(wp::input::kButtonB);
    CHECK(fc::take_recenter());
    CHECK(!fc::take_recenter());
    fc::note_buttons(0);
    fc::note_buttons(wp::input::kButtonB | wp::input::kButtonA);
    CHECK(fc::take_recenter());

    fc::add_mouse(3, -4);
    fc::add_mouse(2, 1);
    float mx = 0.0f;
    float my = 0.0f;
    fc::take_mouse(mx, my);
    CHECK(mx == 5.0f && my == -3.0f);
    fc::take_mouse(mx, my);
    CHECK(mx == 0.0f && my == 0.0f);

    wp::settings::load("");
    fc::Settings defaults = fc::current();
    CHECK(defaults.enabled && defaults.mouse == 1.0f && defaults.stick == 1.0f && !defaults.invert);
    wp::settings::store("camera.mouse_speed", "200");
    wp::settings::store("camera.stick_speed", "50");
    wp::settings::store("camera.invert_y", "1");
    wp::settings::store("camera.free", "0");
    fc::Settings stored = fc::current();
    CHECK(!stored.enabled && stored.mouse == 2.0f && stored.stick == 0.5f && stored.invert);
    wp::settings::load("");

    std::vector<std::string> keyboard = wp::options::tab_keys(3, wp::options::Device::Keyboard);
    std::vector<std::string> gamepad = wp::options::tab_keys(3, wp::options::Device::Gamepad);
    auto has = [](const std::vector<std::string>& keys, const char* key) { return std::find(keys.begin(), keys.end(), key) != keys.end(); };
#ifdef __ANDROID__
    CHECK(has(keyboard, "camera.free") && has(keyboard, "camera.touch_speed") && has(keyboard, "input.touch") && !has(keyboard, "camera.mouse_speed"));
#else
    CHECK(has(keyboard, "camera.free") && has(keyboard, "camera.mouse_speed") && has(keyboard, "camera.invert_y") && !has(keyboard, "camera.stick_speed"));
#endif
    CHECK(has(gamepad, "camera.free") && has(gamepad, "camera.stick_speed") && has(gamepad, "camera.invert_y") && !has(gamepad, "camera.mouse_speed"));
    CHECK(wp::options::kind("camera.free") == wp::options::Kind::Toggle && wp::options::kind("camera.mouse_speed") == wp::options::Kind::Slider);
    CHECK(wp::options::live("camera.free") && wp::options::live("camera.stick_speed"));
    CHECK(std::strcmp(wp::ui::label("camera.free", wp::ui::Language::French), "Caméra libre") == 0);
}

void test_phone_options() {
    auto has = [](const std::vector<std::string>& keys, const char* key) { return std::find(keys.begin(), keys.end(), key) != keys.end(); };
    CHECK(!has(wp::options::tab_keys(0), "video.fullscreen") && has(wp::options::tab_keys(0), "video.scale"));
    CHECK(!has(wp::options::tab_keys(1), "system.discord") && has(wp::options::tab_keys(1), "game.text_speed"));
    CHECK(!has(wp::options::tab_keys(5), "video.bug_recorder") && !has(wp::options::tab_keys(5), "video.dump_textures"));
    std::vector<std::string> touch_page = wp::options::tab_keys(3, wp::options::Device::Keyboard);
    CHECK((touch_page == std::vector<std::string>{"controls.device", "input.touch", "input.touch_size", "input.touch_opacity", "input.phone_shake", "camera.free",
                                                  "camera.touch_speed", "camera.invert_y"}));
    CHECK(wp::options::kind("input.touch") == wp::options::Kind::Toggle && wp::options::kind("input.touch_size") == wp::options::Kind::Slider);
    CHECK((wp::options::choices("controls.device") == std::vector<std::string>{"touch", "gamepad"}));
    CHECK(wp::gx::render::auto_scale() == 2);
}

void test_options_menu() {
    wp::settings::load("");
    for (wp::ui::Language language : {wp::ui::Language::English, wp::ui::Language::French, wp::ui::Language::Spanish, wp::ui::Language::Galician, wp::ui::Language::German, wp::ui::Language::Italian, wp::ui::Language::Dutch, wp::ui::Language::Portuguese}) {
        wp::ui::set_language(language);
        for (size_t tab = 0; tab < wp::options::kTabCount; tab++) {
            CHECK(std::string(wp::options::tab_label(tab)).rfind("tab.", 0) != 0);
            wp::options::Menu probe;
            probe.set_open(true);
            probe.select_tab(tab);
            for (int device = 0; device < (tab == 3 ? 2 : 1); device++) {
                if (device == 1) {
                    probe.handle(wp::options::Action::Next);
                }
                for (const wp::options::Row& row : probe.rows()) {
                    CHECK(!row.label.empty() && row.label != row.key);
                    CHECK(!row.help.empty() && row.help.rfind("help.", 0) != 0);
                    if (row.kind == wp::options::Kind::Choice || row.kind == wp::options::Kind::Toggle || row.kind == wp::options::Kind::Slider) {
                        CHECK(!wp::options::choices(row.key).empty());
                    }
                }
            }
        }
    }
    for (wp::ui::Language language : {wp::ui::Language::English, wp::ui::Language::French, wp::ui::Language::Spanish, wp::ui::Language::Galician, wp::ui::Language::German, wp::ui::Language::Italian, wp::ui::Language::Dutch, wp::ui::Language::Portuguese}) {
        wp::ui::set_language(language);
        wp::options::Menu controls;
        controls.set_open(true);
        controls.select_tab(3);
        for (int device = 0; device < 2; device++) {
            if (device == 1) {
                controls.handle(wp::options::Action::Next);
            }
            std::set<std::string> helps;
            for (const wp::options::Row& row : controls.rows()) {
                if (row.kind == wp::options::Kind::Key || row.kind == wp::options::Kind::Pad) {
                    helps.insert(row.help);
                    CHECK(row.help.find("L1/LB") == std::string::npos);
                }
            }
            CHECK(helps.size() >= (device == 0 ? 12u : 9u));
        }
    }
    wp::ui::set_language(wp::ui::Language::English);
    CHECK(wp::options::kTabCount == 10);
    CHECK(std::strcmp(wp::ui::label("tab.screen", wp::ui::Language::French), "Écran") == 0);
    CHECK(std::strcmp(wp::ui::label("tab.advanced", wp::ui::Language::English), "Advanced") == 0);
    CHECK(std::strcmp(wp::ui::label("tab.controls", wp::ui::Language::Galician), "Controls") != 0);
    CHECK(std::strcmp(wp::ui::label("help.video.scale", wp::ui::Language::Spanish), wp::ui::label("help.video.scale", wp::ui::Language::English)) != 0);
    std::vector<std::string> screen_keys = {"video.scale", "video.fullscreen", "video.aspect", "system.widescreen", "video.smooth", "video.anisotropy", "video.copy_filter", "video.fps", "video.vsync",
                                                                 "video.brightness", "video.contrast", "video.saturation", "video.gamma", "video.colors_reset"};
#ifdef _WIN32
    screen_keys.insert(screen_keys.begin(), "video.effects");
    screen_keys.insert(screen_keys.begin() + 9, "video.frame_gen");
#endif
    screen_keys.insert(screen_keys.begin(), "video.auto_setup");
    CHECK(wp::options::tab_keys(0) == screen_keys);
    CHECK((wp::options::choices("video.effects") == std::vector<std::string>{"0", "1", "2"}) && wp::options::live("video.effects"));
    CHECK(wp::options::shown_value("video.effects", "0") == "Off" && wp::options::shown_value("video.effects", "2") == "High");
    CHECK(std::strcmp(wp::ui::label("video.colors_reset", wp::ui::Language::French), "Couleurs d'origine") == 0);
    CHECK(std::strcmp(wp::ui::label("video.brightness", wp::ui::Language::French), "Luminosité") == 0);
    CHECK((wp::options::tab_keys(1) == std::vector<std::string>{"game.photo_mode", "game.text_speed", "game.skip_movies", "game.button_icons", "game.save_photos", "game.hard_mode", "game.all_swim", "system.discord", "stats.play_time"}));
    CHECK((wp::options::tab_keys(7) == std::vector<std::string>{"saves.cloud_status", "saves.cloud_create", "saves.cloud_enter", "saves.backups"}));
    CHECK((wp::options::tab_keys(2) == std::vector<std::string>{"audio.volume", "audio.mute", "audio.wiimote_speaker"}));
    CHECK((wp::options::tab_keys(6) == std::vector<std::string>{"cheats.fly_camera", "cheats.need_save"}));
    wp::achievements::set_playing(true);
    CHECK((wp::options::tab_keys(6) == std::vector<std::string>{"cheats.fly_camera", "cheats.unlock"}));
    wp::achievements::set_playing(false);
    CHECK((wp::options::choices("cheats.damage_taken") == std::vector<std::string>{"100", "150", "200", "300", "500", "1000", "0", "25", "50", "75"}) && wp::settings::number("cheats.jump", nullptr) == 100);
    CHECK((wp::options::tab_keys(4) == std::vector<std::string>{"system.interface_language", "system.language"}));
    std::vector<std::string> advanced = {"overlay.show", "overlay.level", "overlay.corner", "video.show_fps", "video.bug_recorder", "video.custom_textures", "video.hd_textures", "video.dump_textures", "system.update"};
    if (!wp::hd_textures::available()) {
        advanced.erase(std::find(advanced.begin(), advanced.end(), "video.hd_textures"));
    }
    CHECK(wp::options::tab_keys(5) == advanced);
    CHECK(wp::options::kind("system.update") == wp::options::Kind::Info);
    CHECK(wp::options::kind("video.hd_textures") == wp::options::Kind::Button);
    std::vector<std::string> keyboard = wp::options::tab_keys(3, wp::options::Device::Keyboard);
    CHECK(keyboard[0] == "controls.device" && keyboard[1] == "camera.free" && keyboard.back() == "keys.reset");
    CHECK(std::find(keyboard.begin(), keyboard.end(), "keys.overlay") != keyboard.end());
    std::vector<std::string> gamepad = wp::options::tab_keys(3, wp::options::Device::Gamepad);
    CHECK(gamepad[0] == "controls.device" && gamepad[1] == "camera.free" && gamepad.back() == "pad.reset");
    CHECK(wp::options::kind("stats.play_time") == wp::options::Kind::Info);
    CHECK(wp::options::kind("controls.device") == wp::options::Kind::Choice);
    CHECK(wp::options::kind("overlay.show") == wp::options::Kind::Toggle);
    CHECK(wp::options::live("overlay.show") && wp::options::live("overlay.level") && wp::options::live("overlay.corner"));
    CHECK((wp::options::choices("overlay.level") == std::vector<std::string>{"minimal", "standard", "full"}));
    CHECK((wp::options::choices("overlay.corner") == std::vector<std::string>{"top_left", "top_right", "bottom_left", "bottom_right"}));
    CHECK(wp::settings::text("overlay.level", nullptr) == "full" && !wp::settings::flag("overlay.show", nullptr));
    CHECK(wp::settings::text("overlay.corner", nullptr) == "top_left");
    CHECK(wp::settings::text("keys.overlay", nullptr) == "F2");
    wp::ui::set_language(wp::ui::Language::French);
    CHECK(wp::options::shown_value("overlay.level", "full") == "Complet");
    CHECK(wp::options::shown_value("overlay.corner", "bottom_right") == "Bas droite");
    wp::ui::set_language(wp::ui::Language::English);
    CHECK(wp::options::shown_value("overlay.level", "minimal") == "Minimal");
    CHECK(wp::options::shown_value("audio.mute", "1") == "On");
    CHECK(wp::options::shown_value("audio.volume", "75") == "75%");
    CHECK(wp::options::shown_value("video.anisotropy", "1") == "Off");
    CHECK(wp::options::shown_value("video.anisotropy", "8") == "8x");
    CHECK(wp::options::shown_value("video.fps", "90") == "90");
    wp::pacing::set_display_hz(75);
    CHECK(wp::options::shown_value("video.fps", "90") == "90 > 60 (75 Hz)" && wp::options::shown_value("video.fps", "60") == "60");
    wp::pacing::set_display_hz(0);
    CHECK(wp::options::shown_value("keys.up", "Up,W") == "Up, W");
    CHECK(wp::options::shown_value("pad.a", "auto") == "A, RB");
    CHECK(wp::options::shown_value("pad.a", "south") == "A");
    for (wp::ui::Language language : {wp::ui::Language::English, wp::ui::Language::French, wp::ui::Language::Spanish, wp::ui::Language::Galician, wp::ui::Language::German, wp::ui::Language::Italian, wp::ui::Language::Dutch, wp::ui::Language::Portuguese}) {
        wp::ui::set_language(language);
        for (size_t i = 0; i < wp::padmap::kActionCount; i++) {
            std::string shown = wp::options::shown_value(wp::padmap::setting_key(i), "auto");
            CHECK(shown.find("Automati") == std::string::npos && shown.find("utom") == std::string::npos);
        }
    }
    wp::ui::set_language(wp::ui::Language::English);
    CHECK(wp::options::kind("audio.volume") == wp::options::Kind::Slider);
    CHECK(wp::options::kind("keys.a") == wp::options::Kind::Key);
    CHECK(wp::options::kind("pad.a") == wp::options::Kind::Pad);
    CHECK(wp::options::kind("audio.mute") == wp::options::Kind::Toggle);
    CHECK(wp::options::kind("keys.reset") == wp::options::Kind::Button);
    CHECK(wp::options::step_value("audio.volume", "300", 1) == "300");
    CHECK(wp::options::step_value("audio.volume", "0", -1) == "0");
    CHECK(wp::options::step_value("audio.volume", "52", 1) == "55");
    wp::ui::set_language(wp::ui::Language::Spanish);
    CHECK(wp::options::shown_value("audio.mute", "0") == "No");
    wp::ui::set_language(wp::ui::Language::English);

    wp::options::Menu menu;
    menu.set_open(true);
    std::vector<wp::options::Row> rows = menu.rows();
#ifdef _WIN32
    constexpr size_t kMore = 2;
    constexpr size_t kLater = 3;
#else
    constexpr size_t kMore = 1;
    constexpr size_t kLater = 1;
#endif
    CHECK(rows[kMore].key == "video.scale" && rows[kMore].value == "Auto (4x)" && rows[kMore].live);
    menu.select(kMore);
    CHECK((wp::options::choices("video.scale") == std::vector<std::string>{"1", "2", "3", "0", "5", "6"}));
    CHECK(menu.handle(wp::options::Action::Next) == "video.scale");
    CHECK(wp::settings::number("video.scale", nullptr) == 5);
    CHECK(menu.handle(wp::options::Action::Previous) == "video.scale");
    CHECK(menu.handle(wp::options::Action::Previous) == "video.scale");
    CHECK(wp::settings::number("video.scale", nullptr) == 3);
    menu.select(0);
    CHECK(menu.handle(wp::options::Action::Up).empty());
    CHECK(menu.selection() == rows.size() - 1);

    CHECK(menu.handle(wp::options::Action::TabNext).empty());
    CHECK(menu.tab() == 1 && menu.selection() == 0);
    rows = menu.rows();
    CHECK(rows[1].key == "game.text_speed" && rows[1].kind == wp::options::Kind::Choice && rows[1].live && rows[1].value == "Original");
    menu.select(1);
    CHECK(menu.handle(wp::options::Action::Next) == "game.text_speed" && wp::settings::number("game.text_speed", nullptr) == 2);
    CHECK(menu.rows()[1].value == "2x");
    CHECK(menu.handle(wp::options::Action::Next) == "game.text_speed" && menu.handle(wp::options::Action::Next) == "game.text_speed");
    CHECK(wp::settings::number("game.text_speed", nullptr) == 0 && menu.rows()[1].value == "Instant");
    wp::settings::store("game.text_speed", "1");
    rows = menu.rows();
    CHECK(rows[2].key == "game.skip_movies" && rows[2].kind == wp::options::Kind::Toggle && rows[2].live);
    CHECK(wp::settings::flag("game.skip_movies", nullptr));
    CHECK(rows[3].key == "game.button_icons" && rows[3].kind == wp::options::Kind::Toggle && rows[3].live);
    CHECK(wp::settings::flag("game.button_icons", nullptr));
    CHECK(rows[4].key == "game.save_photos" && rows[4].kind == wp::options::Kind::Toggle && rows[4].live);
    CHECK(wp::settings::flag("game.save_photos", nullptr));
    CHECK(rows[5].key == "game.hard_mode" && rows[5].kind == wp::options::Kind::Toggle && rows[5].live);
    CHECK(!wp::settings::flag("game.hard_mode", nullptr));
    CHECK(rows[6].key == "game.all_swim" && rows[6].kind == wp::options::Kind::Toggle && rows[6].live);
    CHECK(wp::settings::flag("game.all_swim", nullptr));
    menu.select(8);
    rows = menu.rows();
    CHECK(rows[8].kind == wp::options::Kind::Info && !rows[8].value.empty() && rows[8].live);
    CHECK(menu.handle(wp::options::Action::Accept).empty() && menu.handle(wp::options::Action::Next).empty());
    CHECK(menu.handle(wp::options::Action::Previous).empty() && !menu.capturing());

    menu.select_tab(7);
    rows = menu.rows();
    CHECK(rows[1].value == "Create" && rows[2].value == "Enter");
    menu.select(2);
    menu.handle(wp::options::Action::Accept);
    CHECK(wp::options::code_entry_open() && wp::options::take_keyboard_request() && !wp::options::take_keyboard_request());
    CHECK(wp::options::type_code("k7-p"));
    CHECK(wp::options::code_entry_key('4'));
    CHECK(menu.rows()[0].value == "K7P4_-_____");
    CHECK(wp::options::code_entry_key(0x08));
    CHECK(menu.rows()[0].value == "K7P__-_____");
    menu.select(0);
    menu.handle(wp::options::Action::Next);
    CHECK(menu.rows()[0].value == "K7P0_-_____");
    menu.handle(wp::options::Action::Next);
    CHECK(menu.rows()[0].value == "K7P1_-_____");
    CHECK(wp::options::code_entry_key(0x1B) && !wp::options::code_entry_open());
    menu.select(0);

    menu.select_tab(3);
    rows = menu.rows();
    CHECK(rows[0].key == "controls.device" && menu.device() == wp::options::Device::Keyboard);
    CHECK(rows[0].value == "Keyboard and mouse" && rows[0].live);
    size_t keys = rows.size();
    CHECK(menu.handle(wp::options::Action::Up).empty());
    CHECK(menu.selection() == keys - 1 && menu.scroll() > 0 && menu.scroll() < keys);
    {
        wp::options::Layout frame = wp::options::layout({1920, 1080}, menu, rows);
        CHECK(frame.scrolls && frame.rows[keys - 1].width > 0 && frame.rows[0].width == 0);
        CHECK(frame.rows[keys - 1].y + frame.rows[keys - 1].height <= frame.list.y + frame.list.height + 2);
    }
    size_t first = 0;
    while (first < keys && rows[first].key != "keys.a") {
        first++;
    }
    CHECK(first == 5);
    menu.select(first);
    CHECK(menu.rows()[first].help == "Calls a partner Pokémon or switches to it.");
    CHECK(menu.handle(wp::options::Action::Accept).empty());
    CHECK(menu.capturing() && menu.capture_kind() == wp::options::Kind::Key);
    CHECK(menu.rows()[first].help == "Press the new key or mouse button; Esc cancels.");
    CHECK(menu.rows()[first + 1].help != menu.rows()[first].help);
    CHECK(menu.capture("K") == "keys.a");
    CHECK(!menu.capturing());
    CHECK(wp::settings::text("keys.a", nullptr) == "K");
    menu.select(keys - 1);
    CHECK(menu.handle(wp::options::Action::Accept) == "keys.reset");
    CHECK(wp::settings::text("keys.a", nullptr) == "E");
    menu.select(first);
    CHECK(menu.handle(wp::options::Action::Accept).empty());
    CHECK(menu.handle(wp::options::Action::Down).empty());
    CHECK(!menu.capturing() && menu.selection() == first);
    menu.select(0);
    CHECK(menu.handle(wp::options::Action::Next).empty());
    rows = menu.rows();
    CHECK(menu.device() == wp::options::Device::Gamepad && rows[1].key == "camera.free" && rows[0].value == "Gamepad");
    CHECK(menu.selection() == 0 && menu.scroll() == 0);
    menu.select(rows.size() - 2);
    CHECK(menu.handle(wp::options::Action::Accept).empty() && menu.capture_kind() == wp::options::Kind::Pad);
    CHECK(menu.rows()[menu.selection()].help == "Press the new button on the gamepad.");
    CHECK(menu.capture("south") == rows[rows.size() - 2].key);
    CHECK(wp::settings::text("pad.pointer", nullptr) == "south");
    CHECK(wp::settings::text("pad.a", nullptr) == "right_shoulder");
    for (size_t i = 0; i < rows.size(); i++) {
        if (rows[i].key == "pad.shake") {
            menu.select(i);
        }
    }
    CHECK(menu.handle(wp::options::Action::Accept).empty());
    CHECK(menu.capture("south") == "pad.shake");
    CHECK(wp::settings::text("pad.shake", nullptr) == "south");
    CHECK(wp::settings::text("pad.pointer", nullptr) == "none");
    menu.select(rows.size() - 1);
    CHECK(menu.handle(wp::options::Action::Accept) == "pad.reset");
    CHECK(wp::settings::text("pad.a", nullptr) == "south,right_shoulder");
    CHECK(wp::settings::text("pad.pointer", nullptr) == "left_stick");
    menu.select(0);
    CHECK(menu.handle(wp::options::Action::Accept).empty() && menu.device() == wp::options::Device::Keyboard);
    menu.handle(wp::options::Action::Previous);
    CHECK(menu.device() == wp::options::Device::Gamepad);
    menu.set_open(true);
    CHECK(menu.device() == wp::options::Device::Keyboard);

    menu.select_tab(0);
    std::vector<wp::options::Row> screen = menu.rows();
#ifdef _WIN32
    CHECK(screen[1].key == "video.effects" && screen[1].kind == wp::options::Kind::Choice && screen[1].live && screen[1].value == "Off");
    menu.select(1);
    std::string limit_before = wp::settings::text("video.fps", nullptr);
    wp::settings::store("video.fps", "240");
    CHECK(menu.handle(wp::options::Action::Next) == "video.effects" && wp::settings::text("video.effects", nullptr) == "1");
#ifdef _WIN32
    CHECK(wp::settings::shown_rate() >= 60 && wp::settings::game_rate() == 60 && wp::settings::text("video.frame_gen", nullptr) != "0");
#endif
    wp::settings::store("video.frame_gen", "0");
    wp::settings::store("video.fps", limit_before);
    size_t closed = menu.rows().size();
    menu.select(2);
    CHECK(menu.rows()[2].key == "video.effects_parts" && closed == screen.size() + 3);
    CHECK(menu.rows()[3].key == "video.hour" && menu.rows()[3].value == "As in the game" && menu.rows()[4].key == "video.weather" && wp::options::live("video.hour"));
    CHECK(menu.handle(wp::options::Action::Accept).empty() && menu.rows().size() == closed + 9 && menu.selection() == 2);
    CHECK(wp::settings::graphics_parts() == 0x1FF);
    menu.select(6);
    CHECK(menu.rows()[6].key == "video.fx_shadows" && menu.handle(wp::options::Action::Accept) == "video.fx_shadows" && wp::settings::graphics_parts() == (0x1FFu & ~wp::settings::kFxShadows));
    wp::settings::store("video.fx_shadows", "1");
    menu.select(2);
    CHECK(menu.handle(wp::options::Action::Next).empty() && menu.rows().size() == closed);
    wp::settings::store("video.effects", "0");
    CHECK(screen[10].key == "video.frame_gen" && screen[10].live && screen[10].value == "Off" && wp::settings::generated_rate() == 0);
    wp::settings::store("video.fps", "30");
    wp::settings::store("video.frame_gen", "240");
    CHECK(wp::settings::game_rate() == 60 && wp::settings::shown_rate() == 240);
    CHECK(menu.rows()[9].key == "video.fps" && menu.rows()[9].kind == wp::options::Kind::Info && menu.rows()[9].value == "60");
    menu.select(9);
    CHECK(menu.handle(wp::options::Action::Next).empty() && wp::settings::text("video.fps", nullptr) == "30");
    wp::settings::store("video.frame_gen", "0");
    CHECK(wp::settings::game_rate() == 30 && wp::settings::shown_rate() == 30);
    wp::settings::store("video.fps", "60");
#endif
    CHECK(screen.size() == 14 + kLater && screen[2 + kMore].key == "video.aspect" && screen[2 + kMore].kind == wp::options::Kind::Choice && screen[2 + kMore].live);
    CHECK(screen[2 + kMore].value == "16:9 (original)" && screen[9 + kLater].key == "video.brightness" && screen[13 + kLater].key == "video.colors_reset");
    CHECK(screen[6 + kMore].key == "video.copy_filter" && screen[6 + kMore].kind == wp::options::Kind::Toggle && screen[6 + kMore].live);
    for (size_t i = 9; i < 13; i++) {
        CHECK(screen[i + kLater].kind == wp::options::Kind::Slider && screen[i + kLater].value == "100%" && screen[i + kLater].live && screen[i + kLater].fraction == 0.5);
    }
    CHECK(screen[13 + kLater].kind == wp::options::Kind::Button && screen[13 + kLater].live);
    menu.select(2 + kMore);
    CHECK(menu.handle(wp::options::Action::Next) == "video.aspect");
    CHECK(wp::settings::text("video.aspect", nullptr) == "16:10");
    wp::settings::store("video.aspect", "16:9");
    menu.select(6 + kMore);
    bool filtered = wp::settings::flag("video.copy_filter", nullptr);
    CHECK(menu.handle(wp::options::Action::Accept) == "video.copy_filter" && wp::settings::flag("video.copy_filter", nullptr) != filtered);
    CHECK(menu.handle(wp::options::Action::Accept) == "video.copy_filter" && wp::settings::flag("video.copy_filter", nullptr) == filtered);
    menu.select(9 + kLater);
    CHECK(menu.handle(wp::options::Action::Next) == "video.brightness");
    CHECK(wp::settings::number("video.brightness", nullptr) == 105);
    wp::settings::store("video.saturation", "0");
    menu.select(13 + kLater);
    CHECK(menu.handle(wp::options::Action::Accept) == "video.colors_reset");
    CHECK(wp::settings::number("video.brightness", nullptr) == 100 && wp::settings::number("video.saturation", nullptr) == 100);

    menu.select_tab(6);
    CHECK(menu.rows()[0].key == "cheats.fly_camera" && menu.rows()[0].kind == wp::options::Kind::Button && menu.rows()[0].value == "F6");
    menu.select(0);
    CHECK(menu.handle(wp::options::Action::Accept).empty() && wp::free_camera::flying() && !menu.open());
    wp::free_camera::toggle_fly();
    CHECK(!wp::free_camera::flying());
    menu.set_open(true);
    menu.select_tab(6);
    CHECK(menu.rows().size() == 2 && menu.rows()[1].key == "cheats.need_save");
    wp::achievements::set_playing(true);
    CHECK(menu.rows().size() == 2 && menu.rows()[1].key == "cheats.unlock");
    menu.select(1);
    CHECK(menu.handle(wp::options::Action::Accept).empty());
    CHECK(menu.popup() && menu.rows().size() == 2 && menu.rows()[0].key == "cheats.confirm" && menu.selection() == 1);
    CHECK(menu.handle(wp::options::Action::Next).empty() && menu.selection() == 0);
    CHECK(menu.handle(wp::options::Action::Close).empty() && menu.open() && !menu.popup() && menu.rows().size() == 2);
    menu.select(1);
    menu.handle(wp::options::Action::Accept);
    CHECK(menu.handle(wp::options::Action::Accept).empty() && menu.rows().size() == 2 && !menu.popup());
    menu.select(1);
    menu.handle(wp::options::Action::Accept);
    menu.select(0);
    CHECK(menu.handle(wp::options::Action::Accept).empty() && !menu.popup());
    CHECK(menu.rows().size() == 8 && menu.rows()[1].key == "cheats.run_speed");
    wp::achievements::set_playing(false);
    menu.select_tab(2);
    CHECK(menu.rows()[0].key == "audio.volume");
    CHECK(menu.handle(wp::options::Action::Previous) == "audio.volume");
    CHECK(wp::settings::number("audio.volume", nullptr) == 95);
    CHECK(menu.set_fraction(0, 0.5) == "audio.volume");
    CHECK(wp::settings::number("audio.volume", nullptr) == 150);
    CHECK(menu.rows()[0].fraction == 0.5);
    CHECK(menu.set_fraction(1, 0.5).empty());
    menu.select(1);
    CHECK(menu.rows()[1].kind == wp::options::Kind::Toggle);
    CHECK(menu.handle(wp::options::Action::Next).empty() && !wp::settings::flag("audio.mute", nullptr));
    CHECK(menu.handle(wp::options::Action::Previous).empty() && !wp::settings::flag("audio.mute", nullptr));
    CHECK(menu.handle(wp::options::Action::Accept) == "audio.mute" && wp::settings::flag("audio.mute", nullptr));
    CHECK(menu.handle(wp::options::Action::Next).empty() && wp::settings::flag("audio.mute", nullptr));
    CHECK(menu.set_toggle(1, false) == "audio.mute" && !wp::settings::flag("audio.mute", nullptr));
    CHECK(menu.set_toggle(1, false).empty());
    CHECK(menu.set_toggle(0, true).empty());
    std::string english = menu.rows()[1].help;
    wp::ui::set_language(wp::ui::Language::French);
    CHECK(menu.rows()[1].help != english && menu.rows()[1].label == "Couper le son");
    wp::ui::set_language(wp::ui::Language::English);
    CHECK(menu.handle(wp::options::Action::TabPrevious).empty());
    CHECK(menu.tab() == 1);
    CHECK(menu.handle(wp::options::Action::Close).empty());
    CHECK(!menu.open());
    wp::settings::load("");
}

void test_options_repeat() {
    wp::options::Repeat repeat(0x3, 400, 100);
    CHECK(repeat.update(0x1, 0) == 0x1);
    CHECK(repeat.update(0x1, 100) == 0);
    CHECK(repeat.update(0x1, 399) == 0);
    CHECK(repeat.update(0x1, 400) == 0x1);
    CHECK(repeat.update(0x1, 450) == 0);
    CHECK(repeat.update(0x1, 500) == 0x1);
    CHECK(repeat.update(0x5, 510) == 0x4);
    CHECK(repeat.update(0x5, 700) == 0x1);
    CHECK(repeat.update(0x0, 800) == 0);
    CHECK(repeat.update(0x4, 810) == 0x4);
    CHECK(repeat.update(0x4, 5000) == 0);
}

void test_options_layout() {
    wp::options::Menu menu;
    menu.set_open(true);
    menu.select_tab(3);
    std::vector<wp::options::Row> listed = menu.rows();
    CHECK(wp::options::layout({0, 0}, menu, listed).width == 0);
    for (wp::ui::Language language : {wp::ui::Language::English, wp::ui::Language::French, wp::ui::Language::Spanish, wp::ui::Language::Galician, wp::ui::Language::German, wp::ui::Language::Italian, wp::ui::Language::Dutch, wp::ui::Language::Portuguese}) {
        wp::ui::set_language(language);
        for (const wp::options::Client& client : {wp::options::Client{1280, 720}, wp::options::Client{1920, 1080}, wp::options::Client{1280, 800}, wp::options::Client{3440, 1440}, wp::options::Client{640, 480},
                                                  wp::options::Client{2400, 1080, 90, 0, 40}, wp::options::Client{1280, 752, 0, 32, 0}, wp::options::Client{3840, 2160}}) {
            wp::options::Layout frame = wp::options::layout(client, menu, listed);
            CHECK(frame.width == client.width && frame.height == client.height);
            CHECK(frame.bar.y == client.top && frame.card.x >= client.left && frame.close.x + frame.close.width <= client.width - client.right);
            int reached = frame.sign.x + frame.sign.width;
            for (const wp::options::Rect& tab : frame.tabs) {
                CHECK(tab.x >= reached && tab.width > 0);
                reached = tab.x + tab.width;
            }
            CHECK(reached <= frame.close.x);
            CHECK(frame.card.y >= frame.bar.y + frame.bar.height && frame.card.y + frame.card.height < frame.foot.y);
            CHECK(frame.help.x > frame.card.x + frame.card.width && frame.help.x + frame.help.width <= client.width - client.right);
            CHECK(frame.foot.y + frame.foot.height == client.height);
            int below = frame.list.y;
            for (const wp::options::Rect& row : frame.rows) {
                if (row.width > 0) {
                    CHECK(row.y >= below && row.y + row.height <= frame.list.y + frame.list.height + 2);
                    below = row.y + row.height;
                }
            }
        }
    }
    wp::ui::set_language(wp::ui::Language::English);
    CHECK(wp::options::layout({7680, 4320}, menu, listed).height == 2160);

    wp::options::Layout frame = wp::options::layout({1280, 720}, menu, listed);
    wp::options::Rect placed = wp::options::place(1280, 720, frame.width, frame.height);
    CHECK(placed.x == 0 && placed.y == 0 && placed.width == 1280 && placed.height == 720);
    wp::options::Rect half = wp::options::place(640, 360, frame.width, frame.height);
    CHECK(half.width == 640 && half.height == 360);
    wp::options::Rect larger = wp::options::place(2560, 1440, frame.width, frame.height);
    CHECK(larger.width == 2560 && larger.height == 1440);

    auto centre = [&](const wp::options::Rect& r) { return wp::options::hit_test(frame, placed, r.x + r.width / 2, r.y + r.height / 2); };
    for (size_t tab = 0; tab < wp::options::kTabCount; tab++) {
        wp::options::Hover over = centre(frame.tabs[tab]);
        CHECK(over.part == wp::options::Part::Tab && over.tab == static_cast<int>(tab) && over.row == -1);
    }
    wp::options::Rect row = frame.rows[2];
    wp::options::Hover hit = wp::options::hit_test(frame, placed, row.x + 10, row.y + row.height / 2);
    CHECK(hit.row == 2 && hit.part == wp::options::Part::Label);
    wp::options::Rect control = wp::options::control_rect(frame, 2);
    int control_y = control.y + control.height / 2;
    CHECK(wp::options::hit_test(frame, placed, control.x + 4, control_y).part == wp::options::Part::Previous);
    CHECK(wp::options::hit_test(frame, placed, control.x + control.width / 2, control_y).part == wp::options::Part::Value);
    CHECK(wp::options::hit_test(frame, placed, control.x + control.width - 4, control_y).part == wp::options::Part::Next);
    CHECK(wp::options::hit_test(frame, larger, (control.x + control.width - 4) * 2, control_y * 2).part == wp::options::Part::Next);
    CHECK(centre(frame.close).part == wp::options::Part::Close);
    CHECK(centre(frame.search).part == wp::options::Part::Search);
    hit = centre(frame.help);
    CHECK(hit.row == -1 && hit.part == wp::options::Part::None);
    CHECK(wp::options::control_rect(frame, listed.size()).width == 0);
    CHECK(wp::options::slider_fraction(frame, placed, 2, 0) == 0.0);
    CHECK(wp::options::slider_fraction(frame, placed, 2, frame.width) == 1.0);
    CHECK(wp::options::control_fraction(frame, placed, 2, control.x) == 0.0);
    CHECK(wp::options::control_fraction(frame, placed, 2, control.x + control.width) == 1.0);

    wp::ui::set_language(wp::ui::Language::French);
    wp::options::open_search();
    CHECK(wp::options::searching() && wp::options::text_field_open());
    CHECK(wp::options::type_code("LUMINOSITE") && wp::options::search_text() == "LUMINOSITE");
    std::vector<wp::options::Row> found = menu.rows();
    CHECK(found.size() == 1 && found[0].key == "video.brightness" && found[0].section == wp::options::tab_label(0));
    menu.select(0);
    CHECK(menu.handle(wp::options::Action::Next) == "video.brightness" && !wp::options::searching());
    CHECK(menu.rows().size() == 1);
    wp::options::open_search();
    CHECK(wp::options::type_code("zz") && menu.rows().empty());
    CHECK(menu.handle(wp::options::Action::Down).empty() && menu.handle(wp::options::Action::Accept).empty());
    wp::options::open_search();
    for (int i = 0; i < 12; i++) {
        CHECK(wp::options::code_entry_key(0x08));
    }
    CHECK(wp::options::type_code("\xC3\xA9") && wp::options::search_text().size() == 2 && !menu.rows().empty());
    CHECK(wp::options::code_entry_key(0x08) && wp::options::search_text().empty());
    CHECK(wp::options::code_entry_key(0x1B) && !wp::options::searching() && menu.rows().size() == listed.size());
    wp::options::open_search(true);
    CHECK(wp::options::type_code("f") && wp::options::search_text().empty());
    CHECK(wp::options::type_code("f") && wp::options::search_text() == "f");
    wp::options::open_search();
    wp::options::type_code("touche");
    CHECK(menu.handle(wp::options::Action::Close).empty() && menu.open() && wp::options::search_text().empty());
    wp::settings::store("video.brightness", "100");
    wp::ui::set_language(wp::ui::Language::English);

    wp::options::Menu hovering;
    CHECK(hovering.set_hover(hit) == false);
    CHECK(hovering.set_hover(wp::options::Hover{3, wp::options::Part::Next}) == true);
    CHECK(hovering.set_hover(wp::options::Hover{3, wp::options::Part::Next}) == false);
    hovering.set_open(true);
    CHECK(hovering.hover().row == -1);

    uint64_t version = 0;
    wp::options::Image image;
    bool visible = false;
    CHECK(!wp::options::take_overlay(version, image, visible));
    wp::options::show_overlay(wp::options::Image{{1, 2, 3, 4}, 2, 2});
    CHECK(wp::options::take_overlay(version, image, visible));
    CHECK(visible && image.width == 2 && image.pixels.size() == 4);
    CHECK(!wp::options::take_overlay(version, image, visible));
    wp::options::hide_overlay();
    CHECK(wp::options::take_overlay(version, image, visible));
    CHECK(!visible && image.pixels.empty());
}

void test_canvas() {
    CHECK(!wp::canvas::embedded_font("nunito_extrabold").empty());
    CHECK(!wp::canvas::embedded_font("nunito_black").empty());
    CHECK(wp::canvas::embedded_font("missing").empty());
    CHECK(wp::canvas::font_ok(wp::canvas::FontId::Body) && wp::canvas::font_ok(wp::canvas::FontId::Heavy));
    CHECK(wp::canvas::font_ok(wp::canvas::FontId::Mono) && wp::canvas::font_ok(wp::canvas::FontId::System));
    wp::canvas::Face tight = wp::canvas::make_face(wp::canvas::FontId::Body, 20);
    wp::canvas::Face wide = wp::canvas::make_face(wp::canvas::FontId::Body, 20, 0.1f);
    CHECK(wp::canvas::text_width(wide, "Options") > wp::canvas::text_width(tight, "Options") + 10.0f);
    wp::canvas::Canvas canvas{40, 40, std::vector<uint32_t>(1600, 0)};
    canvas.fill_polygon({{{0, 0}}, {{20, 0}}, {{20, 20}}, {{0, 20}}}, 0xFFF27D0C);
    CHECK(canvas.pixels[5 * 40 + 5] == 0xFFF27D0C);
    CHECK(canvas.pixels[30 * 40 + 30] == 0);
    canvas.fill_polygon({{{0, 30}}, {{40, 30.5f}}, {{40, 40}}, {{0, 40}}}, 0xFF000000);
    unsigned edge = canvas.pixels[30 * 40 + 20] >> 24;
    CHECK(edge > 0 && edge < 255);
    canvas.blend(30, 5, 0x80FFFFFF, 255);
    CHECK((canvas.pixels[5 * 40 + 30] >> 24) == 0x80);
}

void test_play_time() {
    std::string path = (std::filesystem::temp_directory_path() / "wp_play_time_test.ini").string();
    std::filesystem::remove(path);
    CHECK(wp::play_time::read_file(path) == 0);
    CHECK(wp::play_time::write_file(path, 45296));
    CHECK(wp::play_time::read_file(path) == 45296);
    {
        std::ofstream bad(path);
        bad << "play_time_seconds=abc" << std::endl;
    }
    CHECK(wp::play_time::read_file(path) == 0);
    CHECK(wp::play_time::format(45296, wp::ui::Language::English) == "12h 34m");
    CHECK(wp::play_time::format(300, wp::ui::Language::English) == "0h 05m");
    CHECK(wp::play_time::format(45296, wp::ui::Language::French) == "12 h 34 min");
    CHECK(wp::play_time::format(59, wp::ui::Language::Spanish) == "0 h 00 min");
    CHECK(wp::play_time::seconds() == 0);
    wp::play_time::write_file(path, 120);
    wp::play_time::start(path);
    CHECK(wp::play_time::seconds() >= 120 && wp::play_time::seconds() < 125);
    wp::play_time::save();
    CHECK(wp::play_time::read_file(path) >= 120);
    std::filesystem::remove(path);
}

void test_system_stats() {
    wp::perf::system_cpu_percent();
    std::this_thread::sleep_for(std::chrono::milliseconds(200));
    double cpu = wp::perf::system_cpu_percent();
    double gpu = wp::perf::gpu_engine_percent();
    double used = 0;
    double total = 0;
    wp::perf::memory(used, total);
#ifdef _WIN32
    CHECK(cpu >= 0.0 && cpu <= 100.0);
    CHECK(used > 0.0 && total > used);
    CHECK(!wp::perf::cpu_name().empty() && wp::perf::cpu_name().back() != ' ');
#endif
    CHECK(cpu == -1.0 || (cpu >= 0.0 && cpu <= 100.0));
    CHECK(gpu == -1.0 || (gpu >= 0.0 && gpu <= 100.0));
    double own = wp::perf::gpu_process_percent();
    CHECK(own == -1.0 || (own >= 0.0 && own <= 100.0));
    wp::perf::Sample sample;
    CHECK(sample.fps == -1.0 && sample.vram_used_gb == -1.0 && sample.render_width == 0);
    sample.fps = 120;
    uint64_t before = wp::perf::revision();
    wp::perf::publish(sample);
    CHECK(wp::perf::revision() == before + 1 && wp::perf::latest().fps == 120);
    wp::perf::SystemFigures figures = wp::perf::system_figures();
    CHECK(figures.cpu_percent == -1.0 || (figures.cpu_percent >= 0.0 && figures.cpu_percent <= 100.0));
}

void save_menu_png(const wp::options::Image& image, const std::string& path) {
    std::vector<uint32_t> composed(image.pixels.size());
    for (uint32_t y = 0; y < image.height; y++) {
        for (uint32_t x = 0; x < image.width; x++) {
            size_t index = static_cast<size_t>(y) * image.width + x;
            uint32_t pixel = image.pixels[index];
            uint32_t alpha = pixel >> 24;
            uint32_t back = ((x / 16 + y / 16) % 2) ? 0x3CA0E0 : 0xF0C040;
            uint32_t result = 0;
            for (int shift = 0; shift <= 16; shift += 8) {
                uint32_t front = (pixel >> shift) & 0xFF;
                uint32_t behind = (back >> shift) & 0xFF;
                result |= ((front * alpha + behind * (255 - alpha)) / 255) << shift;
            }
            composed[index] = result;
        }
    }
    wp::video::save_png(path.c_str(), composed, image.width, image.height);
}

bool near(double a, double b) {
    return std::fabs(a - b) < 1e-6;
}

void test_update_check() {
    using wp::update::newer;
    using wp::update::tag_of;
    CHECK(tag_of("{\"url\":\"x\",\"tag_name\": \"v0.2.0-alpha\",\"name\":\"y\"}") == "v0.2.0-alpha");
    CHECK(tag_of("{\"tag_name\":\"v1.0\"}") == "v1.0");
    CHECK(tag_of("{\"tag_name\":\"v1<b>\"}").empty() && tag_of("{\"message\":\"Not Found\"}").empty() && tag_of("").empty());
    CHECK(tag_of("{\"tag_name\":\"v1.0").empty());
    CHECK(newer("v0.2.0-alpha", "0.1.0-alpha") && newer("v0.1.1", "0.1.0-alpha") && newer("v1.0", "0.9.9"));
    CHECK(!newer("v0.1.0-alpha", "0.1.0-alpha") && !newer("v0.1.0", "0.1.0-alpha") && !newer("v0.0.9", "0.1.0-alpha"));
    CHECK(!newer("nightly", "0.1.0-alpha") && !newer("v0.2.0", "custom"));
    int parts[3];
    CHECK(wp::update::parse_version(wp::update::version(), parts));
    CHECK(wp::update::state() == wp::update::State::Off);
}

void test_frame_pacing() {
    using wp::pacing::plan_frame;
    double next = 0;
    wp::pacing::FramePlan plan = plan_frame(next, 1.0 / 60, 120, 3);
    CHECK(plan.images == 1 && near(plan.fractions[0], 0.5) && plan.show_real && near(plan.slot, 1.0 / 120));
    plan = plan_frame(next, 1.0 / 30, 120, 3);
    CHECK(plan.images == 3 && near(plan.fractions[0], 0.25) && near(plan.fractions[1], 0.5) && near(plan.fractions[2], 0.75) && plan.show_real);
    plan = plan_frame(next, 1.0 / 50, 120, 3);
    CHECK(plan.images == 1 && near(plan.fractions[0], 0.5) && plan.show_real && near(plan.slot, 0.01));

    next = 0;
    plan = plan_frame(next, 1.0 / 60, 90, 3);
    CHECK(plan.images == 1 && near(plan.fractions[0], 2.0 / 3) && !plan.show_real && near(plan.slot, 1.0 / 90));
    plan = plan_frame(next, 1.0 / 60, 90, 3);
    CHECK(plan.images == 1 && near(plan.fractions[0], 1.0 / 3) && plan.show_real && near(plan.slot, 1.0 / 90));
    plan = plan_frame(next, 1.0 / 60, 90, 3);
    CHECK(plan.images == 1 && near(plan.fractions[0], 2.0 / 3) && !plan.show_real);
    next = 0;
    plan = plan_frame(next, 1.0 / 30, 90, 3);
    CHECK(plan.images == 2 && near(plan.fractions[0], 1.0 / 3) && near(plan.fractions[1], 2.0 / 3) && plan.show_real && near(plan.slot, 1.0 / 90));

    next = 0;
    uint32_t outputs = 0;
    uint32_t real = 0;
    for (int frame = 0; frame < 600; frame++) {
        plan = plan_frame(next, 1.0 / 59.94, 90, 3);
        outputs += plan.images + (plan.show_real ? 1 : 0);
        real += plan.show_real ? 1 : 0;
    }
    CHECK(outputs == 900 && real == 300);

    next = 1.0 / 3;
    plan = plan_frame(next, 1.0 / 60, 120, 3);
    CHECK(plan.images == 1 && near(plan.fractions[0], 0.5) && plan.show_real && next == 0);

    next = 0;
    plan = plan_frame(next, 0.1, 120, 3);
    CHECK(plan.images == 3 && plan.show_real && next == 0);
    CHECK(near(plan.fractions[0], 0.25) && near(plan.fractions[1], 0.5) && near(plan.fractions[2], 0.75) && near(plan.slot, 0.025));
    plan = plan_frame(next, 0.04, 120, 3);
    CHECK(plan.images == 3 && near(plan.fractions[0], 0.25) && near(plan.fractions[2], 0.75) && plan.show_real && near(plan.slot, 0.01));
    plan = plan_frame(next, 0.1, 90, 3);
    CHECK(plan.images == 3 && near(plan.fractions[0], 0.25) && plan.show_real && next == 0);
    next = 0.4;
    plan = plan_frame(next, 1.0 / 60, 90, 0);
    CHECK(plan.images == 0 && plan.show_real && next == 0);

    CHECK(wp::pacing::interpolation_wanted(120, 0) && wp::pacing::interpolation_wanted(120, 144) && wp::pacing::interpolation_wanted(120, 90));
    CHECK(!wp::pacing::interpolation_wanted(240, 60) && wp::pacing::interpolation_wanted(240, 144) && wp::pacing::capped_rate(240, 144) == 144);
    CHECK(wp::pacing::capped_rate(165, 0) == 165 && wp::pacing::capped_rate(144, 240) == 144 && wp::pacing::capped_rate(120, 100) == 100);

    next = 0;
    outputs = 0;
    real = 0;
    for (int frame = 0; frame < 600; frame++) {
        plan = plan_frame(next, 1.0 / 60, 144, 3);
        outputs += plan.images + (plan.show_real ? 1 : 0);
        real += plan.show_real ? 1 : 0;
    }
    CHECK(outputs == 1440 && real == 120 && near(plan.slot, 1.0 / 144));
    next = 0;
    outputs = 0;
    for (int frame = 0; frame < 600; frame++) {
        plan = plan_frame(next, 1.0 / 60, 165, 3);
        outputs += plan.images + (plan.show_real ? 1 : 0);
    }
    CHECK(outputs == 1650);
    next = 0;
    plan = plan_frame(next, 1.0 / 60, 240, 3);
    CHECK(plan.images == 3 && near(plan.fractions[0], 0.25) && near(plan.fractions[2], 0.75) && plan.show_real && near(plan.slot, 1.0 / 240));
    CHECK(wp::pacing::interpolation_wanted(90, 0) && wp::pacing::interpolation_wanted(90, 89) && wp::pacing::interpolation_wanted(90, 144));
    CHECK(!wp::pacing::interpolation_wanted(90, 75) && !wp::pacing::interpolation_wanted(60, 144) && !wp::pacing::interpolation_wanted(45, 144) && !wp::pacing::interpolation_wanted(30, 0));
    CHECK(wp::pacing::output_rate(90) == 90 && wp::pacing::output_rate(120) == 120);

    constexpr uint64_t input = 1012500;
    constexpr uint64_t marker = input * 2 + 1;
    using wp::pacing::frame_alarm;
    wp::pacing::AlarmPeriods alarm = frame_alarm(input, input * 2, input * 2, 60, false);
    CHECK(alarm.period == input * 2 && alarm.pending == input);
    alarm = frame_alarm(input, input, input, 60, false);
    CHECK(alarm.period == input && alarm.pending == input);
    alarm = frame_alarm(input, input, input, 30, false);
    CHECK(alarm.period == input && alarm.pending == input * 2);
    alarm = frame_alarm(input, input, input, 90, false);
    CHECK(alarm.pending == input);
    alarm = frame_alarm(input, input, input, 120, false);
    CHECK(alarm.pending == input);
    alarm = frame_alarm(input, input, input, 60, true);
    CHECK(alarm.pending == input * 2);
    alarm = frame_alarm(input, input, input, 45, false);
    CHECK(alarm.period == input && alarm.pending == input * 4 / 3);
    alarm = frame_alarm(input, input * 4 / 3, input * 4 / 3, 45, false);
    CHECK(alarm.period == marker && alarm.pending == marker && marker / input == 2);
    alarm = frame_alarm(input, marker, marker, 45, false);
    CHECK(alarm.period == marker && alarm.pending == marker);
    alarm = frame_alarm(input, marker, input * 2, 45, false);
    CHECK(alarm.period == marker && alarm.pending == input * 4 / 3);
    alarm = frame_alarm(input, marker, marker, 60, false);
    CHECK(alarm.period == marker && alarm.pending == input);
    alarm = frame_alarm(input, marker, marker, 30, false);
    CHECK(alarm.pending == input * 2);
    alarm = frame_alarm(input, marker, marker, 45, true);
    CHECK(alarm.pending == input * 2);
    alarm = frame_alarm(0, input, input * 2, 45, false);
    CHECK(alarm.period == input && alarm.pending == input * 2);

#ifdef __ANDROID__
    std::vector<std::string> phone_rates = wp::options::choices("video.fps");
    CHECK(phone_rates.size() >= 2 && phone_rates[0] == "30" && phone_rates[1] == "60");
#else
    if (wp::pacing::kInBetweenImages) {
        CHECK((wp::options::choices("video.fps") == std::vector<std::string>{"30", "45", "60", "90", "120", "144", "165", "240"}));
    } else {
        CHECK((wp::options::choices("video.fps") == std::vector<std::string>{"30", "45", "60"}));
    }
#endif
    for (auto language : {wp::ui::Language::English, wp::ui::Language::French, wp::ui::Language::Spanish, wp::ui::Language::Galician, wp::ui::Language::German, wp::ui::Language::Italian, wp::ui::Language::Dutch, wp::ui::Language::Portuguese}) {
        std::string help = wp::ui::label("help.video.fps_without_between", language);
        CHECK(help.find("45") != std::string::npos && help.find("90") == std::string::npos);
    }
    CHECK(std::string(wp::ui::label("help.video.fps")).find("45") != std::string::npos);
    CHECK(std::string(wp::ui::label("help.video.fps", wp::ui::Language::French)).find("90") != std::string::npos);
    const std::pair<wp::ui::Language, const char*> experimental[] = {
        {wp::ui::Language::English, "experimental"}, {wp::ui::Language::French, "expérimentaux"},
        {wp::ui::Language::Spanish, "experimentales"}, {wp::ui::Language::Galician, "experimentais"},
        {wp::ui::Language::German, "experimentell"}, {wp::ui::Language::Italian, "sperimental"}, {wp::ui::Language::Dutch, "experimente"}, {wp::ui::Language::Portuguese, "experimental"}};
    for (const auto& [language, word] : experimental) {
        std::string help = wp::ui::label("help.video.fps", language);
        CHECK(help.find(word) != std::string::npos && help.find("60") != std::string::npos && help.find("240") != std::string::npos);
        for (int height : {720, 1080}) {
            wp::options::Layout frame = wp::options::layout({height * 16 / 9, height}, wp::options::Menu{}, {});
            wp::canvas::Face face = wp::canvas::make_face(wp::canvas::FontId::Body, frame.px(20.5));
            CHECK(wp::canvas::text_width(face, help) < (frame.help.width - frame.px(64)) * 4.5f);
        }
    }
}

void test_perf_overlay() {
    wp::perf::Sample sample;
    sample.fps = 120;
    sample.frame_ms = 8.33;
    sample.cpu_percent = 23;
    sample.game_thread_percent = 71;
    sample.gpu_thread_percent = 88;
    sample.gpu_percent = 64;
    sample.gpu_ms = 5.1;
    sample.vram_used_gb = 2.1;
    sample.vram_total_gb = 8.0;
    sample.ram_used_gb = 1.8;
    sample.ram_total_gb = 32;
    sample.cpu_name = "CPU X";
    sample.gpu_name = "GPU Y";
    sample.api = "D3D11";
    sample.render_width = 3840;
    sample.render_height = 3168;
    sample.scale = 6;
    sample.refresh_hz = 144;
    sample.vsync = true;
    auto minimal = wp::perf::lines(sample, wp::perf::Level::Minimal);
    CHECK(minimal.size() == 1 && minimal[0][0].text == "FPS" && minimal[0][1].text == "120" && minimal[0][2].text == "8.3 ms");
    auto standard = wp::perf::lines(sample, wp::perf::Level::Standard);
    CHECK(standard.size() == 4 && standard[1][0].text == "CPU" && standard[1][1].text == "23 %");
    CHECK(standard[2][0].text == "GPU" && standard[2][1].text == "64 %" && standard[2][2].text == "2.1 GB" && standard[3][1].text == "1.8 GB");
    auto full = wp::perf::lines(sample, wp::perf::Level::Full);
    CHECK(full.size() == 8 && full[1][2].text == "CPU X");
    CHECK(full[2][1].text == "71 %" && full[2][2].text == "GPU thr. 88 %" && full[3][2].text == "5.1 ms");
    CHECK(full[4][0].text == "VRAM" && full[4][2].text == "/ 8.0 GB" && full[5][2].text == "/ 32 GB");
    CHECK(full[6][0].text == "D3D11" && full[6][1].text == "3840\xC3\x97" "3168" && full[6][2].text == "6x \xC2\xB7 VSync on");
    CHECK(full[7].size() == 1 && full[7][0].text == "GPU Y \xC2\xB7 144 Hz");
    CHECK(full[0][0].color == 0xFFFFFF && full[1][0].color == 0x4FC3F7 && full[3][0].color == 0x81C784 && full[5][0].color == 0xF48FB1);
    CHECK(full[6][0].color == 0xFFB74D && full[0][2].color == 0x9AA0A6);
    auto empty = wp::perf::lines(wp::perf::Sample{}, wp::perf::Level::Full);
    const std::string dash = "\xE2\x80\x93";
    CHECK(empty.size() == 8 && empty[0][1].text == dash && empty[0][2].text == dash && empty[1][2].text == dash);
    CHECK(empty[3][1].text == dash && empty[4][1].text == dash && empty[6][0].text == dash && empty[7][0].text == dash);
    CHECK(wp::perf::level_from("standard") == wp::perf::Level::Standard && wp::perf::level_from("bad") == wp::perf::Level::Full);
    CHECK(wp::perf::corner_from("bottom_right") == wp::perf::Corner::BottomRight && wp::perf::corner_from("") == wp::perf::Corner::TopLeft);

    wp::options::Image image = wp::perf::render(full, 1080);
    CHECK(image.width > 0 && image.height > 0 && image.width < 1920 / 2 && image.height < 1080 / 2);
    CHECK(image.pixels.size() == static_cast<size_t>(image.width) * image.height);
    CHECK((image.pixels[static_cast<size_t>(image.height / 2) * image.width + 2] >> 24) >= 150);
    size_t blue = 0;
    for (uint32_t pixel : image.pixels) {
        blue += (pixel & 0xFFFFFF) == 0x4FC3F7;
    }
    CHECK(blue > 10);
    wp::options::Image tiny = wp::perf::render(minimal, 100);
    CHECK(tiny.height > 0 && tiny.height < 100);
    wp::options::Image dashes = wp::perf::render(empty, 720);
    CHECK(dashes.width > 0);
    if (const char* prefix = std::getenv("WP_MENU_PNG")) {
        save_menu_png(image, std::string(prefix) + "_overlay_full.png");
        save_menu_png(wp::perf::render(standard, 1080), std::string(prefix) + "_overlay_standard.png");
        save_menu_png(wp::perf::render(minimal, 1080), std::string(prefix) + "_overlay_minimal.png");
    }

    wp::options::Rect top_left = wp::perf::corner_rect(1920, 1080, 300, 200, wp::perf::Corner::TopLeft);
    CHECK(top_left.x == 27 && top_left.y == 27 && top_left.width == 300 && top_left.height == 200);
    wp::options::Rect bottom_right = wp::perf::corner_rect(1920, 1080, 300, 200, wp::perf::Corner::BottomRight);
    CHECK(bottom_right.x == 1920 - 27 - 300 && bottom_right.y == 1080 - 27 - 200);
    wp::options::Rect top_right = wp::perf::corner_rect(1920, 1080, 300, 200, wp::perf::Corner::TopRight);
    CHECK(top_right.x == 1920 - 27 - 300 && top_right.y == 27);
    wp::options::Rect squeezed = wp::perf::corner_rect(200, 100, 300, 200, wp::perf::Corner::BottomLeft);
    CHECK(squeezed.x >= 0 && squeezed.y >= 0 && squeezed.x + squeezed.width <= 200 && squeezed.y + squeezed.height <= 100 && squeezed.width > 0);

    CHECK(!wp::keymap::reserved(wp::keymap::key_code("F2")));
    CHECK(wp::input::bindings().has(wp::keymap::Action::Overlay, wp::keymap::key_code("F2")));
    uint64_t version = 0;
    bool visible = false;
    wp::perf::Corner corner = wp::perf::Corner::TopLeft;
    wp::options::Image taken;
    wp::perf::show(image, wp::perf::Corner::BottomRight);
    CHECK(wp::perf::take(version, taken, visible, corner) && visible && corner == wp::perf::Corner::BottomRight && taken.width == image.width);
    CHECK(!wp::perf::take(version, taken, visible, corner));
    wp::perf::hide();
    CHECK(wp::perf::take(version, taken, visible, corner) && !visible);
    CHECK(!wp::options::menu_capturing());
}

void test_sky() {
    using namespace wp;
    CHECK(sky::hour_of("game", 0.0, 9.0f) < 0.0f && sky::hour_of("clock", 0.0, 9.5f) == 9.5f && sky::hour_of("cycle", 1440.0 * 7 + 720.0, 0.0f) == 12.0f && sky::hour_of("6.5", 0.0, 0.0f) == 6.5f);
    for (const std::string& hour : options::choices("video.hour")) {
        CHECK(hour == "game" || sky::hour_of(hour, 1000.0, 3.0f) >= 0.0f);
    }
    sky::Light noon = sky::light_at(13.0f, 112.0f, 33.0f);
    CHECK(std::fabs(noon.around - 112.0f) < 0.01f && std::fabs(noon.above - 33.0f) < 0.01f && noon.strength == 1.0f && noon.night == 0.0f && noon.golden == 0.0f);
    sky::Light midnight = sky::light_at(0.6f, 112.0f, 33.0f);
    CHECK(midnight.night == 1.0f && midnight.golden == 0.0f && midnight.strength == 1.0f && midnight.star_above > 40.0f);
    CHECK(sky::light_at(18.9f, 112.0f, 33.0f).golden > 0.8f && sky::light_at(7.3f, 112.0f, 33.0f).golden > 0.8f);
    // The light only changes sides in the dark, and nothing else jumps.
    sky::Light before = sky::light_at(0.0f, 0.0f, 50.0f);
    for (int i = 1; i <= 2400; i++) {
        sky::Light light = sky::light_at(static_cast<float>(i) / 100.0f, 0.0f, 50.0f);
        CHECK(std::fabs(light.strength - before.strength) < 0.05f && std::fabs(light.night - before.night) < 0.05f && std::fabs(light.golden - before.golden) < 0.05f && light.above >= 12.0f);
        CHECK(std::fabs(light.above - before.above) < 1.0f || light.strength < 0.02f);
        before = light;
    }
    int rainy = 0;
    for (int turn = 0; turn < 500; turn++) {
        rainy += sky::weather_of("changing", turn * 240.0, 301).rain > 0.0f;
        CHECK(sky::weather_of("changing", turn * 240.0, 401).rain == 0.0f && sky::weather_of("changing", turn * 240.0, 402).rain == 0.0f);
    }
    CHECK(rainy > 100 && rainy < 200 && sky::weather_of("snow", 0.0, 301).snow == 1.0f && sky::weather_of("game", 0.0, 301).fog == 0.0f);
}

void test_photo_mode() {
    using namespace wp;
    std::vector<uint32_t> narrow = {0xFF000000, 0xFF0000FF, 0xFF0000FF, 0xFF000000};
    uint32_t narrow_width = 2;
    screenshot::to_shape(narrow, narrow_width, 2, 2.0);
    CHECK(narrow_width == 4 && narrow.size() == 8 && narrow[0] == 0xFF000000 && narrow[3] == 0xFF0000FF && narrow[1] > narrow[0] && narrow[1] < narrow[2] && narrow[7] == 0xFF000000);
    CHECK(!photo_mode::press('H') && photo_mode::scale(3) == 3 && photo_mode::lens().zoom == 1.0f);
    free_camera::note_driving();
    photo_mode::toggle();
    CHECK(photo_mode::on() && free_camera::flying());
    CHECK(photo_mode::press(keymap::kWheelUp) && photo_mode::lens().zoom > 1.0f);
    for (int i = 0; i < 99; i++) {
        photo_mode::press(keymap::kWheelDown);
    }
    CHECK(photo_mode::lens().zoom > 0.5f && photo_mode::lens().zoom < 1.0f);
    CHECK(color::neutral(photo_mode::filtered({})));
    for (int i = 0; i < photo_mode::kFilters - 1; i++) {
        photo_mode::press('3');
    }
    CHECK(photo_mode::filtered({}).saturation == 0.0f);
    photo_mode::press('3');
    CHECK(color::neutral(photo_mode::filtered({})));
    CHECK(!photo_mode::photo_ready() && photo_mode::scale(2) == 2);
    photo_mode::press(13);
#ifdef __ANDROID__
    CHECK(photo_mode::scale(2) == 2 && photo_mode::scale(5) == 5 && !photo_mode::photo_ready());
#else
    CHECK(photo_mode::scale(2) == 4 && photo_mode::scale(5) == 6 && !photo_mode::photo_ready());
#endif
    std::this_thread::sleep_for(std::chrono::milliseconds(550));
    CHECK(photo_mode::photo_ready() && !photo_mode::photo_ready() && photo_mode::scale(2) == 2);
    photo_mode::press(27);
    CHECK(!photo_mode::on() && !free_camera::flying() && color::neutral(photo_mode::filtered({})));
    options::Image keys = hint::keys_preview({{"Enter", "take the photo"}, {"Wheel", "zoom"}, {"1  2", "tilt"}, {"3", "filter: black and white"}, {"H", "hide this"}, {"Esc", "leave"}}, 1080);
    CHECK(keys.width > 300 && keys.width < 1400 && keys.height > 60 && keys.height < 240);
    if (const char* prefix = std::getenv("WP_MENU_PNG")) {
        save_menu_png(keys, std::string(prefix) + "_photo_keys.png");
    }
}

void test_auto_setup() {
    using wp::auto_setup::Choice;
    CHECK((wp::auto_setup::choices(true, 4) == std::vector<Choice>{{2, 0}, {2, 2}, {1, 0}, {1, 3}, {0, 0}, {0, 3}, {0, 2}, {0, 1}}));
    CHECK((wp::auto_setup::choices(true, 1) == std::vector<Choice>{{2, 0}, {1, 0}, {0, 0}}));
    CHECK((wp::auto_setup::choices(false, 3) == std::vector<Choice>{{0, 0}, {0, 2}, {0, 1}}));
    wp::perf::Sample sample;
    sample.fps = sample.game_fps = 60;
    sample.gpu_percent = 70;
    CHECK(wp::auto_setup::smooth(sample, 60) && !wp::auto_setup::smooth(sample, 120));
    sample.gpu_percent = 95;
    CHECK(!wp::auto_setup::smooth(sample, 60) && wp::auto_setup::held(sample, 60));
    sample.gpu_percent = -1;
    CHECK(wp::auto_setup::smooth(sample, 60));
    sample.game_fps = 50;
    CHECK(!wp::auto_setup::smooth(sample, 60));
    wp::auto_setup::start();
    CHECK(!wp::auto_setup::running());
}

void test_options_render() {
    wp::settings::load("");
    const char* prefix = std::getenv("WP_MENU_PNG");
    if (const char* game = std::getenv("WP_MENU_DISC"); game && wp::disc::mount(game)) {
        wp::menu_art::prepare();
        for (int i = 0; i < 100 && wp::menu_art::version() == 0; i++) {
            std::this_thread::sleep_for(std::chrono::milliseconds(20));
        }
    }
    for (size_t page = 0; page <= wp::options::kTabCount; page++) {
        size_t tab = page == wp::options::kTabCount ? 3 : page;
        wp::options::Menu menu;
        menu.set_open(true);
        menu.select_tab(tab);
        if (page == wp::options::kTabCount) {
            menu.handle(wp::options::Action::Next);
        }
        menu.select(tab == 3 ? 2 : 1);
        if (tab == 3 && page != wp::options::kTabCount) {
            menu.handle(wp::options::Action::Accept);
        }
        for (int height : {480, 720, 1080}) {
            for (wp::ui::Language language : {wp::ui::Language::French, wp::ui::Language::English, wp::ui::Language::Spanish, wp::ui::Language::Galician, wp::ui::Language::German, wp::ui::Language::Italian, wp::ui::Language::Dutch, wp::ui::Language::Portuguese}) {
                if (height != 720 && language != wp::ui::Language::French && language != wp::ui::Language::German) {
                    continue;
                }
                wp::ui::set_language(language);
                wp::options::Client client{height * 16 / 9, height};
                wp::options::Image image = wp::options::render(menu, client);
                wp::options::Layout frame = wp::options::layout(client, menu, menu.rows());
                CHECK(image.width == static_cast<uint32_t>(client.width) && image.height == static_cast<uint32_t>(client.height));
                CHECK(image.pixels.size() == static_cast<size_t>(image.width) * image.height);
                if (image.pixels.empty()) {
                    continue;
                }
                auto at = [&](int x, int y) { return image.pixels[static_cast<size_t>(y) * image.width + x]; };
                CHECK((at(client.width * 9 / 10, client.height / 2) >> 24) == 0);
                CHECK((at(frame.card.x + frame.card.width / 2, frame.card.y + frame.px(10)) & 0xFFFFFF) == 0xFFFAF0);
                CHECK((at(client.width / 2, client.height - 3) & 0xFFFFFF) == 0xFFFAF0);
                CHECK(at(frame.close.x + frame.close.width / 2, frame.close.y + 4) == 0xFFE2343B);
                size_t orange = 0;
                size_t ink = 0;
                for (uint32_t pixel : image.pixels) {
                    orange += pixel == 0xFFFF7D20;
                    ink += pixel == 0xFF4A2C14;
                }
                CHECK(orange > (height == 480 ? 100u : 300u) && ink > 100);
                if (prefix && height == 1080) {
                    save_menu_png(image, std::string(prefix) + "_tab" + std::to_string(page) + (language == wp::ui::Language::French ? "_fr.png" : "_de.png"));
                }
            }
        }
    }
    for (int height : {480, 1080}) {
        wp::ui::set_language(wp::ui::Language::French);
        uint32_t ticket_width = 0;
        uint32_t ticket_height = 0;
        for (const char* name : {"plants_100", "friends_50", "boss_2", "friends_all"}) {
            std::string key = std::string("ach.") + name;
            wp::options::Image ticket = wp::hint::toast_preview(wp::ui::label(key.c_str()), wp::ui::label(("help." + key).c_str()), 2, 14, 50, height);
            CHECK(ticket.width > 0 && (ticket_width == 0 || (ticket.width == ticket_width && ticket.height == ticket_height)));
            ticket_width = ticket.width;
            ticket_height = ticket.height;
        }
        CHECK(wp::hint::key_preview("hint.skip_movie", "Tab", 0.5, height).width > wp::hint::key_preview("hint.skip_movie", "", 0.5, height).width);
        CHECK(wp::hint::note_preview({"HD", "1", "2"}, 0.5, height).width > 0);
        CHECK(wp::hint::player_preview("Nina", "a rejoint", 0x4CB050, 2, false, height).width > 0);
        CHECK(wp::hint::scores_preview("Scores", {{"1. Nina", "12 500"}, {"2. Sacha", "9 000"}}, height).width > 0);
        CHECK(wp::hint::players_preview({{0, true}, {3, false}}, height).width > 0);
    }
    if (prefix) {
        std::vector<uint8_t> save(wp::game::kSaveDataSize, 0);
        std::vector<uint8_t> slots(4 * wp::game::kSpecies, 0);
        std::vector<uint8_t> groups(wp::game::kSpecies, 0);
        std::vector<wp::achievements::State> shown;
        int index = 0;
        for (const wp::game::Achievement& state : wp::game::achievement_states(save.data(), slots.data(), groups.data())) {
            bool earned = index % 4 == 0;
            int goal = state.goal > 1 ? state.goal : 0;
            shown.push_back({state.name, earned, goal ? goal * (index % 7 + 1) / 9 : 0, goal, wp::game::achievement_tier(state.name)});
            index++;
        }
        std::string dates = std::string(prefix) + "_dates.txt";
        std::remove(dates.c_str());
        wp::achievements::keep_dates(dates);
        for (const wp::achievements::State& state : shown) {
            if (state.earned) {
                wp::achievements::unlocked(state.name);
            }
        }
        wp::achievements::seen(shown[4].name);
        wp::achievements::publish(shown);
        wp::ui::set_language(wp::ui::Language::French);
        wp::options::Menu list;
        list.set_open(true);
        list.select_tab(wp::options::kTabCount - 1);
        list.select(2);
        save_menu_png(wp::options::render(list, {1920, 1080}), std::string(prefix) + "_succes_fr.png");
        for (int i = 0; i < 12; i++) {
            list.handle(wp::options::Action::Down);
        }
        save_menu_png(wp::options::render(list, {1920, 1080}), std::string(prefix) + "_succes_bas_fr.png");
        wp::achievements::set_locked(true);
        list.select(0);
        save_menu_png(wp::options::render(list, {1920, 1080}), std::string(prefix) + "_succes_triche_fr.png");
        wp::achievements::set_locked(false);
        wp::achievements::set_playing(true);
        wp::options::Menu cheats;
        cheats.set_open(true);
        cheats.select_tab(6);
        cheats.select(1);
        cheats.handle(wp::options::Action::Accept);
        save_menu_png(wp::options::render(cheats, {1920, 1080}), std::string(prefix) + "_triches_question_fr.png");
        wp::achievements::set_playing(false);
        wp::options::Menu title;
        title.set_open(true);
        title.select_tab(6);
        save_menu_png(wp::options::render(title, {1920, 1080}), std::string(prefix) + "_triches_titre_fr.png");
        const char* names[] = {"plants_100", "friends_50", "boss_2", "friends_all"};
        for (int tier = 0; tier < 4; tier++) {
            std::string key = std::string("ach.") + names[tier];
            save_menu_png(wp::hint::toast_preview(wp::ui::label(key.c_str()), wp::ui::label(("help." + key).c_str()), tier, 14, 50, 1080),
                          std::string(prefix) + "_banniere" + std::to_string(tier) + "_fr.png");
        }
        save_menu_png(wp::hint::key_preview("hint.hold_skip_scene", "Tab", 0.6, 1080), std::string(prefix) + "_touche_fr.png");
        save_menu_png(wp::hint::key_preview("hint.open_settings", "F1", -1.0, 1080), std::string(prefix) + "_reglages_fr.png");
        save_menu_png(wp::hint::note_preview({"Textures HD \xC2\xB7 Agrandissement", "1240 sur 2015 \xC2\xB7 environ 6 min"}, 0.61, 1080), std::string(prefix) + "_hd_fr.png");
        save_menu_png(wp::hint::scores_preview("Scores de l'attraction", {{"1. Nina", "12 500"}, {"2. Sacha", "9 000"}}, 1080), std::string(prefix) + "_scores.png");
        save_menu_png(wp::hint::player_preview("Nina", "a rejoint la partie", 0x4CB050, 2, false, 1080), std::string(prefix) + "_joueur_fr.png");
        save_menu_png(wp::hint::player_preview("Sacha", "a quitt\xC3\xA9 la partie", 0xFFD83D, 0, true, 1080), std::string(prefix) + "_parti_fr.png");
        save_menu_png(wp::hint::player_preview("", "Reconnexion...", 0xFFFFFF, -1, false, 1080), std::string(prefix) + "_etat_fr.png");
        wp::achievements::publish({});
        wp::options::Menu small;
        small.set_open(true);
        small.select_tab(0);
        wp::ui::set_language(wp::ui::Language::French);
        save_menu_png(wp::options::render(small, {853, 480}), std::string(prefix) + "_small_fr.png");
    }
    wp::ui::set_language(wp::ui::Language::English);
}

}

void test_hollywood_registers() {
    constexpr uint32_t kOut = 0xCD8000C0;
    constexpr uint32_t kDirection = 0xCD8000C4;
    constexpr uint32_t kIn = 0xCD8000C8;
    constexpr uint32_t kBroadwayOwned = 0xC3A0;
    CHECK(wp::hollywood::owns(kOut) && wp::hollywood::owns(kDirection) && wp::hollywood::owns(kIn));
    CHECK(wp::hollywood::owns(0xCD800180) && wp::hollywood::owns(0xCD8001CC) && wp::hollywood::owns(0xCD8001D0));
    CHECK(!wp::hollywood::owns(0xCD8000CC));
    CHECK(wp::hollywood::read32(kIn) == 0x80);
    wp::hollywood::write32(kIn, 0);
    CHECK(wp::hollywood::read32(kIn) == 0x80);
    CHECK(wp::hollywood::read32(kDirection) == 0xFFDF3F);
    wp::hollywood::write32(kOut, 0xFFFFFFFF);
    CHECK(wp::hollywood::read32(kOut) == kBroadwayOwned);
    wp::hollywood::write32(kOut, 0);
    CHECK(wp::hollywood::read32(kOut) == 0);
    wp::hollywood::write32(kDirection, 0);
    CHECK(wp::hollywood::read32(kDirection) == (0xFFDF3F & ~kBroadwayOwned));
    wp::hollywood::write32(kDirection, 0xFFFFFFFF);
    CHECK(wp::hollywood::read32(kDirection) == (0xFFDF3F | kBroadwayOwned));
    for (uint32_t address : {0xCD800180u, 0xCD8001CCu, 0xCD8001D0u}) {
        wp::hollywood::write32(address, 0x12345678);
        CHECK(wp::hollywood::read32(address) == 0);
    }
}

void test_wiimote_speaker_decoder() {
    wp::wiimote::SpeakerDecoder adpcm;
    const uint8_t adpcm_data[3] = {0x80, 0x00, 0x77};
    int16_t out[8] = {};
    CHECK(adpcm.decode(false, adpcm_data, 3, out) == 6);
    CHECK(out[0] == -15);
    CHECK(out[1] == 0);
    CHECK(out[2] == 15);
    CHECK(out[3] == 30);
    CHECK(out[4] > out[3]);
    CHECK(out[5] > out[4]);
    wp::wiimote::SpeakerDecoder big;
    const uint8_t loud[40] = {0x77, 0x77, 0x77, 0x77, 0x77, 0x77, 0x77, 0x77, 0x77, 0x77, 0x77, 0x77, 0x77, 0x77, 0x77, 0x77, 0x77, 0x77, 0x77, 0x77,
                              0x77, 0x77, 0x77, 0x77, 0x77, 0x77, 0x77, 0x77, 0x77, 0x77, 0x77, 0x77, 0x77, 0x77, 0x77, 0x77, 0x77, 0x77, 0x77, 0x77};
    int16_t wide[80];
    CHECK(big.decode(false, loud, 40, wide) == 80);
    CHECK(wide[79] == 32767);
    CHECK(big.step <= 24576);
    wp::wiimote::SpeakerDecoder pcm;
    const uint8_t samples[3] = {0x7F, 0x80, 0x00};
    CHECK(pcm.decode(true, samples, 3, out) == 3);
    CHECK(out[0] == 127 * 256);
    CHECK(out[1] == -128 * 256);
    CHECK(out[2] == 0);
    CHECK(wp::wiimote::speaker_rate(false, 2000) == 6000);
    CHECK(wp::wiimote::speaker_rate(true, 6000) == 4000);
    int portal_state = 0;
    int portal_shakes = 0;
    bool swung_up = false;
    bool swung_down = false;
    for (int step = 0; step < 900; step++) {
        double y = wp::wiimote::shake_wave(step / 60.0);
        swung_up = swung_up || y > 0.1;
        swung_down = swung_down || y < -1.1;
        bool& wanted = portal_state == 0 || portal_state == 3 ? swung_up : swung_down;
        if (wanted) {
            wanted = false;
            portal_state = (portal_state + 1) % 4;
            portal_shakes += portal_state == 0;
        }
    }
    CHECK(portal_shakes >= 105);
    CHECK(wp::wiimote::speaker_rate(false, 0) == 0);
}

void test_linked_fifo_registers() {
    constexpr uint32_t kBase = 0x00200000;
    constexpr uint32_t kRawEnd = kBase + 0x7C;
    auto cp = [](uint32_t low, uint32_t value) {
        wp::mmio::write16(low, static_cast<uint16_t>(value));
        wp::mmio::write16(low + 2, static_cast<uint16_t>(value >> 16));
    };
    auto cp_read = [](uint32_t low) { return static_cast<uint32_t>(wp::mmio::read16(low)) | (static_cast<uint32_t>(wp::mmio::read16(low + 2)) << 16); };
    wp::mmio::write32(0xCC00300C, kBase);
    wp::mmio::write32(0xCC003010, kRawEnd);
    wp::mmio::write32(0xCC003014, kBase);
    cp(0xCC000020, kBase);
    cp(0xCC000024, kRawEnd);
    cp(0xCC000034, kBase);
    cp(0xCC000038, kBase);
    cp(0xCC000030, 0);
    wp::mmio::write16(0xCC000002, 0x0011);
    auto burst = [&](uint8_t fill) {
        for (int i = 0; i < 4; i++) {
            wp::gx::push(0x0000000000000000ull, 8);
        }
        (void)fill;
    };
    burst(0);
    CHECK(wp::mmio::read32(0xCC003014) == kBase + 0x20);
    CHECK(cp_read(0xCC000034) == kBase + 0x20 && cp_read(0xCC000038) == kBase + 0x20 && cp_read(0xCC000030) == 0);
    burst(0);
    burst(0);
    CHECK(wp::mmio::read32(0xCC003014) == kBase + 0x60);
    burst(0);
    CHECK(wp::mmio::read32(0xCC003014) == kBase);
    CHECK(cp_read(0xCC000034) == kBase && cp_read(0xCC000038) == kBase);
    wp::gx::push(0x0000000000000000ull, 8);
    CHECK(wp::mmio::read32(0xCC003014) == kBase);
    wp::mmio::write16(0xCC00100A, 0x000F);
    CHECK(wp::mmio::read16(0xCC00100A) == 0x0003);
    wp::mmio::write16(0xCC000002, 0);
}

void test_draw_tokens() {
    constexpr uint32_t kControl = 0xCC00100A;
    constexpr uint32_t kToken = 0xCC00100E;
    auto send = [](uint32_t token) {
        wp::gx::push(0x61, 1);
        wp::gx::push(0x48000000u | token, 4);
        CHECK(wp::gx::wait_for_token(std::chrono::seconds(5)));
    };
    wp::mmio::write16(kControl, 0x0001);
    send(0x101);
    CHECK(wp::gx::take_token_interrupt());
    CHECK(wp::mmio::read16(kToken) == 0x101);
    send(0x102);
    CHECK(wp::mmio::read16(kToken) == 0x101);
    wp::mmio::write16(kControl, 0x0005);
    CHECK(wp::gx::take_token_interrupt());
    CHECK(wp::mmio::read16(kToken) == 0x102);
    CHECK(!wp::gx::take_token_interrupt());
    send(0x103);
    send(0x104);
    CHECK(wp::gx::take_token_interrupt());
    CHECK(wp::mmio::read16(kToken) == 0x104);
    CHECK(!wp::gx::take_token_interrupt());
    wp::mmio::write16(kControl, 0);
}

struct FiberRun {
    wp::fiber::Handle main = nullptr;
    wp::fiber::Handle other = nullptr;
    int steps = 0;
    double sum = 0.0;
};

void fiber_body(void* data) {
    FiberRun& run = *static_cast<FiberRun*>(data);
    volatile double local = 0.25;
    for (int i = 0; i < 1000; i++) {
        run.steps++;
        run.sum += local * 2.0 + std::sqrt(static_cast<double>(i));
        wp::fiber::switch_to(run.main);
    }
    wp::fiber::switch_to(run.main);
}

void test_fibers() {
    FiberRun run;
    run.main = wp::fiber::adopt_current_thread();
    run.other = wp::fiber::create(256 * 1024, fiber_body, &run);
    double expected = 0.0;
    volatile double kept = 3.0;
    long long counter = 7;
    for (int i = 0; i < 1000; i++) {
        wp::fiber::switch_to(run.other);
        expected += 0.5 + std::sqrt(static_cast<double>(i));
        counter += i;
        CHECK(wp::fiber::current() == run.main);
    }
    CHECK(run.steps == 1000);
    CHECK(std::fabs(run.sum - expected) < 1e-9);
    CHECK(kept == 3.0 && counter == 7 + 999 * 1000 / 2);
    wp::fiber::switch_to(run.other);
    wp::fiber::destroy(run.other);
}

void test_touch() {
    wp::touch::set_enabled(true);
    const int width = 2400;
    const int height = 1080;
    wp::touch::finger(1, wp::touch::Phase::Down, width - 0.15f * height, height - 0.17f * height, width, height);
    CHECK(wp::touch::poll(true).buttons == wp::input::kButtonTwo);
    wp::touch::finger(2, wp::touch::Phase::Down, 300, 800, width, height);
    wp::touch::finger(2, wp::touch::Phase::Move, 450, 800, width, height);
    wp::touch::State sideways = wp::touch::poll(true);
    CHECK(sideways.buttons == (wp::input::kButtonTwo | wp::input::kButtonDown) && sideways.stick_x > 0.9f);
    CHECK(wp::touch::poll(false).buttons == (wp::input::kButtonTwo | wp::input::kButtonRight));
    wp::touch::finger(1, wp::touch::Phase::Up, 0, 0, width, height);
    wp::touch::finger(2, wp::touch::Phase::Up, 0, 0, width, height);
    std::this_thread::sleep_for(std::chrono::milliseconds(100));
    CHECK(wp::touch::poll(true).buttons == 0);
    wp::touch::finger(3, wp::touch::Phase::Down, 0.09f * height, 0.08f * height, width, height);
    CHECK(wp::touch::take_menu_press() && !wp::touch::take_menu_press());
    wp::touch::finger(3, wp::touch::Phase::Up, 0, 0, width, height);
    uint64_t version = 0;
    wp::options::Image image;
    wp::options::Image knob;
    bool visible = false;
    CHECK(wp::touch::take(version, image, knob, visible, width, height) && visible && image.width == width && image.height == height);
    CHECK(!wp::touch::take(version, image, knob, visible, width, height));
    CHECK(wp::touch::in_use());

    float turn_x = 0.0f;
    float turn_y = 0.0f;
    wp::free_camera::take_mouse(turn_x, turn_y);
    wp::touch::finger(4, wp::touch::Phase::Down, 1500, 300, width, height);
    wp::touch::finger(4, wp::touch::Phase::Move, 1600, 300, width, height);
    wp::touch::finger(4, wp::touch::Phase::Up, 1600, 300, width, height);
    std::this_thread::sleep_for(std::chrono::milliseconds(100));
    wp::free_camera::take_mouse(turn_x, turn_y);
    CHECK(turn_x > 50.0f && std::fabs(turn_y) < 1.0f && wp::touch::poll(true).buttons == 0);

    wp::attraction::set_mode(wp::attraction::Mode::Aim);
    wp::touch::finger(5, wp::touch::Phase::Down, 1500, 400, width, height);
    wp::touch::finger(5, wp::touch::Phase::Up, 1500, 400, width, height);
    wp::touch::State aim = wp::touch::poll(true);
    CHECK(aim.pointer_valid && aim.pointer_x == 1500.0f && aim.pointer_y == 400.0f && aim.width == width && (aim.buttons & wp::input::kButtonA));
    std::this_thread::sleep_for(std::chrono::milliseconds(200));
    CHECK(wp::touch::poll(true).buttons == 0 && wp::touch::poll(true).pointer_valid);
    wp::attraction::set_mode(wp::attraction::Mode::Shake);
    CHECK(!wp::touch::poll(true).pointer_valid);
    wp::touch::finger(6, wp::touch::Phase::Down, width - 0.19f * height, height - 0.44f * height, width, height);
    CHECK(wp::touch::poll(true).buttons == wp::input::kMotionShakeLeft);
    wp::touch::finger(6, wp::touch::Phase::Up, 0, 0, width, height);
    wp::attraction::set_mode(wp::attraction::Mode::None);
    std::this_thread::sleep_for(std::chrono::milliseconds(100));
    wp::touch::phone_motion(0.0f, 0.3f, 1.0f);
    CHECK(wp::touch::poll(true).buttons == 0);
    wp::touch::phone_motion(2.5f, 0.0f, 1.0f);
    CHECK(wp::touch::poll(true).buttons == wp::input::kMotionShake);
    std::this_thread::sleep_for(std::chrono::milliseconds(300));
    CHECK(wp::touch::poll(true).buttons == 0);

    wp::touch::set_insets(0, 0, 100, 0);
    wp::touch::finger(7, wp::touch::Phase::Down, width - 100 - 0.15f * height, height - 0.17f * height, width, height);
    CHECK(wp::touch::poll(true).buttons == wp::input::kButtonTwo);
    wp::touch::finger(7, wp::touch::Phase::Up, 0, 0, width, height);
    wp::touch::set_insets(0, 0, 0, 0);

    wp::touch::other_input();
    CHECK(!wp::touch::in_use());
    CHECK(wp::touch::take(version, image, knob, visible, width, height) && !visible);
    wp::touch::set_enabled(false);
    CHECK(wp::touch::poll(true).buttons == 0);
}

int main() {
    wp::g_memory = static_cast<uint8_t*>(std::calloc(wp::kMemorySize, 1));
    test_memory();
    test_fast_clock();
    std::thread(test_fibers).join();
    test_rotate_and_shift();
    test_arithmetic();
    test_condition_register();
    test_floating_point();
    test_paired_singles();
    test_quantization();
    test_disc_drive();
    test_save_backups();
    test_presence();
    test_npc_leads();
    test_coop_rules();
    test_chat();
    test_text_entry();
    test_presence_relay();
    test_presence_rejoin();
    test_presence_session();
    test_discord_invite();
    test_achievement_rules();
    test_ghost_projection();
    test_snapshot_blend();
    test_online_menu();
    test_save_cloud();
    test_adopt_root_files();
    test_title_data_directory();
    test_read_directory_forms();
    test_file_attributes();
    test_descriptor_reuse();
    test_pad_mapping();
    test_control_names();
    test_custom_texture_hash();
    test_custom_texture_names();
    test_custom_texture_index();
    test_disc_textures();
    test_hd_progress_text();
    test_gx_logic_ops();
    test_gx_line_point_offsets();
    test_texture_keys();
    test_fit_motion();
    test_texture_hash_sees_every_byte();
    test_texture_decoder_matches_reference();
    test_cmpr_to_bc1_matches_decoder();
    test_key_names();
    test_key_defaults();
    test_bindings_upgrade();
    test_keyboard_buttons();
    test_settings_file_keys();
    test_screenshot_names();
    test_recent_images();
    test_live_settings();
    test_color();
    test_free_camera();
    test_token_wait();
    test_stall_watch();
    test_guest_call_chain();
    test_facing_of_thin_triangles();
#ifdef __ANDROID__
    test_phone_options();
#else
    test_options_menu();
#endif
    test_pad_motion();
    test_options_repeat();
    test_options_layout();
    test_canvas();
    test_play_time();
    test_frame_pacing();
    test_update_check();
    test_system_stats();
    test_photo_mode();
    test_sky();
    test_auto_setup();
    test_options_render();
    test_perf_overlay();
    test_software_fma();
    test_hollywood_registers();
    test_linked_fifo_registers();
    test_draw_tokens();
    test_wiimote_speaker_decoder();
    test_touch();
    std::free(wp::g_memory);
    if (failures == 0) {
        std::puts("all runtime tests passed");
    }
    std::fflush(stdout);
    std::_Exit(failures == 0 ? 0 : 1);
}
