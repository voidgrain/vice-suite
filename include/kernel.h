#pragma once
#include <stdint.h>
#include <stddef.h>

#ifdef __cplusplus
extern "C" {
#endif

#define SCE_KERNEL_VQ_FIND_NEXT 1

#define SCE_KERNEL_PROT_CPU_READ  0x1
#define SCE_KERNEL_PROT_CPU_WRITE 0x2
#define SCE_KERNEL_PROT_CPU_EXEC  0x4
#define SCE_KERNEL_PROT_CPU_RW    (SCE_KERNEL_PROT_CPU_READ | SCE_KERNEL_PROT_CPU_WRITE)

#define SCE_KERNEL_O_RDONLY 0x0000
#define SCE_KERNEL_O_WRONLY 0x0001
#define SCE_KERNEL_O_RDWR   0x0002
#define SCE_KERNEL_O_APPEND 0x0008
#define SCE_KERNEL_O_CREAT  0x0200
#define SCE_KERNEL_O_TRUNC  0x0400

#define SCE_KERNEL_CLOCK_MONOTONIC 4

struct SceKernelVirtualQueryInfo {
    void* start;
    void* end;
    uint64_t offset;
    int32_t protection;
    int32_t memoryType;
    uint8_t isDirectMemory : 1;
    uint8_t isPooled : 1;
    uint8_t isVirtualMapped : 1;
    uint8_t isMapped : 1;
    uint8_t isCommitted : 1;
    uint8_t flagsPad : 3;
    char name[32];
    uint8_t pad[7];
};
static_assert(sizeof(SceKernelVirtualQueryInfo) == 0x48, "SceKernelVirtualQueryInfo size");

struct SceKernelTimespec {
    int64_t tv_sec;
    int64_t tv_nsec;
};

typedef void* ScePthread;
typedef void* ScePthreadAttr;
typedef void* ScePthreadMutex;
typedef void* ScePthreadMutexattr;

int sceKernelVirtualQuery(const void* addr, int flags, SceKernelVirtualQueryInfo* info, size_t infoSize);
int sceKernelMprotect(const void* addr, size_t len, int prot);
int sceKernelOpen(const char* path, int flags, int mode);
int64_t sceKernelRead(int fd, void* buf, size_t nbytes);
int64_t sceKernelWrite(int fd, const void* buf, size_t nbytes);
int sceKernelClose(int fd);
int sceKernelMkdir(const char* path, int mode);
int sceKernelSleep(unsigned int seconds);
int sceKernelUsleep(unsigned int microseconds);
uint64_t sceKernelGetProcessTime(void);
int sceKernelClockGettime(int clockId, SceKernelTimespec* tp);

int scePthreadAttrInit(ScePthreadAttr* attr);
int scePthreadAttrSetstacksize(ScePthreadAttr* attr, size_t stacksize);
int scePthreadAttrDestroy(ScePthreadAttr* attr);
int scePthreadCreate(ScePthread* thread, const ScePthreadAttr* attr, void* (*entry)(void*), void* arg, const char* name);
int scePthreadDetach(ScePthread thread);
int scePthreadMutexInit(ScePthreadMutex* mutex, const ScePthreadMutexattr* attr, const char* name);
int scePthreadMutexLock(ScePthreadMutex* mutex);
int scePthreadMutexUnlock(ScePthreadMutex* mutex);

int sceKernelGetModuleList(int32_t* list, size_t maxCount, size_t* actualCount);
int sceKernelDlsym(int32_t handle, const char* symbol, void** addr);

#ifdef __cplusplus
}
#endif
