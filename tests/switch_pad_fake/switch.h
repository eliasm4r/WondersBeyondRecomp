#pragma once
// The part of libnx's pad API that gamepad_switch.cpp uses, driven by the test. Values are those of libnx 4.
#include <cstdint>
#include <cstring>

typedef uint8_t u8;
typedef uint32_t u32;
typedef uint64_t u64;
typedef int32_t s32;
typedef u32 Result;
#define JOYSTICK_MAX (0x7FFF)
#define FAKE_BIT(n) (1ull << (n))
enum HidNpadButton : u64 {
    HidNpadButton_A = FAKE_BIT(0), HidNpadButton_B = FAKE_BIT(1), HidNpadButton_X = FAKE_BIT(2), HidNpadButton_Y = FAKE_BIT(3),
    HidNpadButton_StickL = FAKE_BIT(4), HidNpadButton_StickR = FAKE_BIT(5), HidNpadButton_L = FAKE_BIT(6), HidNpadButton_R = FAKE_BIT(7),
    HidNpadButton_ZL = FAKE_BIT(8), HidNpadButton_ZR = FAKE_BIT(9), HidNpadButton_Plus = FAKE_BIT(10), HidNpadButton_Minus = FAKE_BIT(11),
    HidNpadButton_Left = FAKE_BIT(12), HidNpadButton_Up = FAKE_BIT(13), HidNpadButton_Right = FAKE_BIT(14), HidNpadButton_Down = FAKE_BIT(15),
    HidNpadButton_LeftSL = FAKE_BIT(24), HidNpadButton_LeftSR = FAKE_BIT(25), HidNpadButton_RightSL = FAKE_BIT(26), HidNpadButton_RightSR = FAKE_BIT(27),
};
enum { HidNpadStyleTag_NpadFullKey = 1, HidNpadStyleTag_NpadHandheld = 2, HidNpadStyleTag_NpadJoyDual = 4, HidNpadStyleTag_NpadJoyLeft = 8,
       HidNpadStyleTag_NpadJoyRight = 16, HidNpadStyleSet_NpadStandard = 31 };
enum { HidNpadIdType_No1 = 0, HidNpadIdType_No2 = 1, HidNpadIdType_No3 = 2, HidNpadIdType_No4 = 3, HidNpadIdType_Handheld = 0x20 };
enum HidNpadJoyHoldType { HidNpadJoyHoldType_Vertical = 0, HidNpadJoyHoldType_Horizontal = 1 };
struct HidAnalogStickState { s32 x; s32 y; };
struct FakePad { u32 style; u64 buttons; HidAnalogStickState sticks[2]; };
extern FakePad g_fake[4];
struct PadState { int first; u32 style; u64 buttons; HidAnalogStickState sticks[2]; };
inline void padConfigureInput(u32, u32) {}
inline Result hidSetNpadJoyHoldType(HidNpadJoyHoldType) { return 0; }
inline void fakeInitialize(PadState* pad, int first, int = 0) { *pad = PadState{}; pad->first = first; }
#define padInitialize(pad, ...) fakeInitialize(pad, __VA_ARGS__)
inline void padUpdate(PadState* pad) {
    const FakePad& from = g_fake[pad->first];
    pad->style = from.style; pad->buttons = from.buttons; pad->sticks[0] = from.sticks[0]; pad->sticks[1] = from.sticks[1];
}
inline bool padIsConnected(const PadState* pad) { return pad->style != 0; }
inline u32 padGetStyleSet(const PadState* pad) { return pad->style; }
inline u64 padGetButtons(const PadState* pad) { return pad->buttons; }
inline HidAnalogStickState padGetStickPos(const PadState* pad, unsigned i) { return pad->sticks[i]; }
