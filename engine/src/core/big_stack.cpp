#include "wp/big_stack.h"
#include "wp/switch_diagnostics.h"

#ifdef _WIN32
#include <windows.h>
#else
#include <pthread.h>
#ifdef __SWITCH__
#include <cstdio>
#include <cstdlib>
#endif
#endif

namespace wp {

namespace {

#ifdef _WIN32
DWORD WINAPI run(LPVOID parameter) {
    (*static_cast<const std::function<void()>*>(parameter))();
    return 0;
}
#else
void* run(void* parameter) {
    (*static_cast<const std::function<void()>*>(parameter))();
    return nullptr;
}
#endif

}

void run_with_stack(size_t stack_size, const std::function<void()>& work) {
#ifdef _WIN32
    HANDLE thread = CreateThread(nullptr, stack_size, run, const_cast<std::function<void()>*>(&work), STACK_SIZE_PARAM_IS_A_RESERVATION, nullptr);
    WaitForSingleObject(thread, INFINITE);
    CloseHandle(thread);
#else
    pthread_attr_t attributes;
    pthread_attr_init(&attributes);
    int stack_result = pthread_attr_setstacksize(&attributes, stack_size);
    WP_SWITCH_MARK("thread: pthread_attr_setstacksize(%llu) = %d", static_cast<unsigned long long>(stack_size), stack_result);
    (void)stack_result;
    pthread_t thread;
    pthread_create(&thread, &attributes, run, const_cast<std::function<void()>*>(&work));
    pthread_attr_destroy(&attributes);
    pthread_join(thread, nullptr);
#endif
}

void start_with_stack(size_t stack_size, std::function<void()> work) {
    auto* owned = new std::function<void()>(std::move(work));
#ifdef _WIN32
    CloseHandle(CreateThread(nullptr, stack_size, run, owned, STACK_SIZE_PARAM_IS_A_RESERVATION, nullptr));
#else
    pthread_attr_t attributes;
    pthread_attr_init(&attributes);
    int stack_result = pthread_attr_setstacksize(&attributes, stack_size);
    WP_SWITCH_MARK("game thread: pthread_attr_setstacksize(%llu) = %d", static_cast<unsigned long long>(stack_size), stack_result);
    (void)stack_result;
#ifndef __SWITCH__
    pthread_attr_setdetachstate(&attributes, PTHREAD_CREATE_DETACHED);
#endif
    pthread_t thread;
    int result = pthread_create(&thread, &attributes, run, owned);
    pthread_attr_destroy(&attributes);
#ifdef __SWITCH__
    if (result != 0) {
        WP_SWITCH_MARK("game thread: pthread_create FAILED %d", result);
        std::fprintf(stderr, "cannot start game thread: pthread error %d\n", result);
        delete owned;
        std::abort();
    }
    result = pthread_detach(thread);
    if (result != 0) {
        WP_SWITCH_MARK("game thread: pthread_detach FAILED %d", result);
        std::abort();
    }
    WP_SWITCH_MARK("game thread: pthread_create succeeded");
#else
    (void)result;
#endif
#endif
}

}
