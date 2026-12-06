#include <3ds.h>

namespace wp {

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
