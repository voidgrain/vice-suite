#pragma once
#include <stdint.h>
#include <stddef.h>

namespace Loader {

constexpr uint32_t CMD_PROC_LIST    = 0xBDAA0001u;
constexpr uint32_t CMD_PROC_READ    = 0xBDAA0002u;
constexpr uint32_t CMD_PROC_WRITE   = 0xBDAA0003u;
constexpr uint32_t CMD_PROC_MAPS    = 0xBDAA0004u;
constexpr uint32_t CMD_PROC_PROTECT = 0xBDAA0008u;
constexpr uint32_t CMD_PROC_ALLOC   = 0xBDAA000Bu;
constexpr uint32_t CMD_SUCCESS      = 0x80000000u;

struct ProcMapsInfo {
    uint64_t ebootStart;
    uint64_t ebootEnd;
    uint64_t lkBase;
    uint64_t lkEnd;
};

struct LibkernelSyscalls {
    uint64_t dlsym;
    uint64_t modList;
    uint64_t mmap;
    uint64_t clockGettime;
};

int  ConnectPs5Debug();
bool SendAll(int sock, const void* buf, size_t len);
bool RecvAll(int sock, void* buf, size_t len);
bool DbgCmd(int sock, uint32_t cmd, const void* payload, uint32_t plen);
bool DbgReadMem(int sock, int32_t pid, uint64_t addr, void* out, uint32_t len);
bool DbgWriteMem(int sock, int32_t pid, uint64_t addr, const void* data, uint32_t len);
bool QueryProcMaps(int sock, int32_t pid, ProcMapsInfo* out);
bool ResolveLibkernelSyscalls(int sock, int32_t pid, uint64_t lkBase, uint64_t lkEnd,
                              LibkernelSyscalls* out);

} // namespace Loader
