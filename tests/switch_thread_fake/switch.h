#pragma once
#include <atomic>
#include <chrono>
#include <condition_variable>
#include <cstdint>
#include <mutex>

struct Mutex {
    Mutex(int) {}
    std::mutex value;
};
struct CondVar {
    CondVar(int) {}
    std::condition_variable value;
};
struct Thread {
    std::atomic<bool>* handle;
};
inline void mutexLock(Mutex* m) { m->value.lock(); }
inline void mutexUnlock(Mutex* m) { m->value.unlock(); }
inline void condvarWakeOne(CondVar* c) { c->value.notify_one(); }
inline void condvarWait(CondVar* c, Mutex* m) {
    std::unique_lock<std::mutex> lock(m->value, std::adopt_lock);
    c->value.wait(lock);
    lock.release();
}
inline void condvarWaitTimeout(CondVar* c, Mutex* m, uint64_t ns) {
    std::unique_lock<std::mutex> lock(m->value, std::adopt_lock);
    c->value.wait_for(lock, std::chrono::nanoseconds(ns));
    lock.release();
}
inline int svcWaitSynchronizationSingle(std::atomic<bool>* h, uint64_t) {
    return h->load() ? 0 : 1;
}
#define R_SUCCEEDED(result) ((result) == 0)
