#pragma once

#include <chrono>
#include <csetjmp>
#include <cstdint>
#include <string>
#include <vector>

#include "wp/cpu.h"

namespace wp {

[[noreturn]] void missing_function(Cpu& c, uint32_t address);
[[noreturn]] void fatal_error(const char* message);
bool decrementer_due();
struct DecrementerState {
    bool due;
    bool imminent;
};
/// Both at once, for a single look at the clock.
DecrementerState decrementer_state();
bool decrementer_imminent();
void decrementer_fired();
std::chrono::microseconds ticks_ahead(uint64_t tick);
std::chrono::microseconds decrementer_wait();
void print_call_stack();
void start_profiler();
void print_profile();
bool call_module_function(Cpu& c, uint32_t address);
void (*find_module_resume(uint32_t address))(Cpu&);
void describe_loaded_modules(uint32_t address);
uint32_t external_address(uint32_t module_identifier, uint32_t section, uint32_t offset);
void init_threads(Cpu& c);
void load_context(Cpu& c);
void enter_exception_context(uint32_t context);
void forget_saved_context(uint32_t context, std::jmp_buf* point);
void long_jump(Cpu& c);
void print_thread_stacks();
void print_guest_registers();
void print_guest_threads();
/// WP_DUMP_HANG=file keeps all of the game's memory when it stops, to find out why. Does nothing without it.
void keep_guest_memory();
std::vector<uint32_t> guest_call_chain(uint32_t stack_pointer, size_t limit);
uint32_t symbol_address(const char* name);
void interrupt_left();
void set_retrace_speed(uint32_t speed);

}
