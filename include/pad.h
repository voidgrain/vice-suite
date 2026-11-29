#pragma once
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

#define SCE_PAD_BUTTON_L3     0x00000002u
#define SCE_PAD_BUTTON_R3     0x00000004u
#define SCE_PAD_BUTTON_OPTIONS 0x00000008u
#define SCE_PAD_BUTTON_UP     0x00000010u
#define SCE_PAD_BUTTON_RIGHT  0x00000020u
#define SCE_PAD_BUTTON_DOWN   0x00000040u
#define SCE_PAD_BUTTON_LEFT   0x00000080u
#define SCE_PAD_BUTTON_L2     0x00000100u
#define SCE_PAD_BUTTON_R2     0x00000200u
#define SCE_PAD_BUTTON_L1     0x00000400u
#define SCE_PAD_BUTTON_R1     0x00000800u
#define SCE_PAD_BUTTON_TRIANGLE 0x00001000u
#define SCE_PAD_BUTTON_CIRCLE 0x00002000u
#define SCE_PAD_BUTTON_CROSS  0x00004000u
#define SCE_PAD_BUTTON_SQUARE 0x00008000u

struct ScePadData {
    uint32_t buttons;
    uint8_t lx, ly;
    uint8_t rx, ry;
    uint8_t l2, r2;
    uint8_t pad0[0x42];
    uint8_t connected;
    uint8_t pad1[0x13];
};

#ifdef __cplusplus
}
#endif
