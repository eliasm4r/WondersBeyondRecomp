#include <switch.h>
#include <pthread.h>
#include <cerrno>
#include <cstdlib>

// This adapter targets the devkitPro libnx/newlib ABI: pthread_t is the
// Thread* allocated by libnx's __syscall_thread_create, and pthread_join
// waits for it and frees both its mapped stack and its Thread object.
// libounce on Switch 2 has the same Thread structure and the same create and
// join functions. Neither library provides newlib's optional __syscall_thread_detach hook.
// A single joinable, process-lifetime reaper periodically collects finished
// detached threads; it never waits behind a still-running thread.
namespace {
struct Entry {
    pthread_t thread;
    Entry* next;
};

Mutex lock = 0;
CondVar changed = 0;
Entry* entries = nullptr;
bool reaper_started = false;

void* reap(void*) {
    for (;;) {
        mutexLock(&lock);
        Entry** cursor = &entries;
        Entry* finished = nullptr;
        while (*cursor) {
            Entry* entry = *cursor;
            Thread* thread = reinterpret_cast<Thread*>(entry->thread);
            if (R_SUCCEEDED(svcWaitSynchronizationSingle(thread->handle, 0))) {
                *cursor = entry->next;
                entry->next = finished;
                finished = entry;
            } else {
                cursor = &entry->next;
            }
        }
        if (!finished) {
            if (entries) {
                condvarWaitTimeout(&changed, &lock, 100000000ULL);
            } else {
                condvarWait(&changed, &lock);
            }
        }
        mutexUnlock(&lock);
        while (finished) {
            Entry* entry = finished;
            finished = entry->next;
            pthread_join(entry->thread, nullptr);
            std::free(entry);
        }
    }
}
} // namespace

extern "C" int __syscall_thread_detach(pthread_t thread) {
    if (!thread || reinterpret_cast<Thread*>(thread) == reinterpret_cast<Thread*>(-1)) return ESRCH;
    Entry* entry = static_cast<Entry*>(std::malloc(sizeof(Entry)));
    if (!entry) return ENOMEM;
    entry->thread = thread;

    mutexLock(&lock);
    for (Entry* item = entries; item; item = item->next) {
        if (item->thread == thread) {
            mutexUnlock(&lock);
            std::free(entry);
            return EINVAL;
        }
    }
    if (!reaper_started) {
        pthread_t reaper;
        int result = pthread_create(&reaper, nullptr, reap, nullptr);
        if (result != 0) {
            mutexUnlock(&lock);
            std::free(entry);
            return result;
        }
        reaper_started = true;
    }
    entry->next = entries;
    entries = entry;
    condvarWakeOne(&changed);
    mutexUnlock(&lock);
    return 0;
}
