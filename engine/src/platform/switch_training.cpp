// Only in a training build (WP_TRAINING=collect): the compiler has added a counter to every branch, and this writes them to
// the SD card every 20 seconds, all in one file. tools/training.py turns that into the files a normal build is compiled
// with (WP_TRAINING=use), so that the compiler knows which code of the game runs and which hardly ever does.
#include <switch.h>

extern "C" { // The header leaves this to C++ programs.
#include <gcov.h>
}

#include <cstdio>
#include <cstdlib>
#include <filesystem>
#include <string>
#include <system_error>
#include <thread>
#include <vector>

#include "wp/log.h"
#include "wp/switch_training.h"

extern "C" {
extern const gcov_info* const __start_wp_gcov_info[] __attribute__((visibility("hidden")));
extern const gcov_info* const __stop_wp_gcov_info[] __attribute__((visibility("hidden")));
}

namespace wp::training {

namespace {

using Bytes = std::vector<unsigned char>;

void add(const void* data, unsigned size, void* bytes) {
    const auto* from = static_cast<const unsigned char*>(data);
    static_cast<Bytes*>(bytes)->insert(static_cast<Bytes*>(bytes)->end(), from, from + size);
}

void add_name(const char* name, void* bytes) {
    __gcov_filename_to_gcfn(name, add, bytes);
}

void* allocate(unsigned size, void*) {
    return std::malloc(size);
}

void write_counters() {
    const std::string path = WP_TRAINING_FILE;
    const std::string part = path + ".part";
    std::error_code ignored;
    std::filesystem::create_directories(std::filesystem::path(path).parent_path(), ignored);
    std::FILE* file = std::fopen(part.c_str(), "wb");
    if (!file) {
        log::write("training", "cannot write %s", part.c_str());
        return;
    }
    size_t total = 0;
    bool complete = true;
    Bytes bytes;
    for (const gcov_info* const* info = __start_wp_gcov_info; info != __stop_wp_gcov_info; info++) {
        bytes.clear();
        __gcov_info_to_gcda(*info, add_name, add, allocate, &bytes);
        complete = std::fwrite(bytes.data(), 1, bytes.size(), file) == bytes.size() && complete;
        total += bytes.size();
        svcSleepThread(1'000'000);
    }
    complete = std::fclose(file) == 0 && complete;
    if (complete) {
        std::remove(path.c_str());
        complete = std::rename(part.c_str(), path.c_str()) == 0;
    }
    log::write("training", "%zu KB of counters %s", total / 1024, complete ? "written" : "could not be written");
}

}

void start() {
    std::thread([] {
        while (true) {
            svcSleepThread(20'000'000'000);
            write_counters();
        }
    }).detach();
}

}
