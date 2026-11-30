#pragma once
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

struct SceVideoOutBuffers {
    void* data;
    void* metadata;
    void* reserved[2];
};
static_assert(sizeof(SceVideoOutBuffers) == 0x20, "SceVideoOutBuffers size");

struct SceVideoOutBufferAttribute2 {
    uint32_t option;
    int32_t tilingMode;
    uint32_t aspectRatio;
    uint32_t width;
    uint32_t height;
    uint32_t pitchInPixel;
    uint8_t pad0[8];
    uint64_t pixelFormat;
    uint8_t pad1[0x30];
};

struct SceVideoOutFlipStatus {
    uint64_t count;
    uint64_t processTime;
    uint64_t tsc;
    int64_t flipArg;
    uint64_t submitTsc;
    uint64_t reserved0;
    int32_t gcQueueNum;
    int32_t flipPendingNum;
    int32_t currentBuffer;
    uint32_t reserved1;
    uint8_t pad[0x80];
};
static_assert(sizeof(SceVideoOutFlipStatus) >= 0x80, "SceVideoOutFlipStatus extended size");

int32_t sceVideoOutGetFlipStatus(int32_t handle, SceVideoOutFlipStatus* status);

#ifdef __cplusplus
}
#endif
