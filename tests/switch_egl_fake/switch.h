#pragma once
#include <cstdint>
using u32 = uint32_t;
using Result = uint32_t;
struct NWindow {};
#define R_SUCCEEDED(rc) ((rc) == 0)
NWindow* nwindowGetDefault();
Result nwindowGetDimensions(NWindow*, u32*, u32*);
