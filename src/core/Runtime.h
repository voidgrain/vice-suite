#pragma once
#include <stdint.h>
#include <stddef.h>

struct HostApi {
    uint64_t magic; // 0x4D454E55484F5354 ("MENUHOST")
    int (*sceKernelGetModuleList)(int32_t* list, size_t maxCount, size_t* actualCount);
    int (*sceKernelDlsym)(int32_t handle, const char* symbol, void** addr);
    uint64_t origPadReadState;
    uint64_t padGotSlot;
    uint64_t libkernelBase;
    uint64_t gamePid;
    uint64_t ebootBase;
    uint64_t sysMmap;
    uint64_t sysClockGettime;
};

static constexpr uint32_t kPatchMailboxMagic = 0x50415432u; // "PAT2"
static constexpr uint32_t kPatchMaxBatch     = 4u;

struct PatchEntry {
    uint32_t op;         // +0x00: 1 = raw write, 2 = verify (want/alt), 3 = cave (zero/want)
    uint32_t len;        // +0x04: 1..112 bytes
    uint64_t addr;       // +0x08
    uint8_t  want[112];  // +0x10
    uint8_t  alt[112];   // +0x80
};
static_assert(sizeof(PatchEntry) == 240, "PatchEntry size");

struct PatchMailbox {
    volatile uint32_t magic;       // +0x00: kPatchMailboxMagic ("PAT2")
    volatile uint32_t daemonAlive; // +0x04: 1 when ViceSuiteAutoLoader daemon is servicing requests
    volatile uint32_t reqSeq;      // +0x08
    volatile uint32_t ackSeq;      // +0x0C
    volatile uint32_t result;      // +0x10: 1 = ok, 2 = byte conflict, 0 = io fail
    volatile uint32_t count;       // +0x14: 1..kPatchMaxBatch
    PatchEntry entries[kPatchMaxBatch]; // +0x18
};
static_assert(sizeof(PatchMailbox) == 984, "PatchMailbox size");

extern "C" HostApi g_hostApi;
extern "C" PatchMailbox g_patchMailbox;

namespace Runtime {
    bool Init();
    void LogSummary();
    void SetEbootRange(uint64_t base, uint64_t end);
    uint64_t EbootBase();
    uint64_t EbootEnd();
    void* AllocAnon(size_t len);
    bool PatchRemoteMem(uint64_t addr, const void* data, size_t len);
    void SetWaitPump(void (*pumpFn)());
    int PatchMailboxBatch(const PatchEntry* entries, uint32_t count);
    int PatchMailboxOp(uint32_t op, uint64_t addr, const void* want, const void* alt, size_t len);
}
