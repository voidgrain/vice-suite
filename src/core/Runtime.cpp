#include "Runtime.h"
#include "Log.h"
#include "game/Offsets.h"
#include <kernel.h>
#include <video_out.h>
#include <np/np_common.h>
#include <user_service/user_service_api.h>
#include <stdio.h>
#include <string.h>
#include <stdarg.h>

extern "C" {
HostApi g_hostApi = { 0x4D454E55484F5354ull, nullptr, nullptr, 0, 0, 0, 0, 0, 0, 0 };
PatchMailbox g_patchMailbox = { kPatchMailboxMagic, 0u, 0u, 0u, 0u, 0u, {} };
uint64_t __stack_chk_guard = 0x595e9fbd94fda766ull;
void __stack_chk_fail(void) { for (;;) {} }
}

namespace {
    int32_t s_modules[256];
    size_t s_moduleCount = 0;
    uint64_t s_ebootBase = 0;
    uint64_t s_ebootEnd = 0;

    inline bool IsExternalImport(uint64_t v, uint64_t eboot, uint64_t ebootEnd) {
        if (v < 0x100000ull) return false;
        if (eboot && v >= eboot && v < ebootEnd) return false;
        return true;
    }

    inline void* ReadGotImport(uint64_t rva) {
        if (!s_ebootBase) return nullptr;
        uint64_t end = s_ebootEnd ? s_ebootEnd : (s_ebootBase + Offsets::ImageSize);
        if (s_ebootBase + rva + 8u > end) return nullptr;
        uint64_t v = *(const volatile uint64_t*)(s_ebootBase + rva);
        return IsExternalImport(v, s_ebootBase, end) ? (void*)v : nullptr;
    }

    void* Resolve(const char* name) {
        if (!g_hostApi.sceKernelDlsym) return nullptr;
        void* addr = nullptr;
        const int32_t fixed[4] = { 0x2001, 0x1, 0x2000, 0x2 };
        for (int k = 0; k < 4; k++) {
            if (g_hostApi.sceKernelDlsym(fixed[k], name, &addr) == 0 && addr) {
                return addr;
            }
        }
        for (size_t i = 0; i < s_moduleCount; i++) {
            if (g_hostApi.sceKernelDlsym(s_modules[i], name, &addr) == 0 && addr) {
                return addr;
            }
        }
        return nullptr;
    }

    void* (*p_mmap)(void*, size_t, int, int, int, int64_t) = nullptr;
    int (*p_sceKernelMapFlexibleMemory)(void**, size_t, int, int) = nullptr;
    int (*p_sceKernelMapNamedFlexibleMemory)(void**, size_t, int, int, const char*) = nullptr;

    int (*p_sceKernelVirtualQuery)(const void*, int, SceKernelVirtualQueryInfo*, size_t) = nullptr;
    int (*p_sceKernelMprotect)(const void*, size_t, int) = nullptr;
    int (*p_sceKernelOpen)(const char*, int, int) = nullptr;
    int64_t (*p_sceKernelRead)(int, void*, size_t) = nullptr;
    int64_t (*p_sceKernelWrite)(int, const void*, size_t) = nullptr;
    int (*p_sceKernelClose)(int) = nullptr;
    int (*p_sceKernelMkdir)(const char*, int) = nullptr;
    int (*p_sceKernelSleep)(unsigned int) = nullptr;
    int (*p_sceKernelUsleep)(unsigned int) = nullptr;
    uint64_t (*p_sceKernelGetProcessTime)(void) = nullptr;
    int (*p_sceKernelClockGettime)(int, SceKernelTimespec*) = nullptr;
    int (*p_scePthreadAttrInit)(ScePthreadAttr*) = nullptr;
    int (*p_scePthreadAttrSetstacksize)(ScePthreadAttr*, size_t) = nullptr;
    int (*p_scePthreadAttrDestroy)(ScePthreadAttr*) = nullptr;
    int (*p_scePthreadCreate)(ScePthread*, const ScePthreadAttr*, void* (*)(void*), void*, const char*) = nullptr;
    int (*p_scePthreadDetach)(ScePthread) = nullptr;
    int (*p_scePthreadMutexInit)(ScePthreadMutex*, const ScePthreadMutexattr*, const char*) = nullptr;
    int (*p_scePthreadMutexLock)(ScePthreadMutex*) = nullptr;
    int (*p_scePthreadMutexUnlock)(ScePthreadMutex*) = nullptr;
    int32_t (*p_sceVideoOutGetFlipStatus)(int32_t, SceVideoOutFlipStatus*) = nullptr;
    int (*p_sceUserServiceGetInitialUser)(SceUserServiceUserId*) = nullptr;
    int (*p_sceNpGetState)(SceUserServiceUserId, SceNpState*) = nullptr;
    int (*p_sceNpGetNpReachabilityState)(SceUserServiceUserId, SceNpReachabilityState*) = nullptr;
    int (*p_vsnprintf)(char*, size_t, const char*, va_list) = nullptr;
    int (*p_printf)(const char*, ...) = nullptr;
    int (*p_socket)(int, int, int) = nullptr;
    int (*p_connect)(int, const void*, uint32_t) = nullptr;
    int64_t (*p_send)(int, const void*, size_t, int) = nullptr;
    int64_t (*p_recv)(int, void*, size_t, int) = nullptr;
    int (*p_sockClose)(int) = nullptr;
    void (*p_waitPump)() = nullptr;

    struct SockAddrIn {
        uint8_t sin_len;
        uint8_t sin_family;
        uint16_t sin_port;
        uint32_t sin_addr;
        char sin_zero[8];
    };

    bool SockSendAll(int sock, const void* buf, size_t len) {
        const uint8_t* p = (const uint8_t*)buf;
        size_t off = 0;
        while (off < len) {
            int64_t n = p_send(sock, p + off, len - off, 0x20000 /*MSG_NOSIGNAL*/);
            if (n <= 0) return false;
            off += (size_t)n;
        }
        return true;
    }

    bool SockRecvAll(int sock, void* buf, size_t len) {
        uint8_t* p = (uint8_t*)buf;
        size_t off = 0;
        while (off < len) {
            int64_t n = p_recv(sock, p + off, len - off, 0);
            if (n <= 0) return false;
            off += (size_t)n;
        }
        return true;
    }

    int MiniVsnprintf(char* buf, size_t size, const char* fmt, va_list ap) {
        if (!buf || !size) return 0;
        size_t pos = 0;
        auto put = [&](char c) {
            if (pos + 1 < size) buf[pos] = c;
            pos++;
        };
        auto putStr = [&](const char* s) {
            if (!s) s = "(null)";
            while (*s) put(*s++);
        };
        auto putUInt = [&](uint64_t v, int base, int width, char pad, bool upper) {
            char tmp[32];
            const char* digits = upper ? "0123456789ABCDEF" : "0123456789abcdef";
            int len = 0;
            do {
                tmp[len++] = digits[v % (uint64_t)base];
                v /= (uint64_t)base;
            } while (v);
            while (len < width) tmp[len++] = pad;
            while (len--) put(tmp[len]);
        };
        for (; *fmt; fmt++) {
            if (*fmt != '%') { put(*fmt); continue; }
            fmt++;
            char pad = ' ';
            if (*fmt == '0') { pad = '0'; fmt++; }
            int width = 0;
            while (*fmt >= '0' && *fmt <= '9') { width = width * 10 + (*fmt - '0'); fmt++; }
            int lcount = 0;
            if (*fmt == 'z' || *fmt == 't') { lcount = 2; fmt++; }
            else { while (*fmt == 'l') { lcount++; fmt++; } }
            switch (*fmt) {
            case 's': putStr(va_arg(ap, const char*)); break;
            case 'c': put((char)va_arg(ap, int)); break;
            case 'd': case 'i': {
                int64_t v = (lcount >= 2) ? va_arg(ap, long long) : (lcount == 1 ? va_arg(ap, long) : va_arg(ap, int));
                if (v < 0) { put('-'); v = -v; if (width > 0) width--; }
                putUInt((uint64_t)v, 10, width, pad, false);
                break;
            }
            case 'u': {
                uint64_t v = (lcount >= 2) ? va_arg(ap, unsigned long long) : (lcount == 1 ? va_arg(ap, unsigned long) : va_arg(ap, unsigned int));
                putUInt(v, 10, width, pad, false);
                break;
            }
            case 'x': case 'X': {
                uint64_t v = (lcount >= 2) ? va_arg(ap, unsigned long long) : (lcount == 1 ? va_arg(ap, unsigned long) : va_arg(ap, unsigned int));
                putUInt(v, 16, width, pad, *fmt == 'X');
                break;
            }
            case 'p': {
                uint64_t v = (uint64_t)va_arg(ap, void*);
                put('0'); put('x');
                putUInt(v, 16, width, pad, false);
                break;
            }
            case '%': put('%'); break;
            default: put('%'); put(*fmt); break;
            }
        }
        buf[pos < size ? pos : size - 1] = 0;
        return (int)pos;
    }
}

bool Runtime::Init() {
    uint64_t eboot = g_hostApi.ebootBase;
    if (!eboot && g_hostApi.padGotSlot > Offsets::GOT_scePadReadState) {
        eboot = g_hostApi.padGotSlot - Offsets::GOT_scePadReadState;
    }
    s_ebootBase = eboot;
    s_ebootEnd = eboot ? (eboot + Offsets::ImageSize) : 0;

    // 1. Firmware-agnostic imports straight from eboot.bin's resolved GOT
    if (eboot) {
        #define GOT(fn, rva) p_##fn = (decltype(p_##fn))ReadGotImport(rva)
        GOT(sceKernelOpen,              Offsets::GOT_sceKernelOpen);
        GOT(sceKernelRead,              Offsets::GOT_sceKernelRead);
        GOT(sceKernelWrite,             Offsets::GOT_sceKernelWrite);
        GOT(sceKernelClose,             Offsets::GOT_sceKernelClose);
        GOT(sceKernelMkdir,             Offsets::GOT_sceKernelMkdir);
        GOT(sceKernelMprotect,          Offsets::GOT_sceKernelMprotect);
        GOT(sceKernelUsleep,            Offsets::GOT_sceKernelUsleep);
        GOT(sceKernelVirtualQuery,      Offsets::GOT_sceKernelVirtualQuery);
        GOT(scePthreadAttrInit,         Offsets::GOT_scePthreadAttrInit);
        GOT(scePthreadAttrSetstacksize, Offsets::GOT_scePthreadAttrSetstacksize);
        GOT(scePthreadAttrDestroy,      Offsets::GOT_scePthreadAttrDestroy);
        GOT(scePthreadCreate,           Offsets::GOT_scePthreadCreate);
        GOT(scePthreadMutexInit,        Offsets::GOT_scePthreadMutexInit);
        GOT(scePthreadMutexLock,        Offsets::GOT_scePthreadMutexLock);
        GOT(scePthreadMutexUnlock,      Offsets::GOT_scePthreadMutexUnlock);
        GOT(sceVideoOutGetFlipStatus,   Offsets::GOT_sceVideoOutGetFlipStatus);
        #undef GOT
    }

    // 2. Firmware-agnostic kernel syscall stubs located in libkernel.sprx
    if (g_hostApi.sysMmap) {
        p_mmap = (decltype(p_mmap))g_hostApi.sysMmap;
    }
    if (g_hostApi.sysClockGettime) {
        p_sceKernelClockGettime = (decltype(p_sceKernelClockGettime))g_hostApi.sysClockGettime;
    }

    // 3. Optional dynamic dlsym resolution for non-sandboxed / extra module exports
    if (g_hostApi.sceKernelDlsym) {
        if (g_hostApi.sceKernelGetModuleList) {
            if (g_hostApi.sceKernelGetModuleList(s_modules, 256, &s_moduleCount) == 0) {
                if (s_moduleCount > 256) s_moduleCount = 256;
            } else {
                s_moduleCount = 0;
            }
        }
        #define FILL(fn, sym) do { if (!p_##fn) p_##fn = (decltype(p_##fn))Resolve(sym); } while (0)
        FILL(sceKernelVirtualQuery,           "sceKernelVirtualQuery");
        FILL(sceKernelMprotect,               "sceKernelMprotect");
        FILL(sceKernelOpen,                   "sceKernelOpen");
        FILL(sceKernelRead,                   "sceKernelRead");
        FILL(sceKernelWrite,                  "sceKernelWrite");
        FILL(sceKernelClose,                  "sceKernelClose");
        FILL(sceKernelMkdir,                  "sceKernelMkdir");
        FILL(sceKernelSleep,                  "sceKernelSleep");
        FILL(sceKernelUsleep,                 "sceKernelUsleep");
        FILL(sceKernelGetProcessTime,         "sceKernelGetProcessTime");
        FILL(sceKernelClockGettime,           "sceKernelClockGettime");
        FILL(scePthreadAttrInit,              "scePthreadAttrInit");
        FILL(scePthreadAttrSetstacksize,      "scePthreadAttrSetstacksize");
        FILL(scePthreadAttrDestroy,           "scePthreadAttrDestroy");
        FILL(scePthreadCreate,                "scePthreadCreate");
        FILL(scePthreadDetach,                "scePthreadDetach");
        FILL(scePthreadMutexInit,             "scePthreadMutexInit");
        FILL(scePthreadMutexLock,             "scePthreadMutexLock");
        FILL(scePthreadMutexUnlock,           "scePthreadMutexUnlock");
        FILL(sceKernelMapFlexibleMemory,      "sceKernelMapFlexibleMemory");
        FILL(sceKernelMapNamedFlexibleMemory, "sceKernelMapNamedFlexibleMemory");
        FILL(mmap,                            "mmap");
        FILL(sceVideoOutGetFlipStatus,        "sceVideoOutGetFlipStatus");
        FILL(sceUserServiceGetInitialUser,    "sceUserServiceGetInitialUser");
        FILL(sceNpGetState,                   "sceNpGetState");
        FILL(sceNpGetNpReachabilityState,     "sceNpGetNpReachabilityState");
        FILL(vsnprintf,                       "vsnprintf");
        FILL(printf,                          "printf");
        FILL(socket,                          "socket");
        FILL(connect,                         "connect");
        FILL(send,                            "send");
        FILL(recv,                            "recv");
        FILL(sockClose,                       "close");
        #undef FILL
        if (!p_sockClose) p_sockClose = p_sceKernelClose;
    }

    return p_sceKernelVirtualQuery && p_scePthreadCreate &&
           p_sceKernelUsleep && (p_sceKernelGetProcessTime || p_sceKernelClockGettime);
}

void Runtime::SetEbootRange(uint64_t base, uint64_t end) {
    if (base) s_ebootBase = base;
    if (end > base) s_ebootEnd = end;
}

uint64_t Runtime::EbootBase() { return s_ebootBase; }
uint64_t Runtime::EbootEnd()  { return s_ebootEnd; }

void Runtime::LogSummary() {
    int gotOk = 0;
    const void* gotPtrs[] = {
        (const void*)p_sceKernelOpen, (const void*)p_sceKernelRead,
        (const void*)p_sceKernelWrite, (const void*)p_sceKernelClose,
        (const void*)p_sceKernelMkdir, (const void*)p_sceKernelMprotect,
        (const void*)p_sceKernelUsleep, (const void*)p_sceKernelVirtualQuery,
        (const void*)p_scePthreadAttrInit, (const void*)p_scePthreadAttrSetstacksize,
        (const void*)p_scePthreadAttrDestroy, (const void*)p_scePthreadCreate,
        (const void*)p_scePthreadMutexInit, (const void*)p_scePthreadMutexLock,
        (const void*)p_scePthreadMutexUnlock
    };
    const int gotTotal = (int)(sizeof(gotPtrs) / sizeof(gotPtrs[0]));
    for (int i = 0; i < gotTotal; i++) {
        if (gotPtrs[i]) gotOk++;
    }
    Log("runtime: firmware-agnostic init ok (got=%d/%d, mmap=%d, clock=%d, mods=%zu, dlsym_np=%d)",
        gotOk, gotTotal,
        p_mmap ? 1 : 0,
        (p_sceKernelGetProcessTime || p_sceKernelClockGettime) ? 1 : 0,
        s_moduleCount,
        p_sceNpGetState ? 1 : 0);
}

bool Runtime::PatchRemoteMem(uint64_t addr, const void* data, size_t len) {
    if (!addr || !data || !len || !g_hostApi.gamePid) return false;
    if (!p_socket || !p_connect || !p_send || !p_recv || !p_sockClose) return false;

    int sock = p_socket(2 /*AF_INET*/, 1 /*SOCK_STREAM*/, 0);
    if (sock < 0) return false;

    SockAddrIn sa;
    memset(&sa, 0, sizeof(sa));
    sa.sin_len = sizeof(sa);
    sa.sin_family = 2;
    sa.sin_port = __builtin_bswap16(744);
    sa.sin_addr = 0x0100007Fu; // 127.0.0.1

    if (p_connect(sock, &sa, sizeof(sa)) != 0) {
        p_sockClose(sock);
        return false;
    }

    const uint32_t CMD_PROC_WRITE = 0xBDAA0003u;
    const uint32_t CMD_SUCCESS    = 0x80000000u;
    struct { uint32_t magic; uint32_t cmd; uint32_t plen; int32_t pid; uint64_t addr; uint32_t len; }
        __attribute__((packed)) pkt = {
            0xFFAABBCCu, CMD_PROC_WRITE, 16u, (int32_t)g_hostApi.gamePid, addr, (uint32_t)len
        };
    uint32_t st1 = 0, st2 = 0;

    bool ok = SockSendAll(sock, &pkt, sizeof(pkt)) &&
              SockRecvAll(sock, &st1, sizeof(st1)) && st1 == CMD_SUCCESS &&
              SockSendAll(sock, data, len) &&
              SockRecvAll(sock, &st2, sizeof(st2)) && st2 == CMD_SUCCESS;

    p_sockClose(sock);
    return ok;
}

void Runtime::SetWaitPump(void (*pumpFn)()) {
    p_waitPump = pumpFn;
}

int Runtime::PatchMailboxBatch(const PatchEntry* entries, uint32_t count) {
    if (!g_patchMailbox.daemonAlive || !entries || count == 0 || count > kPatchMaxBatch)
        return 0;
    for (uint32_t i = 0; i < count; i++) {
        if (!entries[i].addr || entries[i].len == 0 || entries[i].len > sizeof(entries[i].want))
            return 0;
        g_patchMailbox.entries[i] = entries[i];
    }
    g_patchMailbox.count = count;
    g_patchMailbox.result = 0;
    __sync_synchronize();
    uint32_t seq = g_patchMailbox.reqSeq + 1u;
    g_patchMailbox.reqSeq = seq;
    __sync_synchronize();

    // Keep Overlay::Poll() pumping every 500us while waiting so the panel NEVER flickers/blinks!
    uint64_t startMs = sceKernelGetProcessTime() / 1000;
    for (;;) {
        __sync_synchronize();
        if (g_patchMailbox.ackSeq == seq) {
            return (int)g_patchMailbox.result;
        }
        if (p_waitPump) p_waitPump();
        uint64_t nowMs = sceKernelGetProcessTime() / 1000;
        if (nowMs - startMs >= 1500) break;
        sceKernelUsleep(500);
    }
    return 0;
}

int Runtime::PatchMailboxOp(uint32_t op, uint64_t addr, const void* want, const void* alt, size_t len) {
    if (!addr || !want || len == 0 || len > sizeof(PatchEntry::want))
        return 0;
    PatchEntry e;
    memset(&e, 0, sizeof(e));
    e.op = op;
    e.len = (uint32_t)len;
    e.addr = addr;
    memcpy(e.want, want, len);
    if (alt) memcpy(e.alt, alt, len);
    return PatchMailboxBatch(&e, 1u);
}

void* Runtime::AllocAnon(size_t len) {
    if (!len) return nullptr;
    size_t aligned = (len + 0x3FFFull) & ~0x3FFFull;
    void* addr = nullptr;
    if (p_sceKernelMapFlexibleMemory &&
        p_sceKernelMapFlexibleMemory(&addr, aligned, 3 /*PROT_CPU_RW*/, 0) == 0 && addr) {
        return addr;
    }
    addr = nullptr;
    if (p_sceKernelMapNamedFlexibleMemory &&
        p_sceKernelMapNamedFlexibleMemory(&addr, aligned, 3, 0, "vice_suite") == 0 && addr) {
        return addr;
    }
    if (p_mmap) {
        auto validMap = [](void* p) -> bool {
            uintptr_t a = (uintptr_t)p;
            return a >= 0x10000ull && a < 0xFFFFFFFFFFFF0000ull;
        };
        void* p = p_mmap((void*)0x200000000ull, aligned, 3, 0x3000, -1, 0);
        if (validMap(p)) return p;
        p = p_mmap(nullptr, aligned, 3, 0x1002, -1, 0);
        if (validMap(p)) return p;
        p = p_mmap(nullptr, aligned, 3, 0x3000, -1, 0);
        if (validMap(p)) return p;
    }
    return nullptr;
}

extern "C" {

#define LAZY_GOT(fn, rva) do { if (!p_##fn) p_##fn = (decltype(p_##fn))ReadGotImport(rva); } while (0)

int sceKernelVirtualQuery(const void* addr, int flags, SceKernelVirtualQueryInfo* info, size_t infoSize) {
    LAZY_GOT(sceKernelVirtualQuery, Offsets::GOT_sceKernelVirtualQuery);
    return p_sceKernelVirtualQuery ? p_sceKernelVirtualQuery(addr, flags, info, infoSize) : -1;
}
int sceKernelMprotect(const void* addr, size_t len, int prot) {
    LAZY_GOT(sceKernelMprotect, Offsets::GOT_sceKernelMprotect);
    return p_sceKernelMprotect ? p_sceKernelMprotect(addr, len, prot) : -1;
}
int sceKernelOpen(const char* path, int flags, int mode) {
    LAZY_GOT(sceKernelOpen, Offsets::GOT_sceKernelOpen);
    return p_sceKernelOpen ? p_sceKernelOpen(path, flags, mode) : -1;
}
int64_t sceKernelRead(int fd, void* buf, size_t nbytes) {
    LAZY_GOT(sceKernelRead, Offsets::GOT_sceKernelRead);
    return p_sceKernelRead ? p_sceKernelRead(fd, buf, nbytes) : -1;
}
int64_t sceKernelWrite(int fd, const void* buf, size_t nbytes) {
    LAZY_GOT(sceKernelWrite, Offsets::GOT_sceKernelWrite);
    return p_sceKernelWrite ? p_sceKernelWrite(fd, buf, nbytes) : -1;
}
int sceKernelClose(int fd) {
    LAZY_GOT(sceKernelClose, Offsets::GOT_sceKernelClose);
    return p_sceKernelClose ? p_sceKernelClose(fd) : -1;
}
int sceKernelMkdir(const char* path, int mode) {
    LAZY_GOT(sceKernelMkdir, Offsets::GOT_sceKernelMkdir);
    return p_sceKernelMkdir ? p_sceKernelMkdir(path, mode) : -1;
}
int sceKernelSleep(unsigned int seconds) {
    if (p_sceKernelSleep) return p_sceKernelSleep(seconds);
    LAZY_GOT(sceKernelUsleep, Offsets::GOT_sceKernelUsleep);
    if (!p_sceKernelUsleep) return -1;
    while (seconds--) p_sceKernelUsleep(1000000u);
    return 0;
}
int sceKernelUsleep(unsigned int microseconds) {
    LAZY_GOT(sceKernelUsleep, Offsets::GOT_sceKernelUsleep);
    return p_sceKernelUsleep ? p_sceKernelUsleep(microseconds) : -1;
}
uint64_t sceKernelGetProcessTime(void) {
    if (p_sceKernelGetProcessTime) return p_sceKernelGetProcessTime();
    if (p_sceKernelClockGettime) {
        SceKernelTimespec ts = { 0, 0 };
        if (p_sceKernelClockGettime(15 /*CLOCK_PROCTIME*/, &ts) == 0 ||
            p_sceKernelClockGettime(SCE_KERNEL_CLOCK_MONOTONIC, &ts) == 0) {
            return (uint64_t)ts.tv_sec * 1000000ull + (uint64_t)(ts.tv_nsec / 1000);
        }
    }
    return 0;
}
int sceKernelClockGettime(int clockId, SceKernelTimespec* tp) {
    return p_sceKernelClockGettime ? p_sceKernelClockGettime(clockId, tp) : -1;
}
int scePthreadAttrInit(ScePthreadAttr* attr) {
    LAZY_GOT(scePthreadAttrInit, Offsets::GOT_scePthreadAttrInit);
    return p_scePthreadAttrInit ? p_scePthreadAttrInit(attr) : -1;
}
int scePthreadAttrSetstacksize(ScePthreadAttr* attr, size_t stacksize) {
    LAZY_GOT(scePthreadAttrSetstacksize, Offsets::GOT_scePthreadAttrSetstacksize);
    return p_scePthreadAttrSetstacksize ? p_scePthreadAttrSetstacksize(attr, stacksize) : -1;
}
int scePthreadAttrDestroy(ScePthreadAttr* attr) {
    LAZY_GOT(scePthreadAttrDestroy, Offsets::GOT_scePthreadAttrDestroy);
    return p_scePthreadAttrDestroy ? p_scePthreadAttrDestroy(attr) : -1;
}
int scePthreadCreate(ScePthread* thread, const ScePthreadAttr* attr, void* (*entry)(void*), void* arg, const char* name) {
    LAZY_GOT(scePthreadCreate, Offsets::GOT_scePthreadCreate);
    return p_scePthreadCreate ? p_scePthreadCreate(thread, attr, entry, arg, name) : -1;
}
int scePthreadDetach(ScePthread thread) {
    return p_scePthreadDetach ? p_scePthreadDetach(thread) : 0;
}
int scePthreadMutexInit(ScePthreadMutex* mutex, const ScePthreadMutexattr* attr, const char* name) {
    LAZY_GOT(scePthreadMutexInit, Offsets::GOT_scePthreadMutexInit);
    return p_scePthreadMutexInit ? p_scePthreadMutexInit(mutex, attr, name) : -1;
}
int scePthreadMutexLock(ScePthreadMutex* mutex) {
    LAZY_GOT(scePthreadMutexLock, Offsets::GOT_scePthreadMutexLock);
    return p_scePthreadMutexLock ? p_scePthreadMutexLock(mutex) : -1;
}
int scePthreadMutexUnlock(ScePthreadMutex* mutex) {
    LAZY_GOT(scePthreadMutexUnlock, Offsets::GOT_scePthreadMutexUnlock);
    return p_scePthreadMutexUnlock ? p_scePthreadMutexUnlock(mutex) : -1;
}
int32_t sceVideoOutGetFlipStatus(int32_t handle, SceVideoOutFlipStatus* status) {
    LAZY_GOT(sceVideoOutGetFlipStatus, Offsets::GOT_sceVideoOutGetFlipStatus);
    return p_sceVideoOutGetFlipStatus ? p_sceVideoOutGetFlipStatus(handle, status) : -1;
}
#undef LAZY_GOT
int sceUserServiceGetInitialUser(SceUserServiceUserId* userId) {
    return p_sceUserServiceGetInitialUser ? p_sceUserServiceGetInitialUser(userId) : -1;
}
int sceNpGetState(SceUserServiceUserId userId, SceNpState* state) {
    return p_sceNpGetState ? p_sceNpGetState(userId, state) : -1;
}
int sceNpGetNpReachabilityState(SceUserServiceUserId userId, SceNpReachabilityState* state) {
    return p_sceNpGetNpReachabilityState ? p_sceNpGetNpReachabilityState(userId, state) : -1;
}

int vsnprintf(char* buf, size_t size, const char* fmt, va_list ap) {
    if (p_vsnprintf) return p_vsnprintf(buf, size, fmt, ap);
    return MiniVsnprintf(buf, size, fmt, ap);
}
int snprintf(char* buf, size_t size, const char* fmt, ...) {
    va_list ap;
    va_start(ap, fmt);
    int r = vsnprintf(buf, size, fmt, ap);
    va_end(ap);
    return r;
}
int printf(const char* fmt, ...) {
    if (!p_printf) return 0;
    char tmp[512];
    va_list ap;
    va_start(ap, fmt);
    int n = vsnprintf(tmp, sizeof(tmp), fmt, ap);
    va_end(ap);
    if (n > 0) p_printf("%s", tmp);
    return n;
}

void* memset(void* dst, int c, size_t n) {
    uint8_t* p = (uint8_t*)dst;
    while (n--) *p++ = (uint8_t)c;
    return dst;
}
void* memcpy(void* dst, const void* src, size_t n) {
    uint8_t* d = (uint8_t*)dst;
    const uint8_t* s = (const uint8_t*)src;
    while (n--) *d++ = *s++;
    return dst;
}
int memcmp(const void* a, const void* b, size_t n) {
    const uint8_t* x = (const uint8_t*)a;
    const uint8_t* y = (const uint8_t*)b;
    while (n--) {
        if (*x != *y) return (int)*x - (int)*y;
        x++; y++;
    }
    return 0;
}
size_t strlen(const char* s) {
    size_t n = 0;
    while (s[n]) n++;
    return n;
}
int strcmp(const char* a, const char* b) {
    while (*a && *a == *b) { a++; b++; }
    return (unsigned char)*a - (unsigned char)*b;
}
char* strcpy(char* dst, const char* src) {
    char* r = dst;
    while ((*dst++ = *src++)) {}
    return r;
}
char* strcat(char* dst, const char* src) {
    char* d = dst;
    while (*d) d++;
    while ((*d++ = *src++)) {}
    return dst;
}
const char* strstr(const char* haystack, const char* needle) {
    if (!*needle) return haystack;
    for (; *haystack; haystack++) {
        const char* h = haystack;
        const char* n = needle;
        while (*h && *n && *h == *n) { h++; n++; }
        if (!*n) return haystack;
    }
    return nullptr;
}

}
