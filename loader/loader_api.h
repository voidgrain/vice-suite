#pragma once
#include <stdint.h>
#include <stddef.h>

extern "C" {
extern const uint8_t g_menuElfStart[];
extern const uint8_t g_menuElfEnd[];
}

struct payload_args_t {
    int (*dlsym)(int handle, const char* sym, void** addr);
    int* rwpipe;
    int* rwpair;
    uint64_t kpipe_addr;
    uint64_t kdata_base;
    int* payloadout;
};

namespace Loader {

// GTA VI PPSA38500 01.002.001 offsets (firmware-agnostic)
constexpr uint64_t kGameEbootBaseDefault     = 0x400000ull;
constexpr uint64_t kGameImageSize            = 0xE7C8000ull;
constexpr uint64_t kGameMinImageSize         = 0xE700000ull;
constexpr uint64_t kGameMaxImageSize         = 0x12000000ull;
constexpr uint64_t kGameGotScePadReadState   = 0xA3EA780ull;
constexpr uint64_t kGameCheatTable2          = 0x9ECE1D0ull + 16ull;
constexpr uint64_t kGameCheatTable3          = 0x9ECE1D0ull + 24ull;
constexpr uint64_t kGameCheatHealRepair      = 0x53775C0ull;
constexpr uint64_t kGameCheatWantedUp        = 0x5377AC0ull;

// FreeBSD / PS5 immutable kernel syscall numbers
constexpr uint32_t kSysClockGettime          = 232u; // 0x0E8
constexpr uint32_t kSysMmap                  = 477u; // 0x1DD
constexpr uint32_t kSysDynlibDlsym           = 591u; // 0x24F
constexpr uint32_t kSysDynlibGetList         = 592u; // 0x250
constexpr uint32_t kSysDynlibGetList2        = 659u; // 0x293 (PS5 SDK 5.00+)

constexpr uint32_t kPatchMailboxMagic = 0x50415432u; // "PAT2"
constexpr uint32_t kPatchMaxBatch     = 4u;

struct PatchEntry {
    uint32_t op;         // 1=raw, 2=verify want/alt, 3=cave zero/want
    uint32_t len;        // 1..112
    uint64_t addr;
    uint8_t  want[112];
    uint8_t  alt[112];
};
static_assert(sizeof(PatchEntry) == 240, "PatchEntry size");

struct PatchMailbox {
    uint32_t magic;
    uint32_t daemonAlive;
    uint32_t reqSeq;
    uint32_t ackSeq;
    uint32_t result;
    uint32_t count;
    PatchEntry entries[kPatchMaxBatch];
};
static_assert(sizeof(PatchMailbox) == 984, "PatchMailbox size");

struct Syscalls {
    int     (*open)(const char*, int, int);
    int64_t (*read)(int, void*, size_t);
    int64_t (*write)(int, const void*, size_t);
    int     (*close)(int);
    int     (*mkdir)(const char*, int);
    void*   (*mmap)(void*, size_t, int, int, int, int64_t);
    int     (*munmap)(void*, size_t);
    int     (*socket)(int, int, int);
    int     (*connect)(int, const void*, uint32_t);
    int64_t (*send)(int, const void*, size_t, int);
    int64_t (*recv)(int, void*, size_t, int);
    int     (*sleep)(unsigned int);
    int     (*usleep)(unsigned int);
    int     (*getpid)(void);
    int     (*kill)(int, int);
};

extern Syscalls g_sys;

inline void z_memset(void* dst, int v, size_t n) {
    uint8_t* p = (uint8_t*)dst;
    while (n--) *p++ = (uint8_t)v;
}
inline void z_memcpy(void* dst, const void* src, size_t n) {
    uint8_t* d = (uint8_t*)dst;
    const uint8_t* s = (const uint8_t*)src;
    while (n--) *d++ = *s++;
}
inline size_t z_strlen(const char* s) {
    size_t n = 0;
    while (s[n]) n++;
    return n;
}
inline int z_strcmp(const char* a, const char* b) {
    while (*a && *a == *b) { a++; b++; }
    return (unsigned char)*a - (unsigned char)*b;
}
inline bool z_contains(const char* haystack, const char* needle) {
    if (!*needle) return true;
    for (; *haystack; haystack++) {
        const char* h = haystack;
        const char* n = needle;
        while (*h && *n && *h == *n) { h++; n++; }
        if (!*n) return true;
    }
    return false;
}
inline bool z_memeq(const uint8_t* a, const uint8_t* b, size_t n) {
    for (size_t i = 0; i < n; i++) if (a[i] != b[i]) return false;
    return true;
}
inline bool z_iszero(const uint8_t* a, size_t n) {
    for (size_t i = 0; i < n; i++) if (a[i] != 0) return false;
    return true;
}

const char* LogPath();
void LogLine(const char* msg);
void LogHex(const char* prefix, uint64_t val);
void Notify(const char* msg);

} // namespace Loader
