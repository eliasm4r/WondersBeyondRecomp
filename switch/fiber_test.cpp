#include <switch.h>

#include <cstdio>

#include "wp/fiber.h"

namespace {

struct Test {
    wp::fiber::Handle parent;
    wp::fiber::Handle child;
    int stage = 0;
    bool passed = true;
};

void run_child(void* parameter) {
    auto& test = *static_cast<Test*>(parameter);
    volatile int stack_value = 12345;
    test.passed &= wp::fiber::current() == test.child;
    test.stage = 1;
    wp::fiber::switch_to(test.parent);
    test.passed &= wp::fiber::current() == test.child && stack_value == 12345 && test.stage == 2;
    test.stage = 3;
    wp::fiber::switch_to(test.parent);
    // The fiber entry point must never return.
    for (;;) {}
}

bool run_test() {
    Test test{};
    test.parent = wp::fiber::adopt_current_thread();
    test.child = wp::fiber::create(64 * 1024, run_child, &test);
    if (!test.parent || !test.child) {
        return false;
    }
    test.passed &= wp::fiber::current() == test.parent;
    wp::fiber::switch_to(test.child);
    test.passed &= wp::fiber::current() == test.parent && test.stage == 1;
    test.stage = 2;
    wp::fiber::switch_to(test.child);
    test.passed &= wp::fiber::current() == test.parent && test.stage == 3;
    wp::fiber::destroy(test.child);
    // The adopted handle is still current; keep it alive until the process exits.
    return test.passed;
}

} // namespace

int main() {
    consoleInit(nullptr);
    std::printf("WondersBeyondRecomp ARM64 fiber diagnostic\n\n");
    std::printf("Result: %s\n\n", run_test() ? "PASS" : "FAIL");
    std::printf("Press + to exit.\n");
    PadState pad;
    padConfigureInput(1, HidNpadStyleSet_NpadStandard);
    padInitializeDefault(&pad);
    while (appletMainLoop()) {
        padUpdate(&pad);
        if (padGetButtonsDown(&pad) & HidNpadButton_Plus) {
            break;
        }
        consoleUpdate(nullptr);
    }
    consoleExit(nullptr);
    return 0;
}
