// Host-side model of the libnx ABI; this does not replace a hardware test.
#include <switch.h>
#include <pthread.h>
#include <atomic>
#include <cassert>
#include <chrono>
#include <thread>

static std::atomic<int> joined{0};
static int test_create(pthread_t* out, const pthread_attr_t*, void* (*entry)(void*), void* arg) {
    *out = 1;
    std::thread([entry, arg] { entry(arg); }).detach();
    return 0;
}
static int test_join(pthread_t id, void**) {
    delete reinterpret_cast<Thread*>(id);
    ++joined;
    return 0;
}
#define pthread_create test_create
#define pthread_join test_join
#include "../engine/src/platform/switch_thread_detach.cpp"
#undef pthread_create
#undef pthread_join

static void wait_for(int target) {
    auto deadline = std::chrono::steady_clock::now() + std::chrono::seconds(3);
    while (joined.load() < target && std::chrono::steady_clock::now() < deadline)
        std::this_thread::sleep_for(std::chrono::milliseconds(10));
    assert(joined.load() == target);
}

int main() {
    std::atomic<bool> slow{false}, fast_a{false}, fast_b{false};
    auto a = reinterpret_cast<pthread_t>(new Thread{&slow});
    auto b = reinterpret_cast<pthread_t>(new Thread{&fast_a});
    auto c = reinterpret_cast<pthread_t>(new Thread{&fast_b});
    assert(__syscall_thread_detach(a) == 0);
    assert(__syscall_thread_detach(a) == EINVAL);
    assert(__syscall_thread_detach(b) == 0);
    assert(__syscall_thread_detach(c) == 0);
    fast_a = true;
    fast_b = true;
    wait_for(2); // Neither fast worker may be blocked behind the slow one.
    slow = true;
    wait_for(3);
    assert(__syscall_thread_detach(0) == ESRCH);
    assert(__syscall_thread_detach(static_cast<pthread_t>(-1)) == ESRCH);
    // The reaper is deliberately process-lifetime. Do not run global
    // destructors while its model thread is waiting on the condition variable.
    std::_Exit(0);
}
