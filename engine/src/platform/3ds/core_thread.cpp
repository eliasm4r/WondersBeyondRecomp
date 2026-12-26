#include <3ds.h>

#include "wp/hle_audio.h"

namespace wp {

namespace {

constexpr uint32_t kSoundJobs = 4;

struct SoundJob {
    void (*run)(const uint32_t*) = nullptr;
    uint32_t values[5] = {};
};

SoundJob g_sound_jobs[kSoundJobs];
uint32_t g_sound_added = 0;
uint32_t g_sound_done = 0;
LightEvent g_sound_added_event;
LightEvent g_sound_done_event;

void sound_worker(void*) {
    while (true) {
        while (__atomic_load_n(&g_sound_added, __ATOMIC_ACQUIRE) == g_sound_done) {
            LightEvent_Wait(&g_sound_added_event);
        }
        const SoundJob& job = g_sound_jobs[g_sound_done % kSoundJobs];
        job.run(job.values);
        __atomic_store_n(&g_sound_done, g_sound_done + 1, __ATOMIC_RELEASE);
        LightEvent_Signal(&g_sound_done_event);
    }
}

bool start_sound_worker() {
    bool new3ds = false;
    APT_CheckNew3DS(&new3ds);
    if (!new3ds) {
        return false;
    }
    LightEvent_Init(&g_sound_added_event, RESET_ONESHOT);
    LightEvent_Init(&g_sound_done_event, RESET_ONESHOT);
    return threadCreate(sound_worker, nullptr, 32768, 0x2E, 2, true) != nullptr;
}

}

namespace hle_audio {

void finish_beside() {
    while (__atomic_load_n(&g_sound_done, __ATOMIC_ACQUIRE) != g_sound_added) {
        LightEvent_Wait(&g_sound_done_event);
    }
}

void run_beside(void (*run)(const uint32_t*), const uint32_t values[5]) {
    static const bool started = start_sound_worker();
    if (!started) {
        run(values);
        return;
    }
    if (g_sound_added - __atomic_load_n(&g_sound_done, __ATOMIC_ACQUIRE) == kSoundJobs) {
        finish_beside();
    }
    SoundJob& job = g_sound_jobs[g_sound_added % kSoundJobs];
    job.run = run;
    for (uint32_t i = 0; i < 5; i++) {
        job.values[i] = values[i];
    }
    __atomic_store_n(&g_sound_added, g_sound_added + 1, __ATOMIC_RELEASE);
    LightEvent_Signal(&g_sound_added_event);
}

}

bool start_on_second_core(void (*entry)()) {
    bool new3ds = false;
    APT_CheckNew3DS(&new3ds);
    if (!new3ds) {
        return false;
    }
    Thread thread = threadCreate([](void* argument) { reinterpret_cast<void (*)()>(argument)(); }, reinterpret_cast<void*>(entry), 1u << 20, 0x2F, 2, true);
    return thread != nullptr;
}

void put_ahead_of_game() {
    svcSetThreadPriority(CUR_THREAD_HANDLE, 0x2F);
}

}
